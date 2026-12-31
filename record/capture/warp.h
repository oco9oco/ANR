#pragma once
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdio>
namespace warp {
using Time=int64_t;
constexpr int M=1024,N=512;
struct Mouse{Time t;int x,y;};
struct Config{
    float hfov=105,counts360=12000,windowMs=5,limitDeg=1.5f;
    int enabled=0,invert=0,epoch=0;
};
struct Push{float tx,ty,yaw,pitch;};
struct Result{
    Time t,oldInput,newInput;
    int dx,dy;
    Push p;
};
struct History{
    Mouse m[M]{};
    unsigned n=0;
    void add(Mouse s){m[n++%M]=s;}
    Result read(Time now,Config c,float aspect) const {
        Result r{};r.t=now;
        Time cutoff=now-Time(std::clamp(c.windowMs,1.f,24.f)*1000);
        for(unsigned i=0;i<std::min(n,unsigned(M));i++){
            auto a=m[(n-1-i)%M];
            if(a.t>now)continue;
            if(now-a.t>50000)break;
            if(!r.newInput)r.newInput=a.t;
            if(a.t<=cutoff){r.oldInput=a.t;break;}
            r.dx+=std::clamp(a.x,-32768,32768);r.dy+=std::clamp(a.y,-32768,32768);
        }
        constexpr float rad=.01745329252f;
        float k=360*rad/std::clamp(c.counts360,500.f,200000.f);
        float limit=rad*std::clamp(c.limitDeg,.1f,4.f);
        float tx=std::tan(std::clamp(c.hfov,40.f,155.f)*rad*.5f);
        r.p={tx,tx/aspect,std::clamp(k*r.dx,-limit,limit),
             std::clamp(k*r.dy*(c.invert?-1:1),-limit,limit)};
        return r;
    }
};
enum Status{Waiting,Running,Unsupported,NoGraphics,InitFailed,SubmitFailed,Inactive,Busy,Multiple,Released,UnknownQueue,MissingWait,QueueChanged};
enum Route{Direct,Bridge,Bypass};
struct QueueInfo {
    int family=-1,work=-1;
    unsigned flags=0,known=0,waits=0;
    Route route=Bypass;
    Status reason=Waiting;
};
inline Status chooseQueue(QueueInfo& q,bool shared,bool spare,int graphicsFamily){
    if(q.family<0)return UnknownQueue;
    if(q.flags&1u){q.work=q.family;q.route=Direct;return Running;}
    if(!shared||!spare)return NoGraphics;
    if(!q.waits)return MissingWait;
    q.work=graphicsFamily;q.route=Bridge;return Running;
}
struct Record{
    QueueInfo queue;
    Result input;
    Config config;
    double gpuMs=-1,readyMs=-1,uncertainty=-1;
    unsigned width=0,height=0;
    int applied=0;
    double age() const{
        Time t=applied?input.newInput:input.oldInput;
        return t&&readyMs>=0?readyMs+(input.t-t)*.001:-1;
    }
};

struct Bus{
    Time heartbeat;
    uint32_t pid,status,head;
    Config config;
    History mouse;
    Record log[N];
};
struct Stats{
    double elapsed=0,gpu=0,ready=0,age=0,worst=0;
    unsigned frames=0,g=0,r=0,a=0;
    void add(const Record& x,double ms){
        if(ms<=0||ms>1000)return;
        elapsed+=ms;frames++;worst=std::max(worst,ms);
        if(x.gpuMs>=0){gpu+=x.gpuMs;g++;}
        if(x.readyMs>=0){ready+=x.readyMs;r++;}
        if(x.age()>=0){age+=x.age();a++;}
    }
    double fps() const{return elapsed?frames*1000/elapsed:0;}
};
#ifdef _WIN32
inline Time freq(){LARGE_INTEGER f;QueryPerformanceFrequency(&f);return f.QuadPart;}
inline Time us(Time ticks){static const Time f=freq();return ticks/f*1000000+ticks%f*1000000/f;}
inline Time now(){LARGE_INTEGER t;QueryPerformanceCounter(&t);return us(t.QuadPart);}
struct Link{
    HANDLE mutex{},mem{};Bus* b{};
    bool open(bool owner){
        constexpr auto key=L"Local\\Scope02.Warp.4",lock=L"Local\\Scope02.Lock.4";
        mutex=owner?CreateMutexW(nullptr,FALSE,lock):OpenMutexW(SYNCHRONIZE|MUTEX_MODIFY_STATE,FALSE,lock);
        mem=owner?CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Bus),key):
                  OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,key);
        if(mem)b=(Bus*)MapViewOfFile(mem,FILE_MAP_ALL_ACCESS,0,0,sizeof(Bus));
        return b&&mutex;
    }
    bool take(int timeout=0){
        if(!b||!mutex)return false;
        auto x=WaitForSingleObject(mutex,timeout);return x==WAIT_OBJECT_0||x==WAIT_ABANDONED;
    }
    void drop(){ReleaseMutex(mutex);}
    void close(){
        if(b)UnmapViewOfFile(b);
        if(mem)CloseHandle(mem);
        if(mutex)CloseHandle(mutex);
        b=nullptr;mem=mutex=nullptr;
    }
};
#endif
}
