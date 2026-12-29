#!/usr/bin/env python3
"""Print the header fields of Xbox 360 XEX files. Usage: xex_info.py FILE..."""
import struct
import sys

KEYS = {0x10100: "entry_point", 0x10201: "image_base", 0x18002: "checksum/timestamp", 0x40006: "execution_info",
        0x183FF: "bounding_path/pe_name", 0x3FF: "file_format", 0x103FF: "import_libraries", 0x20200: "stack_size",
        0x20401: "heap_size", 0x30000: "system_flags"}

for path in sys.argv[1:]:
    data = open(path, "rb").read()
    magic, flags, pe_offset, _, security, count = struct.unpack_from(">4sIIIII", data, 0)
    print(f"{path}\n  magic {magic} module_flags {flags:#x} pe_offset {pe_offset:#x}")
    image_size = struct.unpack_from(">I", data, security + 4)[0]
    load_address = struct.unpack_from(">I", data, security + 0x110)[0]
    print(f"  image {load_address:#010x}-{load_address + image_size:#010x} ({image_size:#x})")
    for i in range(count):
        key, value = struct.unpack_from(">II", data, 24 + i * 8)
        name = KEYS.get(key)
        if key == 0x40006:
            media, version, base_version, title = struct.unpack_from(">IIII", data, value)
            v = lambda x: f"{x >> 28}.{x >> 24 & 15}.{x >> 8 & 0xFFFF}.{x & 255}"
            print(f"  title {title:08X} media {media:08X} version {v(version)} base {v(base_version)}")
        elif key == 0x183FF:
            size = struct.unpack_from(">I", data, value)[0]
            print("  pe name", data[value + 4:value + size].rstrip(b"\0"))
        elif key == 0x3FF:
            size, enc, comp = struct.unpack_from(">IHH", data, value)
            print(f"  encryption {enc} compression {comp}")
        elif key == 0x103FF:
            size, strings, libs = struct.unpack_from(">III", data, value)
            print("  imports", [s.decode() for s in data[value + 12:value + 12 + strings].split(b"\0") if s])
        elif name:
            print(f"  {name} {value:#x}")
        else:
            print(f"  key {key:#x} = {value:#x}")
