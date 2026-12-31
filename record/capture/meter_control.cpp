#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#pragma comment(lib,"comdlg32.lib")
#include <filesystem>
#include <string>
#include <fstream>
#include <deque>
#include <cwchar>
#include "meter.h"
using namespace meter;
namespace fs=std::filesystem;
namespace {
fs::path dir;
constexpr auto launchTitle=L"Scope Meter 0.3.0";
constexpr auto layerDll=L"scope_meter.dll",layerManifest=L"scope_meter.json",layerName=L"VK_LAYER_SCOPE_meter";
#include "scope_launch.h"
#include "meter_sensors.h"
Link bus;
Audit audit;
Monitor monitor;
unsigned head=0,lost=0,excluded=0;
Frame live{},prev{};
Time beginTime=0;
FILE* logFile=nullptr;
Stats capture;
std::deque<Frame> recent;
std::wstring result=L"F9 in game   /   30 seconds, auto-save   /   F9 again to end early";
std::wstring saved;
bool test=false;
bool failed=false;
bool start(){
    SYSTEMTIME t;GetLocalTime(&t);wchar_t name[128];
    swprintf_s(name,L"Meter-%04d%02d%02d-%02d%02d%02d-%03d.csv",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
    if(_wfopen_s(&logFile,(dir/name).c_str(),L"wx")){
        result=L"Cannot create CSV. Extract to a writable directory.";return false;
    }
    saved=name;capture={};prev={};beginTime=now();lost=excluded=0;failed=false;
    fprintf(logFile,"qpc_us,sequence,chain,width,height,present_mode,valid,reason,interval_ms,present_cpu_ms,acquire_cpu_ms,heap_sample_us,query_us,local_mib,budget_mib,nonlocal_mib,capacity_mib,sensor_us,gpu_pct,mem_busy_pct,graphics_mhz,temp_c,watts,process_cpu_cores,clock_flags,trace_calls,indirect_calls,as_items,local_loader,session_file,game_dll,real_dll,rtx_channel,ring_lost\n");
    return true;
}
void stop(){
    if(!logFile)return;
    failed|=ferror(logFile)!=0;
    failed|=fclose(logFile)!=0;logFile=nullptr;
    wchar_t line[180];
    swprintf_s(line,L"%.1f FPS    P95 %.2f ms    P99 %.2f ms    Excluded %u    Lost %u",capture.fps(),capture.percentile(.95),capture.percentile(.99),excluded,lost);
    result=failed?L"CSV write failed":capture.ms.empty()?L"No valid frame intervals. Keep the game in focus.":line;
    if(!test)MessageBeep(MB_OK);
}
void record(Frame f){
    if(test)f.focus=1;
    if(classify(live,f)!=Good)recent.clear();
    recent.push_back(f);live=f;
    while(!recent.empty()&&recent.front().t<f.t-1000000)recent.pop_front();
    if(!logFile||f.t<beginTime)return;
    auto reason=classify(prev,f);
    double dt=prev.t?(f.t-prev.t)*.001:0;
    if(reason==Good)capture.add(dt);else ++excluded;
    auto& s=monitor.last;
    fprintf(logFile,"%lld,%u,%u,%u,%u,%u,%d,%d,%.3f,%.3f",static_cast<long long>(f.t),f.sequence,f.id,f.width,f.height,f.mode,int(reason==Good),int(reason),dt,.001*f.present);
    auto num=[](double x){fputc(',',logFile);if(x>=0)fprintf(logFile,"%.3f",x);};
    num(f.acquire*.001);
    if(f.sampleTime)fprintf(logFile,",%lld,%lld",(long long)f.sampleTime,(long long)f.queryCost);
    else fputs(",,",logFile);
    for(auto x:{f.usage,f.budget,f.nonlocal,f.capacity})num(f.budget?x/1048576.:-1.);
    fprintf(logFile,",%lld",(long long)s.t);
    for(auto x:{s.gpu,s.mem,s.mhz,s.temp,s.watts,s.cpu})num(x);
    if(s.reasons>=0)fprintf(logFile,",%lld",s.reasons);else fputc(',',logFile);
    if(reason==Good)fprintf(logFile,",%llu,%llu,%llu",f.rays-prev.rays,f.indirect-prev.indirect,f.builds-prev.builds);
    else fputs(",,,",logFile);
    fprintf(logFile,",%d,%d,%d,%d,%d,%u\n",f.gameLoader,audit.session,audit.proxy,audit.real,audit.mode,lost);
    prev=f;
}
void tick(HWND w){
    static Frame batch[N];
    unsigned count=0;
    if(bus.take(1)){
        auto b=bus.b;
        if(b->head-head>N){lost+=b->head-head-N;head=b->head-N;}
        while(head!=b->head&&count<N)batch[count++]=b->frames[head++%N];
        bus.drop();
    }
    if(count){
        auto before=monitor.last.t;
        monitor.poll(batch[count-1]);
        if(before!=monitor.last.t)audit.refresh();
        for(unsigned j=0;j<count;++j)record(batch[j]);
    }
    static bool held=false;
    bool down=(GetAsyncKeyState(VK_F9)&0x8000)!=0;
    DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);
    if(!test&&down&&!held&&(pid==live.pid||GetForegroundWindow()==w)){
        if(logFile)stop();
        else if(now()-live.t<1000000&&live.t){if(start())MessageBeep(MB_ICONASTERISK);}
        else result=L"Waiting for game presents. Check the Steam launch path.";
    }
    held=down;
    if(logFile&&now()-beginTime>=30000000)stop();
    static Time draw=0;
    if(w&&now()-draw>=200000){
        draw=now();InvalidateRect(w,nullptr,FALSE);
        if(logFile&&fflush(logFile))failed=true;
    }
}
void paint(HWND w){
    PAINTSTRUCT ps;auto screen=BeginPaint(w,&ps);RECT r;GetClientRect(w,&r);
    auto dc=CreateCompatibleDC(screen);auto bmp=CreateCompatibleBitmap(screen,r.right,r.bottom);
    auto prior=SelectObject(dc,bmp);
    auto bg=CreateSolidBrush(RGB(13,20,30));FillRect(dc,&r,bg);DeleteObject(bg);SetBkMode(dc,TRANSPARENT);
    auto teal=RGB(89,229,193),white=RGB(234,242,251),gray=RGB(166,188,211),amber=RGB(255,199,100);
    auto line=[&](int y,int size,COLORREF color,const wchar_t* fmt,auto... args){
        wchar_t buf[300];swprintf_s(buf,fmt,args...);
        auto font=CreateFontW(-size,0,0,0,500,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Consolas");
        auto old=SelectObject(dc,font);SetTextColor(dc,color);TextOutW(dc,24,y,buf,int(wcslen(buf)));SelectObject(dc,old);DeleteObject(font);
    };
    auto val=[](double n){return n<0?std::wstring(L"--"):std::to_wstring((long long)std::round(n));};
    bool fresh=live.t&&now()-live.t<1000000;
    line(19,18,teal,L"SCOPE   /   METER 0.3.0        %ls     %ls",fresh?(live.focus?L"LIVE":L"BACKGROUND"):L"WAITING",logFile?L"REC":L"MONITOR");
    auto& s=monitor.last;
    if(fresh){
        auto& x=recent.front();
        double fps=live.t>x.t?(recent.size()-1)*1.e6/(live.t-x.t):0;
        line(56,29,white,L"%.1f FPS     %u x %u     GPU %ls%%",fps,live.width,live.height,val(s.gpu).c_str());
        line(111,18,gray,L"Local / budget   %ls / %ls MiB     Nonlocal   %ls MiB",val(live.budget?live.usage/1048576.:-1.).c_str(),val(live.budget?live.budget/1048576.:-1.).c_str(),val(live.budget?live.nonlocal/1048576.:-1.).c_str());
        line(145,18,gray,L"GPU   %ls MHz    %ls C    %ls W     Memory busy   %ls%%",val(s.mhz).c_str(),val(s.temp).c_str(),val(s.watts).c_str(),val(s.mem).c_str());
        line(195,18,white,L"RT recording ~1s    Direct %llu    Indirect %llu    AS items %llu",live.rays-x.rays,live.indirect-x.indirect,live.builds-x.builds);
        line(225,16,gray,L"Command recording only. Inline ray queries and GPU execution are not counted.");
    }else line(85,19,gray,L"Launch through Steam or use PickMeter.cmd. Waiting for a Vulkan frame.");
    line(262,17,audit.mode||audit.session||audit.proxy||audit.real?amber:teal,L"RTX fork   /   %ls",audit.status());
    line(292,16,gray,L"Game DLL %d    Real DLL %d    Session %d    Loader in game folder %d",audit.proxy,audit.real,audit.session,live.gameLoader);
    if(logFile)line(340,19,amber,L"REC   %.1f / 30 s    %.1f FPS      F9 to stop",(now()-beginTime)/1.e6,capture.fps());
    else line(340,17,white,L"%ls",result.c_str());
    line(376,16,teal,L"%ls",saved.empty()?L"F9 starts a new capture. No warp. No graphics settings changed.":saved.c_str());
    BitBlt(screen,0,0,r.right,r.bottom,dc,0,0,SRCCOPY);SelectObject(dc,prior);DeleteObject(bmp);DeleteDC(dc);EndPaint(w,&ps);
}
LRESULT CALLBACK wnd(HWND w,UINT m,WPARAM a,LPARAM b){
    if(m==WM_TIMER){tick(w);return 0;}
    if(m==WM_PAINT){paint(w);return 0;}
    if(m==WM_DESTROY){stop();PostQuitMessage(0);return 0;}
    return DefWindowProcW(w,m,a,b);
}
void check(const fs::path& exe){audit.check(exe);}
}
int WINAPI wWinMain(HINSTANCE app,HINSTANCE,PWSTR args,int){
    wchar_t path[32768];GetModuleFileNameW(nullptr,path,32768);dir=fs::path(path).parent_path();
    if(trim(args)==L"--check"){
        Target target;if(!selectGame(nullptr,target))return 1;
        check(target.exe);
        wchar_t msg[900];
        swprintf_s(msg,L"%ls\n\nGame folder vulkan-1.dll     %d\nGame folder vulkan-1_real.dll     %d\nDoomPascal session.json     %d\nRTX channel     %d\n\n1 = present, 0 = absent, -1 = unknown\nChannel 1 = OFF / LEAN, 2 = BASELINE\n\nNo files were changed. See METER.md before recovery.",audit.status(),audit.proxy,audit.real,audit.session,audit.mode);
        MessageBoxW(nullptr,msg,launchTitle,MB_OK);return 0;
    }
    auto lock=CreateMutexW(nullptr,FALSE,L"Local\\ScopeMeter03.Panel");
    if(!lock)return 1;
    if(GetLastError()==ERROR_ALREADY_EXISTS){
        if(*args)return launch(nullptr,args)?0:4;
        return 0;
    }
    if(!bus.open(true)||!bus.take(100))return 2;
    head=bus.b->head;bus.drop();
    test=trim(args)==L"--test";
    if(test){
        if(!start()||!spawn(nullptr,{dir/L"ScopeProbe.exe",L"--meter-test"},true))return 5;
        tick(nullptr);stop();
        if(failed||capture.ms.size()<15||live.width==0||live.rays||live.builds)return 6;
        bus.close();return 0;
    }
    monitor.init();
    WNDCLASSW wc{};wc.lpfnWndProc=wnd;wc.hInstance=app;wc.lpszClassName=L"ScopeMeter03";
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&wc);
    auto w=CreateWindowW(wc.lpszClassName,launchTitle,WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX|WS_VISIBLE,
        CW_USEDEFAULT,CW_USEDEFAULT,790,455,nullptr,nullptr,app,nullptr);
    if(!w||!SetTimer(w,1,16,nullptr))return 3;
    if(*args&&!launch(w,args,check))return 4;
    MSG msg;while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
    bus.close();return 0;
}
