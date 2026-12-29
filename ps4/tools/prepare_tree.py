#!/usr/bin/env python3
"""Mirror the generated code (codegen/generated/default/) for the PS4 build (from mp3-nx's tools/prepare_tree.py).

The generated files include "fs_pch.h" with quotes, which always finds the copy next to the includer first. So the
PS4 build compiles a mirror of the tree made of symlinks, where only the PCH is replaced by the PS4 one
(make_ps4_pch.py).

Usage: prepare_tree.py <generated/default> <out_dir> [PCH script, default make_ps4_pch.py] [PCH name, fs_pch.h] [TABLE_BASE]
"""
import os
import subprocess
import sys
from pathlib import Path

src = Path(sys.argv[1]).resolve()
out = Path(sys.argv[2]).resolve()
here = Path(__file__).resolve().parent
pch_tool = Path(sys.argv[3]) if len(sys.argv) > 3 else here / "make_ps4_pch.py"
PCH = sys.argv[4] if len(sys.argv) > 4 else "fs_pch.h"

n = 0
for root, dirs, files in os.walk(src):
    rel = Path(root).relative_to(src)
    (out / rel).mkdir(parents=True, exist_ok=True)
    for f in files:
        if rel == Path(".") and f == PCH:
            continue
        link = out / rel / f
        target = Path(root) / f
        if link.is_symlink() or link.exists():
            if link.is_symlink() and Path(os.readlink(link)) == target:
                continue
            link.unlink()
        link.symlink_to(target)
        n += 1
subprocess.check_call([sys.executable, "-I", str(pch_tool), str(src / PCH), str(out / PCH), *sys.argv[5:6]])
print(f"{n} links in {out}")
