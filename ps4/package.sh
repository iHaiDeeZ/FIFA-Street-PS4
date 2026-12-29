#!/usr/bin/env bash
# Makes the PS4 packages from the built eboot (build.sh).
#   package.sh art    the icon (your own art/cover.webp, cut to a square, or else a plain one drawn by tools/make_art.py)
#                     and the start picture (your disc's own background, or else drawn too)
#   package.sh app    the program only: the game goes to /data/FIFAStreet/game on the console
#   package.sh full   the program with the game's files inside
# Both have the same title and content ID, so either can be installed over the other.
# FS_WORK, PS4_KIT as in build.sh; FS_GAME = the extracted disc; FS_VERSION = XX.YY; FS_OUT = the output folder
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
work=${FS_WORK:-$HOME/fs-build}
disc=$(realpath "${FS_GAME:-$root/../disc}")
version=${FS_VERSION:-00.07}
out=${FS_OUT:-$root/out}
art=$work/pkg-art
title_id=FIFS00001
make_art() {
    mkdir -p "$art"
    python3 -I "$root/tools/make_art.py" package "$art"
    if [ -f "$disc/nxeart" ]; then python3 -I "$root/tools/stfs_extract.py" "$disc/nxeart" "$work/art-nxe" > /dev/null; fi
    python3 -I - "$root/art/cover.webp" "$work/art-nxe/nxeart/nxebg.jpg" "$art" <<'PY'
from PIL import Image
import os
import sys
cover, background, dest = sys.argv[1:]
if os.path.isfile(cover):
    with Image.open(cover) as im:
        w, h = im.size
        side = min(w, h)
        top = min(round(h * 0.072), h - side)
        im.convert("RGB").crop((0, top, side, top + side)).resize((512, 512), Image.LANCZOS).save(dest + "/icon0.png")
if os.path.isfile(background):
    with Image.open(background) as im:
        im = im.convert("RGB")
        if im.size != (1920, 1080):
            im = im.resize((1920, 1080), Image.LANCZOS)
        im.save(dest + "/pic1.png")
PY
}
mode=${1:-app}
case $mode in
art) make_art; ls -l "$art"; exit ;;
app|full) ;;
*) echo "usage: package.sh art|app|full" >&2; exit 2 ;;
esac
[ -s "$art/icon0.png" ] || make_art
eboot=$work/build/fifastreet_eboot/eboot.bin
[ -s "$eboot" ] || { echo "no $eboot: run build.sh" >&2; exit 1; }
mkdir -p "$out/$mode"
if [ "$mode" = full ]; then
    # The game's files are read from a copy in the work folder: across the Windows drive every build takes minutes.
    mkdir -p "$work/game"
    rsync -a --delete --exclude='/$SystemUpdate/' --exclude='/nxeart' "$disc/" "$work/game/"
    stage=$(mktemp -d "$work/full-stage.XXXXXXXX")
    trap 'rm -rf "$stage" "$stage.pkg"' EXIT
    cp -al "$work/game" "$stage/game"
    (cd "$stage/game" && sha256sum -c "$root/ps4/modules.sha256")
    file=FIFAStreet-v$version-full.pkg
else
    stage=$(mktemp -d "$work/app-stage.XXXXXXXX")
    trap 'rm -rf "$stage" "$stage.pkg"' EXIT
    file=FIFAStreet-v$version.pkg
fi
mkdir -p "$stage/sce_sys" "$stage.pkg"
cp "$art/icon0.png" "$art/pic1.png" "$stage/sce_sys/"
cp "$eboot" "$stage/eboot.bin"
bash "${PS4_KIT:-$HOME/ps4-kit}/scripts/make-pkg.sh" "$stage" "$title_id" "FIFA Street" "$version" FIFASTREET "$stage.pkg"
mv "$stage.pkg/"*.pkg "$out/$mode/$file"
rmdir "$stage.pkg"
ls -l "$out/$mode/$file"
