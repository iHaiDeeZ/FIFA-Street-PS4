// The two recompiled guest DLLs, linked into the eboot. When the game loads one of them, the kernel's module loader
// (KernelState::LoadUserModule) opens the shared library the code generator named for it and asks for its two entry
// points; on the PS4 that library is this table. tools/rename_shared.py gave the entry points their suffixes.
#include <rex/platform/dynlib.h>

#include "guest_modules.h"

extern "C" void ReXModule_Register_game();
extern "C" void ReXModule_GetImageInfo_game();
extern "C" void ReXModule_Register_compeng();
extern "C" void ReXModule_GetImageInfo_compeng();

namespace fifa {
namespace {
using rex::platform::StaticLibrarySymbol;
const StaticLibrarySymbol kGame[] = {
    {"ReXModule_Register", reinterpret_cast<void*>(&ReXModule_Register_game)},
    {"ReXModule_GetImageInfo", reinterpret_cast<void*>(&ReXModule_GetImageInfo_game)},
};
const StaticLibrarySymbol kCompetitionEngine[] = {
    {"ReXModule_Register", reinterpret_cast<void*>(&ReXModule_Register_compeng)},
    {"ReXModule_GetImageInfo", reinterpret_cast<void*>(&ReXModule_GetImageInfo_compeng)},
};
}  // namespace

void RegisterGuestModules() {
  static bool registered = false;
  if (registered) return;
  registered = true;
  // The names in generated/launcher/module_registry.cpp.
  rex::platform::RegisterStaticLibrary("fs_fifadllzf_xex", kGame, 2);
  rex::platform::RegisterStaticLibrary("fs_FootballCompEngzf_xex", kCompetitionEngine, 2);
}
}  // namespace fifa
