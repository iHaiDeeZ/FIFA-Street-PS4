#!/usr/bin/env bash
# Makes the port's own copy of the PS4 ReXGlue SDK: the Gears of War 2 port's, with patches/sdk and the frame
# generation (framegen/) on top. The unchanged files are hard links to that tree, so nothing here may edit a file in
# place (patch and cp --remove-destination both make a new one).
#   FS_WORK = ~/fs-build, GOW2_WORK = ~/gow2-build
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
work=${FS_WORK:-$HOME/fs-build}
base=${GOW2_WORK:-$HOME/gow2-build}/src/sdk
sdk=$work/sdk
[ ! -e "$sdk" ] || { echo "$sdk is there already" >&2; exit 1; }
mkdir -p "$sdk"
rsync -a --exclude=/out --exclude=/.git --link-dest="$base" "$base/" "$sdk/"
for p in "$root"/patches/sdk/*.patch; do patch -d "$sdk" -p1 --no-backup-if-mismatch < "$p"; done
fg=$root/ps4/framegen
cp -r --remove-destination "$fg/frame_interpolation" "$fg/frame_interpolation.cpp" "$fg/frame_interpolation.h" "$sdk/src/ui/vulkan/"
cp --remove-destination "$fg/frame_generation.h" "$sdk/include/rex/ui/"
echo "$sdk is ready"
