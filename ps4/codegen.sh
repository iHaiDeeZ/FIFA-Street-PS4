#!/usr/bin/env bash
# Recompiles the disc's three PowerPC modules to C++: the launcher (default.xex), the game (fifadllzf.xex.dll) and the
# competition engine (FootballCompEngzf.xex.dll), then applies the PS4 passes. Work happens in a staging folder; only
# files whose text changed are copied to generated/, so Ninja rebuilds only those.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
work=${FS_WORK:-$HOME/fs-build}
game=${FS_GAME:-"$root/../disc"}
generator=${REXGLUE:-$work/host/out/linux-amd64/rexglue}
compeng=dlc/dlc_FootballCompEng/dlc/FootballCompEng/FootballCompEngzf.xex.dll
tools=$root/ps4/tools
cg=$work/codegen
st=$cg/staging
mkdir -p "$cg/game/$(dirname "$compeng")" "$cg/logs"
(cd "$game" && sha256sum -c "$root/ps4/modules.sha256")
for module in default.xex fifadllzf.xex.dll "$compeng"; do
    cmp -s "$game/$module" "$cg/game/$module" || cp "$game/$module" "$cg/game/$module"
done
rm -rf "$st"
mkdir -p "$st"
ln -s ../game "$st/game"
cd "$st"
for name in launcher game compeng; do cp "$root/ps4/functions-$name.toml" "functions-$name.toml"; done
ulimit -c 0
cat > fs_manifest.toml <<TOML
[project]
name = "fs"
sdk_version = "0.10.0"
game_root = "game"
[entrypoint]
file_path = "game/default.xex"
out_directory_path = "generated/launcher"
includes = ["functions-launcher.toml"]
[[modules]]
file_path = "game/fifadllzf.xex.dll"
guest_path = "fifadllzf.xex.dll"
out_directory_path = "generated/game"
includes = ["functions-game.toml"]
[[modules]]
file_path = "game/$compeng"
guest_path = "$compeng"
out_directory_path = "generated/compeng"
includes = ["functions-compeng.toml"]
TOML
echo "== codegen"
REX_DUMP_IMAGE="$cg/image" "$generator" --force codegen fs_manifest.toml > "$cg/codegen.log" 2>&1 || { tail -40 "$cg/codegen.log"; exit 1; }
grep -E "Codegen summary" "$cg/codegen.log" || true
# The launcher finds the game through the DLL's export table: every export must have its function.
check=$root/tools/coverage_check.py
python3 -I "$check" game/default.xex "$cg/image" generated/launcher > "$cg/logs/coverage-launcher.log" &
python3 -I "$check" game/fifadllzf.xex.dll "$cg/image.fifadllzf_xex" generated/game > "$cg/logs/coverage-game.log" &
python3 -I "$check" "game/$compeng" "$cg/image.FootballCompEngzf_xex" generated/compeng > "$cg/logs/coverage-compeng.log" &
wait
if grep -H -E "MISSING" "$cg"/logs/coverage-*.log; then echo "add these to functions-*.toml"; exit 1; fi
grep -c -E "ordinal .* ok$" "$cg/logs/coverage-game.log" | sed 's/^/game DLL exports with a function: /'

# The PS4 passes, in the Gears of War 2 port's order (see each script's header):
#   patch_switch_traps   under-counted jump tables and unknown targets dispatch through the function table
#   patch_vmx_exact      vmaddfp/vnmsubfp as macros; ps4_unfused_fma: no software fma on the Jaguar
#   patch_stack_access   guest stack accesses without volatile
#   patch_inline_calls   same-file calls reach the body; register save/restore helpers inline
#   patch_local_regs     guest registers in host locals (LOCALREGS=0 skips it)
#   patch_phys_base      the 0xE0000000 heap's host offset taken from the base register
#   patch_sound_ring     the game's mixer keeps as many blocks ahead as fifa_sound_blocks_ahead says, not 3
#   patch_sound_math     the mixer's effects in single precision, in fs_sound.cpp
#   rename_shared        the names the modules share get a suffix (one eboot)
hooks=("$root/ps4" "$work/sdk/src" "$work/sdk/include")
passes() {
    local name=$1 gen=generated/$1 log=$cg/logs/passes-$1.log
    set -e
    {
        python3 -I "$tools/patch_switch_traps.py" "$gen/*.cpp"
        python3 -I "$tools/patch_vmx_exact.py" "$gen"/fs_recomp.*.cpp
        python3 -I "$tools/ps4_unfused_fma.py" "$gen"/fs_recomp.*.cpp
        python3 -I "$tools/patch_stack_access.py" "$gen"/*.cpp
        python3 -I "$tools/patch_inline_calls.py" "${hooks[@]}" -- "$gen"/fs_recomp.*.cpp
        if [ "${LOCALREGS:-1}" = 1 ]; then
            python3 -I "$tools/patch_local_regs.py" "$gen/fs_inline_helpers.h" "${hooks[@]}" -- "$gen"/fs_recomp.*.cpp
        fi
        python3 -I "$tools/patch_phys_base.py" "$gen"/fs_recomp.*.cpp
        [ "$name" != game ] || python3 -I "$tools/patch_sound_ring.py" "$gen"/fs_recomp.*.cpp
        [ "$name" = launcher ] || python3 -I "$tools/rename_shared.py" "$name" "$gen"/*.cpp "$gen"/*.h
        [ "$name" != game ] || python3 -I "$tools/patch_sound_math.py" "$gen"
    } > "$log" 2>&1
}
echo "== the PS4 passes"
pids=()
for name in launcher compeng game; do passes "$name" & pids+=("$!:$name"); done
for entry in "${pids[@]}"; do
    wait "${entry%%:*}" || { echo "passes failed for ${entry#*:}"; tail -20 "$cg/logs/passes-${entry#*:}.log"; exit 1; }
done
for name in launcher game compeng; do echo "$name: $(grep -E 'patched|patch_local_regs: [0-9]+ functions' "$cg/logs/passes-$name.log" | tr '\n' ';' | cut -c1-330)"; done
left=$( (grep -l -E 'REX_FATAL\("Unresolved|__builtin_trap\(\); // Switch case out of range' generated/*/*.cpp || true) | wc -l)
echo "files with an unresolved branch left: $left"
python3 -I - "$st/generated" "$cg/generated" <<'PY'
import filecmp, os, shutil, sys
new, old = sys.argv[1:]
for module in ("launcher", "game", "compeng"):
    a_dir, b_dir = os.path.join(new, module), os.path.join(old, module)
    os.makedirs(b_dir, exist_ok=True)
    names, changed = set(os.listdir(a_dir)), 0
    for n in sorted(names):
        a, b = os.path.join(a_dir, n), os.path.join(b_dir, n)
        if not os.path.isfile(b) or not filecmp.cmp(a, b, shallow=False):
            shutil.copy2(a, b)
            changed += 1
    for n in set(os.listdir(b_dir)) - names:
        os.remove(os.path.join(b_dir, n))
    print(f"{module}: {changed} of {len(names)} files changed")
PY
rm -rf "$st"
