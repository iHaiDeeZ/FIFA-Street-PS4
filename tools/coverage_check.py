#!/usr/bin/env python3
"""Two checks that the generated code covers a module, both from the module's own tables rather than from guesses:
  - every address in the DLL's export table must be a registered function (the launcher finds the game this way);
  - every run of non-zero code words that no generated function holds is listed, with what its first words look like.
Usage: coverage_check.py XEX IMAGE GENERATED_DIR [--gaps]
Exit code 1 when an export has no function.
"""
import glob
import re
import struct
import sys

xex_path, image_path, generated = sys.argv[1:4]
xex = open(xex_path, "rb").read()
image = open(image_path, "rb").read()
be32 = lambda b, o: struct.unpack_from(">I", b, o)[0]
header = open(glob.glob(f"{generated}/*_pch.h")[0]).read()
value = lambda name: int(re.search(rf"define {name} (0x[0-9A-Fa-f]+)", header).group(1), 16)
base, code, size = value("REX_IMAGE_BASE"), value("REX_CODE_BASE"), value("REX_CODE_SIZE")

known, emitted = set(), set()
for path in glob.glob(f"{generated}/*.cpp"):
    text = open(path).read()
    if "register" in path:
        known.update(int(a, 16) for a in re.findall(r"SetFunction\((0x[0-9A-Fa-f]+)", text))
        continue
    at = None
    for line in text.splitlines():
        if line.startswith("\t// ") and at is not None:
            emitted.add(at)
            at += 4
        elif line.startswith("loc_"):
            at = int(line[4:12], 16)
        elif line.startswith("DEFINE_REX_FUNC("):
            match = re.search(r"_([0-9A-F]{8})\)", line)
            at = int(match.group(1), 16) if match else None

security = be32(xex, 0x10)
export_table = be32(xex, security + 0x160)
missing = []
if export_table:
    t = export_table - base
    count, first_ordinal = be32(image, t + 0x24), be32(image, t + 0x28)
    export_base = be32(image, t + 0x20) << 16
    print(f"export table {export_table:08X}: {count} exports from ordinal {first_ordinal}, base {export_base:08X}")
    for i in range(count):
        offset = be32(image, t + 0x2C + 4 * i)
        if not offset:
            continue
        address = export_base + offset
        in_code = code <= address < code + size
        state = "ok" if address in known else ("MISSING" if in_code else "data")
        print(f"  ordinal {first_ordinal + i}: {address:08X} {state}")
        if state == "MISSING":
            missing.append(address)
else:
    print("no export table")
entry = None
for i in range(be32(xex, 0x14)):
    key, val = be32(xex, 0x18 + 8 * i), be32(xex, 0x1C + 8 * i)
    if key == 0x10100:
        entry = val
if entry:
    ok = entry in known
    print(f"entry point {entry:08X} {'ok' if ok else 'MISSING'}")
    if not ok:
        missing.append(entry)

gaps, start = [], None
for a in range(code, code + size, 4):
    word = be32(image, a - base)
    # 0 and nop are padding between functions.
    if a in emitted or (start is None and word in (0, 0x60000000)):
        if start is not None:
            gaps.append((start, a))
            start = None
    elif start is None:
        start = a
if start is not None:
    gaps.append((start, code + size))
print(f"code {size} bytes, held by functions {4 * len(emitted)}, {len(gaps)} other runs of {sum(b - a for a, b in gaps)} bytes")
if "--gaps" in sys.argv:
    for a, b in gaps:
        print(f"  {a:08X}-{b:08X} {b - a:6d} " + " ".join(f"{be32(image, x - base):08X}" for x in range(a, min(b, a + 24), 4)))
sys.exit(1 if missing else 0)
