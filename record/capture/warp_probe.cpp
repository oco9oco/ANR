// Standalone Win32 Vulkan swapchain for checking the layer without a game.
#define VK_USE_PLATFORM_WIN32_KHR
#define NOMINMAX
#include <windows.h>
#include <vulkan/vulkan.h>
#include <vector>
#include "warp.h"
#define CHECK(call) do{VkResult r=(call);if(r!=VK_SUCCESS){printf("%s = %d\n",#call,r);return 2;}}while(0)
int main(int argc,char** argv){
    using namespace warp;
    bool meterTest=argc>1&&!strcmp(argv[1],"--meter-test");
    bool test=argc>1&&!meterTest;
    Link l;
    if(test){
        if(!l.open(true)||!l.take(100))return 3;
        memset(l.b,0,sizeof(Bus));l.b->config=Config{};l.b->heartbeat=now();l.drop();
        SetEnvironmentVariableW(L"VK_INSTANCE_LAYERS",L"VK_LAYER_SCOPE_frame_warp");
        wchar_t path[4096];GetCurrentDirectoryW(4096,path);SetEnvironmentVariableW(L"VK_ADD_LAYER_PATH",path);
    }
    auto inst=GetModuleHandleW(nullptr);
    HWND w=CreateWindowW(L"STATIC",L"Scope Probe   /   Move your mouse, F8 to toggle, Esc to quit",
        WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_VISIBLE,20,20,
        std::min(1440,GetSystemMetrics(SM_CXSCREEN)-40),
        std::min(800,GetSystemMetrics(SM_CYSCREEN)-100),nullptr,nullptr,inst,nullptr);
    if(!w)return 4;
    SetForegroundWindow(w);
    printf("probe foreground=%d\n",GetForegroundWindow()==w);
    const char* ex[]={"VK_KHR_surface","VK_KHR_win32_surface"};
    VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    const char* layer=meterTest?"VK_LAYER_SCOPE_meter":"VK_LAYER_SCOPE_frame_warp"; if(test||meterTest){ic.enabledLayerCount=1;ic.ppEnabledLayerNames=&layer;}
    ic.enabledExtensionCount=2;ic.ppEnabledExtensionNames=ex;
    VkInstance i;CHECK(vkCreateInstance(&ic,nullptr,&i));
    VkWin32SurfaceCreateInfoKHR wc{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
    wc.hinstance=inst;wc.hwnd=w;
    VkSurfaceKHR surface;CHECK(vkCreateWin32SurfaceKHR(i,&wc,nullptr,&surface));
    uint32_t n=0;CHECK(vkEnumeratePhysicalDevices(i,&n,nullptr));if(!n)return 5;
    std::vector<VkPhysicalDevice> cards(n);CHECK(vkEnumeratePhysicalDevices(i,&n,cards.data()));
    auto pd=cards[0];vkGetPhysicalDeviceQueueFamilyProperties(pd,&n,nullptr);
    std::vector<VkQueueFamilyProperties> qp(n);vkGetPhysicalDeviceQueueFamilyProperties(pd,&n,qp.data());
    uint32_t family=0;
    for(;family<n;family++){
        VkBool32 supported=0;CHECK(vkGetPhysicalDeviceSurfaceSupportKHR(pd,family,surface,&supported));
        if(supported&&(qp[family].queueFlags&VK_QUEUE_GRAPHICS_BIT))break;
    }
    if(family==n)return 6;
    float prio=1;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};qi.queueFamilyIndex=family;qi.queueCount=1;qi.pQueuePriorities=&prio;
    const char* devext="VK_KHR_swapchain";
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};di.queueCreateInfoCount=1;di.pQueueCreateInfos=&qi;
    di.enabledExtensionCount=1;di.ppEnabledExtensionNames=&devext;
    VkDevice d;CHECK(vkCreateDevice(pd,&di,nullptr,&d));
    VkQueue q;vkGetDeviceQueue(d,family,0,&q);
    VkSurfaceCapabilitiesKHR cap;CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(pd,surface,&cap));
    CHECK(vkGetPhysicalDeviceSurfaceFormatsKHR(pd,surface,&n,nullptr));if(!n)return 7;
    std::vector<VkSurfaceFormatKHR> fmts(n);CHECK(vkGetPhysicalDeviceSurfaceFormatsKHR(pd,surface,&n,fmts.data()));
    auto fmt=fmts[0];for(auto a:fmts)if(a.format==VK_FORMAT_B8G8R8A8_UNORM)fmt=a;
    auto sz=cap.currentExtent;
    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface=surface;ci.minImageCount=cap.minImageCount;ci.imageFormat=fmt.format;ci.imageColorSpace=fmt.colorSpace;
    ci.imageExtent=sz;ci.imageArrayLayers=1;ci.imageUsage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.preTransform=cap.currentTransform;ci.compositeAlpha=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;ci.presentMode=VK_PRESENT_MODE_FIFO_KHR;
    VkSwapchainKHR sc;CHECK(vkCreateSwapchainKHR(d,&ci,nullptr,&sc));
    CHECK(vkGetSwapchainImagesKHR(d,sc,&n,nullptr));std::vector<VkImage> imgs(n);CHECK(vkGetSwapchainImagesKHR(d,sc,&n,imgs.data()));
    VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};bc.size=sz.width*sz.height*4;bc.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VkBuffer buf;CHECK(vkCreateBuffer(d,&bc,nullptr,&buf));VkMemoryRequirements req;vkGetBufferMemoryRequirements(d,buf,&req);
    VkPhysicalDeviceMemoryProperties mem;vkGetPhysicalDeviceMemoryProperties(pd,&mem);
    VkMemoryAllocateInfo ma{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};ma.allocationSize=req.size;
    for(;ma.memoryTypeIndex<mem.memoryTypeCount;ma.memoryTypeIndex++){
        auto j=ma.memoryTypeIndex;
        if((req.memoryTypeBits&(1u<<j))&&(mem.memoryTypes[j].propertyFlags&6)==6)break;
    }
    if(ma.memoryTypeIndex==mem.memoryTypeCount||!(fmt.format==VK_FORMAT_B8G8R8A8_UNORM||fmt.format==VK_FORMAT_B8G8R8A8_SRGB||fmt.format==VK_FORMAT_R8G8B8A8_UNORM))return 8;
    VkDeviceMemory allocation;CHECK(vkAllocateMemory(d,&ma,nullptr,&allocation));CHECK(vkBindBufferMemory(d,buf,allocation,0));
    void* ptr;CHECK(vkMapMemory(d,allocation,0,bc.size,0,&ptr));
    for(unsigned y=0;y<sz.height;y++)for(unsigned x=0;x<sz.width;x++){
        bool cross=(x==sz.width/2||y==sz.height/2);
        ((unsigned*)ptr)[x+y*sz.width]=cross?0xffff9f4a:(x%50<2||y%50<2)?0xff38d6b6:0xff122030;
    }
    vkUnmapMemory(d,allocation);
    VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};pc.queueFamilyIndex=family;pc.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VkCommandPool pool;CHECK(vkCreateCommandPool(d,&pc,nullptr,&pool));
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};ai.commandPool=pool;ai.commandBufferCount=1;
    VkCommandBuffer cb;CHECK(vkAllocateCommandBuffers(d,&ai,&cb));
    VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};VkSemaphore acq,done;
    CHECK(vkCreateSemaphore(d,&si,nullptr,&acq));CHECK(vkCreateSemaphore(d,&si,nullptr,&done));
    for(int f=0;(!test&&!meterTest)||f<32;f++){
        MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}
        if(!IsWindow(w)||(GetAsyncKeyState(VK_ESCAPE)&0x8000))break;
        uint32_t ix;CHECK(vkAcquireNextImageKHR(d,sc,UINT64_MAX,acq,VK_NULL_HANDLE,&ix));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};CHECK(vkBeginCommandBuffer(cb,&begin));
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};b.image=imgs[ix];b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        b.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;b.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&b);
        VkBufferImageCopy region{};region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};region.imageExtent={sz.width,sz.height,1};
        vkCmdCopyBufferToImage(cb,buf,b.image,b.newLayout,1,&region);
        b.oldLayout=b.newLayout;b.newLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;b.srcAccessMask=b.dstAccessMask;b.dstAccessMask=0;
        vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,0,0,nullptr,0,nullptr,1,&b);
        CHECK(vkEndCommandBuffer(cb));
        VkPipelineStageFlags stage=VK_PIPELINE_STAGE_TRANSFER_BIT;
        VkSubmitInfo sub{VK_STRUCTURE_TYPE_SUBMIT_INFO};sub.waitSemaphoreCount=sub.signalSemaphoreCount=sub.commandBufferCount=1;
        sub.pWaitSemaphores=&acq;sub.pWaitDstStageMask=&stage;sub.pCommandBuffers=&cb;sub.pSignalSemaphores=&done;
        CHECK(vkQueueSubmit(q,1,&sub,VK_NULL_HANDLE));
        if(test&&l.take(100)){
            l.b->config.protectedPx=f<22?500.f:175.f;
            l.b->config.enabled=f>=12;l.b->heartbeat=now();l.b->mouse.add({now(),32,10});l.drop();
        }
        VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};pi.waitSemaphoreCount=pi.swapchainCount=1;
        pi.pWaitSemaphores=&done;pi.pSwapchains=&sc;pi.pImageIndices=&ix;
        CHECK(vkQueuePresentKHR(q,&pi));CHECK(vkQueueWaitIdle(q));
    }
    int result=0;
    if(test){
        unsigned on=0,off=0,moved=0,core=0,adjusted=0;
        for(unsigned k=0;k<l.b->head&&k<N;k++){
            auto& r=l.b->log[k];
            if(r.applied){
                on++;if(r.input.p.yaw>0)moved++;
                if(r.input.p.protectedPx==500.f)core++;
                if(r.input.p.protectedPx==175.f)adjusted++;
            }else off++;
        }
        printf("Probe: status=%u, OFF=%u ON=%u rotated=%u\n",l.b->status,off,on,moved);
        printf("Probe: radius500=%u adjusted175=%u\n",core,adjusted);
        if(!on||!off||!moved||!core||!adjusted)result=9;
    }
    vkDeviceWaitIdle(d);vkDestroySemaphore(d,acq,nullptr);vkDestroySemaphore(d,done,nullptr);
    vkDestroyCommandPool(d,pool,nullptr);vkDestroyBuffer(d,buf,nullptr);vkFreeMemory(d,allocation,nullptr);
    vkDestroySwapchainKHR(d,sc,nullptr);vkDestroyDevice(d,nullptr);
    vkDestroySurfaceKHR(i,surface,nullptr);vkDestroyInstance(i,nullptr);return result;
}
