#!/usr/bin/env python3
"""Give the names every recompiled module defines (save/restore helpers, xstart, the image tables and the module's entry
points) a suffix per module, so that the three modules link into one eboot. sub_XXXXXXXX names hold the guest address
and never clash. Run last, after the passes that look for the helpers by name.

Usage: rename_shared.py SUFFIX <generated file>...   (idempotent)
"""
import re
import sys

suffix = sys.argv[1]
NAMES = re.compile(
    r"\b((?:__imp__|rex_inl_|__fast__)?(?:__(?:save|rest)(?:gprlr|fpr|vmx)_\d+|xstart)"
    r"|PPCImageConfig|PPCFuncMappings|ReXModule_Register|ReXModule_GetImageInfo)\b")
changed = 0
for path in sys.argv[2:]:
    text = open(path, encoding="utf-8", errors="surrogateescape").read()
    new = NAMES.sub(rf"\1_{suffix}", text)
    if new != text:
        open(path, "w", encoding="utf-8", errors="surrogateescape", newline="\n").write(new)
        changed += 1
print(f"rename_shared: {changed} files with the suffix _{suffix}")
