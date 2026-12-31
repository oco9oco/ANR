#pragma once
// Optional, controller-side readings. Never load third party DLLs from the game directory.
struct Sensors {
    Time t=0;
    double gpu=-1,mem=-1,mhz=-1,temp=-1,watts=-1,cpu=-1;
    long long reasons=-1;
};
struct Monitor {
    HMODULE lib{};
    void* card{};
    bool ready=false;
    struct Util {unsigned gpu,memory;};
    using Dev=void*;
    template<class... A> bool call(const char* name,A... args){
        auto fn=lib?reinterpret_cast<int(*)(A...)>(GetProcAddress(lib,name)):nullptr;
        return fn&&fn(args...)==0;
    }
    void init(){
        lib=LoadLibraryExW(L"nvml.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
        ready=call("nvmlInit_v2");
        unsigned count=0;
        if(ready&&call("nvmlDeviceGetCount_v2",&count)&&count==1){
            Dev d=nullptr;
            if(call("nvmlDeviceGetHandleByIndex_v2",0u,&d))card=d;
        }
    }
    ~Monitor(){if(ready)call("nvmlShutdown");if(lib)FreeLibrary(lib);}
    Time cpuTime=0;
    unsigned pid=0;
    Sensors last;
    void poll(const Frame& f){
        auto t=now();
        if(pid==f.pid&&t-last.t<500000)return;
        Sensors s;s.t=t;
        HANDLE proc=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,f.pid);
        if(proc){
            FILETIME start,stop,k,u;
            if(GetProcessTimes(proc,&start,&stop,&k,&u)){
                auto n=[](FILETIME x){return (Time(x.dwHighDateTime)<<32)+x.dwLowDateTime;};
                Time total=n(k)+n(u);
                if(pid==f.pid&&cpuTime&&total>=cpuTime&&t>last.t)s.cpu=(total-cpuTime)*.1/(t-last.t);
                cpuTime=total;
            }else cpuTime=0;
            CloseHandle(proc);
        }else cpuTime=0;
        if(card&&f.vendor==0x10de){
            Util v{};unsigned val=0;unsigned long long flags=0;
            if(call("nvmlDeviceGetUtilizationRates",card,&v)){s.gpu=v.gpu;s.mem=v.memory;}
            if(call("nvmlDeviceGetClockInfo",card,0u,&val))s.mhz=val;
            if(call("nvmlDeviceGetTemperature",card,0u,&val))s.temp=val;
            if(call("nvmlDeviceGetPowerUsage",card,&val))s.watts=val*.001;
            if(call("nvmlDeviceGetCurrentClocksEventReasons",card,&flags)||
               call("nvmlDeviceGetCurrentClocksThrottleReasons",card,&flags))s.reasons=(long long)flags;
        }
        last=s;pid=f.pid;
    }
};
// Read only the fork's public channel signature and mode. Do not save its locator or any paths.
struct Audit {
    int session=-1,proxy=-1,real=-1,mode=-1;
    fs::path home;
    static int exists(const fs::path& p){
        std::error_code ec;auto x=fs::exists(p,ec);return ec?-1:int(x);
    }
    void check(const fs::path& exe){
        proxy=exists(exe.parent_path()/L"vulkan-1.dll");
        real=exists(exe.parent_path()/L"vulkan-1_real.dll");
        wchar_t path[32768];auto n=GetEnvironmentVariableW(L"LOCALAPPDATA",path,32768);
        if(!n||n>=32768)return;
        home=fs::path(path)/L"DoomPascalAlpha1";refresh();
    }
    void refresh(){
        if(home.empty())return;
        session=exists(home/L"session.json");mode=-1;
        auto path=home/L"build"/L"channel-v3"/L"rtx-v1";
        if(!exists(path)){mode=0;return;}
        std::ifstream stream(path,std::ios::binary);
        char token[32];if(!stream.read(token,32))return;
        std::wstring channel=L"Local\\DoomPascalRTX-";
        for(auto c:token){
            if(!(('0'<=c&&c<='9')||('a'<=c&&c<='f')))return;
            channel+=wchar_t(c);
        }
        auto map=OpenFileMappingW(FILE_MAP_READ,FALSE,channel.c_str());
        if(!map){if(GetLastError()==ERROR_FILE_NOT_FOUND)mode=0;return;}
        auto data=(const uint64_t*)MapViewOfFile(map,FILE_MAP_READ,0,0,16);
        if(data){
            if(data[0]==0x31585452&&(data[1]==1||data[1]==2))mode=int(data[1]);
            UnmapViewOfFile(data);
        }
        CloseHandle(map);
    }
    const wchar_t* status()const{
        if(mode==1)return L"OFF / LEAN channel active";
        if(mode==2)return L"BASELINE channel active";
        if(mode<0||session<0||real<0||proxy<0)return L"Check incomplete";
        if(session)return L"Session record found - check recovery";
        if(proxy||real)return L"Local Vulkan file found - origin unknown";
        return L"No fork session or local loader found";
    }
};
