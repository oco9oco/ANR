#pragma once
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <vector>
#include <cmath>
namespace meter {
using Time=int64_t;
constexpr unsigned N=4096;
struct Frame {
    Time t=0, present=0, acquire=-1, sampleTime=0, queryCost=0;
    uint64_t usage=0,budget=0,nonlocal=0,capacity=0;
    unsigned pid=0,id=0,width=0,height=0,mode=0,vendor=0,sequence=0;
    int focus=0,gameLoader=-1;
    uint64_t rays=0, indirect=0, builds=0;
    char gpu[256]{};
};
struct Bus { unsigned head; Frame frames[N]; };
struct Stats{
    std::vector<double> ms;
    double elapsed=0;
    void add(double x){ms.push_back(x);elapsed+=x;}
    double fps()const{return elapsed>0?1000*ms.size()/elapsed:0;}
    double percentile(double p)const{
        if(ms.empty())return 0;
        auto temp=ms;
        auto n=size_t(std::ceil(temp.size()*p))-1;
        std::nth_element(temp.begin(),temp.begin()+n,temp.end());
        return temp[n];
    }
};
enum Valid { Good,First,Background,Recreated,Gap,Lost };
inline Valid classify(const Frame& prev,const Frame& f){
    if(!prev.t)return First;
    if(!prev.focus||!f.focus)return Background;
    if(prev.pid!=f.pid||prev.id!=f.id||prev.width!=f.width||prev.height!=f.height)return Recreated;
    if(f.sequence!=prev.sequence+1)return Lost;
    if(f.t<=prev.t||f.t-prev.t>500000)return Gap;
    return Good;
}
#ifdef _WIN32
inline Time now(){
    LARGE_INTEGER t;
    static const auto hz=[](){LARGE_INTEGER f;QueryPerformanceFrequency(&f);return f.QuadPart;}();
    QueryPerformanceCounter(&t);return t.QuadPart/hz*1000000+(t.QuadPart%hz)*1000000/hz;
}
struct Link{
    HANDLE mem{},mutex{};
    Bus* b{};
    bool open(bool owner){
        constexpr auto key=L"Local\\ScopeMeter03.Bus.1",guard=L"Local\\ScopeMeter03.Lock.1";
        mutex=owner?CreateMutexW(nullptr,FALSE,guard):OpenMutexW(SYNCHRONIZE|MUTEX_MODIFY_STATE,FALSE,guard);
        mem=owner?CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Bus),key):
            OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,key);
        if(mem)b=(Bus*)MapViewOfFile(mem,FILE_MAP_ALL_ACCESS,0,0,sizeof(Bus));
        return mutex&&b;
    }
    bool take(unsigned ms=0){
        if(!b||!mutex)return false;
        DWORD x=WaitForSingleObject(mutex,ms);
        return x==WAIT_OBJECT_0||x==WAIT_ABANDONED;
    }
    void drop(){ReleaseMutex(mutex);}
    void close(){
        if(b)UnmapViewOfFile(b);
        if(mem)CloseHandle(mem);
        if(mutex)CloseHandle(mutex);
        *this={};
    }
};
#endif
}
