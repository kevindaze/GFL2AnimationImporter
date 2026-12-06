using System.ComponentModel;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text;

namespace GFL2.Launcher;
internal static class Injector
{
    [DllImport("kernel32.dll", SetLastError=true)] static extern IntPtr OpenProcess(uint access,bool inherit,int pid);
    [DllImport("kernel32.dll", SetLastError=true)] static extern bool CloseHandle(IntPtr handle);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)] static extern IntPtr GetModuleHandle(string name);
    [DllImport("kernel32.dll", CharSet=CharSet.Ansi,ExactSpelling=true, SetLastError=true)] static extern IntPtr GetProcAddress(IntPtr module,string name);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)] static extern bool GetModuleHandleEx(uint flags,IntPtr address,out IntPtr module);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)] static extern uint GetModuleFileName(IntPtr module,StringBuilder path,int size);
    [DllImport("kernel32.dll", SetLastError=true)] static extern IntPtr VirtualAllocEx(IntPtr process,IntPtr address,nuint size,uint type,uint protect);
    [DllImport("kernel32.dll", SetLastError=true)] static extern bool VirtualFreeEx(IntPtr process,IntPtr address,nuint size,uint type);
    [DllImport("kernel32.dll", SetLastError=true)] static extern bool WriteProcessMemory(IntPtr process,IntPtr address,byte[] data,nuint size,out nuint written);
    [DllImport("kernel32.dll", SetLastError=true)] static extern IntPtr CreateRemoteThread(IntPtr process,IntPtr attributes,nuint stack,IntPtr start,IntPtr param,uint flags,out uint tid);
    [DllImport("kernel32.dll", SetLastError=true)] static extern uint WaitForSingleObject(IntPtr handle,uint milliseconds);
    [DllImport("kernel32.dll", SetLastError=true)] static extern bool GetExitCodeThread(IntPtr thread,out uint code);
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)] static extern bool QueryFullProcessImageName(IntPtr process,uint flags,StringBuilder path,ref uint size);
    static Exception Error(string text)=>new Win32Exception(Marshal.GetLastWin32Error(),text);
    public static string ExecutablePath(Process process)
    {
        // Path validation does not require reading the target's module memory.
        IntPtr handle=OpenProcess(0x1000,false,process.Id);
        if(handle==IntPtr.Zero)throw Error("無法查詢遊戲路徑。");
        try{var path=new StringBuilder(32768);uint size=(uint)path.Capacity;if(!QueryFullProcessImageName(handle,0,path,ref size))throw Error("無法讀取遊戲路徑。");return path.ToString();}
        finally{CloseHandle(handle);}
    }
    public static bool IsLoaded(Process process)
    {
        process.Refresh();
        foreach(ProcessModule m in process.Modules)if(string.Equals(m.ModuleName,"GFL2.LoungePose.dll",StringComparison.OrdinalIgnoreCase))
        {
            if(m.FileName==null||!Path.GetFullPath(m.FileName).Equals(Path.GetFullPath(RuntimeFiles.RuntimePath),StringComparison.OrdinalIgnoreCase))throw new InvalidOperationException("遊戲已載入其他目錄的模組，請先重啟遊戲。");
            return true;
        }
        return false;
    }
    public static void Load(Process process,string exe)
    {
        string stage="讀取遊戲路徑";
        try{LoadCore(process,exe,s=>{stage=s;RuntimeFiles.Log("Connection step: "+s);});}
        catch(Win32Exception ex)when(ex.NativeErrorCode==5)
        {
            RuntimeFiles.Log("Access denied at "+stage+"; launcherAdministrator="+RuntimeFiles.IsAdministrator);
            string action=RuntimeFiles.IsAdministrator?"啟動器已是系統管理員，遊戲行程仍拒絕存取。這次已停止連接，請保留 launcher.log 排查。":"請關閉這個模組啟動器，右鍵 GFL2.Launcher.exe 選「以系統管理員身分執行」，再連接。這次尚未完成模組載入。";
            throw new Win32Exception(5,"存取被拒（"+stage+"）。\n"+action);
        }
    }
    static void LoadCore(Process process,string exe,Action<string> step)
    {
        step("讀取遊戲路徑");
        string runningExe=ExecutablePath(process);
        if(!Path.GetFullPath(runningExe).Equals(Path.GetFullPath(exe),StringComparison.OrdinalIgnoreCase))throw new InvalidOperationException("執行中的遊戲與選擇路徑不同。");
        RuntimeFiles.CheckGame(exe);
        step("讀取遊戲模組清單");int startRva=RuntimeFiles.GetStartRva();bool loaded=IsLoaded(process);
        step("取得模組載入所需的行程權限");
        IntPtr handle=OpenProcess(0x0002|0x0008|0x0010|0x0020|0x0400,false,process.Id);
        if(handle==IntPtr.Zero)throw Error("無法開啟遊戲行程；請確認遊戲與啟動器的權限相同。");
        IntPtr memory=IntPtr.Zero,thread=IntPtr.Zero;bool pending=false;
        try
        {
            if(loaded){step("啟動已載入模組的初始化");StartRuntime(handle,process,startRva);return;}
            IntPtr loader=GetProcAddress(GetModuleHandle("kernel32.dll"),"LoadLibraryW");
            if(loader==IntPtr.Zero||!GetModuleHandleEx(0x00000004|0x00000002,loader,out var localModule))throw Error("找不到 LoadLibraryW。");
            var path=new StringBuilder(32768);if(GetModuleFileName(localModule,path,path.Capacity)==0)throw Error("無法取得系統模組。");
            string moduleName=Path.GetFileName(path.ToString());ProcessModule? remote=null;
            foreach(ProcessModule m in process.Modules)if(string.Equals(m.ModuleName,moduleName,StringComparison.OrdinalIgnoreCase)){remote=m;break;}
            if(remote==null)throw new InvalidOperationException("遊戲尚未載入 Windows 系統模組。");
            IntPtr remoteLoader=new(remote.BaseAddress.ToInt64()+loader.ToInt64()-localModule.ToInt64());
            byte[] bytes=Encoding.Unicode.GetBytes(RuntimeFiles.RuntimePath+"\0");
            step("配置模組路徑記憶體");
            memory=VirtualAllocEx(handle,IntPtr.Zero,(nuint)bytes.Length,0x3000,0x04);if(memory==IntPtr.Zero)throw Error("模組路徑配置失敗。");
            step("寫入模組路徑");
            if(!WriteProcessMemory(handle,memory,bytes,(nuint)bytes.Length,out var written)||written!=(nuint)bytes.Length)throw Error("模組路徑寫入失敗。");
            step("要求 Windows 載入模組");
            thread=CreateRemoteThread(handle,IntPtr.Zero,0,remoteLoader,memory,0,out _);if(thread==IntPtr.Zero)throw Error("無法載入模組。");
            pending=true;uint wait=WaitForSingleObject(thread,15000);if(wait!=0)throw new InvalidOperationException("模組載入仍未完成。請查看遊戲狀態與 runtime.log，再重試連接。");
            pending=false;if(!GetExitCodeThread(thread,out uint code))throw Error("無法取得模組載入結果。");
            if(code==0||!IsLoaded(process))throw new InvalidOperationException("Windows 未成功載入模組 DLL。");
            RuntimeFiles.Log("LoadLibrary returned successfully for pid="+process.Id);
            step("啟動模組初始化");
            StartRuntime(handle,process,startRva);
        }
        finally {if(thread!=IntPtr.Zero)CloseHandle(thread);if(memory!=IntPtr.Zero&&!pending)VirtualFreeEx(handle,memory,0,0x8000);CloseHandle(handle);}
    }
    static void StartRuntime(IntPtr handle,Process process,int rva)
    {
        process.Refresh();ProcessModule? module=null;
        foreach(ProcessModule m in process.Modules)if(string.Equals(m.ModuleName,"GFL2.LoungePose.dll",StringComparison.OrdinalIgnoreCase)){module=m;break;}
        if(module==null)throw new InvalidOperationException("載入後找不到模組，請查看 launcher.log。");
        var thread=CreateRemoteThread(handle,IntPtr.Zero,0,new IntPtr(module.BaseAddress.ToInt64()+rva),IntPtr.Zero,0,out _);
        if(thread==IntPtr.Zero)throw Error("無法啟動模組初始化。");
        CloseHandle(thread);RuntimeFiles.Log("Explicit GF2_Start dispatched for pid="+process.Id);
    }
}
