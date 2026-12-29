// FIFA Street (2012) on the PS4: the app around the three recompiled modules. The quick menu, the achievements and
// the settings' defaults are beside it.
#include "fs_init.h"

#include "achievements.h"
#include "guest_modules.h"
#include "quick_menu.h"

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <system_error>

#include <ps4_kit.h>
#include <ps4_kit_diag.h>

#include <rex/cvar.h>
#include <rex/graphics/graphics_system.h>
#include <rex/kernel/xam/ui_hooks.h>
#include <rex/kernel/xboxkrnl/video.h>
#include <rex/logging.h>
#include <rex/rex_app.h>
#include <rex/system/xmemory.h>

PS4_DIAG_DATA_DIR("/data/FIFAStreet");

extern "C" void ps4_kit_configure_heap(ps4_kit_heap_options* options) {
  options->log_tag = "fifastreet";
  // The recompiled code is large and counts against the flexible memory, so the heap takes direct memory first.
  options->source_order = PS4_KIT_HEAP_DIRECT_FIRST;
}

class FifaStreetApp : public rex::ReXApp {
 public:
  using rex::ReXApp::ReXApp;
  static std::unique_ptr<rex::ui::WindowedApp> Create(rex::ui::WindowedAppContext& context) {
    // Before the runtime sets the dispatch tables up: the launcher's own place would cover the game DLL's image.
    rex::memory::Memory::SetFunctionTableBase(uint32_t(REX_CODE_BASE), FS_LAUNCHER_TABLE);
    fifa::RegisterGuestModules();
    // RADV keeps its compiled shaders here, so a shader is compiled once per console, not once per start.
    std::error_code error;
    std::filesystem::create_directories("/data/FIFAStreet/cache/mesa", error);
    setenv("MESA_SHADER_CACHE_DIR", "/data/FIFAStreet/cache/mesa", 1);
    return std::unique_ptr<FifaStreetApp>(new FifaStreetApp(context, "fifa", PPCImageConfig));
  }

 private:
  bool bundled_game_ = false;

 protected:
  void OnConfigureFonts(ImFontAtlas* atlas) override { fifa::menu::AddFonts(atlas); }
  void OnCreateDialogs(rex::ui::ImGuiDrawer* drawer) override {
    fifa::menu::Attach(app_context(), drawer, "/data/FIFAStreet/fifa.toml");
  }
  void OnPostSetup() override {
    if (auto* gpu = runtime()->graphics_system()) fifa::menu::SetPresenter(gpu->presenter());
  }
  void OnPreLaunchModule() override {
    fifa::achievements::Install(*runtime());
    rex::kernel::xam::SetShowAchievementsUiHook(&fifa::menu::ShowAchievementsList);
    rex::kernel::xboxkrnl::SetGuestSwapHook(&fifa::menu::NoteSwap);
  }
  void OnShutdown() override {
    rex::kernel::xboxkrnl::SetGuestSwapHook(nullptr);
    rex::kernel::xam::SetShowAchievementsUiHook(nullptr);
    fifa::menu::Detach();
  }
  void OnPreSetup(rex::RuntimeConfig& config) override {
    fifa::menu::Configure();
    config.gpu_plugin = "xenos";
    rex::cvar::SetFlagByName("content_marketplace_root", "/data/FIFAStreet/content");
    REXLOG_INFO("[FIFA Street] game files from {}", bundled_game_ ? "the package" : "/data/FIFAStreet/game");
  }
  void OnConfigurePaths(rex::PathConfig& paths) override {
    std::error_code error;
    bundled_game_ = std::filesystem::is_regular_file("/app0/game/default.xex", error);
    paths.game_data_root = bundled_game_ ? "/app0/game" : "/data/FIFAStreet/game";
  }
};

REX_DEFINE_APP(fifa, FifaStreetApp::Create)
