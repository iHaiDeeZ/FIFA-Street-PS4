# FIFA Street (2012, Xbox 360) on the PS4, after the Raging Blast 2 and Gears of War 2 ports: the game's PowerPC code
# recompiled to C++ by ReXGlue, its GPU commands drawn by the SDK's Xenos emulation on ps4-kit's RADV. One eboot.
#
# The disc has three modules: the launcher (default.xex), the game (fifadllzf.xex.dll) and the competition engine
# (FootballCompEngzf.xex.dll). The PS4 has no dlopen for homebrew, so the two guest DLLs are linked into the eboot and
# found by name (guest_modules.cpp, rex::platform::RegisterStaticLibrary). ps4/build.sh configures this.
cmake_minimum_required(VERSION 3.25)
project(fifastreet LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT REXGLUE_PLATFORM_PS4)
    message(FATAL_ERROR "This is the PS4 build: run ps4/build.sh")
endif()
set(FS_GENERATED "" CACHE PATH "The codegen's output (launcher/, game/, compeng/)")
set(REXSDK_DIR "" CACHE PATH "The PS4 SDK's source tree")
set(FS_VERSION "00.07")  # in the log and the menu
# The launcher's dispatch table: next to its image it would cover the game DLL (0x82300000). Free guest memory after
# the competition engine's table instead; main.cpp tells the runtime.
set(FS_LAUNCHER_TABLE 0x8A000000)

# The spatial shaders are precompiled in ReXGlue. The temporal SDK is optional.
add_compile_definitions(REX_HAS_FIDELITYFX_SDK=1)
add_subdirectory("${REXSDK_DIR}" rexglue-sdk)
find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)

# A mirror of each generated tree with the PS4 version of its precompiled header (tools/make_ps4_pch.py).
function(fs_add_module name)
    set(_tree "${CMAKE_BINARY_DIR}/generated_ps4/${name}")
    execute_process(
        COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/tools/prepare_tree.py"
                "${FS_GENERATED}/${name}" "${_tree}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/make_ps4_pch.py" fs_pch.h ${ARGN}
        COMMAND_ERROR_IS_FATAL ANY)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${FS_GENERATED}/${name}/fs_pch.h" "${FS_GENERATED}/${name}/sources.cmake"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/make_ps4_pch.py" "${CMAKE_CURRENT_SOURCE_DIR}/tools/prepare_tree.py")
    include("${_tree}/sources.cmake")
    list(LENGTH GENERATED_SOURCES _count)
    message(STATUS "fifastreet: ${name}: ${_count} recompiled sources")
    add_library(fs_${name} OBJECT ${GENERATED_SOURCES})
    # Long tables run once at startup.
    set_source_files_properties("${_tree}/fs_register.cpp" "${_tree}/fs_init.cpp" PROPERTIES
        COMPILE_OPTIONS "-O1" SKIP_PRECOMPILE_HEADERS ON)
    target_include_directories(fs_${name} PRIVATE "${_tree}")
    target_link_libraries(fs_${name} PRIVATE rex::runtime)
    rexglue_apply_target_settings(fs_${name})
    target_precompile_headers(fs_${name} PRIVATE "${_tree}/fs_pch.h")
    # The guest's floating point unfused (the Jaguar has no FMA unit), guest memory read through any type.
    target_compile_options(fs_${name} PRIVATE ${FS_GUEST_OPTIMIZE} -g0 -ffp-contract=off -fno-strict-aliasing
        -ffunction-sections)
endfunction()
set(FS_GUEST_OPTIMIZE "" CACHE STRING "Optimization of the recompiled code (empty: the build type's)")
fs_add_module(launcher ${FS_LAUNCHER_TABLE})
fs_add_module(game)
fs_add_module(compeng)
# The mixer's effects (tools/patch_sound_math.py) without strict floating point, which kept two conversions around every
# single-precision step. No precompiled header: that one is strict.
set_source_files_properties("${CMAKE_BINARY_DIR}/generated_ps4/game/fs_sound.cpp" PROPERTIES
    COMPILE_OPTIONS "-O2;-ffp-model=precise;-ffp-contract=off;-fno-rounding-math;-fno-trapping-math;-ffp-exception-behavior=ignore" SKIP_PRECOMPILE_HEADERS ON)

add_executable(fifastreet main.cpp guest_modules.cpp quick_menu.cpp achievements.cpp guest_threads.cpp
    button_art.cpp)
target_include_directories(fifastreet PRIVATE "${CMAKE_BINARY_DIR}/generated_ps4/launcher")
target_compile_options(fifastreet PRIVATE -ffp-contract=off -fno-strict-aliasing
    "--embed-dir=${CMAKE_CURRENT_SOURCE_DIR}" "--embed-dir=${FS_BUTTONS}")
target_compile_definitions(fifastreet PRIVATE FIFA_VERSION="${FS_VERSION}" FIFA_COMMIT="Europe"
    FS_LAUNCHER_TABLE=${FS_LAUNCHER_TABLE}u)
set_property(SOURCE quick_menu.cpp APPEND PROPERTY OBJECT_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/fonts/Lato-Regular.ttf" "${CMAKE_CURRENT_SOURCE_DIR}/fonts/Lato-Black.ttf")
set_property(SOURCE button_art.cpp APPEND PROPERTY OBJECT_DEPENDS "${FS_BUTTONS}/buttons.bin")
target_link_libraries(fifastreet PRIVATE fs_launcher fs_game fs_compeng rex::runtime)
rexglue_configure_target(fifastreet GPU_PLUGINS xenos)
ps4_kit_link_mesa(fifastreet)
ps4_kit_app(fifastreet)
# libc members the kit wraps and nothing else pulls in (or create-fself refuses the import).
target_link_options(fifastreet PRIVATE --undefined=getaddrinfo --undefined=malloc_usable_size)
