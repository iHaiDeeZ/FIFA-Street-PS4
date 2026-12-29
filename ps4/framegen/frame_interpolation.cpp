/**
 * @file        ui/vulkan/frame_interpolation.cpp
 * @brief       Frame generation in the presenter (frame_interpolation.h)
 *
 * The passes for each game frame B, with A the one before it:
 *   frames[current] <- B; luma pyramid of B; scene change detection (every frame: it keeps a history)
 *   optical flow B -> A, coarsest level first (search, then scaled up as the next level's prediction), filtered
 *   the flow scattered to the middle of the interval; resolve: each pixel from the candidate motions both real
 *   frames agree on, the newest frame's where A and B are equal or after a scene cut
 * At 1280x720 the images take about 15 MiB.
 */
#include "frame_interpolation.h"

#include <algorithm>
#include <atomic>
#include <cstring>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ui/frame_generation.h>
#include <rex/ui/vulkan/presenter.h>
#include <rex/ui/vulkan/util.h>

#include "frame_interpolation/fg_of_scatter_comp_spv.h"
#include "frame_interpolation/fg_resolve_comp_spv.h"
#include "frame_interpolation/of_down_comp_spv.h"
#include "frame_interpolation/of_filter_comp_spv.h"
#include "frame_interpolation/of_luma_comp_spv.h"
#include "frame_interpolation/of_scale_comp_spv.h"
#include "frame_interpolation/of_scd_comp_spv.h"
#include "frame_interpolation/of_scd_fin_comp_spv.h"
#include "frame_interpolation/of_search_comp_spv.h"

REXCVAR_DEFINE_BOOL(frame_generation, false, "UI/Presenter",
                    "Frame generation: between two of the game's frames, present one made from both (optical flow, "
                    "after FSR 3.1). Needs vsync. Only works while the game runs at about 13 to 40 frames a second");
REXCVAR_DEFINE_BOOL(frame_generation_flow_quarter, false, "UI/Presenter",
                    "Frame generation: optical flow at a quarter of the frame's size, not half: less GPU time, "
                    "coarser motion");
REXCVAR_DEFINE_BOOL(frame_generation_hud, true, "UI/Presenter",
                    "Frame generation: pixels equal in both real frames are kept as they are (a still HUD)");
REXCVAR_DEFINE_INT32(frame_generation_debug, 0, "UI/Presenter",
                     "Frame generation, diagnostic: the generated frames show 1 = the vectors, 2 = the pixels kept, "
                     "3 = the optical flow, 4 = the rule that made each pixel")
    .range(0, 4);
REXCVAR_DEFINE_BOOL(frame_generation_always, false, "UI/Presenter",
                    "Frame generation, diagnostic: also when the game runs faster than 40 frames a second (it is "
                    "then held to half the screen's rate)");

namespace rex::ui {
namespace {
std::atomic<bool> g_available{true};
std::atomic<bool> g_generating{false};
std::atomic<float> g_game_fps{0.0f};
std::atomic<float> g_shown_fps{0.0f};
std::atomic<float> g_gpu_ms{0.0f};
}  // namespace

FrameGenerationStatus GetFrameGenerationStatus() {
  FrameGenerationStatus status;
  status.available = g_available.load(std::memory_order_relaxed);
  status.generating = g_generating.load(std::memory_order_relaxed);
  status.game_fps = g_game_fps.load(std::memory_order_relaxed);
  status.shown_fps = g_shown_fps.load(std::memory_order_relaxed);
  status.gpu_ms = g_gpu_ms.load(std::memory_order_relaxed);
  return status;
}
}  // namespace rex::ui

namespace rex::ui::vulkan {
namespace {

constexpr uint64_t kMs = 1'000'000ull;
// Game frames counted for each decision about the pace.
constexpr uint32_t kPaceFrames = 24;
// A game at 40 frames a second or more is left alone; generated frames would hold it to 30.
constexpr uint64_t kFastestNs = 25 * kMs;
// Farther apart than this, two frames have too little in common.
constexpr uint64_t kLongestGapNs = 80 * kMs;
// Average wait for a free screen buffer that means the game is held back.
constexpr uint64_t kHeldBackNs = 6 * kMs;
constexpr uint64_t kCheckEveryNs = 20'000 * kMs;

uint32_t Groups8(uint32_t size) { return std::max((size + 7) / 8, 1u); }

}  // namespace

FrameInterpolator::~FrameInterpolator() {
  const VulkanDevice::Functions& dfn = vulkan_device_->functions();
  const VkDevice device = vulkan_device_->device();
  FreeImages();
  FreeImage(empty_);
  FreeBuffer(scene_change_);
  FreeBuffer(histograms_);
  util::DestroyAndNullHandle(dfn.vkDestroyQueryPool, device, queries_);
  for (VkPipeline& pipeline : pipelines_) {
    util::DestroyAndNullHandle(dfn.vkDestroyPipeline, device, pipeline);
  }
  util::DestroyAndNullHandle(dfn.vkDestroyDescriptorPool, device, descriptor_pool_);
  util::DestroyAndNullHandle(dfn.vkDestroySampler, device, sampler_);
  util::DestroyAndNullHandle(dfn.vkDestroyPipelineLayout, device, pipeline_layout_);
  util::DestroyAndNullHandle(dfn.vkDestroyDescriptorSetLayout, device, set_layout_);
  g_generating = false;
}

uint32_t FrameInterpolator::FlowDivisor() { return REXCVAR_GET(frame_generation_flow_quarter) ? 4 : 2; }

bool FrameInterpolator::FrameArrived(uint64_t now_ns) {
  const uint64_t interval = arrived_ns_ && now_ns > arrived_ns_ ? now_ns - arrived_ns_ : 0;
  arrived_ns_ = now_ns;
  if (!REXCVAR_GET(frame_generation) || (tried_ && !ready_)) {
    pace_ = Pace::kMeasuring;
    pace_frames_ = 0;
    pace_ns_ = 0;
    next_check_ns_ = 0;
    have_previous_ = false;
    g_generating = false;
    return false;
  }
  if (REXCVAR_GET(frame_generation_always)) {
    pace_ = Pace::kGenerating;
    held_back_frames_ = 0;
    held_back_ns_ = 0;
    return true;
  }
  // A loading screen or a stall says nothing about the game's pace.
  if (!interval || interval > 4 * kLongestGapNs) {
    pace_frames_ = 0;
    pace_ns_ = 0;
    return pace_ == Pace::kGenerating;
  }
  ++pace_frames_;
  pace_ns_ += interval;
  if (pace_ == Pace::kMeasuring) {
    if (pace_frames_ < kPaceFrames) return false;
    const uint64_t average = pace_ns_ / pace_frames_;
    pace_frames_ = 0;
    pace_ns_ = 0;
    if (average < kFastestNs || average > kLongestGapNs) return false;
    pace_ = Pace::kGenerating;
    held_back_frames_ = 0;
    held_back_ns_ = 0;
    next_check_ns_ = std::max(next_check_ns_, now_ns + 1'000 * kMs);
    REXLOG_INFO("Frame generation: on, the game runs at {:.1f} fps", 1e9 / double(average));
    return true;
  }
  if (held_back_frames_ >= kPaceFrames) {
    const uint64_t held = held_back_ns_ / held_back_frames_;
    held_back_frames_ = 0;
    held_back_ns_ = 0;
    if (held > kHeldBackNs && now_ns >= next_check_ns_) {
      // Could the game go faster without? Measure it for a moment, and not again soon.
      pace_ = Pace::kMeasuring;
      pace_frames_ = 0;
      pace_ns_ = 0;
      next_check_ns_ = now_ns + kCheckEveryNs;
      have_previous_ = false;
      g_generating = false;
      REXLOG_INFO("Frame generation: paused, the game waits {:.1f} ms a frame for the screen", double(held) / 1e6);
      return false;
    }
  }
  return true;
}

void FrameInterpolator::FramePresentedTwice(uint64_t waited_ns) {
  ++held_back_frames_;
  held_back_ns_ += waited_ns;
}

bool FrameInterpolator::NeedsImages(uint32_t width, uint32_t height) const {
  return width_ != width || height_ != height || flow_divisor_ != FlowDivisor();
}

bool FrameInterpolator::MakeImage(Image& image, VkFormat format, uint32_t width, uint32_t height,
                                  VkImageUsageFlags usage) {
  VkImageCreateInfo image_info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  image_info.imageType = VK_IMAGE_TYPE_2D;
  image_info.format = format;
  image_info.extent = {width, height, 1};
  image_info.mipLevels = 1;
  image_info.arrayLayers = 1;
  image_info.samples = VK_SAMPLE_COUNT_1_BIT;
  image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
  image_info.usage = usage;
  image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  if (!util::CreateDedicatedAllocationImage(vulkan_device_, image_info, util::MemoryPurpose::kDeviceLocal, image.image,
                                            image.memory)) {
    image = {};
    return false;
  }
  VkImageViewCreateInfo view_info = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  view_info.image = image.image;
  view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
  view_info.format = format;
  view_info.subresourceRange = util::InitializeSubresourceRange();
  if (vulkan_device_->functions().vkCreateImageView(vulkan_device_->device(), &view_info, nullptr, &image.view) !=
      VK_SUCCESS) {
    image.view = VK_NULL_HANDLE;
    FreeImage(image);
    return false;
  }
  return true;
}

void FrameInterpolator::FreeImage(Image& image) {
  const VulkanDevice::Functions& dfn = vulkan_device_->functions();
  const VkDevice device = vulkan_device_->device();
  util::DestroyAndNullHandle(dfn.vkDestroyImageView, device, image.view);
  util::DestroyAndNullHandle(dfn.vkDestroyImage, device, image.image);
  util::DestroyAndNullHandle(dfn.vkFreeMemory, device, image.memory);
}

void FrameInterpolator::FreeBuffer(Buffer& buffer) {
  const VulkanDevice::Functions& dfn = vulkan_device_->functions();
  const VkDevice device = vulkan_device_->device();
  util::DestroyAndNullHandle(dfn.vkDestroyBuffer, device, buffer.buffer);
  util::DestroyAndNullHandle(dfn.vkFreeMemory, device, buffer.memory);
}

bool FrameInterpolator::Initialize() {
  tried_ = true;
  const VulkanDevice::Functions& dfn = vulkan_device_->functions();
  const VulkanInstance::Functions& ifn = vulkan_device_->vulkan_instance()->functions();
  const VkDevice device = vulkan_device_->device();
  const auto fail = [](const char* what) {
    REXLOG_ERROR("Frame generation: not available, {}", what);
    g_available = false;
    return false;
  };
  if (!vulkan_device_->properties().shaderStorageImageWriteWithoutFormat) {
    return fail("the GPU has no shaderStorageImageWriteWithoutFormat");
  }
  for (VkFormat format : {VulkanPresenter::kGuestOutputFormat, VK_FORMAT_R8_UNORM, VK_FORMAT_R16G16_SFLOAT}) {
    VkFormatProperties properties;
    ifn.vkGetPhysicalDeviceFormatProperties(vulkan_device_->physical_device(), format, &properties);
    constexpr VkFormatFeatureFlags kNeeded =
        VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    if ((properties.optimalTilingFeatures & kNeeded) != kNeeded) return fail("a storage image format is missing");
  }

  std::array<VkDescriptorSetLayoutBinding, 15> bindings;
  for (uint32_t i = 0; i < bindings.size(); ++i) {
    const VkDescriptorType type = i < 6 || i == 14 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER
                                  : i < 9          ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
                                                   : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[i] = {i, type, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
  }
  VkDescriptorSetLayoutCreateInfo set_layout_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  set_layout_info.bindingCount = uint32_t(bindings.size());
  set_layout_info.pBindings = bindings.data();
  if (dfn.vkCreateDescriptorSetLayout(device, &set_layout_info, nullptr, &set_layout_) != VK_SUCCESS) {
    return fail("no descriptor set layout");
  }
  const VkPushConstantRange constants = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Constants)};
  VkPipelineLayoutCreateInfo layout_info = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  layout_info.setLayoutCount = 1;
  layout_info.pSetLayouts = &set_layout_;
  layout_info.pushConstantRangeCount = 1;
  layout_info.pPushConstantRanges = &constants;
  if (dfn.vkCreatePipelineLayout(device, &layout_info, nullptr, &pipeline_layout_) != VK_SUCCESS) {
    return fail("no pipeline layout");
  }
  VkSamplerCreateInfo sampler_info = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  sampler_info.magFilter = sampler_info.minFilter = VK_FILTER_LINEAR;
  sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
  sampler_info.addressModeU = sampler_info.addressModeV = sampler_info.addressModeW =
      VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  if (dfn.vkCreateSampler(device, &sampler_info, nullptr, &sampler_) != VK_SUCCESS) return fail("no sampler");

  constexpr uint32_t kSets = kSlots * kPassCount;
  const std::array<VkDescriptorPoolSize, 3> sizes = {{{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kSets * 7},
                                                      {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, kSets * 3},
                                                      {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kSets * 5}}};
  VkDescriptorPoolCreateInfo pool_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  pool_info.maxSets = kSets;
  pool_info.poolSizeCount = uint32_t(sizes.size());
  pool_info.pPoolSizes = sizes.data();
  if (dfn.vkCreateDescriptorPool(device, &pool_info, nullptr, &descriptor_pool_) != VK_SUCCESS) {
    return fail("no descriptor pool");
  }
  std::array<VkDescriptorSetLayout, kPassCount> set_layouts;
  set_layouts.fill(set_layout_);
  for (auto& slot : sets_) {
    VkDescriptorSetAllocateInfo set_info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    set_info.descriptorPool = descriptor_pool_;
    set_info.descriptorSetCount = kPassCount;
    set_info.pSetLayouts = set_layouts.data();
    if (dfn.vkAllocateDescriptorSets(device, &set_info, slot.data()) != VK_SUCCESS) return fail("no descriptor sets");
  }

  struct Code {
    const uint32_t* words;
    size_t size;
  };
  const std::array<Code, kShaderCount> codes = {{{of_luma_comp_spv, sizeof(of_luma_comp_spv)},
                                                 {of_down_comp_spv, sizeof(of_down_comp_spv)},
                                                 {of_scd_comp_spv, sizeof(of_scd_comp_spv)},
                                                 {of_scd_fin_comp_spv, sizeof(of_scd_fin_comp_spv)},
                                                 {of_search_comp_spv, sizeof(of_search_comp_spv)},
                                                 {of_scale_comp_spv, sizeof(of_scale_comp_spv)},
                                                 {of_filter_comp_spv, sizeof(of_filter_comp_spv)},
                                                 {fg_of_scatter_comp_spv, sizeof(fg_of_scatter_comp_spv)},
                                                 {fg_resolve_comp_spv, sizeof(fg_resolve_comp_spv)}}};
  for (uint32_t i = 0; i < kShaderCount; ++i) {
    VkShaderModuleCreateInfo module_info = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    module_info.codeSize = codes[i].size;
    module_info.pCode = codes[i].words;
    VkShaderModule module;
    if (dfn.vkCreateShaderModule(device, &module_info, nullptr, &module) != VK_SUCCESS) return fail("no shader module");
    VkComputePipelineCreateInfo pipeline_info = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    pipeline_info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    pipeline_info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    pipeline_info.stage.module = module;
    pipeline_info.stage.pName = "main";
    pipeline_info.layout = pipeline_layout_;
    const VkResult result =
        dfn.vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &pipeline_info, nullptr, &pipelines_[i]);
    dfn.vkDestroyShaderModule(device, module, nullptr);
    if (result != VK_SUCCESS) {
      pipelines_[i] = VK_NULL_HANDLE;
      return fail("a compute pipeline could not be created");
    }
  }

  // GPU time: two timestamps a slot.
  VkPhysicalDeviceProperties device_properties;
  ifn.vkGetPhysicalDeviceProperties(vulkan_device_->physical_device(), &device_properties);
  timestamp_period_ns_ = device_properties.limits.timestampPeriod;
  if (timestamp_period_ns_ > 0.0 && device_properties.limits.timestampComputeAndGraphics) {
    VkQueryPoolCreateInfo query_info = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    query_info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    query_info.queryCount = kSlots * 2;
    if (dfn.vkCreateQueryPool(device, &query_info, nullptr, &queries_) != VK_SUCCESS) queries_ = VK_NULL_HANDLE;
  }

  if (!util::CreateDedicatedAllocationBuffer(vulkan_device_, 256,
                                             VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                             util::MemoryPurpose::kDeviceLocal, scene_change_.buffer,
                                             scene_change_.memory) ||
      !util::CreateDedicatedAllocationBuffer(vulkan_device_, 9 * 64 * 4,
                                             VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                             util::MemoryPurpose::kDeviceLocal, histograms_.buffer,
                                             histograms_.memory) ||
      !MakeImage(empty_, VK_FORMAT_R16G16_SFLOAT, 1, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
    return fail("no memory");
  }
  REXLOG_INFO("Frame generation: ready ({} compute passes a frame)", uint32_t(kPassCount));
  return ready_ = true;
}

void FrameInterpolator::FreeImages() {
  for (Image& image : frames_) FreeImage(image);
  for (auto& levels : luma_) {
    for (Image& image : levels) FreeImage(image);
  }
  for (Image& image : flow_) FreeImage(image);
  for (Image& image : predicted_) FreeImage(image);
  FreeImage(flow_filtered_);
  FreeBuffer(scatter_x_);
  FreeBuffer(scatter_y_);
  width_ = height_ = 0;
}

bool FrameInterpolator::MakeImages(uint32_t width, uint32_t height, uint32_t flow_divisor) {
  FreeImages();
  have_previous_ = false;
  constexpr VkImageUsageFlags kReadWrite = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  bool made = true;
  for (Image& image : frames_) {
    made = made && MakeImage(image, VulkanPresenter::kGuestOutputFormat, width, height,
                             VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
  }
  uint32_t level_width = (width + flow_divisor - 1) / flow_divisor;
  uint32_t level_height = (height + flow_divisor - 1) / flow_divisor;
  for (uint32_t level = 0; level < kLevels; ++level) {
    luma_width_[level] = std::max(level_width, 1u);
    luma_height_[level] = std::max(level_height, 1u);
    blocks_x_[level] = (luma_width_[level] + 7) / 8;
    blocks_y_[level] = (luma_height_[level] + 7) / 8;
    for (auto& levels : luma_) {
      made = made && MakeImage(levels[level], VK_FORMAT_R8_UNORM, luma_width_[level], luma_height_[level], kReadWrite);
    }
    made = made && MakeImage(flow_[level], VK_FORMAT_R16G16_SFLOAT, blocks_x_[level], blocks_y_[level], kReadWrite);
    made =
        made && MakeImage(predicted_[level], VK_FORMAT_R16G16_SFLOAT, blocks_x_[level], blocks_y_[level], kReadWrite);
    level_width = (level_width + 1) / 2;
    level_height = (level_height + 1) / 2;
  }
  made = made && MakeImage(flow_filtered_, VK_FORMAT_R16G16_SFLOAT, blocks_x_[0], blocks_y_[0], kReadWrite);
  const VkDeviceSize scatter_size = VkDeviceSize(blocks_x_[0]) * blocks_y_[0] * 4;
  for (Buffer* buffer : {&scatter_x_, &scatter_y_}) {
    made = made && util::CreateDedicatedAllocationBuffer(
                       vulkan_device_, scatter_size,
                       VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       util::MemoryPurpose::kDeviceLocal, buffer->buffer, buffer->memory);
  }
  if (!made) {
    FreeImages();
    REXLOG_ERROR("Frame generation: not available, no memory for {}x{} frames", width, height);
    g_available = false;
    ready_ = false;
    return false;
  }
  width_ = width;
  height_ = height;
  flow_divisor_ = flow_divisor;
  images_new_ = true;
  REXLOG_INFO("Frame generation: frames {}x{}, optical flow {}x{} to {}x{}", width, height, luma_width_[0],
              luma_height_[0], luma_width_[kLevels - 1], luma_height_[kLevels - 1]);
  return true;
}

void FrameInterpolator::Dispatch(VkCommandBuffer command_buffer, uint32_t slot, Pass pass, Shader shader,
                                 const Bindings& bindings, const Constants& constants, uint32_t groups_x,
                                 uint32_t groups_y) {
  const VulkanDevice::Functions& dfn = vulkan_device_->functions();
  const VkDescriptorSet set = sets_[slot][pass];
  std::array<VkDescriptorImageInfo, 10> images;
  std::array<VkDescriptorBufferInfo, 5> buffers;
  std::array<VkWriteDescriptorSet, 15> writes;
  uint32_t image_count = 0, buffer_count = 0, write_count = 0;
  const auto write = [&](uint32_t binding, VkDescriptorType type) -> VkWriteDescriptorSet& {
    VkWriteDescriptorSet& w = writes[write_count++];
    w = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = set;
    w.dstBinding = binding;
    w.descriptorCount = 1;
    w.descriptorType = type;
    return w;
  };
  const auto image = [&](uint32_t binding, VkImageView view, VkDescriptorType type, VkSampler sampler) {
    if (!view) return;
    images[image_count] = {sampler, view, VK_IMAGE_LAYOUT_GENERAL};
    write(binding, type).pImageInfo = &images[image_count++];
  };
  for (uint32_t i = 0; i < 6; ++i) {
    image(i, bindings.sampled[i], VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sampler_);
  }
  for (uint32_t i = 0; i < 3; ++i) {
    image(6 + i, bindings.storage[i], VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_NULL_HANDLE);
  }
  image(14, bindings.sampled_14, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sampler_);
  for (uint32_t i = 0; i < 5; ++i) {
    if (!bindings.buffers[i]) continue;
    buffers[buffer_count] = {bindings.buffers[i], 0, VK_WHOLE_SIZE};
    write(9 + i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER).pBufferInfo = &buffers[buffer_count++];
  }
  dfn.vkUpdateDescriptorSets(vulkan_device_->device(), write_count, writes.data(), 0, nullptr);
  dfn.vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_[shader]);
  dfn.vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_layout_, 0, 1, &set, 0, nullptr);
  dfn.vkCmdPushConstants(command_buffer, pipeline_layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants),
                         &constants);
  dfn.vkCmdDispatch(command_buffer, std::max(groups_x, 1u), std::max(groups_y, 1u), 1);
}

void FrameInterpolator::Report(uint64_t now_ns) {
  if (!report_ns_) {
    report_ns_ = now_ns;
    return;
  }
  const double seconds = double(now_ns - report_ns_) / 1e9;
  if (seconds < 5.0) return;
  g_game_fps = float(report_real_ / seconds);
  g_shown_fps = float((report_real_ + report_generated_) / seconds);
  if (report_timed_) g_gpu_ms = float(report_gpu_ms_ / report_timed_);
  REXLOG_INFO("Frame generation: {:.1f} game -> {:.1f} shown fps, GPU {:.2f} ms a generated frame, {} long gaps",
              g_game_fps.load(), g_shown_fps.load(), g_gpu_ms.load(), report_gaps_);
  report_ns_ = now_ns;
  report_real_ = report_generated_ = report_gaps_ = report_timed_ = 0;
  report_gpu_ms_ = 0.0;
}

bool FrameInterpolator::Record(VkCommandBuffer command_buffer, uint32_t slot, VkImage source, uint32_t width,
                               uint32_t height, VkImageView target_view, uint64_t now_ns) {
  if (!tried_) Initialize();
  if (!ready_ || width < 64 || height < 64) return false;
  if (NeedsImages(width, height) && !MakeImages(width, height, FlowDivisor())) return false;
  const VulkanDevice::Functions& dfn = vulkan_device_->functions();

  // The GPU time of this slot's last generated frame: its submission is complete.
  if (query_pending_[slot]) {
    query_pending_[slot] = false;
    uint64_t times[2];
    if (dfn.vkGetQueryPoolResults(vulkan_device_->device(), queries_, slot * 2, 2, sizeof(times), times, 8,
                                  VK_QUERY_RESULT_64_BIT) == VK_SUCCESS &&
        times[1] > times[0]) {
      report_gpu_ms_ += double(times[1] - times[0]) * timestamp_period_ns_ / 1e6;
      ++report_timed_;
    }
  }
  const uint64_t gap = captured_ns_ && now_ns > captured_ns_ ? now_ns - captured_ns_ : UINT64_MAX;
  captured_ns_ = now_ns;
  // The averages start over after a pause: they would count its time.
  if (gap > 2'000 * kMs) report_ns_ = 0, report_real_ = report_generated_ = report_gaps_ = 0;
  ++report_real_;
  Report(now_ns);

  const auto barrier = [&](VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags from_stage,
                           VkAccessFlags from_access, VkPipelineStageFlags to_stage, VkAccessFlags to_access) {
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = from_access;
    b.dstAccessMask = to_access;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = util::InitializeSubresourceRange();
    dfn.vkCmdPipelineBarrier(command_buffer, from_stage, to_stage, 0, 0, nullptr, 0, nullptr, 1, &b);
  };
  // Every earlier write before every later read or write.
  const auto sync = [&]() {
    VkMemoryBarrier b = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT |
                      VK_ACCESS_TRANSFER_WRITE_BIT;
    constexpr VkPipelineStageFlags kStages = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
    dfn.vkCmdPipelineBarrier(command_buffer, kStages, kStages, 0, 1, &b, 0, nullptr, 0, nullptr);
  };

  if (queries_) {
    dfn.vkCmdResetQueryPool(command_buffer, queries_, slot * 2, 2);
    dfn.vkCmdWriteTimestamp(command_buffer, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, queries_, slot * 2);
  }
  sync();  // the frame before this one's passes
  if (images_new_) {
    images_new_ = false;
    const auto to_general = [&](const Image& image) {
      barrier(image.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0,
              VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
              VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
    };
    for (const Image& image : frames_) to_general(image);
    for (const auto& levels : luma_) {
      for (const Image& image : levels) to_general(image);
    }
    for (const Image& image : flow_) to_general(image);
    for (const Image& image : predicted_) to_general(image);
    to_general(flow_filtered_);
    to_general(empty_);
    const VkClearColorValue zero = {};
    const VkImageSubresourceRange range = util::InitializeSubresourceRange();
    dfn.vkCmdClearColorImage(command_buffer, empty_.image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);
    dfn.vkCmdFillBuffer(command_buffer, histograms_.buffer, 0, VK_WHOLE_SIZE, 0);
    dfn.vkCmdFillBuffer(command_buffer, scene_change_.buffer, 0, VK_WHOLE_SIZE, 0);
  }

  const uint32_t previous = current_;
  const uint32_t current = current_ ^ 1;

  // 1. The new frame.
  barrier(source, VulkanPresenter::kGuestOutputInternalLayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
          VulkanPresenter::kGuestOutputInternalStageMask, 0, VK_PIPELINE_STAGE_TRANSFER_BIT,
          VK_ACCESS_TRANSFER_READ_BIT);
  VkImageCopy copy = {};
  copy.srcSubresource = copy.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  copy.extent = {width, height, 1};
  dfn.vkCmdCopyImage(command_buffer, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, frames_[current].image,
                     VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
  barrier(source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VulkanPresenter::kGuestOutputInternalLayout,
          VK_PIPELINE_STAGE_TRANSFER_BIT, 0, VulkanPresenter::kGuestOutputInternalStageMask,
          VulkanPresenter::kGuestOutputInternalAccessMask);
  sync();

  // 2. Its luma pyramid, and whether the scene changed.
  Constants pc = {};
  Bindings bd;
  pc.a[0] = int32_t(luma_width_[0]);
  pc.a[1] = int32_t(luma_height_[0]);
  pc.a[2] = flow_divisor_ >= 4 ? 2 : 1;
  bd.sampled[0] = frames_[current].view;
  bd.storage[0] = luma_[current][0].view;
  Dispatch(command_buffer, slot, kPassLuma, kLuma, bd, pc, Groups8(luma_width_[0]), Groups8(luma_height_[0]));
  for (uint32_t level = 1; level < kLevels; ++level) {
    sync();
    pc = {};
    bd = {};
    pc.a[0] = int32_t(luma_width_[level]);
    pc.a[1] = int32_t(luma_height_[level]);
    bd.sampled[0] = luma_[current][level - 1].view;
    bd.storage[0] = luma_[current][level].view;
    Dispatch(command_buffer, slot, Pass(kPassDown + level - 1), kDown, bd, pc, Groups8(luma_width_[level]),
             Groups8(luma_height_[level]));
  }
  sync();
  const bool first = !have_previous_;
  pc = {};
  bd = {};
  pc.a[0] = first ? 16 : 0;
  bd.sampled[0] = luma_[current][2].view;
  bd.buffers[0] = scene_change_.buffer;
  bd.buffers[1] = histograms_.buffer;
  Dispatch(command_buffer, slot, kPassSceneChange, kSceneChange, bd, pc, 3, 3);
  sync();
  pc = {};
  bd = {};
  pc.a[0] = first ? 16 : 0;
  pc.f[0] = 0.48f;
  bd.buffers[0] = scene_change_.buffer;
  Dispatch(command_buffer, slot, kPassSceneChangeEnd, kSceneChangeEnd, bd, pc, 1, 1);
  sync();

  const bool generate = have_previous_ && target_view && gap <= kLongestGapNs;
  if (have_previous_ && !generate) ++report_gaps_;
  if (generate) {
    // 3. Optical flow, from the new frame to the one before, coarsest level first.
    for (uint32_t level = kLevels; level-- > 0;) {
      const uint32_t step = kLevels - 1 - level;
      pc = {};
      bd = {};
      pc.a[0] = int32_t(blocks_x_[level]);
      pc.a[1] = int32_t(blocks_y_[level]);
      pc.a[2] = int32_t(level);
      pc.a[3] = int32_t(kLevels);
      bd.sampled[0] = luma_[current][level].view;
      bd.sampled[1] = luma_[previous][level].view;
      bd.sampled[2] = step ? predicted_[level].view : empty_.view;
      bd.storage[0] = flow_[level].view;
      bd.buffers[0] = scene_change_.buffer;
      Dispatch(command_buffer, slot, Pass(kPassSearch + step), kSearch, bd, pc, blocks_x_[level], blocks_y_[level]);
      sync();
      if (!level) break;
      pc = {};
      bd = {};
      pc.a[0] = int32_t(blocks_x_[level - 1]);
      pc.a[1] = int32_t(blocks_y_[level - 1]);
      bd.sampled[0] = luma_[current][level].view;
      bd.sampled[1] = luma_[previous][level].view;
      bd.sampled[2] = flow_[level].view;
      bd.storage[0] = predicted_[level - 1].view;
      bd.buffers[0] = scene_change_.buffer;
      Dispatch(command_buffer, slot, Pass(kPassScale + step), kScale, bd, pc, (blocks_x_[level - 1] + 3) / 4,
               (blocks_y_[level - 1] + 3) / 4);
      sync();
    }
    pc = {};
    bd = {};
    pc.a[0] = int32_t(blocks_x_[0]);
    pc.a[1] = int32_t(blocks_y_[0]);
    bd.sampled[0] = flow_[0].view;
    bd.storage[0] = flow_filtered_.view;
    Dispatch(command_buffer, slot, kPassFilter, kFilter, bd, pc, Groups8(blocks_x_[0]), Groups8(blocks_y_[0]));
    // 4. The flow at the middle of the interval.
    dfn.vkCmdFillBuffer(command_buffer, scatter_x_.buffer, 0, VK_WHOLE_SIZE, 0);
    dfn.vkCmdFillBuffer(command_buffer, scatter_y_.buffer, 0, VK_WHOLE_SIZE, 0);
    sync();
    constexpr float kMiddle = 0.5f;
    pc = {};
    bd = {};
    pc.a[0] = int32_t(blocks_x_[0]);
    pc.a[1] = int32_t(blocks_y_[0]);
    pc.f[0] = 1.0f - kMiddle;
    bd.sampled[0] = flow_filtered_.view;
    bd.buffers[0] = scatter_x_.buffer;
    bd.buffers[1] = scatter_y_.buffer;
    Dispatch(command_buffer, slot, kPassScatter, kScatter, bd, pc, Groups8(blocks_x_[0]), Groups8(blocks_y_[0]));
    sync();
    // 5. The generated frame. No game motion (flags 1 and 2) and no picture before the interface (4): the pixels
    // equal in both frames are the interface's (8); 16 as in FF Resonance.
    pc = {};
    bd = {};
    pc.a[0] = int32_t(width);
    pc.a[1] = int32_t(height);
    pc.a[2] = pc.a[3] = 1;
    pc.b[0] = int32_t(blocks_x_[0]);
    pc.b[1] = int32_t(blocks_y_[0]);
    pc.b[2] = (REXCVAR_GET(frame_generation_hud) ? 8 : 0) | 16;
    pc.b[3] = REXCVAR_GET(frame_generation_debug);
    pc.f[0] = kMiddle;
    pc.f[1] = pc.f[2] = 1.0f;
    pc.g[0] = float(width) / float(luma_width_[0]);
    pc.g[1] = float(height) / float(luma_height_[0]);
    pc.g[2] = 2.5f / 255.0f;
    pc.g[3] = 0.25f;
    bd.sampled[0] = frames_[previous].view;
    bd.sampled[1] = frames_[current].view;
    bd.sampled[2] = frames_[current].view;
    bd.sampled[3] = empty_.view;
    bd.sampled[4] = empty_.view;
    bd.sampled[5] = flow_filtered_.view;
    bd.sampled_14 = frames_[previous].view;
    bd.storage[0] = target_view;
    bd.buffers[0] = scatter_x_.buffer;  // the game's vectors: unused, but bound
    bd.buffers[1] = scatter_y_.buffer;
    bd.buffers[2] = scatter_x_.buffer;
    bd.buffers[3] = scatter_y_.buffer;
    bd.buffers[4] = scene_change_.buffer;
    Dispatch(command_buffer, slot, kPassResolve, kResolve, bd, pc, Groups8(width), Groups8(height));
    ++report_generated_;
    if (queries_) {
      dfn.vkCmdWriteTimestamp(command_buffer, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, queries_, slot * 2 + 1);
      query_pending_[slot] = true;
    }
  }
  g_generating = generate;
  current_ = current;
  have_previous_ = true;
  return generate;
}

}  // namespace rex::ui::vulkan
