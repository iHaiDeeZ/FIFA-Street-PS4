/**
 * @file        ui/vulkan/frame_interpolation.h
 * @brief       Frame generation in the presenter: a frame made between two of the game's frames
 *
 * FF Resonance's frame generation (its port's gfx/framegen, after the structure of AMD FSR 3.1's: optical flow,
 * scatter, resolve) for a game drawn by the Xenos emulation. That game hands over finished pictures only, no motion
 * vectors and no picture before its interface, so the motion comes from optical flow alone, and pixels equal in both
 * real frames keep the newest one (a still HUD stays sharp).
 */
#pragma once

#include <array>
#include <cstdint>

#include <rex/ui/vulkan/device.h>

namespace rex::ui::vulkan {

class FrameInterpolator {
 public:
  // The paint submissions in flight: a slot's previous submission is complete when Record gets it again.
  static constexpr uint32_t kSlots = 3;

  explicit FrameInterpolator(const VulkanDevice* vulkan_device) : vulkan_device_(vulkan_device) {}
  // The GPU must be done with every recorded command buffer.
  ~FrameInterpolator();
  FrameInterpolator(const FrameInterpolator&) = delete;
  FrameInterpolator& operator=(const FrameInterpolator&) = delete;

  // Whether a new game frame should go through Record now. Called once for every new game frame: also decides from
  // the game's pace whether generated frames help (only between about 13 and 40 frames a second: a faster game
  // already fills a 60 Hz screen better on its own).
  bool FrameArrived(uint64_t now_ns);
  // How long the presenter waited for free screen buffers during a frame it presented twice: a game that could go
  // faster than half the screen's rate is being held back.
  void FramePresentedTwice(uint64_t waited_ns);

  // Whether Record would have to make images for this size (then the GPU must be idle first).
  bool NeedsImages(uint32_t width, uint32_t height) const;
  // Records the capture of the game's frame `source` (kGuestOutputFormat, with TRANSFER_SRC usage, in and back in
  // SHADER_READ_ONLY_OPTIMAL) and, when the frame before it was captured, the passes that write the frame between
  // the two to `target_view` (a storage image of the same size, in GENERAL). True when the target was written.
  bool Record(VkCommandBuffer command_buffer, uint32_t slot, VkImage source, uint32_t width, uint32_t height,
              VkImageView target_view, uint64_t now_ns);
  // Whether the frame Record is given next can have a generated one before it.
  bool HasPrevious() const { return have_previous_; }
  void Forget() { have_previous_ = false; }

 private:
  static constexpr uint32_t kLevels = 4;  // optical flow levels

  struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
  };
  struct Buffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
  };
  enum Shader : uint32_t {
    kLuma, kDown, kSceneChange, kSceneChangeEnd, kSearch, kScale, kFilter, kScatter, kResolve, kShaderCount
  };
  // One descriptor set for each dispatch of a frame.
  enum Pass : uint32_t {
    kPassLuma,
    kPassDown,
    kPassSceneChange = kPassDown + kLevels - 1,
    kPassSceneChangeEnd,
    kPassSearch,
    kPassScale = kPassSearch + kLevels,
    kPassFilter = kPassScale + kLevels - 1,
    kPassScatter,
    kPassResolve,
    kPassCount
  };
  struct Constants {
    int32_t a[4], b[4];
    float f[4], g[4];
  };
  struct Bindings {
    VkImageView sampled[6] = {};  // 0 to 5
    VkImageView storage[3] = {};  // 6 to 8
    VkBuffer buffers[5] = {};     // 9 to 13
    VkImageView sampled_14 = VK_NULL_HANDLE;
  };

  bool Initialize();
  bool MakeImages(uint32_t width, uint32_t height, uint32_t flow_divisor);
  void FreeImages();
  bool MakeImage(Image& image, VkFormat format, uint32_t width, uint32_t height, VkImageUsageFlags usage);
  void FreeImage(Image& image);
  void FreeBuffer(Buffer& buffer);
  void Dispatch(VkCommandBuffer command_buffer, uint32_t slot, Pass pass, Shader shader, const Bindings& bindings,
                const Constants& constants, uint32_t groups_x, uint32_t groups_y);
  void Report(uint64_t now_ns);
  static uint32_t FlowDivisor();

  const VulkanDevice* vulkan_device_;
  bool tried_ = false;
  bool ready_ = false;
  VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
  VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
  std::array<VkPipeline, kShaderCount> pipelines_ = {};
  VkSampler sampler_ = VK_NULL_HANDLE;
  VkDescriptorPool descriptor_pool_ = VK_NULL_HANDLE;
  std::array<std::array<VkDescriptorSet, kPassCount>, kSlots> sets_ = {};
  VkQueryPool queries_ = VK_NULL_HANDLE;
  std::array<bool, kSlots> query_pending_ = {};
  double timestamp_period_ns_ = 0.0;

  uint32_t width_ = 0, height_ = 0, flow_divisor_ = 0;
  std::array<uint32_t, kLevels> luma_width_ = {}, luma_height_ = {}, blocks_x_ = {}, blocks_y_ = {};
  std::array<Image, 2> frames_;
  std::array<std::array<Image, kLevels>, 2> luma_;
  std::array<Image, kLevels> flow_, predicted_;
  Image flow_filtered_, empty_;
  Buffer scatter_x_, scatter_y_, scene_change_, histograms_;
  bool images_new_ = false;

  uint32_t current_ = 0;
  bool have_previous_ = false;
  uint64_t captured_ns_ = 0;

  // The game's pace.
  enum class Pace { kMeasuring, kGenerating };
  Pace pace_ = Pace::kMeasuring;
  uint64_t arrived_ns_ = 0;
  uint32_t pace_frames_ = 0;
  uint64_t pace_ns_ = 0;
  uint64_t held_back_ns_ = 0;
  uint32_t held_back_frames_ = 0;
  uint64_t next_check_ns_ = 0;

  // The report.
  uint64_t report_ns_ = 0;
  uint32_t report_real_ = 0, report_generated_ = 0, report_gaps_ = 0, report_timed_ = 0;
  double report_gpu_ms_ = 0.0;
};

}  // namespace rex::ui::vulkan
