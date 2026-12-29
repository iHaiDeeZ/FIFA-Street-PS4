#!/usr/bin/env bash
# Tests how the SDK spreads the game's threads over the PS4's cores (balance_test.cpp).
#   run.sh [XTHREAD_CPP]   default: the SDK copy in $FS_WORK; exit code 1 = the main thread keeps moving or a core is empty
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); work=${FS_WORK:-$HOME/fs-build}
src=${1:-$work/sdk/src/system/xthread.cpp}
dir=$(mktemp -d "$work/balance.XXXXXX"); trap 'rm -rf "$dir"' EXIT
{
    sed -n '/^struct CoreBalanceState {/,/^}$/p' "$src"
    sed -n '/^struct PacedSleep {/,/^}$/p' "$src"
    sed -n '/^void BalanceGameCores() {/,/^}$/p' "$src"
} > "$dir/cut.inc"
inc=$(dirname "$(find "$work/sdk/thirdparty" -path '*include/spdlog/spdlog.h' | head -1)")/..
fmt=$(dirname "$(find "$work/sdk/thirdparty" -path '*include/fmt/format.h' | head -1)")/..
clang++-21 -std=c++20 -O1 -DFMT_HEADER_ONLY -DSPDLOG_FMT_EXTERNAL -I"$dir" -I"$inc" -I"$fmt" "$here/balance_test.cpp" -o "$dir/t" -pthread
"$dir/t"
