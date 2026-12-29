#pragma once
#include <rex/ui/vulkan/device.h>
namespace rex::ui::vulkan::util {
enum class MemoryPurpose { kDeviceLocal, kUpload, kReadback };
template <typename F, typename P, typename O>
bool DestroyAndNullHandle(F* destroy, P parent, O& handle) {
  if (handle == VK_NULL_HANDLE) return false;
  destroy(parent, handle, nullptr);
  handle = VK_NULL_HANDLE;
  return true;
}
inline VkImageSubresourceRange InitializeSubresourceRange() {
  return {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
}
bool CreateDedicatedAllocationBuffer(const VulkanDevice*, VkDeviceSize, VkBufferUsageFlags, MemoryPurpose, VkBuffer&,
                                     VkDeviceMemory&);
bool CreateDedicatedAllocationImage(const VulkanDevice*, const VkImageCreateInfo&, MemoryPurpose, VkImage&,
                                    VkDeviceMemory&);
}  // namespace rex::ui::vulkan::util
