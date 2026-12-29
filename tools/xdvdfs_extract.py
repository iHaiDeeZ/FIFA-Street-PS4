#!/usr/bin/env python3
"""List or extract an Xbox 360 disc image (XDVDFS). Usage: xdvdfs_extract.py IMAGE [OUTDIR]"""
import os
import struct
import sys

SECTOR = 2048
MAGIC = b"MICROSOFT*XBOX*MEDIA"
PARTITIONS = (0xFD90000, 0x2080000, 0x18300000, 0)


def find_partition(f):
    for base in PARTITIONS:
        f.seek(base + 32 * SECTOR)
        if f.read(20) == MAGIC:
            sector, size = struct.unpack("<II", f.read(8))
            return base, sector, size
    raise SystemExit("no XDVDFS volume in this image")


def walk(f, base, sector, size, prefix=""):
    f.seek(base + sector * SECTOR)
    table = f.read(size)
    pending, seen = [0], set()
    while pending:
        offset = pending.pop()
        if offset in seen or offset + 14 > len(table):
            continue
        seen.add(offset)
        left, right, start, length, attributes, name_length = struct.unpack_from("<HHIIBB", table, offset)
        if left == 0xFFFF:
            continue
        name = table[offset + 14:offset + 14 + name_length].decode("latin-1")
        if name in ("", ".", "..") or "/" in name or "\\" in name:
            raise SystemExit(f"unsafe name in the image: {name!r}")
        if left:
            pending.append(left * 4)
        if right:
            pending.append(right * 4)
        if attributes & 0x10:
            if length:
                yield from walk(f, base, start, length, prefix + name + "/")
        else:
            yield prefix + name, base + start * SECTOR, length


def main():
    image = sys.argv[1]
    out = sys.argv[2] if len(sys.argv) > 2 else None
    with open(image, "rb") as f:
        base, sector, size = find_partition(f)
        files = sorted(walk(f, base, sector, size), key=lambda e: e[1])
        for name, offset, length in files:
            if out is None:
                print(f"{length:>12} {name}")
                continue
            path = os.path.join(out, *name.split("/"))
            if os.path.isfile(path) and os.path.getsize(path) == length:
                continue
            os.makedirs(os.path.dirname(path), exist_ok=True)
            f.seek(offset)
            with open(path + ".part", "wb") as o:
                left = length
                while left:
                    chunk = f.read(min(left, 16 << 20))
                    if not chunk:
                        raise SystemExit(f"image ends inside {name}")
                    o.write(chunk)
                    left -= len(chunk)
            os.replace(path + ".part", path)
        print(f"{len(files)} files, {sum(e[2] for e in files)} bytes")


main()
