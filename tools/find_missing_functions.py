#!/usr/bin/env python3
"""Find guest code addresses a module may call through a pointer that the recompiler did not register.

An unregistered target ends the game at run time, and the generator misses short thunks that only data points at.
Two sources are read from the module's image dump (REX_DUMP_IMAGE):
  - words in the data that hold a code address (vtables, callback tables);
  - addresses built in the code by lis + addi into a register.
Each address is then compared with the code the generator did emit:
  - never emitted, and the instruction before it ends a function: a missed function, written to OUT.toml;
  - inside an emitted function but not one of its labels: listed only, usually data that looks like an address.
Usage: find_missing_functions.py IMAGE GENERATED_DIR OUT.toml
"""
import glob
import re
import struct
import sys

image_path, generated, out_path = sys.argv[1:4]
image = open(image_path, "rb").read()
header = open(glob.glob(f"{generated}/*_pch.h")[0]).read()
value = lambda name: int(re.search(rf"define {name} (0x[0-9A-Fa-f]+)", header).group(1), 16)
base, code, size = value("REX_IMAGE_BASE"), value("REX_CODE_BASE"), value("REX_CODE_SIZE")
known, labels, emitted = set(), set(), set()
for path in glob.glob(f"{generated}/*.cpp"):
    if "register" in path:
        known.update(int(a, 16) for a in re.findall(r"SetFunction\((0x[0-9A-Fa-f]+)", open(path).read()))
        continue
    at = None
    for line in open(path):
        # One "// mnemonic operands" comment per guest instruction, in order from the function or label address.
        if line.startswith("\t// ") and at is not None:
            emitted.add(at)
            at += 4
        elif line.startswith("loc_"):
            at = int(line[4:12], 16)
            labels.add(at)
        elif line.startswith("DEFINE_REX_FUNC("):
            match = re.search(r"_([0-9A-F]{8})\)", line)
            at = int(match.group(1), 16) if match else None
words = struct.unpack(f">{len(image) // 4}I", image[:len(image) // 4 * 4])
first, last = (code - base) // 4, (code - base + size) // 4


def ends_function(w):
    if w in (0, 0x60000000, 0x4E800020, 0x4E800420):  # padding, nop, blr, bctr
        return True
    return (w >> 26) == 18 and not w & 1  # b


def plausible(address):
    index = (address - base) // 4
    word = words[index]
    # Not an instruction, or a table of code addresses placed after its bctr.
    if word == 0 or (word >> 26) in (0, 1, 5, 6, 9, 22, 56, 57, 61) or code <= word < code + size:
        return False
    return ends_function(words[index - 1]) or code <= words[index - 1] < code + size


candidates = {}
for index, word in enumerate(words):
    if (index < first or index >= last) and not word & 3 and code <= word < code + size:
        candidates.setdefault(word, "data")
high = {}
for index in range(first, last):
    word = words[index]
    op, rd, ra, imm = word >> 26, word >> 21 & 31, word >> 16 & 31, word & 0xFFFF
    if op == 15 and ra == 0:
        high[rd] = (imm << 16, index)
    elif op == 14 and ra in high and index - high[ra][1] <= 24:
        address = (high[ra][0] + (imm ^ 0x8000) - 0x8000) & 0xFFFFFFFF
        if not address & 3 and code <= address < code + size:
            candidates.setdefault(address, "code")
    if word in (0x4E800020, 0x4E800420):
        high.clear()
unknown = sorted(a for a in candidates if a not in known and a not in labels)
missed = [a for a in unknown if a not in emitted and plausible(a)]
inside = [a for a in unknown if a in emitted]
other = [a for a in unknown if a not in emitted and not plausible(a)]
print(f"{len(known)} registered, {len(emitted)} instructions emitted of {last - first} words; {len(unknown)} unknown "
      f"targets: {len(missed)} missed functions, {len(inside)} inside a function, {len(other)} not code")
show = lambda a: f"  {a:08X} ({candidates[a]}): " + " ".join(f"{words[(a - base) // 4 + k]:08X}" for k in range(-1, 6))
for name, group in (("missed", missed), ("inside", inside), ("not code", other)):
    print(f"{name}:")
    for a in group[:: max(1, len(group) // 8)]:
        print(show(a))
with open(out_path, "w", newline="\n") as f:
    f.write("".join(f"0x{a:08X} = {{}}\n" for a in missed))
