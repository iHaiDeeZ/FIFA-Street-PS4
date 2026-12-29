#!/usr/bin/env bash
# Builds the code generator (ReXGlue v0.10.0) for codegen.sh. It is the Gears of War 2 PS4 port's, whose
# "scripts/build-gow2.sh host" has to run first, with patches/host on top: DLLs' images, gaps and unresolved jumps.
#   FS_WORK = ~/fs-build, GOW2_WORK = ~/gow2-build
#   FS_HOST_SOURCE = the generator's source tree, FS_HOST_DEPS = the unpacked X11 and Wayland development files
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
work=${FS_WORK:-$HOME/fs-build}
gow2=${GOW2_WORK:-$HOME/gow2-build}
source=${FS_HOST_SOURCE:-$gow2/src/rexglue-host}
deps=${FS_HOST_DEPS:-$gow2/host-deps/root}
host=$work/host
[ -f "$source/src/codegen/phase_gapfill.cpp" ] || { echo "no generator source in $source: run the Gears of War 2 port's build-gow2.sh host" >&2; exit 1; }
if [ ! -d "$host" ]; then
    mkdir -p "$work"
    rm -rf "$host.part"
    rsync -a --exclude=/out --exclude=/.git "$source/" "$host.part/"
    for p in "$root"/patches/host/*.patch; do patch -d "$host.part" -p1 --no-backup-if-mismatch < "$p"; done
    mv "$host.part" "$host"
fi
libs=$deps/usr/lib/x86_64-linux-gnu
export PKG_CONFIG_PATH=$libs/pkgconfig:$deps/usr/share/pkgconfig
cmake -S "$host" -B "$host/out/host" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER=clang-21 -DCMAKE_CXX_COMPILER=clang++-21 \
    -DCMAKE_C_FLAGS=-march=x86-64-v2 -DCMAKE_CXX_FLAGS=-march=x86-64-v2 \
    -DCMAKE_SHARED_LINKER_FLAGS="-L$libs" -DCMAKE_EXE_LINKER_FLAGS="-L$libs" \
    -DREXGLUE_USE_VULKAN=ON -DREXGLUE_ENABLE_TRACY=OFF -DREXGLUE_SDL_HEADLESS=ON > "$work/host-configure.log"
ninja -C "$host/out/host" ${FS_JOBS:+-j"$FS_JOBS"} rexglue
ls -l "$host/out/linux-amd64/rexglue"
