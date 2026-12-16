#pragma once
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <algorithm>
#include <cassert>
namespace RE {
struct NiPoint3 {
    float x{},y{},z{};
    float& operator[](int i){return i==0?x:i==1?y:z;}
    float operator[](int i) const{return i==0?x:i==1?y:z;}
    float Dot(NiPoint3 b) const{return x*b.x+y*b.y+z*b.z;}
    float SqrLength() const{return Dot(*this);}
    float Length() const{return std::sqrt(SqrLength());}
    NiPoint3 Cross(NiPoint3 b) const{return {y*b.z-z*b.y,z*b.x-x*b.z,x*b.y-y*b.x};}
    NiPoint3 operator+(NiPoint3 b) const{return {x+b.x,y+b.y,z+b.z};}
    NiPoint3 operator-(NiPoint3 b) const{return {x-b.x,y-b.y,z-b.z};}
    NiPoint3 operator*(float f) const{return {x*f,y*f,z*f};}
    NiPoint3 operator/(float f) const{return *this*(1/f);}
};
struct NiMatrix3 {
    float entry[3][3]={{1,0,0},{0,1,0},{0,0,1}};
    NiPoint3 operator*(NiPoint3 p)const{
        NiPoint3 r{};
        for(int i=0;i<3;i++) for(int k=0;k<3;k++) r[i]+=entry[i][k]*p[k];
        return r;
    }
    NiMatrix3 operator*(NiMatrix3 b)const{
        NiMatrix3 r;
        for(int i=0;i<3;i++)for(int j=0;j<3;j++){
            r.entry[i][j]=0;
            for(int k=0;k<3;k++)r.entry[i][j]+=entry[i][k]*b.entry[k][j];
        }
        return r;
    }
};
struct NiTransform {NiMatrix3 rotate;NiPoint3 translate;float scale=1;};
}
