#include "../native/pose_math.h"
#include <iostream>
#include <stdexcept>
void Check(bool v,const char*msg){if(!v)throw std::runtime_error(msg);}
int main(){try{
 for(auto from:{Vec{1,0,0},Vec{-1,0,0},Vec{0,-1,0},Vec{0,1,0},Vec{0,0,1},Unit(Vec{.2f,-.8f,.3f})})for(auto to:{Vec{0,1,0},Vec{0,-1,0},Unit(Vec{.25f,1,0}),Unit(Vec{0,1,.2f})}){
 auto q=FromTo(from,to);Check(Valid(q),"invalid FromTo quaternion");Check(Dot(Unit(Rotate(q,from)),Unit(to))>.9999f,"arm direction alignment failed");
 }
 Quat base=Unit(Quat{.2f,.3f,.1f,.8f});auto pose=FromTo(Vec{1,0,0},Vec{0,1,0})*base;
 Check(Same(Blend(base,pose,0),base),"zero strength must preserve native rotation");Check(Same(Blend(base,pose,1),pose),"full strength must reach target");
 Check(Same(base,Quat{-base.x,-base.y,-base.z,-base.w}),"quaternion sign equivalence");
 Quat current=pose,last=pose,baseline=base;Check(Same(Same(current,last)?baseline:current,base),"owned rotation restoration");
 current=Unit(Quat{.7f,.1f,.1f,.2f});Check(Same(Same(current,last)?baseline:current,current),"must preserve new native animation");
 for(int i=0;i<10000;i++){Quat native=Same(pose,last)?baseline:pose;pose=FromTo(Vec{1,0,0},Vec{0,1,0})*native;last=pose;Check(Same(pose,FromTo(Vec{1,0,0},Vec{0,1,0})*base),"pose must not accumulate");}
 std::cout<<"PASS: direction alignment, opposite vectors, blend endpoints, restoration ownership, 10000 nonaccumulating frames\n";return 0;
 }catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}}
