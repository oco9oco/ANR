#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include "scope.h"
using namespace scope;
static Panels panels;
static Frame frame;
static Channel *channel;
static HANDLE guard;
static bool simulated,paused,flip,has;
static int pane,step;
static float level=1.5f,exposure=1;
static uint64_t serial,stamp;
static DWORD pid,status;
static void tick(){
    bool changed=false;
    if(simulated){
        if(!paused){demo(frame,step++);changed=has=true;}
    }else{
        DWORD result=WaitForSingleObject(guard,0);
        if(result==WAIT_OBJECT_0||result==WAIT_ABANDONED){
            channel->heartbeat=GetTickCount64();
            status=channel->status;
            if(!paused&&channel->serial&&(!has||serial!=channel->serial||pid!=channel->pid)){
                frame=channel->frame;pid=channel->pid;stamp=channel->stamp;
                serial=channel->serial;changed=has=true;
            }
            ReleaseMutex(guard);
        }
    }
    if(changed)panels.render(frame,level,flip,exposure);
}
static void draw(HWND wnd,HDC screen){
    RECT rc; GetClientRect(wnd,&rc);
    int w=rc.right,h=rc.bottom;
    if(w<100||h<130)return;
    auto dc=CreateCompatibleDC(screen);auto bmp=CreateCompatibleBitmap(screen,w,h);
    auto old=SelectObject(dc,bmp);
    HBRUSH bg=CreateSolidBrush(RGB(12,18,25));FillRect(dc,&rc,bg);DeleteObject(bg);
    auto font=CreateFontW(-16,0,0,0,500,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Consolas");
    auto prior=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);
    auto label=[&](int x,int y,const char* s,COLORREF col){SetTextColor(dc,col);TextOutA(dc,x,y,s,lstrlenA(s));};
    const char* states[]={"WAITING FOR VULKAN SR","PROVIDER READY","NO INPUT / INVALID CROP","GPU INIT FAILED","GPU PENDING","STREAMING","DLSS FORWARD FAILED","FEATURE RELEASED"};
    auto mode=simulated?"SIMULATED":paused?"PAUSED":status==5&&GetTickCount64()-stamp>1200?"STALE":states[status<8?status:0];
    char line[256];
    auto& m=frame.meta;
    sprintf_s(line,"ANR  /  SR SCOPE    %s    %ux%u    VK %u/%u/%u    MV x%.2f y%.2f    #%llu",mode,m.width,m.height,m.formats[0],m.formats[1],m.formats[2],m.sx,m.sy,(unsigned long long)serial);
    label(16,12,line,RGB(86,223,198));
    int cols=pane?1:2,cw=(w-24)/cols,ch=(h-80)/cols;
    BITMAPINFO bi{};bi.bmiHeader={sizeof(BITMAPINFOHEADER),W,-H,1,32,BI_RGB};
    const char* names[]={"01   ORIGINAL  /  SR input","02   DEPTH  /  near = white","03   MOTION  /  R +X   G +Y   B speed","04   DYNAMIC  /  estimated residual"};
    for(int i=0;i<4;i++){
        if(pane&&pane!=i+1)continue;
        int x=16+(pane?0:i%2*cw),y=42+(pane?0:i/2*ch);
        label(x,y,names[i],RGB(198,213,224));
        if(!has)continue;
        float ratio=m.height?std::clamp(float(m.width)/m.height,.25f,5.f):16.f/9;
        int dw=std::min(cw-10,int((ch-32)*ratio)),dh=int(dw/ratio);
        if(dw>0&&dh>0)StretchDIBits(dc,x+(cw-dw-10)/2,y+23, dw,dh,0,0,W,H,panels.img[i],&bi,DIB_RGB_COLORS,SRCCOPY);
    }
    sprintf_s(line,"0 Grid  1-4 Focus  Space Pause  D Depth  +/- Mask %.2f px  [ ] Gain %.2f   Active %.1f%%",level,exposure,100.*panels.changed/N);
    label(16,h-28,line,RGB(167,187,206));
    BitBlt(screen,0,0,w,h,dc,0,0,SRCCOPY);
    SelectObject(dc,prior);DeleteObject(font);SelectObject(dc,old);DeleteObject(bmp);DeleteDC(dc);
}
LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM k,LPARAM l){
    switch(msg){
    case WM_TIMER:tick();InvalidateRect(w,nullptr,FALSE);return 0;
    case WM_KEYDOWN:
        if(k>='0'&&k<='4')pane=int(k-'0');
        if(k==VK_SPACE)paused=!paused;
        if(k=='D')flip=!flip;
        if(k==VK_OEM_PLUS||k==VK_ADD)level=std::min(64.f,level+.25f);
        if(k==VK_OEM_MINUS||k==VK_SUBTRACT)level=std::max(.25f,level-.25f);
        if(k==VK_OEM_4)exposure=std::max(.015625f,exposure/2);
        if(k==VK_OEM_6)exposure=std::min(64.f,exposure*2);
        if(has)panels.render(frame,level,flip,exposure);return 0;
    case WM_PAINT:{PAINTSTRUCT ps;auto dc=BeginPaint(w,&ps);draw(w,dc);EndPaint(w,&ps);return 0;}
    case WM_DESTROY:PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(w,msg,k,l);
}
int WINAPI wWinMain(HINSTANCE inst,HINSTANCE,PWSTR args,int){
    simulated=wcsstr(args,L"--demo")!=nullptr;
    if(!simulated){
        guard=CreateMutexW(nullptr,FALSE,lockName);
        auto file=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Channel),mapName);
        channel=(Channel*)MapViewOfFile(file,FILE_MAP_ALL_ACCESS,0,0,sizeof(Channel));
        if(!guard||!channel)return 1;
    }
    WNDCLASSW wc{};wc.hInstance=inst;wc.lpfnWndProc=proc;wc.lpszClassName=L"ANR.SR.Scope";
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&wc);
    auto w=CreateWindowW(wc.lpszClassName,L"ANR   /   Vulkan SR Scope",WS_OVERLAPPEDWINDOW|WS_VISIBLE,CW_USEDEFAULT,CW_USEDEFAULT,1130,810,nullptr,nullptr,inst,nullptr);
    if(!w||!SetTimer(w,1,33,nullptr))return 2;
    MSG msg;while(GetMessageW(&msg,nullptr,0,0)>0){TranslateMessage(&msg);DispatchMessageW(&msg);}
    return 0;
}
