#pragma once
#include <vulkan/vulkan.h>
#include "scope.h"

namespace scope {
struct Push {
    uint32_t rect[3][4];
    float sx,sy;
    int w=W,h=H;
};
static_assert(sizeof(Push)==64);
struct Gpu {
    VkDevice dev{};
    VkDescriptorSetLayout sets{};
    VkDescriptorPool pool{};
    VkPipelineLayout layout{};
    VkPipeline pipe{};
    VkShaderModule shader{};
    VkSampler sampler{};
    static constexpr int count=4;
    static constexpr size_t bytes=sizeof(Sample)*N;
    struct Slot {
        VkDescriptorSet set{};
        VkBuffer buffer{};
        VkDeviceMemory memory{};
        VkEvent event{};
        void *mapped{};
        uint64_t sent{};
        Meta meta{};
    } slots[count]{};

    bool init(VkPhysicalDevice pd,VkDevice d){
        dev=d;
        static const uint32_t code[]=
#include "scope_spv.inc"
        ;
        VkShaderModuleCreateInfo sm{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        sm.codeSize=sizeof(code);sm.pCode=code;
        if(vkCreateShaderModule(d,&sm,nullptr,&shader))return false;
        VkSamplerCreateInfo sc{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sc.addressModeU=sc.addressModeV=sc.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        if(vkCreateSampler(d,&sc,nullptr,&sampler))return false;
        VkDescriptorSetLayoutBinding b[4]{};
        for(unsigned i=0;i<4;i++)
            b[i]={i,i==3?VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
        VkDescriptorSetLayoutCreateInfo sl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        sl.bindingCount=4;sl.pBindings=b;
        if(vkCreateDescriptorSetLayout(d,&sl,nullptr,&sets))return false;
        VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(Push)};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount=1;pl.pSetLayouts=&sets;pl.pushConstantRangeCount=1;pl.pPushConstantRanges=&push;
        if(vkCreatePipelineLayout(d,&pl,nullptr,&layout))return false;
        VkComputePipelineCreateInfo cp{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        cp.layout=layout;cp.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        cp.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;cp.stage.module=shader;cp.stage.pName="main";
        if(vkCreateComputePipelines(d,VK_NULL_HANDLE,1,&cp,nullptr,&pipe))return false;
        VkDescriptorPoolSize sizes[]={{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,count*3},{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,count}};
        VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dp.maxSets=count;dp.poolSizeCount=2;dp.pPoolSizes=sizes;
        if(vkCreateDescriptorPool(d,&dp,nullptr,&pool))return false;
        VkPhysicalDeviceMemoryProperties props;
        vkGetPhysicalDeviceMemoryProperties(pd,&props);
        for(auto& s:slots){
            VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            ai.descriptorPool=pool;ai.descriptorSetCount=1;ai.pSetLayouts=&sets;
            if(vkAllocateDescriptorSets(d,&ai,&s.set))return false;
            VkEventCreateInfo ei{VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
            if(vkCreateEvent(d,&ei,nullptr,&s.event))return false;
            VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
            bc.size=bytes;bc.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
            if(vkCreateBuffer(d,&bc,nullptr,&s.buffer))return false;
            VkMemoryRequirements req;vkGetBufferMemoryRequirements(d,s.buffer,&req);
            VkMemoryAllocateInfo ma{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            ma.allocationSize=req.size;
            constexpr unsigned mask=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            int best=-1;
            for(unsigned i=0;i<props.memoryTypeCount;i++){
                auto bits=props.memoryTypes[i].propertyFlags;
                if(!(req.memoryTypeBits&(1u<<i))||(bits&mask)!=mask)continue;
                int score=(bits&VK_MEMORY_PROPERTY_HOST_CACHED_BIT?2:0)+(bits&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT?0:1);
                if(score>best){ma.memoryTypeIndex=i;best=score;}
            }
            if(best<0||vkAllocateMemory(d,&ma,nullptr,&s.memory)||
               vkBindBufferMemory(d,s.buffer,s.memory,0)||vkMapMemory(d,s.memory,0,bytes,0,&s.mapped))return false;
        }
        return true;
    }
    void destroy(){
        if(!dev)return;
        vkDestroyDescriptorPool(dev,pool,nullptr);
        for(auto& s:slots){
            if(s.mapped)vkUnmapMemory(dev,s.memory);
            vkDestroyBuffer(dev,s.buffer,nullptr);
            vkFreeMemory(dev,s.memory,nullptr);
            vkDestroyEvent(dev,s.event,nullptr);
        }
        vkDestroyPipeline(dev,pipe,nullptr);vkDestroyPipelineLayout(dev,layout,nullptr);
        vkDestroyDescriptorSetLayout(dev,sets,nullptr);vkDestroySampler(dev,sampler,nullptr);
        vkDestroyShaderModule(dev,shader,nullptr);*this=Gpu{};
    }
    void record(VkCommandBuffer cb,Slot& s,const Push& p,VkImageView views[3]){
        VkDescriptorImageInfo images[3]{};
        VkDescriptorBufferInfo buf{s.buffer,0,bytes};
        VkWriteDescriptorSet writes[4]{};
        for(int i=0;i<4;i++){
            auto& wr=writes[i];wr.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            wr.dstSet=s.set;wr.dstBinding=i;wr.descriptorCount=1;
            if(i==3){wr.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;wr.pBufferInfo=&buf;}
            else{
                images[i]={sampler,views[i],VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
                wr.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;wr.pImageInfo=&images[i];
            }
        }
        vkUpdateDescriptorSets(dev,4,writes,0,nullptr);
        VkMemoryBarrier before{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,VK_ACCESS_MEMORY_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT};
        vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&before,0,nullptr,0,nullptr);
        vkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_COMPUTE,pipe);
        vkCmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&s.set,0,nullptr);
        vkCmdPushConstants(cb,layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(p),&p);
        vkCmdDispatch(cb,(W+7)/8,(H+7)/8,1);
        VkMemoryBarrier after{VK_STRUCTURE_TYPE_MEMORY_BARRIER,nullptr,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT};
        vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&after,0,nullptr,0,nullptr);
        vkCmdSetEvent(cb,s.event,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    }
};
}
