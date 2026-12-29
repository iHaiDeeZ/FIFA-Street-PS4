#!/usr/bin/env bash
# Builds and runs FIFA Street on Linux without a screen, with Mesa's software Vulkan (tools/host_run/host_main.cpp).
#   run.sh build              SDK copy, configure, compile
#   run.sh start SECONDS      starts the game, stops it after SECONDS; log and pictures in $FS_WORK/host-run
#   run.sh set NAME VALUE     changes a setting of the running game
#   run.sh press BUTTONS [S]  holds XInput button bits (hexadecimal; START 10, A 1000, B 2000, DOWN 2) for S seconds
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
work=${FS_WORK:-$HOME/fs-build}
run=$work/host-run
case ${1:-} in
build)
    [ -d "$work/sdk-host" ] || python3 -I "$here/make_sdk.py" "$work/sdk" "$work/sdk-host"
    mkdir -p "$work/buttons"
    python3 -I "$here/../ps4_buttons/make.py" "${FS_GAME:-$work/game}" "$work/buttons/buttons.bin"
    cmake -S "$here" -B "$work/build-host" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-21 \
        -DCMAKE_CXX_COMPILER=clang++-21 -DREXSDK_DIR="$work/sdk-host" -DFS_GENERATED="$work/codegen/generated" \
        -DFS_BUTTONS="$work/buttons" \
        -DREXGLUE_SDL_HEADLESS=ON -DREXGLUE_BUILD_HOST_TOOLS=OFF -DREXGLUE_USE_VULKAN=ON -DREXGLUE_ENABLE_TRACY=OFF \
        -DREXGLUE_BUILD_TESTS=OFF -DREXGLUE_ENABLE_FIDELITYFX=OFF > "$work/logs/host-configure.log"
    ninja -C "$work/build-host" -k 0 -j"${FS_JOBS:-12}" fifastreet_host
    ;;
start)
    mkdir -p "$run/shots" "$run/data"
    rm -f "$run"/shots/*.ppm "$run/data/logs"/*.log
    echo "0 0 0" > "$run/pad.txt"
    export HOST_GAME=${FS_GAME:-$work/game} HOST_DATA=$run/data HOST_SHOTS=$run/shots HOST_PAD=$run/pad.txt HOST_CVARS=$run/cvars.txt
    : > "$run/cvars.txt"
    export LD_LIBRARY_PATH=$work/sdk-host/out/linux-amd64
    export SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json
    export VK_DRIVER_FILES=$VK_ICD_FILENAMES XDG_RUNTIME_DIR=${XDG_RUNTIME_DIR:-/tmp}
    ulimit -c 0
    shift; seconds=${1:-60}; shift || true
    timeout -s KILL "$seconds" ${FS_WRAP:-} "$work/build-host/fifastreet_host" "$@" > "$run/output.log" 2>&1 || echo "ended with $?"
    ;;
press)
    echo "$2 ${4:-0} ${5:-0}" > "$run/pad.txt"; sleep "${3:-0.4}"; echo "0 0 0" > "$run/pad.txt"
    ;;
set)  # set NAME VALUE: a setting of the running game
    echo "$2 $3" > "$run/cvars.txt"
    ;;
*) sed -n 2,7p "$0"; exit 2 ;;
esac
