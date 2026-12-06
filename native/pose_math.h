#pragma once
#include <cmath>
#include <algorithm>

struct Vec { float x=0,y=0,z=0; };
struct Quat { float x=0,y=0,z=0,w=1; };
struct Mat4 { float m[16]{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}; };

inline Vec operator+(Vec a,Vec b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline Vec operator-(Vec a,Vec b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
inline Vec operator*(Vec a,float f){return {a.x*f,a.y*f,a.z*f};}
inline float Dot(Vec a,Vec b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline Vec Cross(Vec a,Vec b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline Vec Unit(Vec v){float n=std::sqrt(Dot(v,v));return n>1e-6f?v*(1.f/n):Vec{};}
inline bool Finite(Vec v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);}
inline Vec Lerp(Vec a,Vec b,float t){return {a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t,a.z+(b.z-a.z)*t};}
inline bool SameVec(Vec a,Vec b,float eps=1e-5f){return std::abs(a.x-b.x)<eps&&std::abs(a.y-b.y)<eps&&std::abs(a.z-b.z)<eps;}

inline float Dot(Quat a,Quat b){return a.x*b.x+a.y*b.y+a.z*b.z+a.w*b.w;}
inline Quat Unit(Quat q){float n=std::sqrt(Dot(q,q));return n>1e-6f?Quat{q.x/n,q.y/n,q.z/n,q.w/n}:Quat{};}
inline Quat Inverse(Quat q){return {-q.x,-q.y,-q.z,q.w};}
inline Quat operator*(Quat a,Quat b){return Unit({a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w,a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z});}
inline Quat FromTo(Vec a,Vec b){a=Unit(a);b=Unit(b);float d=std::clamp(Dot(a,b),-1.f,1.f);if(d < -.9999f){Vec ax=Unit(Cross(a,std::abs(a.x)<.8f?Vec{1,0,0}:Vec{0,1,0}));return {ax.x,ax.y,ax.z,0};}Vec c=Cross(a,b);return Unit({c.x,c.y,c.z,1+d});}
inline Quat Blend(Quat a,Quat b,float t){if(Dot(a,b)<0)b={-b.x,-b.y,-b.z,-b.w};return Unit({a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t,a.z+(b.z-a.z)*t,a.w+(b.w-a.w)*t});}
inline bool Same(Quat a,Quat b){return std::abs(Dot(Unit(a),Unit(b)))>.999999f;}
inline bool Valid(Quat q){float n=Dot(q,q);return std::isfinite(n)&&n>.5f&&n<1.5f;}

inline Vec Rotate(Quat q,Vec v){
 Quat p{v.x,v.y,v.z,0};
 Quat qi=Inverse(q);
 Quat r{q.w*p.x+q.x*p.w+q.y*p.z-q.z*p.y,
        q.w*p.y-q.x*p.z+q.y*p.w+q.z*p.x,
        q.w*p.z+q.x*p.y-q.y*p.x+q.z*p.w,
        q.w*p.w-q.x*p.x-q.y*p.y-q.z*p.z};
 return {r.w*qi.x+r.x*qi.w+r.y*qi.z-r.z*qi.y,
         r.w*qi.y-r.x*qi.z+r.y*qi.w+r.z*qi.x,
         r.w*qi.z+r.x*qi.y-r.y*qi.x+r.z*qi.w};
}

inline Quat EulerDegrees(float xDeg,float yDeg,float zDeg){
 constexpr float halfRad=0.00872664626f;
 float hx=xDeg*halfRad,hy=yDeg*halfRad,hz=zDeg*halfRad;
 Quat qx{std::sin(hx),0,0,std::cos(hx)};
 Quat qy{0,std::sin(hy),0,std::cos(hy)};
 Quat qz{0,0,std::sin(hz),std::cos(hz)};
 return qy*qx*qz;
}

inline Quat YawPitch(float yawDeg,float pitchDeg){
 constexpr float halfRad=0.00872664626f;
 float hy=yawDeg*halfRad,hp=pitchDeg*halfRad;
 return Quat{0,std::sin(hy),0,std::cos(hy)}*Quat{std::sin(hp),0,0,std::cos(hp)};
}
