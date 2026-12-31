#define NOMINMAX
#define VK_NO_PROTOTYPES
#include <windows.h>
#include "warp_device.h"
using namespace warp;
namespace {
std::recursive_mutex gate;
struct Instance{
    VkInstance handle;
    PFN_vkGetInstanceProcAddr next;
    PFN_GetPhysicalDeviceProcAddr phys;
};
std::map<void*,Instance> instances;
std::map<void*,std::unique_ptr<Device>> devices;
std::map<VkSwapchainKHR,std::unique_ptr<Chain>> chains;
Link linkBus;
template<class T> void* key(T h){return *reinterpret_cast<void**>(h);}
template<class T>T* find(const void* p,VkStructureType type,VkLayerFunction fn){
    for(auto x=(const VkBaseInStructure*)p;x;x=x->pNext)
        if(x->sType==type&&((T*)x)->function==fn)return (T*)x;
    return nullptr;
}
void state(Status s){
    if(linkBus.take()){linkBus.b->status=s;linkBus.b->pid=GetCurrentProcessId();linkBus.drop();}
}
using Fn=PFN_vkVoidFunction;
VKAPI_ATTR VkResult VKAPI_CALL makeInstance(const VkInstanceCreateInfo* ci,const VkAllocationCallbacks* a,VkInstance* out){
    auto x=find<VkLayerInstanceCreateInfo>(ci->pNext,VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO,VK_LAYER_LINK_INFO);
    if(!x||!x->u.pLayerInfo)return VK_ERROR_INITIALIZATION_FAILED;
    auto next=x->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    auto phys=x->u.pLayerInfo->pfnNextGetPhysicalDeviceProcAddr;
    auto create=(PFN_vkCreateInstance)next(nullptr,"vkCreateInstance");
    x->u.pLayerInfo=x->u.pLayerInfo->pNext;
    VkResult r=create(ci,a,out);
    if(!r){
        std::lock_guard lock(gate);instances[key(*out)]={*out,next,phys};
        if(!linkBus.b)linkBus.open(false);
    }
    return r;
}
VKAPI_ATTR void VKAPI_CALL dropInstance(VkInstance i,const VkAllocationCallbacks* a){
    if(!i)return;
    std::lock_guard lock(gate);
    auto next=instances.at(key(i)).next;
    instances.erase(key(i));
    if(instances.empty())linkBus.close();
    ((PFN_vkDestroyInstance)next(i,"vkDestroyInstance"))(i,a);
}
VKAPI_ATTR VkResult VKAPI_CALL makeDevice(VkPhysicalDevice pd,const VkDeviceCreateInfo* ci,const VkAllocationCallbacks* a,VkDevice* out){
    std::lock_guard lock(gate);
    auto i=instances.at(key(pd));
    auto x=find<VkLayerDeviceCreateInfo>(ci->pNext,VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO,VK_LAYER_LINK_INFO);
    auto cb=find<VkLayerDeviceCreateInfo>(ci->pNext,VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO,VK_LOADER_DATA_CALLBACK);
    if(!x||!x->u.pLayerInfo)return VK_ERROR_INITIALIZATION_FAILED;
    auto next=x->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    auto create=(PFN_vkCreateDevice)x->u.pLayerInfo->pfnNextGetInstanceProcAddr(i.handle,"vkCreateDevice");
    x->u.pLayerInfo=x->u.pLayerInfo->pNext;
#define GET(n) ((PFN_vk##n)i.next(i.handle,"vk" #n))
    auto v=std::make_unique<Device>();
    v->pd=pd;v->instanceKey=key(pd);
    v->next=next;v->attach=cb?cb->u.pfnSetDeviceLoaderData:nullptr;
    VkPhysicalDeviceProperties prop{};GET(GetPhysicalDeviceProperties)(pd,&prop);
    v->period=prop.limits.timestampPeriod;
    GET(GetPhysicalDeviceMemoryProperties)(pd,&v->memory);
    uint32_t n=0;
    auto families=GET(GetPhysicalDeviceQueueFamilyProperties);
    families(pd,&n,nullptr);v->families.resize(n);families(pd,&n,v->families.data());
    auto ed=GET(EnumerateDeviceExtensionProperties);
    n=0;ed(pd,nullptr,&n,nullptr);
    std::vector<VkExtensionProperties> ex(n);
    bool supported=false;
    if(n&&!ed(pd,nullptr,&n,ex.data()))for(auto& e:ex)
        if(!strcmp(e.extensionName,VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME))supported=true;
    VkDeviceCreateInfo info=*ci;std::vector<const char*> names;
    bool present=false;
    for(uint32_t j=0;j<ci->enabledExtensionCount;j++){
        auto name=ci->ppEnabledExtensionNames[j];names.push_back(name);
        if(!strcmp(name,VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME))present=true;
    }
    if(supported&&!present){
        names.push_back(VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME);
        info.ppEnabledExtensionNames=names.data();info.enabledExtensionCount=uint32_t(names.size());
    }
    v->calibrated=supported;
    // If the application requests a non-graphics family, reserve a spare
    // graphics queue. Never submit on a different application-owned queue.
    std::vector<VkDeviceQueueCreateInfo> requests(ci->pQueueCreateInfos,ci->pQueueCreateInfos+ci->queueCreateInfoCount);
    std::vector<float> priorities;
    bool split=false;
    for(auto& item:requests){
        unsigned f=item.queueFamilyIndex;
        if(f>=n||item.flags)continue;
        v->requested.push_back(f);
        if(!(v->families[f].queueFlags&VK_QUEUE_GRAPHICS_BIT))split=true;
    }
    unsigned extra=0;
    if(split&&v->requested.size()==requests.size()){
        for(auto& item:requests){
            unsigned f=item.queueFamilyIndex;
            auto cap=v->families[f];
            if(!(cap.queueFlags&VK_QUEUE_GRAPHICS_BIT)||item.queueCount>=cap.queueCount)continue;
            extra=item.queueCount;
            priorities.assign(item.pQueuePriorities,item.pQueuePriorities+extra);
            priorities.push_back(.5f);
            item.queueCount++;item.pQueuePriorities=priorities.data();
            v->reserveFamily=f;info.pQueueCreateInfos=requests.data();
            break;
        }
    }
    VkResult r=create(pd,&info,a,out);if(r)return r;
    v->d=*out;v->load();
    // Populate the map even if the application fetched its queue through
    // an alternate loader path which did not call our GetDeviceQueue hook.
    for(unsigned j=0;j<ci->queueCreateInfoCount;j++){
        auto& item=ci->pQueueCreateInfos[j];
        if(item.flags)continue;
        for(unsigned k=0;k<item.queueCount;k++){
            VkQueue queue{};
            v->GetDeviceQueue(v->d,item.queueFamilyIndex,k,&queue);
            if(queue)v->queues[queue]=item.queueFamilyIndex;
        }
    }
    if(v->reserveFamily!=UINT32_MAX){
        v->GetDeviceQueue(v->d,v->reserveFamily,extra,&v->reserve);
        if(v->reserve&&v->attach&&v->attach(v->d,v->reserve)!=VK_SUCCESS)v->reserve=nullptr;
    }
    devices[key(*out)]=std::move(v);
    return r;
#undef GET
}
VKAPI_ATTR void VKAPI_CALL dropDevice(VkDevice d,const VkAllocationCallbacks* a){
    if(!d)return;
    std::lock_guard lock(gate);
    auto fn=devices.at(key(d))->DestroyDevice;devices.erase(key(d));fn(d,a);
}
VKAPI_ATTR void VKAPI_CALL queue1(VkDevice d,uint32_t family,uint32_t index,VkQueue* out){
    std::lock_guard lock(gate);
    auto& v=*devices.at(key(d));v.GetDeviceQueue(d,family,index,out);if(*out)v.queues[*out]=family;
}
VKAPI_ATTR void VKAPI_CALL queue2(VkDevice d,const VkDeviceQueueInfo2* info,VkQueue* out){
    std::lock_guard lock(gate);
    auto& v=*devices.at(key(d));v.GetDeviceQueue2(d,info,out);
    if(*out&&!info->flags)v.queues[*out]=info->queueFamilyIndex;
}
VKAPI_ATTR VkResult VKAPI_CALL makeChain(VkDevice d,const VkSwapchainCreateInfoKHR* ci,const VkAllocationCallbacks* a,VkSwapchainKHR* out){
    std::lock_guard lock(gate);auto& v=*devices.at(key(d));
    VkSwapchainCreateInfoKHR info=*ci;
    constexpr unsigned wanted=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    bool compatible=ci->imageArrayLayers==1&&!(ci->flags&VK_SWAPCHAIN_CREATE_PROTECTED_BIT_KHR)&&
        ci->presentMode!=VK_PRESENT_MODE_SHARED_DEMAND_REFRESH_KHR&&ci->presentMode!=VK_PRESENT_MODE_SHARED_CONTINUOUS_REFRESH_KHR;
    if(compatible&&(ci->imageUsage&wanted)!=wanted){
        auto& i=instances.at(v.instanceKey);
        auto f=(PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR)i.next(i.handle,"vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
        VkSurfaceCapabilitiesKHR caps{};
        if(f&&!f(v.pd,ci->surface,&caps)&&(caps.supportedUsageFlags&wanted)==wanted)info.imageUsage|=wanted;
        else compatible=false;
    }
    // A cross-family handoff requires shared images and a semaphore chain.
    std::vector<unsigned> families;
    if(compatible&&v.reserve){
        families=v.requested;
        if(ci->imageSharingMode==VK_SHARING_MODE_CONCURRENT)
            families.insert(families.end(),ci->pQueueFamilyIndices,ci->pQueueFamilyIndices+ci->queueFamilyIndexCount);
        std::sort(families.begin(),families.end());
        families.erase(std::unique(families.begin(),families.end()),families.end());
        if(families.size()>1){
            info.imageSharingMode=VK_SHARING_MODE_CONCURRENT;
            info.queueFamilyIndexCount=uint32_t(families.size());
            info.pQueueFamilyIndices=families.data();
        }
    }
    auto r=v.CreateSwapchainKHR(d,&info,a,out);
    if(!r){
        auto chain=std::make_unique<Chain>(v,*out,info);
        chain->shared=info.imageSharingMode==VK_SHARING_MODE_CONCURRENT&&v.reserve;
        if(!compatible)chain->status=Unsupported;
        chains[*out]=std::move(chain);
    }
    return r;
}
VKAPI_ATTR void VKAPI_CALL dropChain(VkDevice d,VkSwapchainKHR sc,const VkAllocationCallbacks* a){
    std::lock_guard lock(gate);auto& v=*devices.at(key(d));
    // The caller must have finished all uses of its images before destruction.
    chains.erase(sc);v.DestroySwapchainKHR(d,sc,a);state(Released);
}
VKAPI_ATTR VkResult VKAPI_CALL present(VkQueue q,const VkPresentInfoKHR* src){
    std::unique_lock lock(gate);
    auto& v=*devices.at(key(q));auto fn=v.QueuePresentKHR;
    if(!linkBus.b){lock.unlock();return fn(q,src);}
    QueueInfo meta{};
    meta.known=unsigned(v.queues.size());meta.waits=src->waitSemaphoreCount;
    auto family=v.queues.find(q);
    if(family!=v.queues.end()&&family->second<v.families.size()){
        meta.family=int(family->second);
        meta.flags=v.families[family->second].queueFlags;
    }
    VkExtent2D size{};
    auto pass=[&](Status reason){
        if(linkBus.take()){
            auto b=linkBus.b;
            b->status=reason;b->pid=GetCurrentProcessId();
            if(reason!=Inactive&&reason!=Busy&&reason!=Multiple){
                auto& rec=b->log[b->head%N];rec=Record{};
                rec.config=b->config;rec.input.t=now();
                rec.width=size.width;rec.height=size.height;
                meta.reason=reason;meta.route=Bypass;meta.work=-1;rec.queue=meta;
                ++b->head;
            }
            linkBus.drop();
        }
        lock.unlock();return fn(q,src);
    };
    if(src->swapchainCount!=1||src->waitSemaphoreCount>64)return pass(Multiple);
    auto it=chains.find(src->pSwapchains[0]);if(it==chains.end())return pass(Unsupported);
    auto& c=*it->second;size=c.size;
    if(c.status!=Waiting&&c.status!=Running)return pass(c.status);
    auto route=chooseQueue(meta,c.shared,v.reserve!=VK_NULL_HANDLE,int(v.reserveFamily));
    if(route!=Running)return pass(route);
    auto work=meta.route==Bridge?v.reserve:q;
    if(c.status==Waiting){
        c.status=InitFailed;
        if(!c.init(work,unsigned(meta.work)))return pass(c.status);
        c.status=Running;
    }
    unsigned index=src->pImageIndices[0];
    if(work!=c.owner||index>=c.slots.size())return pass(QueueChanged);
    v.calibrate(now());
    // Drain in submission order. No CPU queue waits on the render path.
    for(;;){
        Slot* first=nullptr;
        for(auto& s:c.slots)if(s.pending&&(!first||s.rec.input.t<first->rec.input.t))first=&s;
        if(!first||v.GetFenceStatus(v.d,first->fence)!=VK_SUCCESS)break;
        c.collect(*first);
        if(!linkBus.take())break;
        auto b=linkBus.b;b->log[b->head%N]=first->rec;b->head++;linkBus.drop();
        first->pending=false;
    }
    auto& s=c.slots[index];
    if(s.pending||!linkBus.take())return pass(Busy);
    auto b=linkBus.b;
    DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);
    Time t=now();
    b->pid=GetCurrentProcessId();
    bool active=pid==b->pid&&t-b->heartbeat<1500000;
    b->status=active?Running:Inactive;
    s.rec=Record{};s.rec.config=b->config;meta.reason=Running;s.rec.queue=meta;
    s.rec.width=c.size.width;s.rec.height=c.size.height;
    s.rec.applied=active&&b->config.enabled;
    s.rec.input=c.filter.read(b->mouse,t,b->config,c.size.width,c.size.height,s.rec.applied!=0);
    linkBus.drop();
    if(!active)return pass(Inactive);
    VkResult r=c.submit(s,*src);
    if(r!=VK_SUCCESS){
        c.status=SubmitFailed;
        if(r==VK_ERROR_DEVICE_LOST)return r;
        return pass(SubmitFailed);
    }
    s.pending=true;
    VkPresentInfoKHR info=*src;
    info.waitSemaphoreCount=1;info.pWaitSemaphores=&s.signal;
    lock.unlock();return fn(q,&info);
}
Fn VKAPI_CALL gipa(VkInstance,const char*);
Fn VKAPI_CALL gdpa(VkDevice,const char*);
Fn hook(const char* n){
#define MAP(name,fn) if(!strcmp(n,"vk" #name))return (Fn)fn
    MAP(GetDeviceProcAddr,gdpa);MAP(DestroyDevice,dropDevice);
    MAP(GetDeviceQueue,queue1);MAP(GetDeviceQueue2,queue2);
    MAP(CreateSwapchainKHR,makeChain);MAP(DestroySwapchainKHR,dropChain);MAP(QueuePresentKHR,present);
    return nullptr;
}
Fn VKAPI_CALL gdpa(VkDevice d,const char* n){
    std::lock_guard lock(gate);if(!d)return nullptr;
    auto ptr=devices.at(key(d))->next(d,n);
    if(ptr)if(auto replacement=hook(n))return replacement;
    return ptr;
}
Fn VKAPI_CALL gipa(VkInstance i,const char* n){
    MAP(GetInstanceProcAddr,gipa);MAP(CreateInstance,makeInstance);
    if(!i)return nullptr;
    MAP(DestroyInstance,dropInstance);MAP(CreateDevice,makeDevice);
    std::lock_guard lock(gate);
    auto ptr=instances.at(key(i)).next(i,n);
    if(ptr)if(auto replacement=hook(n))return replacement;
    return ptr;
}
Fn VKAPI_CALL physProc(VkInstance i,const char* n){
    std::lock_guard lock(gate);auto p=instances.at(key(i)).phys;return p?p(i,n):nullptr;
}
}
#ifdef _MSC_VER
#pragma comment(linker, "/EXPORT:vkNegotiateLoaderLayerInterfaceVersion")
#endif
extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface* p){
    if(!p||p->loaderLayerInterfaceVersion<2)return VK_ERROR_INITIALIZATION_FAILED;
    p->loaderLayerInterfaceVersion=2;p->pfnGetInstanceProcAddr=gipa;p->pfnGetDeviceProcAddr=gdpa;
    p->pfnGetPhysicalDeviceProcAddr=physProc;return VK_SUCCESS;
}
