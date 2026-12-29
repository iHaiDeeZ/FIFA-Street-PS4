# FIFA Street on the PC, to see how far it starts without a console: the PS4 build's generated code and SDK (made a
# Linux one by make_sdk.py) with a window that exists only in memory. run.sh configures this. Not for playing.
cmake_minimum_required(VERSION 3.25)
project(fifastreet_host LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(FS_GENERATED "" CACHE PATH "The codegen's output (launcher/, game/, compeng/)")
set(REXSDK_DIR "" CACHE PATH "make_sdk.py's output")
set(FS_LAUNCHER_TABLE 0x8A000000)
set(PS4_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../ps4")
add_compile_definitions(REX_HAS_FIDELITYFX_SDK=1 REX_HOST_TEST=1)
add_compile_options(-march=x86-64-v2 -mavx)  # SSSE3 and AVX as on the Jaguar, no FMA
add_subdirectory("${REXSDK_DIR}" rexglue-sdk)
find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)

function(fs_add_module name)
    set(_tree "${CMAKE_BINARY_DIR}/generated_ps4/${name}")
    execute_process(
        COMMAND "${Python3_EXECUTABLE}" -I "${PS4_DIR}/tools/prepare_tree.py"
                "${FS_GENERATED}/${name}" "${_tree}" "${PS4_DIR}/tools/make_ps4_pch.py" fs_pch.h ${ARGN}
        COMMAND_ERROR_IS_FATAL ANY)
    include("${_tree}/sources.cmake")
    add_library(fs_${name} OBJECT ${GENERATED_SOURCES})
    set_source_files_properties("${_tree}/fs_register.cpp" "${_tree}/fs_init.cpp" PROPERTIES
        COMPILE_OPTIONS "-O0" SKIP_PRECOMPILE_HEADERS ON)
    target_include_directories(fs_${name} PRIVATE "${_tree}")
    target_link_libraries(fs_${name} PRIVATE rex::runtime)
    # rexglue_apply_target_settings without its large code model, which only slows the compiler here.
    target_precompile_headers(fs_${name} PRIVATE "${_tree}/fs_pch.h")
    target_compile_options(fs_${name} PRIVATE -O1 -g0 -ffp-model=strict -ffp-contract=off -fno-strict-aliasing -w)
endfunction()
fs_add_module(launcher ${FS_LAUNCHER_TABLE})
fs_add_module(game)
fs_add_module(compeng)
# As in ps4/CMakeLists.txt; and the same functions as they were, for HOST_MIX_COMPARE.
set_source_files_properties("${CMAKE_BINARY_DIR}/generated_ps4/game/fs_sound.cpp" PROPERTIES
    COMPILE_OPTIONS "-O2;-ffp-model=precise;-ffp-contract=off;-fno-rounding-math;-fno-trapping-math;-ffp-exception-behavior=ignore" COMPILE_DEFINITIONS FS_SOUND_COMPARE=1
    SKIP_PRECOMPILE_HEADERS ON)
target_sources(fs_game PRIVATE sound_reference.cpp)
set_source_files_properties(sound_reference.cpp PROPERTIES COMPILE_OPTIONS "-O2" SKIP_PRECOMPILE_HEADERS ON)

add_executable(fifastreet_host host_main.cpp sound_compare.cpp "${PS4_DIR}/guest_modules.cpp" "${PS4_DIR}/achievements.cpp" "${PS4_DIR}/guest_threads.cpp"
    "${PS4_DIR}/button_art.cpp")
set_property(SOURCE "${PS4_DIR}/button_art.cpp" APPEND PROPERTY OBJECT_DEPENDS "${FS_BUTTONS}/buttons.bin")
target_include_directories(fifastreet_host PRIVATE "${CMAKE_BINARY_DIR}/generated_ps4/launcher" "${PS4_DIR}")
target_compile_options(fifastreet_host PRIVATE -ffp-contract=off -fno-strict-aliasing "--embed-dir=${FS_BUTTONS}")
target_compile_definitions(fifastreet_host PRIVATE FS_LAUNCHER_TABLE=${FS_LAUNCHER_TABLE}u)
target_link_libraries(fifastreet_host PRIVATE fs_launcher fs_game fs_compeng rex::runtime)
rexglue_configure_target(fifastreet_host GPU_PLUGINS xenos)
target_link_options(fifastreet_host PRIVATE -rdynamic)
