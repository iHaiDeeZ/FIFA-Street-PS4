#!/usr/bin/env bash
# Git Bash with a MinGW g++ and the Vulkan SDK: run.sh [the folder for the pictures]
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
sdk=${VULKAN_SDK:-$(ls -d /c/VulkanSDK/* | tail -1)}
out=${1:-$(mktemp -d)}
fg=$here/../../ps4/framegen
mkdir -p "$out/inc/rex/ui"
cp "$fg/frame_generation.h" "$out/inc/rex/ui/"
g++ -std=c++20 -O2 -Wall -I"$here/include" -I"$out/inc" -I"$fg" -I"$sdk/Include" "$here/framegen_test.cpp" \
    "$fg/frame_interpolation.cpp" -o "$out/framegen_test.exe" -L"$sdk/Lib" -lvulkan-1 -static
export VK_LAYER_PATH=$(cygpath -w "$sdk/Bin")
"$out/framegen_test.exe" "$(cygpath -m "$out")"
