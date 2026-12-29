#pragma once
#include <vulkan/vulkan.h>
namespace rex::ui::vulkan {
class VulkanInstance {
 public:
  struct Functions {
    PFN_vkGetPhysicalDeviceFormatProperties vkGetPhysicalDeviceFormatProperties = ::vkGetPhysicalDeviceFormatProperties;
    PFN_vkGetPhysicalDeviceProperties vkGetPhysicalDeviceProperties = ::vkGetPhysicalDeviceProperties;
  };
  const Functions& functions() const { return functions_; }
  Functions functions_;
};
class VulkanDevice {
 public:
#define F(name) PFN_##name name = ::name;
  struct Functions {
    F(vkAllocateDescriptorSets) F(vkCmdBindDescriptorSets) F(vkCmdBindPipeline) F(vkCmdClearColorImage)
    F(vkCmdCopyImage) F(vkCmdDispatch) F(vkCmdFillBuffer) F(vkCmdPipelineBarrier) F(vkCmdPushConstants)
    F(vkCmdResetQueryPool) F(vkCmdWriteTimestamp) F(vkCreateComputePipelines) F(vkCreateDescriptorPool)
    F(vkCreateDescriptorSetLayout) F(vkCreateImageView) F(vkCreatePipelineLayout) F(vkCreateQueryPool)
    F(vkCreateSampler) F(vkCreateShaderModule) F(vkDestroyBuffer) F(vkDestroyDescriptorPool)
    F(vkDestroyDescriptorSetLayout) F(vkDestroyImage) F(vkDestroyImageView) F(vkDestroyPipeline)
    F(vkDestroyPipelineLayout) F(vkDestroyQueryPool) F(vkDestroySampler) F(vkDestroyShaderModule) F(vkFreeMemory)
    F(vkGetQueryPoolResults) F(vkUpdateDescriptorSets)
  };
#undef F
  struct Properties { bool shaderStorageImageWriteWithoutFormat = true; };
  const Functions& functions() const { return functions_; }
  const Properties& properties() const { return properties_; }
  const VulkanInstance* vulkan_instance() const { return &instance_; }
  VkPhysicalDevice physical_device() const { return physical_; }
  VkDevice device() const { return device_; }
  Functions functions_;
  Properties properties_;
  VulkanInstance instance_;
  VkPhysicalDevice physical_ = VK_NULL_HANDLE;
  VkDevice device_ = VK_NULL_HANDLE;
};
}  // namespace rex::ui::vulkan
