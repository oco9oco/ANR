#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <string>
#include <filesystem>
#include <vector>
#include <deque>
#include "warp.h"
using namespace warp;
namespace fs=std::filesystem;
namespace {
Link channel;
Config cfg;
DWORD game=0;
unsigned status=Waiting,head=0,dropped=0;
Stats stats[2];
Record prev;
Time changed=0;
std::deque<Time> recent;
bool recording=false,cal=false,writeError=false;
bool frozen=false;
int64_t counts=0;
fs::path dir,configPath,logPath;
FILE* csv=nullptr;
bool foreground(){
    DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);
    return pid&&pid==game;
}
void reset(){
    stats[0]=stats[1]=Stats{};dropped=0;
    cfg.epoch++;changed=now();recent.clear();
}
void save(){
    wchar_t tmp[64];
    auto write=[&](const wchar_t* k,float f){
        swprintf_s(tmp,L"%.3f",f);WritePrivateProfileStringW(L"Warp",k,tmp,configPath.c_str());
    };
    write(L"Counts360",cfg.counts360);write(L"HFov",cfg.hfov);
    write(L"WindowMs",cfg.windowMs);write(L"LimitDegrees",cfg.limitDeg);write(L"InvertY",float(cfg.invert));
}
void readSettings(){
    auto read=[](const wchar_t* k,float def,float lo,float hi){
        wchar_t tmp[64];GetPrivateProfileStringW(L"Warp",k,L"",tmp,64,configPath.c_str());
        float f=float(_wtof(tmp));return f>=lo&&f<=hi?f:def;
    };
    cfg.counts360=read(L"Counts360",12000,500,200000);
    cfg.hfov=read(L"HFov",105,40,155);cfg.windowMs=read(L"WindowMs",5,1,24);
    cfg.limitDeg=read(L"LimitDegrees",1.5f,.1f,4);cfg.invert=int(read(L"InvertY",0,0,1));
}
void start(){
    SYSTEMTIME t;GetLocalTime(&t);
    wchar_t name[128];swprintf_s(name,L"Scope-%04d%02d%02d-%02d%02d%02d-%03d.csv",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
    logPath=dir/name;
    writeError=_wfopen_s(&csv,logPath.c_str(),L"wb")!=0;
    if(!csv)return;
    fprintf(csv,"qpc_us,warp,accepted,interval_ms,gpu_pass_ms,submit_sample_to_gpu_end_ms,estimated_input_age_at_gpu_end_ms,clock_deviation_ms,dx,dy,yaw_rad,pitch_rad,width,height,hfov,counts360,window_ms,cap_deg,invert_y,epoch\n");
    recording=true;reset();
}
void stop(){
    if(!csv)return;
    recording=false;
    if(fclose(csv))writeError=true;csv=nullptr;
    auto summary=logPath;summary.replace_extension(L".summary.csv");
    FILE* out=nullptr;
    if(_wfopen_s(&out,summary.c_str(),L"wb")){writeError=true;return;}
    fprintf(out,"mode,intervals,seconds,fps,mean_frame_ms,worst_frame_ms,gpu_pass_ms,ready_ms,estimated_age_ms,age_samples,ring_overflow\n");
    for(int i=0;i<2;i++){
        auto& s=stats[i];
        fprintf(out,"%s,%u,%.3f,%.2f,%.3f,%.3f,",i?"ON":"OFF",s.frames,s.elapsed/1000,s.fps(),s.frames?s.elapsed/s.frames:0,s.worst);
        if(s.g)fprintf(out,"%.4f",s.gpu/s.g);fputc(',',out);
        if(s.r)fprintf(out,"%.4f",s.ready/s.r);fputc(',',out);
        if(s.a)fprintf(out,"%.4f",s.age/s.a);
        fprintf(out,",%u,%u\n",s.a,dropped);
    }
    fclose(out);
}
void process(const Record& r){
    if(r.config.epoch!=cfg.epoch||r.input.t<changed)return;
    double dt=(r.input.t-prev.input.t)*.001;
    if(dt<=0)return;
    if(dt>500||prev.applied!=r.applied)recent.clear();
    recent.push_back(r.input.t);
    while(recent.size()>1&&r.input.t-recent.front()>1000000)recent.pop_front();
    bool good=r.input.t-changed>=1000000&&dt<500&&prev.config.epoch==r.config.epoch&&prev.applied==r.applied&&
        r.width==prev.width&&r.height==prev.height;
    if(good&&!frozen)stats[r.applied?1:0].add(r,dt);
    if(csv){
        fprintf(csv,"%lld,%d,%d,%.4f,",r.input.t,r.applied,int(good),dt);
        for(double x:{r.gpuMs,r.readyMs,r.age(),r.uncertainty}){
            if(x>=0)fprintf(csv,"%.5f",x);fputc(',',csv);
        }
        auto& c=r.config;
        fprintf(csv,"%d,%d,%.6f,%.6f,%u,%u,%.2f,%.1f,%.2f,%.2f,%d,%d\n",r.input.dx,r.input.dy,
            r.applied?r.input.p.yaw:0,r.applied?r.input.p.pitch:0,r.width,r.height,c.hfov,c.counts360,
            c.windowMs,c.limitDeg,c.invert,c.epoch);
    }
    prev=r;
}
bool down(int k){
    static bool held[256]{};
    bool on=(GetAsyncKeyState(k)&0x8000)!=0;bool pressed=on&&!held[k];held[k]=on;return pressed;
}
void tick(HWND w){
    bool active=foreground()||GetForegroundWindow()==w;
    if(active){
        if(down(VK_F8)&&!cal){
            cfg.enabled=!cfg.enabled;cfg.epoch++;changed=now();recent.clear();
        }
        if(down(VK_F9)&&!cal){
            if(recording){stop();frozen=true;}
            else{frozen=false;start();}
        }
        if(!recording){
            if(down(VK_F10)){reset();frozen=false;}
            if(down(VK_F7)){
                if(!cal){counts=0;cfg.enabled=0;cal=true;}
                else{
                    auto mag=std::abs(counts);
                    if(mag>=500&&mag<=200000)cfg.counts360=float(mag);
                    cal=false;save();
                }
                reset();frozen=false;
            }
            if(GetForegroundWindow()==w){
                auto old=cfg;
                if(down(VK_LEFT))cfg.windowMs=std::max(1.f,cfg.windowMs-.5f);
                if(down(VK_RIGHT))cfg.windowMs=std::min(24.f,cfg.windowMs+.5f);
                if(down(VK_UP))cfg.hfov=std::min(155.f,cfg.hfov+1);
                if(down(VK_DOWN))cfg.hfov=std::max(40.f,cfg.hfov-1);
                if(down('I'))cfg.invert=!cfg.invert;
                if(memcmp(&old,&cfg,sizeof(cfg))){reset();frozen=false;save();}
            }
        }
    }
    static Record pending[N];
    if(!channel.take(1))return;
    auto b=channel.b;
    game=b->pid;status=b->status;
    b->config=cfg;b->heartbeat=now();
    if(b->head-head>N){dropped+=b->head-head-N;head=b->head-N;prev={};}
    int n=0;
    while(head!=b->head&&n<N){pending[n++]=b->log[head%N];head++;}
    channel.drop();
    for(int j=0;j<n;j++)process(pending[j]);
    static Time repaint=0;
    if(now()-repaint>100000){
        repaint=now();InvalidateRect(w,nullptr,FALSE);
        if(csv&&fflush(csv))writeError=true;
    }
}
void paint(HWND w){
    PAINTSTRUCT ps;auto screen=BeginPaint(w,&ps);RECT area;GetClientRect(w,&area);
    auto dc=CreateCompatibleDC(screen);auto bmp=CreateCompatibleBitmap(screen,area.right,area.bottom);
    auto prior=SelectObject(dc,bmp);
    auto fill=[&](RECT rc,COLORREF c){auto b=CreateSolidBrush(c);FillRect(dc,&rc,b);DeleteObject(b);};
    fill(area,RGB(14,20,29));SetBkMode(dc,TRANSPARENT);
    constexpr auto aqua=RGB(79,224,193),muted=RGB(158,179,203),white=RGB(236,241,250),amber=RGB(255,185,85);
    auto line=[&](int x,int y,int size,COLORREF c,const char* text){
        auto font=CreateFontW(-size,0,0,0,500,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Consolas");
        auto old=SelectObject(dc,font);SetTextColor(dc,c);TextOutA(dc,x,y,text,lstrlenA(text));SelectObject(dc,old);DeleteObject(font);
    };
    const char* labels[]={"WAITING FOR GAME","LIVE","UNSUPPORTED SWAPCHAIN","NO GRAPHICS QUEUE","PIPELINE INIT FAILED","SUBMIT FAILED","GAME NOT FOCUSED","SLOT BUSY","MULTIPLE SWAPCHAINS","SWAPCHAIN RELEASED"};
    bool fresh=now()-prev.input.t<800000&&prev.config.epoch==cfg.epoch;
    char tmp[256];
    sprintf_s(tmp,"SCOPE  0.2   /   FRAME WARP      %s     %s",status==Running&&!fresh?"WAITING FOR FRAMES":labels[std::min(status,9u)],recording?"REC":frozen?"SAVED":"MONITOR");
    line(24,19,18,aqua,tmp);
    double fps=recent.size()>1&&recent.back()>recent.front()?(recent.size()-1)*1e6/(recent.back()-recent.front()):0;
    sprintf_s(tmp,"%s    %5.1f FPS   %ux%u",fresh?(prev.applied?"ON ":"OFF"):(cfg.enabled?"ON ?":"OFF?"),fresh?fps:0,prev.width,prev.height);
    line(24,56,31,white,tmp);
    line(24,112,16,muted,"MODE    SEC     FPS    FRAME    GPU PASS    READY   AGE EST.    SAMPLES");
    for(int i=0;i<2;i++){
        auto& s=stats[i];int y=145+i*52;
        fill({16,y-8,750,y+32},RGB(24,34,47));
        sprintf_s(tmp,"%-4s %6.1f %7.1f %8.2f",i?"ON":"OFF",s.elapsed/1000,s.fps(),s.frames?s.elapsed/s.frames:0);
        line(24,y,17,i?aqua:white,tmp);
        auto val=[&](int x,double total,unsigned count){
            if(count)sprintf_s(tmp,"%7.2f",total/count);else strcpy_s(tmp,"     --");
            line(x,y,17,white,tmp);
        };
        val(316,s.gpu,s.g);val(413,s.ready,s.r);val(512,s.age,s.a);
        sprintf_s(tmp,"%7u",s.a);line(627,y,17,muted,tmp);
    }
    line(24,249,15,muted,"Milliseconds   /   READY = CPU sample to GPU end   /   AGE is modeled, not display lag");
    sprintf_s(tmp,"HFOV %.0f   Counts/360 %.0f   Window %.1f ms   Cap %.1f deg   Y %s",cfg.hfov,cfg.counts360,cfg.windowMs,cfg.limitDeg,cfg.invert?"inverted":"normal");
    line(24,290,17,white,tmp);
    line(24,329,16,muted,"F7 Calibrate     F8 Toggle     F9 Start / stop CSV     F10 Reset");
    line(24,355,16,muted,"Panel focus   Left/Right  Window    Up/Down  HFOV    I  Invert Y");
    if(cal)sprintf_s(tmp,"CALIBRATE   Turn exactly 360 degrees then F7    %lld counts",counts);
    else if(writeError)strcpy_s(tmp,"CSV write failed. Use a writable folder.");
    else if(frozen)strcpy_s(tmp,"Saved CSV and summary beside ScopeWarp.exe. F10 resumes monitoring.");
    else sprintf_s(tmp,"Warmup 1 s after switch    Ring overflow %u    PID %lu",dropped,game);
    line(24,402,16,amber,tmp);
    BitBlt(screen,0,0,area.right,area.bottom,dc,0,0,SRCCOPY);
    SelectObject(dc,prior);DeleteObject(bmp);DeleteDC(dc);EndPaint(w,&ps);
}
LRESULT CALLBACK wnd(HWND w,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==WM_INPUT&&foreground()){
        RAWINPUT raw{};UINT len=sizeof(raw);
        if(GetRawInputData((HRAWINPUT)lp,RID_INPUT,&raw,&len,sizeof(RAWINPUTHEADER))==sizeof(raw)&&
           raw.header.dwType==RIM_TYPEMOUSE&&!(raw.data.mouse.usFlags&MOUSE_MOVE_ABSOLUTE)){
            auto& m=raw.data.mouse;
            if(m.lLastX||m.lLastY){
                Mouse sample{now(),int(m.lLastX),int(m.lLastY)};
                if(cal)counts+=sample.x;
                if(channel.take(1)){channel.b->mouse.add(sample);channel.drop();}
            }
        }
    }
    if(msg==WM_TIMER){tick(w);return 0;}
    if(msg==WM_PAINT){paint(w);return 0;}
    if(msg==WM_DESTROY){PostQuitMessage(0);return 0;}
    return DefWindowProcW(w,msg,wp,lp);
}
bool launch(PWSTR cmd){
    int argc=0;auto argv=CommandLineToArgvW(cmd,&argc);
    if(!argv||argc<1)return false;
    fs::path exe=argv[0];LocalFree(argv);
    auto name=exe.filename().wstring();
    if(!exe.is_absolute()||_wcsicmp(exe.extension().c_str(),L".exe")||
       (_wcsicmp(name.c_str(),L"DOOMTheDarkAges.exe")&&_wcsicmp(name.c_str(),L"ScopeProbe.exe")))return false;
    wchar_t old[8192]{};
    auto size=GetEnvironmentVariableW(L"VK_INSTANCE_LAYERS",old,8192);
    if(size>=8192)return false;
    std::wstring layers=L"VK_LAYER_SCOPE_frame_warp";
    if(size)layers+=std::wstring(L";")+old;
    SetEnvironmentVariableW(L"VK_ADD_LAYER_PATH",dir.c_str());
    SetEnvironmentVariableW(L"VK_INSTANCE_LAYERS",layers.c_str());
    STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
    if(!CreateProcessW(exe.c_str(),cmd,nullptr,nullptr,FALSE,0,nullptr,exe.parent_path().c_str(),&si,&pi))return false;
    CloseHandle(pi.hThread);CloseHandle(pi.hProcess);return true;
}
}
int WINAPI wWinMain(HINSTANCE app,HINSTANCE,PWSTR args,int){
    auto single=CreateMutexW(nullptr,FALSE,L"Local\\Scope02.Launch");
    if(!single||GetLastError()==ERROR_ALREADY_EXISTS){MessageBoxW(nullptr,L"Close the previous ScopeWarp window first.",L"Scope",0);return 1;}
    wchar_t file[32768];GetModuleFileNameW(nullptr,file,32768);
    dir=fs::path(file).parent_path();configPath=dir/L"ScopeWarp.ini";readSettings();
    if(!channel.open(true)||!channel.take(100))return 2;
    memset(channel.b,0,sizeof(Bus));channel.b->config=cfg;channel.b->heartbeat=now();channel.drop();
    WNDCLASSW wc{};wc.lpfnWndProc=wnd;wc.hInstance=app;wc.lpszClassName=L"ScopeControl02";
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&wc);
    auto w=CreateWindowW(wc.lpszClassName,L"Scope 0.2  /  Vulkan Frame Warp",WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX|WS_VISIBLE,
        CW_USEDEFAULT,CW_USEDEFAULT,790,490,nullptr,nullptr,app,nullptr);
    RAWINPUTDEVICE mouse{1,2,RIDEV_INPUTSINK,w};
    if(!w||!RegisterRawInputDevices(&mouse,1,sizeof(mouse))||!SetTimer(w,1,16,nullptr))return 3;
    if(*args&&!launch(args)){MessageBoxW(w,L"Expected the full path to DOOMTheDarkAges.exe. Check Steam launch options.",L"Scope",MB_ICONERROR);return 4;}
    MSG msg;
    while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
    stop();
    if(channel.take(50)){channel.b->heartbeat=0;channel.b->config.enabled=0;channel.drop();}
    channel.close();return 0;
}
