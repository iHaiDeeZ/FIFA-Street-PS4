#!/usr/bin/env python3
"""mp3-ps4: the guest's fused multiply-adds as REX_FMA (from the MGR port's tools/ps4_unfused_fma.py).

The generator writes PPC's fmadd family (fmadd, fmsub, fnmadd, fnmsub and their single forms) as std::fma. The PS4's
Jaguar has no FMA instruction, so std::fma is libm's software emulation: in the MGR port's first console profile a
third of an audio thread. REX_FMA (tools/make_ps4_pch.py) is a multiply and an add there. For single-precision
operands the result is the fused one (the product of two 24-bit mantissas is exact in a double, so the double add
rounds once, as std::fma does); double-precision operands can differ in the last bit, as on Xenia without FMA.

tools/codegen.sh runs it in its staging folder when PS4=1, before the changed files are copied over generated/.
Idempotent.  Usage: ps4_unfused_fma.py <generated .cpp files>
"""
import sys

files = sites = 0
for path in sys.argv[1:]:
    text = open(path, encoding="utf-8").read()
    n = text.count("std::fma(")
    if not n:
        continue
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text.replace("std::fma(", "REX_FMA("))
    files += 1
    sites += n
print(f"ps4_unfused_fma: {sites} std::fma calls as REX_FMA in {files} files")
