#pragma once
#include <cmath>
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace scope {
constexpr int W=384,H=216,N=W*H;
constexpr wchar_t mapName[]=L"Local\\ANR.Scope.SR.2";
constexpr wchar_t lockName[]=L"Local\\ANR.Scope.Lock.2";
struct Sample {float r,g,b,z,x,y;};
struct Meta {
    uint32_t width,height,flags,formats[3];
    float sx,sy;
};
struct Frame { Meta meta; Sample data[N]; };
struct Channel {
    uint64_t heartbeat,stamp,serial;
    uint32_t pid,status;
    Frame frame;
};
static_assert(sizeof(Sample)==24 && sizeof(Meta)==32);
inline float clean(float x,float limit=1e5f){
    return std::isfinite(x)&&std::abs(x)<limit?x:0;
}
inline uint32_t rgb(float r,float g,float b){
    auto u=[](float v){return uint32_t(std::clamp(clean(v),0.f,255.f));};
    return u(r)*65536+u(g)*256+u(b);
}
inline float normZ(float z,bool reversed){
    float t=std::clamp(clean(z),0.f,1.f);
    return std::log1p(4096*(reversed?t:1-t))/8.318f;
}
// Fit local projective flow with depth-dependent translation. Four robust
// reweighting passes keep minority moving objects from dominating the fit.
struct Fit {
    static constexpr int K=9;
    double a[K][2]{};
    struct Basis {
        double b[K];
        Basis(int i,float depth){
            double x=2.*(i%W)/W-1,y=2.*(i/W)/H-1,z=std::clamp(clean(depth),0.f,1.f);
            double t[K]={1,x,y,x*x,x*y,y*y,z,x*z,y*z};
            std::copy(t,t+K,b);
        }
    };
    float residual(const Sample& p,const Basis& t) const {
        double x=clean(p.x),y=clean(p.y);
        for(int k=0;k<K;k++){x-=a[k][0]*t.b[k];y-=a[k][1]*t.b[k];}
        return float(std::sqrt(x*x+y*y));
    }
    void train(const Frame& f,float threshold){
        for(int pass=0;pass<5;++pass){
            double m[K][K+2]{}; int good=0; if(pass>=2)for(int i=0;i<N;i+=13)good+=residual(f.data[i],Basis(i,f.data[i].z))<threshold;
            for(int y=2;y<H;y+=5)for(int x=2;x<W;x+=5){
                int i=y*W+x;
                auto& p=f.data[i]; Basis t(i,pass>=2?p.z:0.f);
                double r=residual(p,t)/(threshold*(pass==1?0.35:0.7));
                if(good>N*.8/13 && r>3.)continue;
                double w=pass?1./((1.+r*r)*(1.+r*r)):1.;
                for(int j=0;j<K;j++){
                    double v=w*t.b[j];
                    for(int k=0;k<K;k++)m[j][k]+=v*t.b[k];
                    m[j][K]+=v*clean(p.x);m[j][K+1]+=v*clean(p.y);
                }
            }
            for(int j=0;j<K;j++)m[j][j]+=1e-6;
            for(int j=0;j<K;j++){
                double d=m[j][j];
                for(int k=j;k<K+2;k++)m[j][k]/=d;
                for(int l=0;l<K;l++)if(l!=j){
                    double c=m[l][j];
                    for(int k=j;k<K+2;k++)m[l][k]-=c*m[j][k];
                }
            }
            for(int j=0;j<K;j++)for(int k=0;k<2;k++)a[j][k]=m[j][K+k];
        }
    }
};
struct Panels {
    uint32_t img[4][N];
    int changed=0;
    void render(const Frame& f,float threshold,bool flip=false,float exposure=1){
        Fit fit; fit.train(f,threshold);changed=0;
        for(int i=0;i<N;i++){
            auto& p=f.data[i];
            auto tone=[=](float x){float v=std::max(0.f,clean(x))*exposure;return 255*std::sqrt(v/(1+v));};
            img[0][i]=rgb(tone(p.r),tone(p.g),tone(p.b));
            float d=255*normZ(p.z,((f.meta.flags&8)!=0)^flip);
            img[1][i]=rgb(d,d,d);
            float x=clean(p.x),y=clean(p.y),len=std::sqrt(x*x+y*y);
            float gain=std::min(32.f,118.f/(len+0.001f));
            img[2][i]=rgb(128+x*gain,128+y*gain,32+len*gain*1.8f);
            bool moving=fit.residual(p,Fit::Basis(i,p.z))>threshold;
            changed+=moving;
            img[3][i]=moving?0xffa43a:0x071118;
        }
    }
};
inline void demo(Frame& f,int tick){
    f.meta={W,H,8,{0,0,0},1,1};
    int cx=192+int(108*std::sin(tick*.05));
    for(int y=0;y<H;y++)for(int x=0;x<W;x++){
        bool obj=std::abs(x-cx)<34&&std::abs(y-105)<40;
        float z=obj?.6f:.01f+y*.0006f;
        float stripe=((x+tick*2)/32+y/32)%2?.12f:.26f;
        f.data[y*W+x]={obj?2.f:.05f,obj?.26f:stripe,obj?.01f:stripe*2,z,
                      2.f+(x-W/2)*.003f+(obj?6.f:0.f),.004f*y};
    }
}
}
