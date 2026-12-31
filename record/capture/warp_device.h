#pragma once
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include <vector>
#include <map>
#include <memory>
#include <mutex>
#include "warp.h"
namespace warp {
#define DEVICE_FUNCS(X) \
 X(DestroyDevice) X(GetDeviceQueue) X(GetDeviceQueue2) X(CreateSwapchainKHR) X(DestroySwapchainKHR) \
 X(GetSwapchainImagesKHR) X(QueuePresentKHR) X(QueueSubmit) X(DeviceWaitIdle) X(GetFenceStatus) \
 X(CreateFence) X(ResetFences) X(DestroyFence) X(CreateSemaphore) X(DestroySemaphore) \
 X(CreateQueryPool) X(DestroyQueryPool) X(GetQueryPoolResults) X(CmdResetQueryPool) X(CmdWriteTimestamp) \
 X(GetCalibratedTimestampsEXT) X(CreateCommandPool) X(DestroyCommandPool) X(AllocateCommandBuffers) \
 X(ResetCommandBuffer) X(BeginCommandBuffer) X(EndCommandBuffer) X(CreateImage) X(DestroyImage) \
 X(GetImageMemoryRequirements) X(AllocateMemory) X(FreeMemory) X(BindImageMemory) X(CreateImageView) \
 X(DestroyImageView) X(CreateSampler) X(DestroySampler) X(CreateRenderPass) X(DestroyRenderPass) \
 X(CreateFramebuffer) X(DestroyFramebuffer) X(CreateShaderModule) X(DestroyShaderModule) \
 X(CreateDescriptorPool) X(DestroyDescriptorPool) X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) \
 X(AllocateDescriptorSets) X(UpdateDescriptorSets) X(CreatePipelineLayout) X(DestroyPipelineLayout) \
 X(CreateGraphicsPipelines) X(DestroyPipeline) X(CmdPipelineBarrier) X(CmdCopyImage) X(CmdBeginRenderPass) \
 X(CmdEndRenderPass) X(CmdBindPipeline) X(CmdBindDescriptorSets) X(CmdPushConstants) X(CmdDraw)
struct Device{
    VkPhysicalDevice pd{};void* instanceKey{};
    VkDevice d{};
    PFN_vkGetDeviceProcAddr next{};
    PFN_vkSetDeviceLoaderData attach{};
    VkPhysicalDeviceMemoryProperties memory{};
    std::vector<VkQueueFamilyProperties> families;
    std::map<VkQueue,uint32_t> queues;
    VkQueue reserve{};
    unsigned reserveFamily=UINT32_MAX;
    std::vector<uint32_t> requested;
    float period{};
    bool calibrated=false;
    Time lastCal=0,host=0;
    uint64_t gpu=0;
    double error=-1;
#define FIELD(n) PFN_vk##n n{};
    DEVICE_FUNCS(FIELD)
#undef FIELD
    void load(){
#define LOAD(n) n=(PFN_vk##n)next(d,"vk" #n);
        DEVICE_FUNCS(LOAD)
#undef LOAD
    }
    void calibrate(Time t){
        if(!calibrated||!GetCalibratedTimestampsEXT||t-lastCal<1000000)return;
        lastCal=t;
        VkCalibratedTimestampInfoEXT info[2]={{VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_EXT,nullptr,VK_TIME_DOMAIN_DEVICE_EXT},
          {VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_EXT,nullptr,VK_TIME_DOMAIN_QUERY_PERFORMANCE_COUNTER_EXT}};
        uint64_t v[2]{},deviation{};
        if(GetCalibratedTimestampsEXT(d,2,info,v,&deviation)==VK_SUCCESS){
            gpu=v[0];host=us(v[1]);error=deviation/1e6;
        }else error=-1;
    }
};
struct Slot{
    VkImage image{};
    VkImageView view{};
    VkFramebuffer target{};
    VkFence fence{};
    VkSemaphore signal{};
    VkCommandBuffer cmd{};
    VkQueryPool query{};
    bool pending=false;
    Record rec{};
};
struct Chain{
    Stabilizer filter;
    Device& v;VkDevice d;
    bool shared=false;
    VkSwapchainKHR sc;
    VkExtent2D size;
    VkFormat fmt;
    VkImage scratch{};
    VkDeviceMemory mem{};
    VkImageView source{};
    VkSampler sampler{};
    VkDescriptorSetLayout binding{};
    VkDescriptorPool pool{};
    VkDescriptorSet set{};
    VkPipelineLayout layout{};
    VkPipeline pipe{};
    VkRenderPass pass{};
    VkShaderModule vs{},fs{};
    VkCommandPool commands{};
    VkQueue owner{};
    uint32_t bits=0;
    std::vector<Slot> slots;
    Status status=Waiting;
    Chain(Device& dev,VkSwapchainKHR swap,const VkSwapchainCreateInfoKHR& info):
        v(dev),d(dev.d),sc(swap),size(info.imageExtent),fmt(info.imageFormat){}
    ~Chain(){
        if(commands)v.DestroyCommandPool(d,commands,nullptr);
        for(auto& s:slots){
            if(s.query)v.DestroyQueryPool(d,s.query,nullptr);
            if(s.fence)v.DestroyFence(d,s.fence,nullptr);
            if(s.signal)v.DestroySemaphore(d,s.signal,nullptr);
            if(s.target)v.DestroyFramebuffer(d,s.target,nullptr);
            if(s.view)v.DestroyImageView(d,s.view,nullptr);
        }
        if(pipe)v.DestroyPipeline(d,pipe,nullptr);
        if(vs)v.DestroyShaderModule(d,vs,nullptr);
        if(fs)v.DestroyShaderModule(d,fs,nullptr);
        if(pass)v.DestroyRenderPass(d,pass,nullptr);
        if(layout)v.DestroyPipelineLayout(d,layout,nullptr);
        if(pool)v.DestroyDescriptorPool(d,pool,nullptr);
        if(binding)v.DestroyDescriptorSetLayout(d,binding,nullptr);
        if(sampler)v.DestroySampler(d,sampler,nullptr);
        if(source)v.DestroyImageView(d,source,nullptr);
        if(scratch)v.DestroyImage(d,scratch,nullptr);
        if(mem)v.FreeMemory(d,mem,nullptr);
    }
    bool view(VkImage image,VkImageView* out){
        VkImageViewCreateInfo i{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        i.image=image;i.format=fmt;i.viewType=VK_IMAGE_VIEW_TYPE_2D;
        i.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        return v.CreateImageView(d,&i,nullptr,out)==VK_SUCCESS;
    }
    bool pipeline(){
        VkImageCreateInfo im{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        im.imageType=VK_IMAGE_TYPE_2D;im.format=fmt;
        im.extent={size.width,size.height,1};im.mipLevels=im.arrayLayers=1;im.samples=VK_SAMPLE_COUNT_1_BIT;
        im.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
        if(v.CreateImage(d,&im,nullptr,&scratch))return false;
        VkMemoryRequirements mr;v.GetImageMemoryRequirements(d,scratch,&mr);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize=mr.size;
        unsigned n=0;
        for(;n<v.memory.memoryTypeCount;n++)
            if((mr.memoryTypeBits&(1u<<n))&&(v.memory.memoryTypes[n].propertyFlags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))break;
        ai.memoryTypeIndex=n;
        if(n==v.memory.memoryTypeCount||v.AllocateMemory(d,&ai,nullptr,&mem)||
           v.BindImageMemory(d,scratch,mem,0)||!view(scratch,&source))return false;
        VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        si.magFilter=si.minFilter=VK_FILTER_LINEAR;
        si.addressModeU=si.addressModeV=si.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        if(v.CreateSampler(d,&si,nullptr,&sampler))return false;
        VkDescriptorSetLayoutBinding b{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
        VkDescriptorSetLayoutCreateInfo sl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        sl.bindingCount=1;sl.pBindings=&b;
        if(v.CreateDescriptorSetLayout(d,&sl,nullptr,&binding))return false;
        VkDescriptorPoolSize ps{b.descriptorType,1};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets=pi.poolSizeCount=1;pi.pPoolSizes=&ps;
        if(v.CreateDescriptorPool(d,&pi,nullptr,&pool))return false;
        VkDescriptorSetAllocateInfo sa{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        sa.descriptorPool=pool;sa.descriptorSetCount=1;sa.pSetLayouts=&binding;
        if(v.AllocateDescriptorSets(d,&sa,&set))return false;
        VkDescriptorImageInfo di{sampler,source,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet wr{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        wr.dstSet=set;wr.descriptorCount=1;wr.descriptorType=b.descriptorType;wr.pImageInfo=&di;
        v.UpdateDescriptorSets(d,1,&wr,0,nullptr);
        VkPushConstantRange pc{VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(Push)};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount=1;pl.pSetLayouts=&binding;pl.pushConstantRangeCount=1;pl.pPushConstantRanges=&pc;
        if(v.CreatePipelineLayout(d,&pl,nullptr,&layout))return false;
        VkAttachmentDescription color{};
        color.format=fmt;color.samples=VK_SAMPLE_COUNT_1_BIT;color.loadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        color.storeOp=VK_ATTACHMENT_STORE_OP_STORE;color.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        color.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
        color.initialLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;color.finalLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        VkAttachmentReference ref{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{};sub.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount=1;sub.pColorAttachments=&ref;
        VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rp.attachmentCount=rp.subpassCount=1;rp.pAttachments=&color;rp.pSubpasses=&sub;
        if(v.CreateRenderPass(d,&rp,nullptr,&pass))return false;
        static const uint32_t vert[]=
#include "warp_vert.inc"
        ;
        static const uint32_t frag[]=
#include "warp_frag.inc"
        ;
        VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        sm.codeSize=sizeof(vert);sm.pCode=vert;
        if(v.CreateShaderModule(d,&sm,nullptr,&vs))return false;
        sm.codeSize=sizeof(frag);sm.pCode=frag;
        if(v.CreateShaderModule(d,&sm,nullptr,&fs))return false;
        VkPipelineShaderStageCreateInfo sh[2]{};
        for(int i=0;i<2;i++){
            sh[i].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;sh[i].pName="main";
            sh[i].module=i?fs:vs;sh[i].stage=i?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT;
        }
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkViewport vp{0,0,float(size.width),float(size.height),0,1};VkRect2D rect{{0,0},size};
        VkPipelineViewportStateCreateInfo vpInfo{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vpInfo.viewportCount=vpInfo.scissorCount=1;vpInfo.pViewports=&vp;vpInfo.pScissors=&rect;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.lineWidth=1;rs.polygonMode=VK_POLYGON_MODE_FILL;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState ba{};ba.colorWriteMask=15;
        VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blend.attachmentCount=1;blend.pAttachments=&ba;
        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gp.stageCount=2;gp.pStages=sh;gp.pVertexInputState=&vi;gp.pInputAssemblyState=&ia;
        gp.pViewportState=&vpInfo;gp.pRasterizationState=&rs;gp.pMultisampleState=&ms;
        gp.pColorBlendState=&blend;gp.layout=layout;gp.renderPass=pass;
        return v.CreateGraphicsPipelines(d,VK_NULL_HANDLE,1,&gp,nullptr,&pipe)==VK_SUCCESS;
    }
    bool init(VkQueue queue,uint32_t family){
        owner=queue;bits=v.families[family].timestampValidBits;
        uint32_t count=0;
        if(!v.attach||v.GetSwapchainImagesKHR(d,sc,&count,nullptr)||!count||count>32)return false;
        std::vector<VkImage> images(count);
        if(v.GetSwapchainImagesKHR(d,sc,&count,images.data())||!pipeline())return false;
        VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        poolInfo.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;poolInfo.queueFamilyIndex=family;
        if(v.CreateCommandPool(d,&poolInfo,nullptr,&commands))return false;
        slots.resize(count);
        for(unsigned i=0;i<count;i++){
            Slot& s=slots[i];s.image=images[i];
            if(!view(s.image,&s.view))return false;
            VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            fi.renderPass=pass;fi.attachmentCount=1;fi.pAttachments=&s.view;
            fi.width=size.width;fi.height=size.height;fi.layers=1;
            if(v.CreateFramebuffer(d,&fi,nullptr,&s.target))return false;
            VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
            ai.commandPool=commands;ai.commandBufferCount=1;ai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            if(v.AllocateCommandBuffers(d,&ai,&s.cmd)||v.attach(d,s.cmd))return false;
            VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
            VkSemaphoreCreateInfo sem{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            if(v.CreateFence(d,&fence,nullptr,&s.fence)||v.CreateSemaphore(d,&sem,nullptr,&s.signal))return false;
            if(bits){
                VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
                qi.queryType=VK_QUERY_TYPE_TIMESTAMP;qi.queryCount=2;
                if(v.CreateQueryPool(d,&qi,nullptr,&s.query))return false;
            }
        }
        return true;
    }
    void render(Slot& s,const Push& p){
        auto cb=s.cmd;
        VkImageMemoryBarrier b[2]{};
        for(auto& x:b){
            x.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            x.srcQueueFamilyIndex=x.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
            x.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        }
        // Same queue for the lifetime of this swapchain. Finish the prior
        // fragment read before overwriting the one shared scratch image.
        b[0].image=s.image;b[0].oldLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;b[0].newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        b[0].srcAccessMask=VK_ACCESS_MEMORY_WRITE_BIT;b[0].dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
        b[1].image=scratch;b[1].oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;b[1].newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b[1].srcAccessMask=0;b[1].dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        v.CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,2,b);
        VkImageCopy copy{};copy.srcSubresource=copy.dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        copy.extent={size.width,size.height,1};
        v.CmdCopyImage(cb,s.image,b[0].newLayout,scratch,b[1].newLayout,1,&copy);
        for(auto& x:b){x.oldLayout=x.newLayout;x.srcAccessMask=x.dstAccessMask;}
        b[0].newLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;b[0].dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        b[1].newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;b[1].dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        v.CmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT|
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,0,0,nullptr,0,nullptr,2,b);
        VkRenderPassBeginInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        rp.renderPass=pass;rp.framebuffer=s.target;rp.renderArea.extent=size;
        v.CmdBeginRenderPass(cb,&rp,VK_SUBPASS_CONTENTS_INLINE);
        v.CmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,pipe);
        v.CmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,1,&set,0,nullptr);
        v.CmdPushConstants(cb,layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(p),&p);
        v.CmdDraw(cb,3,1,0,0);v.CmdEndRenderPass(cb);
    }
    void collect(Slot& s){
        uint64_t ts[2]{};
        if(!s.query||v.GetQueryPoolResults(d,s.query,0,2,sizeof(ts),ts,8,VK_QUERY_RESULT_64_BIT)!=VK_SUCCESS)return;
        uint64_t mask=UINT64_MAX>>(64-bits);
        s.rec.gpuMs=double((ts[1]-ts[0])&mask)*v.period/1e6;
        if(v.error<0||bits<36)return;
        uint64_t delta=(ts[1]-v.gpu)&mask;
        double dt=(delta>mask/2?-double((v.gpu-ts[1])&mask):double(delta))*v.period/1e6;
        double value=(v.host-s.rec.input.t)*.001+dt;
        if(value>=0&&value<1000){s.rec.readyMs=value;s.rec.uncertainty=v.error;}
    }
    VkResult submit(Slot& s,const VkPresentInfoKHR& info){
        auto cb=s.cmd;
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if(v.ResetCommandBuffer(cb,0)||v.BeginCommandBuffer(cb,&begin))return VK_ERROR_INITIALIZATION_FAILED;
        if(s.query){
            v.CmdResetQueryPool(cb,s.query,0,2);
            v.CmdWriteTimestamp(cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,s.query,0);
        }
        if(s.rec.applied)render(s,s.rec.input.p);
        if(s.query)v.CmdWriteTimestamp(cb,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,s.query,1);
        if(v.EndCommandBuffer(cb)||v.ResetFences(d,1,&s.fence))return VK_ERROR_INITIALIZATION_FAILED;
        VkPipelineStageFlags stages[64];std::fill_n(stages,info.waitSemaphoreCount,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
        VkSubmitInfo sub{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        sub.waitSemaphoreCount=info.waitSemaphoreCount;sub.pWaitSemaphores=info.pWaitSemaphores;sub.pWaitDstStageMask=stages;
        sub.commandBufferCount=1;sub.pCommandBuffers=&cb;sub.signalSemaphoreCount=1;sub.pSignalSemaphores=&s.signal;
        return v.QueueSubmit(owner,1,&sub,s.fence);
    }
};
}
