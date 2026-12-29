// FIFA Street on the PC without a screen (tools/host_run): the same three modules, runtime and settings as the PS4
// build. The picture goes to numbered files, the buttons come from a text file.
//   HOST_GAME   the extracted disc          HOST_DATA   saves, cache and logs
//   HOST_SHOTS  a folder for shot-NNN.ppm   HOST_SHOT_S seconds between two pictures (default 5)
//   HOST_CVARS  a file of "name value" lines, set whenever it changes
//   HOST_PAD    a file with "BUTTONS LX LY" (hexadecimal XInput bits, then -32768..32767); read whenever it changes.
//               Line 2 is a second controller, and so on.
//   HOST_PADS   how many controllers are connected (default 1)   HOST_PLAYERS  the "Local players" setting (default 4)
#include "fs_init.h"

#include "achievements.h"
#include "guest_modules.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>

#include <rex/cvar.h>
#include <rex/graphics/graphics_system.h>
#include <rex/input/input_system.h>
#include <rex/kernel/xboxkrnl/video.h>
#include <rex/logging.h>
#include <rex/rex_app.h>
#include <rex/system/xmemory.h>
#include <rex/ui/presenter.h>

namespace {
using namespace rex;
std::string Env(const char* name, const char* fallback) {
  const char* v = std::getenv(name);
  return v && *v ? v : fallback;
}
std::atomic<uint64_t> g_swaps{0};

class FilePad final : public rex::input::InputDriver {
 public:
  FilePad() : InputDriver(nullptr, 0), path_(Env("HOST_PAD", "")) {}
  X_STATUS Setup() override { return X_STATUS_SUCCESS; }
  void EnumerateDevices(std::vector<rex::input::DeviceInfo>& out) override {
    for (uint32_t i = 0; i < kPads; ++i) {
      rex::input::DeviceInfo info;
      info.id = static_cast<rex::input::DeviceId>(kFirst + i);
      info.name = "File pad " + std::to_string(i + 1);
      info.guid = "file-pad-" + std::to_string(i + 1);
      out.push_back(info);
    }
  }
  X_RESULT GetDeviceState(rex::input::DeviceId id, rex::input::X_INPUT_STATE* out) override {
    const uint32_t n = static_cast<uint32_t>(id) - kFirst;
    if (n >= kPads) return X_ERROR_DEVICE_NOT_CONNECTED;
    std::lock_guard<std::mutex> lock(mutex_);
    Pad& pad = pads_[n];
    std::ifstream file(path_);
    std::string line;
    unsigned buttons = 0;
    int x = 0, y = 0;
    for (uint32_t i = 0; i <= n; ++i) {
      if (!std::getline(file, line)) line.clear();
    }
    std::istringstream(line) >> std::hex >> buttons >> std::dec >> x >> y;
    if (buttons != pad.buttons || x != pad.x || y != pad.y) {
      pad = {buttons, x, y, pad.packet + 1};
      REXLOG_INFO("[pad {}] {:04X} {} {}", n + 1, buttons, x, y);
    }
    if (out) {
      std::memset(out, 0, sizeof(*out));
      out->packet_number = pad.packet;
      out->gamepad.buttons = uint16_t(buttons);
      out->gamepad.thumb_lx = int16_t(x);
      out->gamepad.thumb_ly = int16_t(y);
    }
    return X_ERROR_SUCCESS;
  }
  X_RESULT GetDeviceCapabilities(rex::input::DeviceId id, uint32_t, rex::input::X_INPUT_CAPABILITIES* out) override {
    if (static_cast<uint32_t>(id) - kFirst >= kPads) return X_ERROR_DEVICE_NOT_CONNECTED;
    std::memset(out, 0, sizeof(*out));
    out->type = 1;
    out->sub_type = 1;
    out->gamepad.buttons = 0xF3FF;
    return X_ERROR_SUCCESS;
  }
  X_RESULT SetDeviceVibration(rex::input::DeviceId, rex::input::X_INPUT_VIBRATION*) override { return X_ERROR_SUCCESS; }
  X_RESULT GetDeviceKeystroke(rex::input::DeviceId id, uint32_t, rex::input::X_INPUT_KEYSTROKE*) override {
    return static_cast<uint32_t>(id) - kFirst < kPads ? X_ERROR_EMPTY : X_ERROR_DEVICE_NOT_CONNECTED;
  }

 private:
  struct Pad {
    unsigned buttons = 0;
    int x = 0, y = 0;
    uint32_t packet = 1;
  };
  static constexpr uint32_t kFirst = 0x46494C45;
  const uint32_t kPads = uint32_t(std::clamp(std::atoi(Env("HOST_PADS", "1").c_str()), 1, 4));
  std::string path_;
  std::mutex mutex_;
  std::array<Pad, 4> pads_;
};
}  // namespace

// The quick menu is not in this build; achievements.cpp shows its pop-ups through it.
namespace fifa::menu {
void ShowAchievement(const std::string&, uint32_t) {}
}  // namespace fifa::menu

class FifaStreetHost : public rex::ReXApp {
 public:
  using rex::ReXApp::ReXApp;
  static std::unique_ptr<rex::ui::WindowedApp> Create(rex::ui::WindowedAppContext& context) {
    rex::memory::Memory::SetFunctionTableBase(uint32_t(REX_CODE_BASE), FS_LAUNCHER_TABLE);
    fifa::RegisterGuestModules();
    return std::unique_ptr<FifaStreetHost>(new FifaStreetHost(context, "fifa", PPCImageConfig));
  }

 protected:
  void OnPreSetup(rex::RuntimeConfig& config) override {
    config.gpu_plugin = "xenos";
    // quick_menu.cpp's Configure().
    for (auto [name, value] : {std::pair{"video_mode_width", "1280"}, {"video_mode_height", "720"},
                               {"video_mode_alta_definicion", "true"}, {"gpu_allow_invalid_fetch_constants", "true"}, {"vsync", "true"}}) {
      rex::cvar::SetFlagByName(name, value);
    }
    if (const std::string height = Env("HOST_HEIGHT", ""); !height.empty()) {  // the video mode: 540, 720, 900, 1080
      rex::cvar::SetFlagByName("video_mode_width", std::to_string(std::atoi(height.c_str()) * 16 / 9));
      rex::cvar::SetFlagByName("video_mode_height", height);
    }
    rex::cvar::SetFlagByName("local_users", Env("HOST_PLAYERS", "4"));
    rex::cvar::SetFlagByName("content_marketplace_root", Env("HOST_DATA", ".") + "/content");
    config.input_factory = [](bool tool_mode) -> std::unique_ptr<rex::system::IInputSystem> {
      auto input = rex::input::CreateDefaultInputSystem(tool_mode);
      input->AddDriver(std::make_unique<FilePad>());
      return input;
    };
  }
  void OnConfigurePaths(rex::PathConfig& paths) override {
    paths.game_data_root = Env("HOST_GAME", "game");
    paths.user_data_root = Env("HOST_DATA", ".");
    paths.cache_root = Env("HOST_DATA", ".") + "/cache";
  }
  void OnPreLaunchModule() override {
    fifa::achievements::Install(*runtime());
    rex::kernel::xboxkrnl::SetGuestSwapHook([] { ++g_swaps; });
    auto* gpu = runtime()->graphics_system();
    auto* presenter = gpu ? gpu->presenter() : nullptr;
    std::thread([] {
      const std::string path = Env("HOST_CVARS", "");
      std::filesystem::file_time_type seen{};
      while (!path.empty()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        std::error_code error;
        const auto time = std::filesystem::last_write_time(path, error);
        if (error || time == seen) continue;
        seen = time;
        std::ifstream file(path);
        std::string name, value;
        while (file >> name >> value) {
          rex::cvar::SetFlagByName(name, value);
          REXLOG_INFO("[host] {} = {}", name, rex::cvar::GetFlagByName(name));
        }
      }
    }).detach();
    std::thread([this, presenter] {
      const std::string folder = Env("HOST_SHOTS", "");
      const double period = std::atof(Env("HOST_SHOT_S", "5").c_str());
      uint64_t last = 0;
      for (int n = 0;; ++n) {
        std::this_thread::sleep_for(std::chrono::duration<double>(period));
        const uint64_t swaps = g_swaps;
        REXLOG_INFO("[host] picture {}: {} guest swaps, {:.1f} per second", n, swaps, double(swaps - last) / period);
        last = swaps;
        if (folder.empty() || !presenter) continue;
        app_context().CallInUIThread([&] {
          rex::ui::RawImage image;
          if (!presenter->CaptureGuestOutput(image) || !image.width) return;
          char name[32];
          std::snprintf(name, sizeof(name), "/shot-%04d.ppm", n);
          std::ofstream out(folder + name, std::ios::binary);
          out << "P6\n" << image.width << " " << image.height << "\n255\n";
          std::string row(size_t(image.width) * 3, 0);
          for (uint32_t y = 0; y < image.height; ++y) {
            const uint8_t* p = image.data.data() + y * image.stride;
            for (uint32_t x = 0; x < image.width; ++x) std::memcpy(&row[x * 3], p + x * 4, 3);
            out.write(row.data(), std::streamsize(row.size()));
          }
        });
      }
    }).detach();
  }
};

REX_DEFINE_APP(fifa, FifaStreetHost::Create)
