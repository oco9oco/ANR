// OptiScaler custom DLSS provider, Windows x64. Capture before the native evaluation.
#define NOMINMAX
#include <windows.h>
#include <mutex>
#include "scope_gpu.h"
#include <nvsdk_ngx_defs.h>
#include <nvsdk_ngx_defs_vk.h>
#include <nvsdk_ngx_params.h>
#include "sr_roles.h"

using namespace scope;
using R=NVSDK_NGX_Result;
using P=const NVSDK_NGX_Parameter*;
using Hnd=NVSDK_NGX_Handle;
using CB=VkCommandBuffer;
using Callback=PFN_NVSDK_NGX_ProgressCallback;
constexpr R ok=NVSDK_NGX_Result_Success,fail=NVSDK_NGX_Result_Fail;
#define API(name) extern "C" __declspec(dllexport) R NVSDK_CONV NVSDK_NGX_VULKAN_##name
namespace {
std::recursive_mutex gate;
VkDevice device{};
VkPhysicalDevice physical{};
R (*createFn)(CB,NVSDK_NGX_Feature,P,Hnd**);
R (*evalFn)(CB,const Hnd*,P,Callback);
R (*releaseFn)(Hnd*);
Hnd* selected{};
unsigned flags,ow,oh,rw,rh,cursor;
Gpu gpu;
bool failed;
uint64_t last,delivered,nextOpen;
HANDLE mutexHandle,mapHandle;
Channel* shared;
struct Lock {
    bool valid=false;
    Lock(){
        if(!shared||!mutexHandle)return;
        DWORD r=WaitForSingleObject(mutexHandle,0);
        valid=r==WAIT_OBJECT_0||r==WAIT_ABANDONED;
    }
    ~Lock(){if(valid)ReleaseMutex(mutexHandle);}
};
bool watching(uint64_t now){
    if(!shared&&now>=nextOpen){
        nextOpen=now+500;
        if(!mutexHandle)mutexHandle=OpenMutexW(SYNCHRONIZE|MUTEX_MODIFY_STATE,FALSE,lockName);
        if(!mapHandle)mapHandle=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,mapName);
        if(mapHandle)shared=(Channel*)MapViewOfFile(mapHandle,FILE_MAP_ALL_ACCESS,0,0,sizeof(Channel));
    }
    Lock l;
    return l.valid&&now-shared->heartbeat<1500;
}
void report(unsigned state){
    Lock l;if(l.valid)shared->status=state;
}
void publish(Gpu::Slot& s){
    Lock l;if(!l.valid||s.sent<=delivered)return;
    shared->frame.meta=s.meta;
    memcpy(shared->frame.data,s.mapped,Gpu::bytes);
    shared->stamp=delivered=s.sent;
    shared->pid=GetCurrentProcessId();shared->status=5;++shared->serial;
}
template<class T>T get(P p,const char* key,T fallback){
    T value{};
    return p&&p->Get(key,&value)==ok?value:fallback;
}
bool inputs(P p,Push& push,Meta& meta,VkImageView* views){
    unsigned w=get(p,"DLSS.Render.Subrect.Dimensions.Width",rw);
    unsigned h=get(p,"DLSS.Render.Subrect.Dimensions.Height",rh);
    if(!w)w=rw;
    if(!h)h=rh;
    if(!w||!h||w>32768||h>32768)return false;
    meta.width=w;meta.height=h;meta.flags=flags;
    const char* keys[][2]={{"DLSS.Input.Color.Subrect.Base.X","DLSS.Input.Color.Subrect.Base.Y"},
                          {"DLSS.Input.Depth.Subrect.Base.X","DLSS.Input.Depth.Subrect.Base.Y"},
                          {"DLSS.Input.MV.Subrect.Base.X","DLSS.Input.MV.Subrect.Base.Y"}};
    for(int i=0;i<3;i++){
        auto r=(NVSDK_NGX_Resource_VK*)get<void*>(p,record::SR_ROLES[i].parameter,nullptr);
        if(!r||r->Type!=NVSDK_NGX_RESOURCE_VK_TYPE_VK_IMAGEVIEW)return false;
        auto& v=r->Resource.ImageViewInfo;
        if(!v.ImageView||!v.Width||!v.Height||v.SubresourceRange.layerCount!=1)return false;
        views[i]=v.ImageView;meta.formats[i]=v.Format;
        auto rect=push.rect[i];
        rect[0]=get(p,keys[i][0],0u);rect[1]=get(p,keys[i][1],0u);
        bool full=i==2&&!(flags&NVSDK_NGX_DLSS_Feature_Flags_MVLowRes)&&ow&&oh;
        rect[2]=full?ow:w;rect[3]=full?oh:h;
        if(rect[0]>=v.Width||rect[1]>=v.Height||rect[2]>v.Width-rect[0]||rect[3]>v.Height-rect[1])return false;
    }
    push.sx=meta.sx=get(p,"MV.Scale.X",1.f);
    push.sy=meta.sy=get(p,"MV.Scale.Y",1.f);
    if(!push.sx)push.sx=meta.sx=1;
    if(!push.sy)push.sy=meta.sy=1;
    return true;
}
void capture(CB cb,P p){
    auto now=GetTickCount64();
    if(failed||!watching(now))return;
    if(!gpu.dev){
        if(!gpu.init(physical,device)){
            gpu.destroy();failed=true;report(3);return;
        }
        report(4);
    }
    for(auto& s:gpu.slots){
        if(s.sent&&vkGetEventStatus(device,s.event)==VK_EVENT_SET){
            publish(s);
            if(vkResetEvent(device,s.event)==VK_SUCCESS)s.sent=0;
        }
    }
    if(now-last<33)return;
    auto& slot=gpu.slots[cursor%Gpu::count];
    if(slot.sent)return;
    Push push{};VkImageView views[3]{};
    if(!inputs(p,push,slot.meta,views)){report(2);return;}
    gpu.record(cb,slot,push,views);
    slot.sent=last=now;cursor++;
}
}
API(Init_Ext)(unsigned long long app,const wchar_t* path,VkInstance inst,VkPhysicalDevice pd,
              VkDevice d,NVSDK_NGX_Version ver,const NVSDK_NGX_FeatureCommonInfo* info){
    std::lock_guard lock(gate);
    watching(GetTickCount64());
    HMODULE core=GetModuleHandleW(L"_nvngx.dll");
    if(!core||!d||!pd||(device&&device!=d)){report(6);return fail;}
#define LOAD(name,type) reinterpret_cast<type>(GetProcAddress(core,"NVSDK_NGX_VULKAN_" #name))
    createFn=LOAD(CreateFeature,decltype(createFn));
    evalFn=LOAD(EvaluateFeature,decltype(evalFn));
    releaseFn=LOAD(ReleaseFeature,decltype(releaseFn));
    if(!createFn||!evalFn||!releaseFn){report(6);return fail;}
    using Caps=R(*)(NVSDK_NGX_Parameter**);
    using Free=R(*)(NVSDK_NGX_Parameter*);
    auto caps=LOAD(GetCapabilityParameters,Caps);
    auto freeParams=LOAD(DestroyParameters,Free);
    NVSDK_NGX_Parameter* params=nullptr;
    if(caps&&freeParams&&caps(&params)==ok){
        if(params)freeParams(params);
    }else{
        auto init=LOAD(Init_Ext,decltype(&NVSDK_NGX_VULKAN_Init_Ext));
        if(!init||init(app,path,inst,pd,d,ver,info)!=ok){report(6);return fail;}
    }
    device=d;physical=pd;report(1);return ok;
}
API(CreateFeature)(CB cb,NVSDK_NGX_Feature feature,P p,Hnd** out){
    std::lock_guard lock(gate);
    if(!createFn||feature!=NVSDK_NGX_Feature_SuperSampling||!p||!out)return fail;
    R r=createFn(cb,feature,p,out);
    if(r!=ok){report(6);return r;}
    if(!selected){
        selected=*out;
        flags=get(p,"DLSS.Feature.Create.Flags",int(get(p,"DLSS.Feature.Create.Flags",0u)));
        ow=get(p,"OutWidth",0u);oh=get(p,"OutHeight",0u);
        rw=get(p,"Width",0u);rh=get(p,"Height",0u);
    }
    return r;
}
API(EvaluateFeature)(CB cb,const Hnd* h,P p,Callback callback){
    std::lock_guard lock(gate);
    if(!evalFn||!cb||!p||!h)return fail;
    if(h==selected)capture(cb,p);
    R r=evalFn(cb,h,p,callback);
    if(r!=ok)report(6);
    return r;
}
API(ReleaseFeature)(Hnd* h){
    std::lock_guard lock(gate);
    if(!releaseFn)return fail;
    bool active=h&&h==selected;
    R r=releaseFn(h);
    if(active&&r==ok){
        // The host must finish work using this feature before releasing it.
        selected=nullptr;gpu.destroy();failed=false;report(7);
    }
    return r;
}
