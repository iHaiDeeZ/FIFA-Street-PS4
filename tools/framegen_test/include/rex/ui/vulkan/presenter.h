#pragma once
#include <rex/ui/vulkan/device.h>
namespace rex::ui::vulkan {
struct VulkanPresenter {
  static constexpr VkFormat kGuestOutputFormat = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
  static constexpr VkImageLayout kGuestOutputInternalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  static constexpr VkPipelineStageFlags kGuestOutputInternalStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
  static constexpr VkAccessFlags kGuestOutputInternalAccessMask = VK_ACCESS_SHADER_READ_BIT;
};
}  // namespace rex::ui::vulkan
