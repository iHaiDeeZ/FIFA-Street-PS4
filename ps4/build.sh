#!/usr/bin/env bash
# Configures and builds the PS4 eboot. Run codegen.sh first.
#   FS_WORK    the work folder (default ~/fs-build), PS4_KIT the kit (~/ps4-kit)
#   FS_JOBS    parallel compiles (default: one for each 1.5 GB of free memory)
#   FS_TARGET  what to build (default fifastreet_eboot)
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
work=${FS_WORK:-$HOME/fs-build}
source "${PS4_KIT:-$HOME/ps4-kit}/toolchain/env.sh"
sdk=$work/sdk
gen=$work/codegen/generated
for module in launcher game compeng; do
    [ -d "$gen/$module" ] || { echo "no generated code for $module: run codegen.sh" >&2; exit 1; }
done
[ -d "$sdk/src/ui" ] || { echo "no SDK in $sdk: run sdk.sh" >&2; exit 1; }
mkdir -p "$work/buttons"
python3 -I "$root/tools/ps4_buttons/make.py" "${FS_GAME:-$root/../disc}" "$work/buttons/buttons.bin"
free_mb=$(awk '/MemAvailable/ {print int($2 / 1024)}' /proc/meminfo)
jobs=${FS_JOBS:-$((free_mb / 1500))}
[ "$jobs" -ge 1 ] || jobs=1
[ "$jobs" -le "$(nproc)" ] || jobs=$(nproc)
ps4_cmake -S "$root/ps4" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PROJECT_fifastreet_INCLUDE="$PS4_KIT/ps4-kit.cmake" -DPS4_KIT_NETFS=OFF \
    -DREXSDK_DIR="$sdk" -DFS_GENERATED="$gen" -DFS_BUTTONS="$work/buttons" -DREXGLUE_PLATFORM_PS4=ON \
    -DREXGLUE_BUILD_HOST_TOOLS=OFF -DREXGLUE_USE_VULKAN=ON -DREXGLUE_ENABLE_TRACY=OFF -DREXGLUE_BUILD_TESTS=OFF
echo "== building with $jobs jobs"
time ninja -C "$work/build" -k 0 -j"$jobs" ${FS_TARGET:-fifastreet_eboot}
