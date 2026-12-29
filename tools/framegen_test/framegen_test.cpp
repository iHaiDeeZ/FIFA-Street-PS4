// Runs the port's frame generation (frame_interpolation.cpp as it is) on this PC's GPU: test pictures with known
// movement go in as game frames, and each generated frame is compared with the picture that belongs between them.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <rex/ui/frame_generation.h>
#include <rex/ui/vulkan/presenter.h>
#include <rex/ui/vulkan/util.h>

#include "frame_interpolation.h"

using namespace rex::ui::vulkan;
extern bool FLAG_frame_generation, FLAG_frame_generation_flow_quarter, FLAG_frame_generation_always;
extern int32_t FLAG_frame_generation_debug;

static int g_validation = 0;
static VulkanDevice g_device;
#define CHECK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { std::printf("%s = %d\n", #x, r_); std::exit(2); } } while (0)

static uint32_t MemoryType(uint32_t bits, VkMemoryPropertyFlags flags) {
  VkPhysicalDeviceMemoryProperties p;
  vkGetPhysicalDeviceMemoryProperties(g_device.physical_, &p);
  for (uint32_t i = 0; i < p.memoryTypeCount; ++i)
    if ((bits >> i & 1) && (p.memoryTypes[i].propertyFlags & flags) == flags) return i;
  std::exit(3);
}
static size_t g_bytes = 0;
bool util::CreateDedicatedAllocationBuffer(const VulkanDevice* d, VkDeviceSize size, VkBufferUsageFlags usage,
                                           MemoryPurpose purpose, VkBuffer& buffer, VkDeviceMemory& memory) {
  VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  bi.size = size;
  bi.usage = usage;
  CHECK(vkCreateBuffer(d->device(), &bi, nullptr, &buffer));
  VkMemoryRequirements mr;
  vkGetBufferMemoryRequirements(d->device(), buffer, &mr);
  VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  ai.allocationSize = mr.size;
  ai.memoryTypeIndex = MemoryType(mr.memoryTypeBits, purpose == MemoryPurpose::kDeviceLocal
                                                         ? VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT
                                                         : VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
  CHECK(vkAllocateMemory(d->device(), &ai, nullptr, &memory));
  CHECK(vkBindBufferMemory(d->device(), buffer, memory, 0));
  g_bytes += mr.size;
  return true;
}
bool util::CreateDedicatedAllocationImage(const VulkanDevice* d, const VkImageCreateInfo& info, MemoryPurpose,
                                          VkImage& image, VkDeviceMemory& memory) {
  CHECK(vkCreateImage(d->device(), &info, nullptr, &image));
  VkMemoryRequirements mr;
  vkGetImageMemoryRequirements(d->device(), image, &mr);
  VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  ai.allocationSize = mr.size;
  ai.memoryTypeIndex = MemoryType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  CHECK(vkAllocateMemory(d->device(), &ai, nullptr, &memory));
  CHECK(vkBindImageMemory(d->device(), image, memory, 0));
  g_bytes += mr.size;
  return true;
}

static VKAPI_ATTR VkBool32 VKAPI_CALL OnMessage(VkDebugUtilsMessageSeverityFlagBitsEXT, VkDebugUtilsMessageTypeFlagsEXT,
                                                const VkDebugUtilsMessengerCallbackDataEXT* data, void*) {
  if (++g_validation <= 12) std::printf("VALIDATION: %.900s\n", data->pMessage);
  return VK_FALSE;
}

// ---- the test pictures

static float Hash(int x, int y, int s) {
  uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + uint32_t(s) * 2246822519u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return float((h ^ (h >> 16)) & 0xffff) / 65535.0f;
}
static float Noise(float x, float y, int s) {
  const int xi = int(std::floor(x)), yi = int(std::floor(y));
  float fx = x - float(xi), fy = y - float(yi);
  fx = fx * fx * (3 - 2 * fx), fy = fy * fy * (3 - 2 * fy);
  const float a = Hash(xi, yi, s) + (Hash(xi + 1, yi, s) - Hash(xi, yi, s)) * fx;
  const float b = Hash(xi, yi + 1, s) + (Hash(xi + 1, yi + 1, s) - Hash(xi, yi + 1, s)) * fx;
  return a + (b - a) * fy;
}
struct Rgb { float r, g, b; };
using Picture = std::vector<Rgb>;
// At time t (in game frames): a wall seen by a panning camera, a ball crossing it, a still score panel.
static Picture Draw(int w, int h, float t, float pan_x, float pan_y, float ball_x, float ball_y, int scene) {
  Picture p(size_t(w) * h);
  const float bx = w * 0.35f + ball_x * t, by = h * 0.55f + ball_y * t, radius = h * 0.09f;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const float u = x + pan_x * t, v = y + pan_y * t;
      const float n = 0.55f * Noise(u / 37, v / 37, scene) + 0.3f * Noise(u / 11, v / 11, scene + 1) +
                      0.15f * Noise(u / 4, v / 4, scene + 2);
      Rgb c = {0.15f + 0.6f * n, 0.1f + 0.4f * n, 0.1f + 0.25f * n};
      const float d = std::hypot(x - bx, y - by);
      if (d < radius) {
        const float m = Noise((x - bx) / 9 + 50, (y - by) / 9 + 50, 77);
        c = {0.4f + 0.55f * m, 0.4f + 0.55f * m, 0.45f + 0.5f * m};
      }
      if (x > w / 20 && x < w / 4 && y > h / 16 && y < h / 8)
        c = (x / 6 + y / 6) % 2 ? Rgb{0.95f, 0.95f, 0.9f} : Rgb{0.05f, 0.1f, 0.3f};
      p[size_t(y) * w + x] = c;
    }
  }
  return p;
}
static uint32_t Pack(Rgb c) {
  const auto q = [](float v) { return uint32_t(std::clamp(v, 0.0f, 1.0f) * 1023.0f + 0.5f); };
  return q(c.r) | q(c.g) << 10 | q(c.b) << 20 | 3u << 30;
}
static Rgb Unpack(uint32_t v) { return {(v & 1023) / 1023.0f, (v >> 10 & 1023) / 1023.0f, (v >> 20 & 1023) / 1023.0f}; }
static double Psnr(const Picture& a, const Picture& b, int w, int h, int x0 = 0, int y0 = 0, int x1 = 1 << 30, int y1 = 1 << 30) {
  double sum = 0, n = 0;
  for (int y = y0; y < std::min(h, y1); ++y)
    for (int x = x0; x < std::min(w, x1); ++x) {
      const Rgb &p = a[size_t(y) * w + x], &q = b[size_t(y) * w + x];
      sum += (p.r - q.r) * (p.r - q.r) + (p.g - q.g) * (p.g - q.g) + (p.b - q.b) * (p.b - q.b);
      n += 3;
    }
  return sum <= 1e-12 ? 99.0 : 10 * std::log10(n / sum);
}
static void Save(const std::string& name, const Picture& p, int w, int h) {
  FILE* f = std::fopen(name.c_str(), "wb");
  if (!f) return;
  std::fprintf(f, "P6\n%d %d\n255\n", w, h);
  for (const Rgb& c : p) {
    const unsigned char b[3] = {(unsigned char)(std::clamp(c.r, 0.f, 1.f) * 255 + .5f), (unsigned char)(std::clamp(c.g, 0.f, 1.f) * 255 + .5f), (unsigned char)(std::clamp(c.b, 0.f, 1.f) * 255 + .5f)};
    std::fwrite(b, 1, 3, f);
  }
  std::fclose(f);
}

struct Test { const char* name; int w, h; float px, py, bx, by; bool quarter; double least_gain; };

int main(int argc, char** argv) {
  const std::string out = argc > 1 ? argv[1] : ".";
  const char* layers[] = {"VK_LAYER_KHRONOS_validation"};
  const char* extensions[] = {VK_EXT_DEBUG_UTILS_EXTENSION_NAME, VK_EXT_LAYER_SETTINGS_EXTENSION_NAME};
  VkDebugUtilsMessengerCreateInfoEXT mi = {VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
  mi.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
  mi.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
  mi.pfnUserCallback = OnMessage;
  const VkBool32 yes = VK_TRUE;
  const VkLayerSettingEXT settings[] = {
      {layers[0], "validate_sync", VK_LAYER_SETTING_TYPE_BOOL32_EXT, 1, &yes},
      {layers[0], "syncval_shader_accesses_heuristic", VK_LAYER_SETTING_TYPE_BOOL32_EXT, 1, &yes}};
  VkLayerSettingsCreateInfoEXT vf = {VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT, &mi, 2, settings};
  VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.apiVersion = VK_API_VERSION_1_1;
  VkInstanceCreateInfo ii = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, &vf};
  ii.pApplicationInfo = &app;
  ii.enabledLayerCount = 1, ii.ppEnabledLayerNames = layers;
  ii.enabledExtensionCount = 2, ii.ppEnabledExtensionNames = extensions;
  VkInstance instance;
  CHECK(vkCreateInstance(&ii, nullptr, &instance));
  // (the structure given above only listens while the instance is created and destroyed)
  VkDebugUtilsMessengerEXT messenger;
  CHECK(reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"))(instance, &mi, nullptr, &messenger));
  uint32_t n = 1;
  VkResult er = vkEnumeratePhysicalDevices(instance, &n, &g_device.physical_);
  if (er < 0 || !n) return 2;
  VkPhysicalDeviceProperties pp;
  vkGetPhysicalDeviceProperties(g_device.physical_, &pp);
  std::printf("GPU: %s\n", pp.deviceName);
  const float priority = 1;
  VkDeviceQueueCreateInfo qi = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
  qi.queueCount = 1, qi.pQueuePriorities = &priority;  // family 0: graphics and compute on every desktop GPU
  VkPhysicalDeviceFeatures features = {};
  features.shaderStorageImageWriteWithoutFormat = VK_TRUE;
  VkDeviceCreateInfo di = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
  di.queueCreateInfoCount = 1, di.pQueueCreateInfos = &qi, di.pEnabledFeatures = &features;
  CHECK(vkCreateDevice(g_device.physical_, &di, nullptr, &g_device.device_));
  const VkDevice device = g_device.device_;
  VkQueue queue;
  vkGetDeviceQueue(device, 0, 0, &queue);
  VkCommandPoolCreateInfo ci = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  ci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  VkCommandPool pool;
  CHECK(vkCreateCommandPool(device, &ci, nullptr, &pool));
  VkCommandBufferAllocateInfo cai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  cai.commandPool = pool, cai.commandBufferCount = 1;
  VkCommandBuffer cmd;
  CHECK(vkAllocateCommandBuffers(device, &cai, &cmd));

  // Two mistakes on purpose: the validation must be listening, its synchronization checks included.
  {
    VkBuffer buffer; VkDeviceMemory memory;
    util::CreateDedicatedAllocationBuffer(&g_device, 256, VK_BUFFER_USAGE_TRANSFER_DST_BIT, util::MemoryPurpose::kDeviceLocal, buffer, memory);
    VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    CHECK(vkBeginCommandBuffer(cmd, &bi));
    std::printf("two mistakes on purpose:\n");
    vkCmdFillBuffer(cmd, buffer, 1, 4, 0);  // the offset is not a multiple of 4
    const int core = std::exchange(g_validation, 0);
    vkCmdFillBuffer(cmd, buffer, 0, 16, 0);
    vkCmdFillBuffer(cmd, buffer, 0, 16, 1);  // no barrier between two writes
    const int sync = std::exchange(g_validation, 0);
    CHECK(vkEndCommandBuffer(cmd));
    vkDestroyBuffer(device, buffer, nullptr), vkFreeMemory(device, memory, nullptr);
    if (!core || !sync) return std::printf("FAIL: the validation is not listening (%d, %d)\n", core, sync), 2;
    std::printf("both seen\n");
  }

  FLAG_frame_generation = true;
  const Test tests[] = {
      {"camera pan 14 px", 1280, 720, 14, 4, 0, 0, false, 6.0},
      {"pan + fast ball", 1280, 720, 10, 0, 42, -18, false, 4.0},
      {"pan + ball, low detail", 1280, 720, 10, 0, 42, -18, true, 3.0},
      {"still picture", 1280, 720, 0, 0, 0, 0, false, -1000},
      {"odd size 1136x640", 1136, 640, 9, 3, 24, 8, false, 4.0},
  };
  int failed = 0, index = 0;
  auto interpolator = std::make_unique<FrameInterpolator>(&g_device);
  uint64_t now = 1'000'000'000;
  for (const Test& t : tests) {
    FLAG_frame_generation_flow_quarter = t.quarter;
    const VkDeviceSize size = VkDeviceSize(t.w) * t.h * 4;
    VkBuffer staging; VkDeviceMemory staging_memory; void* mapped;
    util::CreateDedicatedAllocationBuffer(&g_device, size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, util::MemoryPurpose::kUpload, staging, staging_memory);
    CHECK(vkMapMemory(device, staging_memory, 0, VK_WHOLE_SIZE, 0, &mapped));
    VkImage images[2]; VkDeviceMemory memories[2]; VkImageView target_view;
    VkImageCreateInfo im = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    im.imageType = VK_IMAGE_TYPE_2D, im.format = VulkanPresenter::kGuestOutputFormat;
    im.extent = {uint32_t(t.w), uint32_t(t.h), 1}, im.mipLevels = im.arrayLayers = 1, im.samples = VK_SAMPLE_COUNT_1_BIT;
    im.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    for (int i = 0; i < 2; ++i) util::CreateDedicatedAllocationImage(&g_device, im, util::MemoryPurpose::kDeviceLocal, images[i], memories[i]);
    VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = images[1], vi.viewType = VK_IMAGE_VIEW_TYPE_2D, vi.format = im.format, vi.subresourceRange = util::InitializeSubresourceRange();
    CHECK(vkCreateImageView(device, &vi, nullptr, &target_view));
    bool generated = false;
    constexpr int kFrames = 5;
    now += 5'000'000'000;
    g_bytes = 0;
    for (int frame = 0; frame < kFrames; ++frame, now += 33'333'333) {
      const Picture picture = Draw(t.w, t.h, float(frame), t.px, t.py, t.bx, t.by, 5);
      for (size_t i = 0; i < picture.size(); ++i) static_cast<uint32_t*>(mapped)[i] = Pack(picture[i]);
      VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
      CHECK(vkBeginCommandBuffer(cmd, &bi));
      const auto barrier = [&](VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags ss, VkAccessFlags sa, VkPipelineStageFlags ds, VkAccessFlags da) {
        VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, sa, da, from, to, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, image, util::InitializeSubresourceRange()};
        vkCmdPipelineBarrier(cmd, ss, ds, 0, 0, nullptr, 0, nullptr, 1, &b);
      };
      VkBufferImageCopy copy = {};
      copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, copy.imageExtent = im.extent;
      barrier(images[0], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
      vkCmdCopyBufferToImage(cmd, staging, images[0], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
      barrier(images[0], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VulkanPresenter::kGuestOutputInternalLayout, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VulkanPresenter::kGuestOutputInternalStageMask, VulkanPresenter::kGuestOutputInternalAccessMask);
      barrier(images[1], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VulkanPresenter::kGuestOutputInternalStageMask, 0, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT);
      generated = interpolator->Record(cmd, uint32_t(frame % 3), images[0], uint32_t(t.w), uint32_t(t.h), target_view, now);
      if (generated != (frame > 0)) std::printf("frame %d: generated = %d\n", frame, generated), ++failed;
      if (generated && frame == kFrames - 1) {
        // the picture was copied out of the staging buffer already: read the generated one back into it
        VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT};
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
        barrier(images[1], VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        vkCmdCopyImageToBuffer(cmd, images[1], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, staging, 1, &copy);
        VkMemoryBarrier hb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &hb, 0, nullptr, 0, nullptr);
      }
      CHECK(vkEndCommandBuffer(cmd));
      VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
      si.commandBufferCount = 1, si.pCommandBuffers = &cmd;
      CHECK(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE));
      CHECK(vkQueueWaitIdle(queue));
    }
    Picture result(size_t(t.w) * t.h);
    for (size_t i = 0; i < result.size(); ++i) result[i] = Unpack(static_cast<uint32_t*>(mapped)[i]);
    const Picture truth = Draw(t.w, t.h, kFrames - 1.5f, t.px, t.py, t.bx, t.by, 5);
    const Picture a = Draw(t.w, t.h, kFrames - 2.0f, t.px, t.py, t.bx, t.by, 5), b = Draw(t.w, t.h, kFrames - 1.0f, t.px, t.py, t.bx, t.by, 5);
    Picture blend(a.size());
    for (size_t i = 0; i < a.size(); ++i) blend[i] = {(a[i].r + b[i].r) / 2, (a[i].g + b[i].g) / 2, (a[i].b + b[i].b) / 2};
    const double made = Psnr(result, truth, t.w, t.h), repeat = Psnr(a, truth, t.w, t.h), mixed = Psnr(blend, truth, t.w, t.h);
    const double hud = Psnr(result, truth, t.w, t.h, t.w / 20 + 1, t.h / 16 + 1, t.w / 4, t.h / 8);
    const bool ok = made >= std::max(repeat, mixed) + t.least_gain && hud > 45 && (t.px || made > 45);
    std::printf("%-4s %-24s generated %.1f dB, repeating a frame %.1f dB, blending %.1f dB, score panel %.1f dB, %.1f MiB\n",
                ok ? "ok" : "FAIL", t.name, made, repeat, mixed, hud, double(g_bytes) / 1048576.0);
    failed += !ok;
    Save(out + "/generated" + std::to_string(index) + ".ppm", result, t.w, t.h);
    Save(out + "/truth" + std::to_string(index++) + ".ppm", truth, t.w, t.h);
    vkDestroyImageView(device, target_view, nullptr);
    for (int i = 0; i < 2; ++i) vkDestroyImage(device, images[i], nullptr), vkFreeMemory(device, memories[i], nullptr);
    vkDestroyBuffer(device, staging, nullptr), vkFreeMemory(device, staging_memory, nullptr);
  }
  interpolator->Forget();

  // The pace: which game speeds get generated frames.
  const auto pace = [&](double fps, bool held, double wait_ms) {
    FrameInterpolator p(&g_device);
    uint64_t t = 1;
    int on = 0;
    const int frames = int(fps * 30);
    for (int i = 0; i < frames; ++i, t += uint64_t(1e9 / fps)) {
      const bool generate = p.FrameArrived(t);
      on += generate;
      if (generate && held) p.FramePresentedTwice(uint64_t(wait_ms * 1e6));
    }
    return double(on) / frames;
  };
  FLAG_frame_generation_flow_quarter = false;
  const double p30 = pace(30, true, 0.5), p60 = pace(60, false, 0), p10 = pace(10, false, 0), p37 = pace(37, true, 3);
  std::printf("pace: 30 fps %.0f%%, 37 fps %.0f%%, 60 fps %.0f%%, 10 fps %.0f%% of the frames\n", p30 * 100, p37 * 100, p60 * 100, p10 * 100);
  if (p30 < 0.9 || p37 < 0.9 || p60 > 0 || p10 > 0) std::printf("FAIL pace\n"), ++failed;

  interpolator.reset();
  vkDestroyCommandPool(device, pool, nullptr);
  vkDestroyDevice(device, nullptr);
  std::printf("%d failed, %d validation messages\n", failed, g_validation);
  return failed || g_validation ? 1 : 0;
}
