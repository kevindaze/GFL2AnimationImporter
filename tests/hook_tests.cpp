// Exercise production shared-entry routing with executable stubs, without the game.
#include "../native/runtime.cpp"
#include <iostream>
struct StubMethod{void* entry;};
StubMethod* testLate=nullptr;StubMethod* testExit=nullptr;
Method Lookup(Obj,const char* name,int){return std::string(name)=="LateUpdate"?static_cast<Method>(testLate):static_cast<Method>(testExit);}
void CheckHook(bool condition,const char* failure){if(!condition)throw std::runtime_error(failure);}
int lateCalls=0,exitCalls=0;bool lateAfterOriginal=true,exitBeforeOriginal=true;
void SeenLate(Obj object){++lateCalls;lateAfterOriginal&=*static_cast<int*>(object)==1;}
void SeenExit(Obj object){++exitCalls;exitBeforeOriginal&=*static_cast<int*>(object)==0;}
void Dummy(Obj,Method){}
int renderCalls=0;
void TestRender(Method method){CheckHook(method==reinterpret_cast<Method>(0x1234),"render metadata preserved");++renderCalls;} 
void ExerciseFaultCapture(){
 __try{ULONG_PTR arguments[]{0,0x1234};RaiseException(EXCEPTION_ACCESS_VIOLATION,0,2,arguments);}
 __except(CaptureNativeFault(GetExceptionInformation())){}
}
int main(){
 auto code=static_cast<unsigned char*>(VirtualAlloc(nullptr,4096,MEM_RESERVE|MEM_COMMIT,PAGE_EXECUTE_READWRITE));
 if(!code)return 1;
 memset(code,0x90,4096);for(int i=0;i<8;i++){code[i*64]=0xFF;code[i*64+1]=0x01;code[i*64+32]=0xC3;}
 FlushInstructionCache(GetCurrentProcess(),code,4096);
 try{
  home=fs::current_path()/L"build";
  CheckHook(MH_Initialize()==MH_OK,"MinHook init");
  api.il2cpp_class_get_method_from_name=&Lookup;observeLate=&SeenLate;observeExit=&SeenExit;
  StubMethod late1{code},exit1{code},late2{code},exit2{code},unrelated{code};
  testLate=&late1;testExit=&exit1;Install(reinterpret_cast<Obj>(1),0,"OnDestroy");
  testLate=&late2;testExit=&exit2;Install(reinterpret_cast<Obj>(1),1,"OnDestroy");
  CheckHook(sharedHooks[0].routes.size()==4,"shared native thunk must hold four distinct method routes");
  CheckHook(MH_EnableHook(code)==MH_OK,"enable shared hook");
  auto call=reinterpret_cast<Callback>(code);
  int value=0;call(&value,&late1);CheckHook(value==1&&lateCalls==1&&exitCalls==0,"first LateUpdate dispatch");
  value=0;call(&value,&late2);CheckHook(value==1&&lateCalls==2&&exitCalls==0,"second LateUpdate dispatch");
  value=0;call(&value,&exit1);CheckHook(value==1&&lateCalls==2&&exitCalls==1,"first exit dispatch");
  value=0;call(&value,&exit2);CheckHook(value==1&&lateCalls==2&&exitCalls==2,"second exit dispatch");
  value=0;call(&value,&unrelated);CheckHook(value==1&&lateCalls==2&&exitCalls==2,"unrelated methods must only call original");
  value=0;call(&value,nullptr);CheckHook(value==1&&lateCalls==2&&exitCalls==2,"null method identity must only call original");
  CheckHook(lateAfterOriginal&&exitBeforeOriginal,"lifecycle observer ordering");
  MH_DisableHook(MH_ALL_HOOKS);
  StubMethod late3{code+128},badExit{reinterpret_cast<void*>(1)};testLate=&late3;testExit=&badExit;bool rejected=false;
  try{Install(reinterpret_cast<Obj>(1),2,"OnDestroy");}catch(const std::exception&){rejected=true;}
  CheckHook(rejected,"nonexecutable exit must be rejected");void* original=nullptr;
  CheckHook(MH_CreateHook(code+128,reinterpret_cast<void*>(&Dummy),&original)==MH_OK,"failed pair must remove new native hook");MH_RemoveHook(code+128);
  StubMethod late4{code};testLate=&late4;testExit=&badExit;rejected=false;
  try{Install(reinterpret_cast<Obj>(1),3,"OnDestroy");}catch(const std::exception&){rejected=true;}
  CheckHook(rejected&&sharedHooks[0].routes.size()==4,"failed pair on shared thunk must preserve existing routes");
  originalRender=&TestRender; renderReady=false;
  RenderEntry(reinterpret_cast<Method>(0x1234));
  CheckHook(renderCalls==1,"render original runs before initialization");
  renderReady=true; faulted=true;
  RenderEntry(reinterpret_cast<Method>(0x1234));
  CheckHook(renderCalls==2,"render original preserved after pose fault");
  renderReady=false;
  ExerciseFaultCapture();
  std::ifstream dump(home/L"native-fault.dmp",std::ios::binary);
  std::vector<char> dumpBytes((std::istreambuf_iterator<char>(dump)),std::istreambuf_iterator<char>());
  CheckHook(dumpBytes.size()>sizeof(MINIDUMP_HEADER),"native fault minidump must be written");
  PMINIDUMP_DIRECTORY directory=nullptr;void* exceptionData=nullptr;ULONG exceptionSize=0;
  CheckHook(MiniDumpReadDumpStream(dumpBytes.data(),ExceptionStream,&directory,&exceptionData,&exceptionSize)!=FALSE,"native fault dump must contain an exception stream");
  CheckHook(exceptionSize>=sizeof(MINIDUMP_EXCEPTION_STREAM)&&static_cast<MINIDUMP_EXCEPTION_STREAM*>(exceptionData)->ExceptionRecord.ExceptionCode==EXCEPTION_ACCESS_VIOLATION,"native fault dump must preserve the exception code");
  MH_Uninitialize();VirtualFree(code,0,MEM_RELEASE);
  std::cout<<"PASS: shared entry routing and rollback; native exception context capture and minidump exception stream\n";return 0;
 }catch(const std::exception&e){MH_Uninitialize();VirtualFree(code,0,MEM_RELEASE);std::cerr<<e.what()<<'\n';return 1;}
}

