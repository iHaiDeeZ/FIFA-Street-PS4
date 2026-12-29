#!/usr/bin/env python3
"""A copy of the PS4 SDK tree that builds for Linux with a window that exists only in memory (REX_HOST_TEST).

The copy is made of hard links; every changed file is written anew and moved into place, so the PS4 tree keeps its own.
Usage: make_sdk.py PS4_SDK OUT
"""
import os
import re
import shutil
import subprocess
import sys

src, out = map(os.path.abspath, sys.argv[1:3])
if os.path.exists(out):
    shutil.rmtree(out)
subprocess.check_call(["cp", "-al", src, out])


def edit(path, *pairs):
    full = os.path.join(out, path)
    text = open(full, encoding="utf-8").read()
    for old, new, count in pairs:
        if text.count(old) != count:
            sys.exit(f"{path}: {old!r} found {text.count(old)} times, not {count}")
        text = text.replace(old, new)
    with open(full + ".new", "w", encoding="utf-8") as f:
        f.write(text)
    os.replace(full + ".new", full)


edit("include/rex/platform/dynlib.h",
     ("#if REX_PLATFORM_SWITCH || REX_PLATFORM_PS4\n", "#if REX_PLATFORM_SWITCH || REX_PLATFORM_PS4 || REX_HOST_TEST\n", 1))
edit("include/rex/ui/vulkan/instance.h",
     ("#if REX_PLATFORM_PS4\n", "#if REX_PLATFORM_PS4 || REX_HOST_TEST\n", 2))
edit("src/ui/vulkan/vulkan_presenter.cpp",
     ("#if REX_PLATFORM_PS4\n", "#if REX_PLATFORM_PS4 || REX_HOST_TEST\n", 3))
for anchor in ("    // #257.\n", "  if (vulkan_instance->extensions_.ext_EXT_headless_surface) {\n"):
    edit("src/ui/vulkan/vulkan_instance.cpp",
         ("#if REX_PLATFORM_PS4\n" + anchor, "#if REX_PLATFORM_PS4 || REX_HOST_TEST\n" + anchor, 1))
edit("src/ui/window_sdl.cpp",
     ("std::unique_ptr<Surface> WindowSDL::CreateSurfaceImpl(Surface::TypeFlags allowed_types) {\n",
      "std::unique_ptr<Surface> WindowSDL::CreateSurfaceImpl(Surface::TypeFlags allowed_types) {\n"
      "  if (allowed_types & Surface::kTypeFlag_PS4VideoOut) return std::make_unique<PS4VideoOutSurface>();\n", 1),
     ("#include <rex/ui/window_sdl.h>\n", "#include <rex/ui/window_sdl.h>\n#include <rex/ui/surface_ps4.h>\n", 1))

# Mesa's software renderer blends texels with NaN weights when a texture coordinate is infinite or NaN (black shirts:
# the kit shader divides by a number area of size 0). The PS4's GPU clamps the coordinates first, so do that here.
edit("src/graphics/pipeline/shader/spirv_translator_fetch.cpp",
     ("                                          spv::Id lerp_first_unsigned, spv::Id lerp_first_signed) {\n",
      "                                          spv::Id lerp_first_unsigned, spv::Id lerp_first_signed) {\n"
      "  for (spv::Id* value : {&texture_parameters.coords, &texture_parameters.gradX, &texture_parameters.gradY}) {\n"
      "    if (*value == spv::NoResult) continue;\n"
      "    const int n = builder_->getNumComponents(*value);\n"
      "    spv::Id low = builder_->makeFloatConstant(-65536.0f), high = builder_->makeFloatConstant(65536.0f);\n"
      "    if (n > 1) {\n"
      "      low = builder_->makeCompositeConstant(type_float_vectors_[n - 1], std::vector<spv::Id>(n, low));\n"
      "      high = builder_->makeCompositeConstant(type_float_vectors_[n - 1], std::vector<spv::Id>(n, high));\n"
      "    }\n"
      "    *value = builder_->createTriBuiltinCall(type_float_vectors_[n - 1], ext_inst_glsl_std_450_, GLSLstd450NClamp,\n"
      "                                            *value, low, high);\n"
      "  }\n", 1))

# No X11 and no Wayland.
edit("include/rex/ui/vulkan/api.h", ("#if REX_PLATFORM_GNU_LINUX\n", "#if REX_PLATFORM_GNU_LINUX && !REX_HOST_TEST\n", 1))
edit("src/ui/window_sdl.cpp",
     ("#else\n#include <X11/Xlib-xcb.h>\n", "#elif !REX_HOST_TEST\n#include <X11/Xlib-xcb.h>\n", 1),
     ("#else\n  SDL_PropertiesID props", "#elif !REX_HOST_TEST\n  SDL_PropertiesID props", 1))
text = open(os.path.join(out, "src/ui/vulkan/vulkan_presenter.cpp"), encoding="utf-8").read()
gated = re.sub(r"#if REX_PLATFORM_GNU_LINUX\n", "#if REX_PLATFORM_GNU_LINUX && !REX_HOST_TEST\n", text)
edit("src/ui/vulkan/vulkan_presenter.cpp", (text, gated, 1))
edit("src/ui/CMakeLists.txt", ("        surface_gnulinux.cpp\n", "", 1),
     ("if(UNIX AND NOT APPLE)\n    find_package(PkgConfig REQUIRED)", "if(FALSE)\n    find_package(PkgConfig REQUIRED)", 1))

# The linked-in guest DLLs first, dlopen for everything else.
ps4 = open(os.path.join(src, "src/core/dynlib_ps4.cpp"), encoding="utf-8").read()
ps4 = ps4.replace('static_assert(REX_PLATFORM_PS4, "This file is PS4-only");', "#include <dlfcn.h>")
a = ps4.index("  // Matched by stem"); b = ps4.index("void DynamicLibrary::Close()")
ps4 = ps4[:a] + '''  for (auto& library : StaticLibraries()) {
    if (path.string() == library.name) {
      handle_ = &library;
      return true;
    }
  }
  handle_ = dlopen(path.c_str(), RTLD_NOW);
  return handle_ != nullptr;
}

void DynamicLibrary::Close() { handle_ = nullptr; }

void* DynamicLibrary::GetRawSymbol(const char* name) const {
  for (auto& library : StaticLibraries()) {
    if (&library != handle_) continue;
    for (size_t i = 0; i < library.count; ++i) {
      if (std::strcmp(library.symbols[i].name, name) == 0) return library.symbols[i].address;
    }
    return nullptr;
  }
  return handle_ ? dlsym(handle_, name) : nullptr;
}

}  // namespace rex::platform
'''
with open(os.path.join(out, "src/core/dynlib_host.cpp"), "w", encoding="utf-8") as f:
    f.write(ps4)
edit("src/core/CMakeLists.txt", ("        dynlib_posix.cpp\n", "        dynlib_host.cpp\n", 1))
print("made", out)
