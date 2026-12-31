#define NOMINMAX
#define VK_NO_PROTOTYPES
#include <windows.h>
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include <mutex>
#include <cstring>
#include <map>
#include "meter.h"
using namespace meter;
namespace {
std::recursive_mutex gate;
struct Instance{
    VkInstance handle;
    PFN_vkGetInstanceProcAddr next;
    PFN_GetPhysicalDeviceProcAddr phys;
    uint32_t api;
};
std::map<void*,Instance> instances;
struct Device {
    VkPhysicalDevice pd;
    PFN_vkGetDeviceProcAddr next;
    PFN_vkQueuePresentKHR present;
    PFN_vkGetPhysicalDeviceMemoryProperties2 memory;
    VkPhysicalDeviceProperties props;
    uint64_t rays=0, indirect=0, builds=0;
    PFN_vkCmdTraceRaysKHR ray;
    PFN_vkCmdTraceRaysIndirectKHR rayI;
    PFN_vkCmdTraceRaysIndirect2KHR rayII;
    PFN_vkCmdBuildAccelerationStructuresKHR build;
    PFN_vkCmdBuildAccelerationStructuresIndirectKHR buildI;
};
struct Chain {Frame f{}; Time acquired=-1;};
std::map<void*,Device> devices;
std::map<VkSwapchainKHR,Chain> chains;
unsigned serial=0;
Link linkBus;
template<class T> void* key(T h){return *reinterpret_cast<void**>(h);}
template<class T>T* find(const void* p,VkStructureType type,VkLayerFunction fn){
    for(auto x=(const VkBaseInStructure*)p;x;x=x->pNext)
        if(x->sType==type&&((T*)x)->function==fn)return (T*)x;
    return nullptr;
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
        std::lock_guard lock(gate);instances[key(*out)]={*out,next,phys,ci->pApplicationInfo?ci->pApplicationInfo->apiVersion:0};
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
    if(!x||!x->u.pLayerInfo)return VK_ERROR_INITIALIZATION_FAILED;
    auto next=x->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    auto create=(PFN_vkCreateDevice)x->u.pLayerInfo->pfnNextGetInstanceProcAddr(i.handle,"vkCreateDevice");
    x->u.pLayerInfo=x->u.pLayerInfo->pNext;
#define GET(n) ((PFN_vk##n)i.next(i.handle,"vk" #n))
    // Forward original device and swapchain requests unchanged. No extra GPU submissions.
    VkResult rc=create(pd,ci,a,out);if(rc)return rc;
    auto& v=devices[key(*out)];
    v.pd=pd;v.next=next;v.present=(PFN_vkQueuePresentKHR)next(*out,"vkQueuePresentKHR");
    v.ray=(PFN_vkCmdTraceRaysKHR)next(*out,"vkCmdTraceRaysKHR");
    v.rayI=(PFN_vkCmdTraceRaysIndirectKHR)next(*out,"vkCmdTraceRaysIndirectKHR");
    v.rayII=(PFN_vkCmdTraceRaysIndirect2KHR)next(*out,"vkCmdTraceRaysIndirect2KHR");
    v.build=(PFN_vkCmdBuildAccelerationStructuresKHR)next(*out,"vkCmdBuildAccelerationStructuresKHR");
    v.buildI=(PFN_vkCmdBuildAccelerationStructuresIndirectKHR)next(*out,"vkCmdBuildAccelerationStructuresIndirectKHR");
    GET(GetPhysicalDeviceProperties)(pd,&v.props);
    uint32_t n=0;
    auto ed=GET(EnumerateDeviceExtensionProperties);
    if(i.api>=VK_API_VERSION_1_1&&v.props.apiVersion>=VK_API_VERSION_1_1&&
       ed(pd,nullptr,&n,nullptr)==VK_SUCCESS&&n){
        std::vector<VkExtensionProperties> ex(n);
        if(!ed(pd,nullptr,&n,ex.data()))for(auto& e:ex)
            if(!strcmp(e.extensionName,VK_EXT_MEMORY_BUDGET_EXTENSION_NAME))
                v.memory=GET(GetPhysicalDeviceMemoryProperties2);
    }
    return rc;
#undef GET
}
#define DEVICE(d,name) ((PFN_vk##name)devices.at(key(d)).next(d,"vk" #name))
VKAPI_ATTR void VKAPI_CALL dropDevice(VkDevice d,const VkAllocationCallbacks* a){
    if(!d)return;
    std::unique_lock lock(gate);auto fn=DEVICE(d,DestroyDevice);
    devices.erase(key(d));lock.unlock();fn(d,a);
}
// Count command recording only. No command buffer edits, replay or GPU waits.
using Region=const VkStridedDeviceAddressRegionKHR*;
using Info=const VkAccelerationStructureBuildGeometryInfoKHR*;
VKAPI_ATTR void VKAPI_CALL trace(VkCommandBuffer cb,Region a,Region b,Region c,Region d,uint32_t x,uint32_t y,uint32_t z){
    std::unique_lock lock(gate);auto& v=devices.at(key(cb));++v.rays;auto fn=v.ray;lock.unlock();
    fn(cb,a,b,c,d,x,y,z);
}
VKAPI_ATTR void VKAPI_CALL traceI(VkCommandBuffer cb,Region a,Region b,Region c,Region d,VkDeviceAddress addr){
    std::unique_lock lock(gate);auto& v=devices.at(key(cb));++v.indirect;auto fn=v.rayI;lock.unlock();
    fn(cb,a,b,c,d,addr);
}
VKAPI_ATTR void VKAPI_CALL traceII(VkCommandBuffer cb,VkDeviceAddress addr){
    std::unique_lock lock(gate);auto& v=devices.at(key(cb));++v.indirect;auto fn=v.rayII;lock.unlock();
    fn(cb,addr);
}
VKAPI_ATTR void VKAPI_CALL buildAS(VkCommandBuffer cb,uint32_t n,Info infos,const VkAccelerationStructureBuildRangeInfoKHR* const* ranges){
    std::unique_lock lock(gate);auto& v=devices.at(key(cb));v.builds+=n;auto fn=v.build;lock.unlock();
    fn(cb,n,infos,ranges);
}
VKAPI_ATTR void VKAPI_CALL buildASI(VkCommandBuffer cb,uint32_t n,Info infos,const VkDeviceAddress* addrs,const uint32_t* strides,const uint32_t* const* counts){
    std::unique_lock lock(gate);auto& v=devices.at(key(cb));v.builds+=n;auto fn=v.buildI;lock.unlock();
    fn(cb,n,infos,addrs,strides,counts);
}
int loaderLocation(){
    auto loader=GetModuleHandleW(L"vulkan-1.dll");
    wchar_t app[1024]{},lib[1024]{};
    if(!loader)return -1;
    auto a=GetModuleFileNameW(nullptr,app,1024),b=GetModuleFileNameW(loader,lib,1024);
    if(!a||!b||a>=1024||b>=1024)return -1;
    auto x=wcsrchr(app,L'\\'),y=wcsrchr(lib,L'\\');
    if(!x||!y)return -1;
    *x=*y=0;return _wcsicmp(app,lib)==0;
}
VKAPI_ATTR VkResult VKAPI_CALL makeChain(VkDevice d,const VkSwapchainCreateInfoKHR* ci,const VkAllocationCallbacks* a,VkSwapchainKHR* out){
    std::unique_lock lock(gate);auto fn=DEVICE(d,CreateSwapchainKHR);lock.unlock();
    auto r=fn(d,ci,a,out);
    if(!r){
        lock.lock();auto& props=devices.at(key(d)).props;
        auto& c=chains[*out];c={};auto& f=c.f;
        f.gameLoader=loaderLocation();f.pid=GetCurrentProcessId();f.id=++serial;f.mode=ci->presentMode;
        f.width=ci->imageExtent.width;f.height=ci->imageExtent.height;f.vendor=props.vendorID;
        memcpy(f.gpu,props.deviceName,sizeof(f.gpu));f.gpu[255]=0;
    }
    return r;
}
VKAPI_ATTR void VKAPI_CALL dropChain(VkDevice d,VkSwapchainKHR sc,const VkAllocationCallbacks* a){
    std::unique_lock lock(gate);auto fn=DEVICE(d,DestroySwapchainKHR);
    chains.erase(sc);lock.unlock();fn(d,sc,a);
}
VkResult acquired(VkResult r,VkSwapchainKHR sc,Time dt){
    if(r==VK_SUCCESS||r==VK_SUBOPTIMAL_KHR){
        std::lock_guard lock(gate);auto it=chains.find(sc);
        if(it!=chains.end())it->second.acquired=dt;
    }
    return r;
}
VKAPI_ATTR VkResult VKAPI_CALL acquire1(VkDevice d,VkSwapchainKHR sc,uint64_t timeout,VkSemaphore sem,VkFence fence,uint32_t* index){
    std::unique_lock lock(gate);auto fn=DEVICE(d,AcquireNextImageKHR);lock.unlock();
    auto t=now();auto r=fn(d,sc,timeout,sem,fence,index);return acquired(r,sc,now()-t);
}
VKAPI_ATTR VkResult VKAPI_CALL acquire2(VkDevice d,const VkAcquireNextImageInfoKHR* info,uint32_t* index){
    std::unique_lock lock(gate);auto fn=DEVICE(d,AcquireNextImage2KHR);lock.unlock();
    auto t=now();auto r=fn(d,info,index);return acquired(r,info->swapchain,now()-t);
}
void sample(const Device& v,Frame& f){
    if(!v.memory||f.t-f.sampleTime<500000)return;
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 data{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2,&budget};
    f.sampleTime=now();v.memory(v.pd,&data);f.queryCost=now()-f.sampleTime;
    f.usage=f.capacity=f.budget=f.nonlocal=0;
    for(uint32_t j=0;j<data.memoryProperties.memoryHeapCount;j++){
        const auto& heap=data.memoryProperties.memoryHeaps[j];
        if(heap.flags&VK_MEMORY_HEAP_DEVICE_LOCAL_BIT){
            f.usage+=budget.heapUsage[j];f.budget+=budget.heapBudget[j];f.capacity+=heap.size;
        }else f.nonlocal+=budget.heapUsage[j];
    }
}
VKAPI_ATTR VkResult VKAPI_CALL present(VkQueue q,const VkPresentInfoKHR* src){
    std::unique_lock lock(gate);
    auto& v=devices.at(key(q));
    auto fn=v.present;
    auto it=src->swapchainCount==1?chains.find(src->pSwapchains[0]):chains.end();
    if(!linkBus.b||it==chains.end()){lock.unlock();return fn(q,src);}
    auto& c=it->second;
    auto dt=c.acquired;c.acquired=-1;
    lock.unlock();
    auto t=now();auto r=fn(q,src);auto end=now();
    if(r!=VK_SUCCESS&&r!=VK_SUBOPTIMAL_KHR)return r;
    lock.lock();
    auto& f=c.f;f.t=t;f.sequence++;f.present=end-t;f.acquire=dt;
    DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);f.focus=pid==f.pid;
    f.rays=v.rays;f.indirect=v.indirect;f.builds=v.builds;
    sample(v,f);
    if(linkBus.take()){
        auto b=linkBus.b;b->frames[b->head%N]=f;b->head++;linkBus.drop();
    }
    return r;
}
Fn VKAPI_CALL gipa(VkInstance,const char*);
Fn VKAPI_CALL gdpa(VkDevice,const char*);
Fn hook(const char* n){
#define MAP(name,fn) if(!strcmp(n,"vk" #name))return (Fn)fn
    MAP(GetDeviceProcAddr,gdpa);MAP(DestroyDevice,dropDevice);
    MAP(CmdTraceRaysKHR,trace);MAP(CmdTraceRaysIndirectKHR,traceI);MAP(CmdTraceRaysIndirect2KHR,traceII);
    MAP(CmdBuildAccelerationStructuresKHR,buildAS);MAP(CmdBuildAccelerationStructuresIndirectKHR,buildASI);
    MAP(AcquireNextImageKHR,acquire1);MAP(AcquireNextImage2KHR,acquire2);
    MAP(CreateSwapchainKHR,makeChain);MAP(DestroySwapchainKHR,dropChain);MAP(QueuePresentKHR,present);
    return nullptr;
}
Fn VKAPI_CALL gdpa(VkDevice d,const char* n){
    std::lock_guard lock(gate);if(!d)return nullptr;
    auto ptr=devices.at(key(d)).next(d,n);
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
