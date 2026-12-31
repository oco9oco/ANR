#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <commdlg.h>
#pragma comment(lib,"comdlg32.lib")
#include <string>
#include <filesystem>
#include <vector>
#include <deque>
#include "warp.h"
#include <cwchar>
using namespace warp;
namespace fs=std::filesystem;
namespace {
Link channel;
Config cfg;
DWORD game=0;
unsigned status=Waiting,head=0,dropped=0;
Stats stats[2],bypassed;
const char* labels[]={"WAITING FOR GAME","LIVE","UNSUPPORTED SWAPCHAIN","NO SPARE QUEUE","PIPELINE INIT FAILED","SUBMIT FAILED","GAME NOT FOCUSED","SLOT BUSY","MULTIPLE SWAPCHAINS","SWAPCHAIN RELEASED","QUEUE NOT MAPPED","NO WAIT SEMAPHORE","QUEUE CHANGED"};
const char* reason(unsigned s){return s<=QueueChanged?labels[s]:"UNKNOWN";}
const char* pathName(Route r){return r==Direct?"DIRECT":r==Bridge?"BRIDGE":"FPS ONLY";}
unsigned skipped=0;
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
    stats[0]=stats[1]=bypassed=Stats{};dropped=skipped=0;prev=Record{};
    cfg.epoch++;changed=now();recent.clear();
}
void save(){
    wchar_t tmp[64];
    auto write=[&](const wchar_t* k,float f){
        swprintf_s(tmp,L"%.3f",f);WritePrivateProfileStringW(L"Warp",k,tmp,configPath.c_str());
    };
    write(L"ProtectedRadiusPx",cfg.protectedPx);
    write(L"MaxPixels",cfg.maxPixels);write(L"Counts360",cfg.counts360);write(L"HFov",cfg.hfov);
    write(L"WindowMs",cfg.windowMs);write(L"LimitDegrees",cfg.limitDeg);write(L"InvertY",float(cfg.invert));
}
void readSettings(){
    auto read=[](const wchar_t* k,float def,float lo,float hi){
        wchar_t tmp[64];GetPrivateProfileStringW(L"Warp",k,L"",tmp,64,configPath.c_str());
        wchar_t* end=nullptr;
        float f=std::wcstof(tmp,&end);return end!=tmp&&f>=lo&&f<=hi?f:def;
    };
    cfg.protectedPx=read(L"ProtectedRadiusPx",500,0,4096);
    cfg.maxPixels=read(L"MaxPixels",3,1,8);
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
    fprintf(csv,"qpc_us,warp,accepted,interval_ms,gpu_pass_ms,submit_sample_to_gpu_end_ms,estimated_input_age_at_gpu_end_ms,clock_deviation_ms,dx,dy,yaw_rad,pitch_rad,width,height,hfov,counts360,window_ms,cap_deg,invert_y,epoch,requested,route,reason,present_family,work_family,queue_flags,mapped_count,wait_count,span_ms,horizon_dx,horizon_dy,max_pixels,protected_radius_px\n");
    recording=true;reset();
}
void stop(){
    if(!csv)return;
    recording=false;
    if(fclose(csv))writeError=true;csv=nullptr;
    auto summary=logPath;summary.replace_extension(L".summary.csv");
    FILE* out=nullptr;
    if(_wfopen_s(&out,summary.c_str(),L"wb")){writeError=true;return;}
    fprintf(out,"mode,intervals,seconds,fps,mean_frame_ms,worst_frame_ms,gpu_pass_ms,ready_ms,estimated_age_ms,age_samples,ring_overflow,bypass_frames,bypass_fps\n");
    for(int i=0;i<2;i++){
        auto& s=stats[i];
        fprintf(out,"%s,%u,%.3f,%.2f,%.3f,%.3f,",i?"ON":"OFF",s.frames,s.elapsed/1000,s.fps(),s.frames?s.elapsed/s.frames:0,s.worst);
        if(s.g)fprintf(out,"%.4f",s.gpu/s.g);fputc(',',out);
        if(s.r)fprintf(out,"%.4f",s.ready/s.r);fputc(',',out);
        if(s.a)fprintf(out,"%.4f",s.age/s.a);
        fprintf(out,",%u,%u,%u,%.3f\n",s.a,dropped,skipped,bypassed.fps());
    }
    fclose(out);
}
void process(const Record& r){
    if(r.config.epoch!=cfg.epoch||r.input.t<changed)return;
    double dt=(r.input.t-prev.input.t)*.001;
    if(dt<=0)return;
    bool continuous=prev.input.t&&dt<500&&prev.queue.route==r.queue.route&&
        prev.queue.reason==r.queue.reason&&prev.config.epoch==r.config.epoch&&
        prev.width==r.width&&prev.height==r.height&&prev.applied==r.applied;
    if(!continuous){recent.clear();dt=0;}
    bool bypass=r.queue.route==Bypass;
    if(bypass&&!frozen){skipped++;if(continuous)bypassed.add(r,dt);}
    recent.push_back(r.input.t);
    while(recent.size()>1&&r.input.t-recent.front()>1000000)recent.pop_front();
    bool good=continuous&&!bypass&&r.input.t-changed>=1000000;
    if(good&&!frozen)stats[r.applied?1:0].add(r,dt);
    if(csv){
        fprintf(csv,"%lld,%d,%d,%.4f,",r.input.t,r.applied,int(good),dt);
        for(double x:{r.gpuMs,r.readyMs,r.age(),r.uncertainty}){
            if(x>=0)fprintf(csv,"%.5f",x);fputc(',',csv);
        }
        auto& c=r.config;
        fprintf(csv,"%d,%d,%.6f,%.6f,%u,%u,%.2f,%.1f,%.2f,%.2f,%d,%d",r.input.dx,r.input.dy,
            r.applied?r.input.p.yaw:0,r.applied?r.input.p.pitch:0,r.width,r.height,c.hfov,c.counts360,
            c.windowMs,c.limitDeg,c.invert,c.epoch);
        auto& q=r.queue;
        fprintf(csv,",%d,%s,%s,%d,%d,%u,%u,%u,%.3f,%d,%d,%.1f,%.1f\n",c.enabled,pathName(q.route),reason(q.reason),q.family,q.work,q.flags,q.known,q.waits,r.input.spanMs,r.input.rawX,r.input.rawY,c.maxPixels,c.protectedPx);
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
                if(down(VK_OEM_MINUS)||down(VK_SUBTRACT))cfg.maxPixels=std::max(1.f,cfg.maxPixels-1.f);
                if(down(VK_OEM_PLUS)||down(VK_ADD))cfg.maxPixels=std::min(8.f,cfg.maxPixels+1.f);
                if(down(VK_OEM_4))cfg.protectedPx=std::max(0.f,cfg.protectedPx-25.f);
                if(down(VK_OEM_6))cfg.protectedPx=std::min(4096.f,cfg.protectedPx+25.f);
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
    bool fresh=now()-prev.input.t<800000&&prev.config.epoch==cfg.epoch;
    char tmp[256];
    sprintf_s(tmp,"SCOPE  0.2.5 /   FRAME WARP      %s     %s",status==Running&&!fresh?"WAITING FOR FRAMES":reason(status),recording?"REC":frozen?"SAVED":"MONITOR");
    line(24,19,18,aqua,tmp);
    double fps=recent.size()>1&&recent.back()>recent.front()?(recent.size()-1)*1e6/(recent.back()-recent.front()):0;
    sprintf_s(tmp,"%s    %5.1f FPS   %ux%u",fresh?(prev.queue.route==Bypass?"N/A":prev.applied?"ON ":"OFF"):(cfg.enabled?"ON ?":"OFF?"),fresh?fps:0,prev.width,prev.height);
    line(24,56,31,white,tmp);
    if(fresh){
        auto& q=prev.queue;
        sprintf_s(tmp,"%s   Q %d > %d   flags 0x%X",pathName(q.route),q.family,q.work,q.flags);
        line(460,66,16,q.route==Bypass?amber:aqua,tmp);
    }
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
    line(24,249,15,muted,"Milliseconds   /   READY = CPU sample to GPU end   /   AGE = raw sample age, not display lag");
    sprintf_s(tmp,"HFOV %.0f  Counts/360 %.0f  Window %.1fms  Cap %.0fpx  Radius %.0fpx  Y %s",cfg.hfov,cfg.counts360,cfg.windowMs,cfg.maxPixels,cfg.protectedPx,cfg.invert?"inverted":"normal");
    line(24,290,17,white,tmp);
    line(24,329,16,muted,"F7 Calibrate     F8 Toggle     F9 Start / stop CSV     F10 Reset");
    line(24,355,16,muted,recording?"Settings locked during REC. Press F9 to stop.":"Panel focus   [ ] Radius   +/- Cap   Left/Right Window   Up/Down HFOV   I Flip Y");
    if(cal)sprintf_s(tmp,"CALIBRATE   Turn exactly 360 degrees then F7    %lld counts",counts);
    else if(writeError)strcpy_s(tmp,"CSV write failed. Use a writable folder.");
    else if(frozen&&stats[0].frames+stats[1].frames==0)sprintf_s(tmp,"No valid A/B data. %u bypass frames. See CSV reason column.",skipped);
    else if(frozen)strcpy_s(tmp,"Saved CSV and summary beside ScopeWarp.exe. F10 resumes monitoring.");
    else if(fresh&&prev.queue.route==Bypass)sprintf_s(tmp,"Warp inactive. Present rate only. Mapped: %u  Waits: %u  Bypass: %u",prev.queue.known,prev.queue.waits,skipped);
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
struct Target { fs::path exe;std::wstring tail; };
bool allowed(const fs::path& path){
    auto n=path.filename().wstring();
    return !_wcsicmp(n.c_str(),L"DOOMTheDarkAges.exe")||!_wcsicmp(n.c_str(),L"ScopeProbe.exe");
}
bool fileExists(const fs::path& p){
    std::error_code ec;
    return fs::is_regular_file(p,ec);
}
std::wstring trim(std::wstring s){
    auto a=s.find_first_not_of(L" \t\r\n");
    if(a==std::wstring::npos)return {};
    return s.substr(a,s.find_last_not_of(L" \t\r\n")-a+1);
}
Target parseTarget(std::wstring s){
    s=trim(s);
    if(s.empty())return {};
    // Steam may supply a quoted path, redundant outer quotes, or an
    // unquoted absolute path with spaces. Never search PATH or run a shell.
    auto first=s.find_first_not_of(L'"');
    if(first==std::wstring::npos)return {};
    auto end=first?s.find(L'"',first):std::wstring::npos;
    if(end==std::wstring::npos){
        for(size_t i=first;i+4<=s.size();i++){
            if(_wcsnicmp(s.c_str()+i,L".exe",4))continue;
            size_t next=i+4;
            if(next==s.size()||s[next]==L'"'||s[next]==L' '||s[next]==L'\t'){
                end=next;break;
            }
        }
    }
    if(end==std::wstring::npos)return {};
    fs::path p=trim(s.substr(first,end-first));
    if(!allowed(p))return {};
    while(end<s.size()&&s[end]==L'"')end++;
    if(end<s.size()&&s[end]!=L' '&&s[end]!=L'\t')return {};
    std::wstring tail=trim(s.substr(end));
    if(first>=2&&!tail.empty()&&tail.back()==L'"'&&std::count(tail.begin(),tail.end(),L'"')%2)
        tail.pop_back();
    if(!p.is_absolute()){
        if(p.has_root_name()||p.has_root_directory())return {};
        if(!_wcsicmp(p.filename().c_str(),L"ScopeProbe.exe"))p=dir/p.filename();
        else {
            std::error_code ec;auto full=fs::absolute(p,ec);
            if(ec)return {};
            p=full;
        }
    }
    return {p.lexically_normal(),tail};
}
std::wstring command(const Target& t){
    std::wstring c=L"\""+t.exe.wstring()+L"\"";
    if(!t.tail.empty())c+=L" "+t.tail;
    return c;
}
void failure(HWND w,const std::wstring& stage,DWORD code,const fs::path& p={}){
    wchar_t msg[1024]{};
    if(code)FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,
                           nullptr,code,0,msg,1024,nullptr);
    auto text=stage+L"\n"+p.wstring()+L"\nWin32 "+std::to_wstring(code)+L"  "+msg;
    if(code==ERROR_ELEVATION_REQUIRED)text+=L"\nCheck compatibility settings. Run the game and Steam at normal privilege.";
    if(code==ERROR_FILE_NOT_FOUND||code==ERROR_PATH_NOT_FOUND)text+=L"\nExtract the entire ZIP to the same folder.";
    MessageBoxW(w,text.c_str(),L"Scope 0.2.5",MB_ICONERROR);
}
bool selectGame(HWND w,Target& target){
    wchar_t file[32768]{};
    OPENFILENAMEW f{};f.lStructSize=sizeof(f);f.hwndOwner=w;
    f.lpstrTitle=L"Scope - Select DOOMTheDarkAges.exe in your Steam game folder";
    f.lpstrFilter=L"DOOM The Dark Ages\0DOOMTheDarkAges.exe\0Executables\0*.exe\0\0";
    f.lpstrFile=file;f.nMaxFile=32768;
    f.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_EXPLORER;
    if(!GetOpenFileNameW(&f)){
        auto code=CommDlgExtendedError();
        if(code)failure(w,L"File dialog failed",code);
        return false;
    }
    fs::path p(file);
    if(!p.is_absolute()||_wcsicmp(p.filename().c_str(),L"DOOMTheDarkAges.exe")){
        MessageBoxW(w,L"Only DOOMTheDarkAges.exe can be selected.",L"Scope 0.2.5",MB_ICONWARNING);
        return false;
    }
    target.exe=p;
    return true;
}
bool spawn(HWND w,const Target& target,bool check=false){
    if(!target.exe.is_absolute()||!allowed(target.exe))return false;
    std::wstring c=command(target);
    STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};
    auto parent=target.exe.parent_path();
    if(!CreateProcessW(target.exe.c_str(),c.data(),nullptr,nullptr,FALSE,0,nullptr,parent.c_str(),&si,&pi)){
        auto code=GetLastError();
        if(!check)failure(w,L"CreateProcessW failed",code,target.exe);
        return false;
    }
    CloseHandle(pi.hThread);
    DWORD rc=0;
    if(check&&(WaitForSingleObject(pi.hProcess,10000)!=WAIT_OBJECT_0||!GetExitCodeProcess(pi.hProcess,&rc)))rc=1;
    CloseHandle(pi.hProcess);
    return rc==0;
}
bool launch(HWND w,PWSTR raw){
    for(auto n:{L"scope_warp.dll",L"scope_warp.json"}){
        if(!fileExists(dir/n)){failure(w,L"Missing layer file",ERROR_FILE_NOT_FOUND,dir/n);return false;}
    }
    auto arg=trim(raw);auto target=parseTarget(arg);
    if(arg==L"--demo")target={dir/L"ScopeProbe.exe",L""};
    if(arg==L"--pick")target={};
    if(!fileExists(target.exe)){
        if(!_wcsicmp(target.exe.filename().c_str(),L"ScopeProbe.exe")){
            if(fileExists(dir/L"ScopeProbe.exe"))target.exe=dir/L"ScopeProbe.exe";
            else {failure(w,L"Missing test app",ERROR_FILE_NOT_FOUND,dir/L"ScopeProbe.exe");return false;}
        }else{
            if(arg!=L"--pick"){
                auto msg=target.exe.empty()?std::wstring(L"Could not parse the Steam executable path."):
                    L"File not found:\n"+target.exe.wstring();
                msg+=L"\nSelect DOOMTheDarkAges.exe manually? Unrecognized launcher arguments will not be passed.";
                if(MessageBoxW(w,msg.c_str(),L"Scope 0.2.5",MB_OKCANCEL|MB_ICONINFORMATION)!=IDOK)return false;
            }
            if(!selectGame(w,target))return false;
        }
    }
    for(auto key:{L"VK_ADD_LAYER_PATH",L"VK_INSTANCE_LAYERS"}){
        wchar_t old[32768]{};
        DWORD n=GetEnvironmentVariableW(key,old,32768);
        if(n>=32768){failure(w,key,ERROR_BUFFER_OVERFLOW);return false;}
        auto val=!wcscmp(key,L"VK_ADD_LAYER_PATH")?dir.wstring():std::wstring(L"VK_LAYER_SCOPE_frame_warp");
        if(n)val+=std::wstring(L";")+old;
        if(!SetEnvironmentVariableW(key,val.c_str())){failure(w,key,GetLastError());return false;}
    }
    return spawn(w,target);
}
// Reuse the existing controller and its mapping. A Steam relaunch may
// have the real game command even when the first launcher is still open.
int reusePanel(PWSTR args){
    HWND panel=nullptr;
    for(int tries=0;tries<60&&!panel;tries++){
        panel=FindWindowW(L"ScopeControl02",nullptr);
        if(!panel)Sleep(25);
    }
    if(!panel){
        MessageBoxW(nullptr,L"Scope is starting or closing. Retry in a moment.",L"Scope 0.2.5",MB_ICONINFORMATION);
        return 2;
    }
    auto focus=[panel](){
        if(IsIconic(panel))ShowWindowAsync(panel,SW_RESTORE);
        SetForegroundWindow(GetLastActivePopup(panel));
        return 0;
    };
    if(trim(args).empty()||!IsWindowEnabled(panel))return focus();
    wchar_t title[128]{};GetWindowTextW(panel,title,128);
    if(!wcsstr(title,L"0.2.5")){
        MessageBoxW(nullptr,L"Exit the old Scope version before using 0.2.5.",L"Scope",MB_ICONINFORMATION);
        return focus();
    }
    Link current;
    if(!current.open(false)||!current.take(200)){
        current.close();
        MessageBoxW(nullptr,L"Controller connection failed. Check that both programs use the same Windows session and privileges.",L"Scope 0.2.5",MB_ICONWARNING);
        return 2;
    }
    DWORD pid=current.b->pid;
    current.drop();current.close();
    if(pid){
        HANDLE child=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
        if(child){
            std::wstring path(32768,L'\0');DWORD len=DWORD(path.size());
            bool active=WaitForSingleObject(child,0)==WAIT_TIMEOUT&&
                QueryFullProcessImageNameW(child,0,path.data(),&len)&&allowed(fs::path(path.substr(0,len)));
            CloseHandle(child);
            if(active){
                if(!_wcsicmp(fs::path(path.substr(0,len)).filename().c_str(),L"ScopeProbe.exe")&&
                   trim(args)!=L"--demo")
                    MessageBoxW(nullptr,L"Press Esc in the test grid, then start the game again. The Scope panel can stay open.",L"Scope 0.2.5",MB_ICONINFORMATION);
                return focus();
            }
        }
    }
    // Launch from this process, not by passing untrusted commands into
    // the existing panel. The same executable allowlist applies.
    return launch(nullptr,args)?0:4;
}
// CI uses the same path resolution and CreateProcessW code with a temporary
// test copy of this launcher. No game binaries or Steam credentials required.
int launchChecks(){
    auto game=dir/L"Steam Library"/L"DOOMTheDarkAges.exe";
    auto path=game.wstring();
    std::wstring tail=L"+test \"two words\"";
    for(auto s:{path,L"\""+path+L"\"",L"\"\""+path+L"\"\""}){
        auto t=parseTarget(L"  "+s+L" "+tail);
        if(t.exe!=game||t.tail!=tail)return 11;
    }
    if(parseTarget(L".\\DOOMTheDarkAges.exe").exe.filename()!=game.filename())return 12;
    if(!parseTarget(L"cmd.exe /c DOOMTheDarkAges.exe").exe.empty())return 13;
    if(!parseTarget(L"%command%").exe.empty())return 14;
    if(parseTarget(L"ScopeProbe.exe").exe!=dir/L"ScopeProbe.exe")return 15;
    auto test=dir/L"ScopeProbe.exe";
    if(!spawn(nullptr,parseTarget(test.wstring()+L" --check-child \"two words\""),true))return 16;
    if(!spawn(nullptr,parseTarget(L"\""+test.wstring()+L"\" --check-child \"two words\""),true))return 17;
    return 0;
}
}
int WINAPI wWinMain(HINSTANCE app,HINSTANCE,PWSTR args,int){
    wchar_t file[32768];GetModuleFileNameW(nullptr,file,32768);
    dir=fs::path(file).parent_path();
    if(!wcscmp(args,L"--launch-checks"))return launchChecks();
    if(!wcscmp(args,L"--check-child \"two words\""))return 0;
    auto single=CreateMutexW(nullptr,FALSE,L"Local\\Scope02.Launch");
    DWORD singleError=GetLastError();
    if(!single){failure(nullptr,L"CreateMutexW failed",singleError);return 1;}
    if(singleError==ERROR_ALREADY_EXISTS){
        CloseHandle(single);
        return reusePanel(args);
    }
    configPath=dir/L"ScopeWarp.ini";readSettings();
    if(!channel.open(true)||!channel.take(100))return 2;
    memset(channel.b,0,sizeof(Bus));channel.b->config=cfg;channel.b->heartbeat=now();channel.drop();
    WNDCLASSW wc{};wc.lpfnWndProc=wnd;wc.hInstance=app;wc.lpszClassName=L"ScopeControl02";
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&wc);
    auto w=CreateWindowW(wc.lpszClassName,L"Scope 0.2.5  /  Vulkan Frame Warp",WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX|WS_VISIBLE,
        CW_USEDEFAULT,CW_USEDEFAULT,790,490,nullptr,nullptr,app,nullptr);
    RAWINPUTDEVICE mouse{1,2,RIDEV_INPUTSINK,w};
    if(!w||!RegisterRawInputDevices(&mouse,1,sizeof(mouse))||!SetTimer(w,1,16,nullptr))return 3;
    if(*args&&!launch(w,args))return 4;
    MSG msg;
    while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
    stop();
    if(channel.take(50)){channel.b->heartbeat=0;channel.b->config.enabled=0;channel.drop();}
    channel.close();return 0;
}
