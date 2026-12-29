#!/usr/bin/env python3
"""patch_sound_ring.py FILES: how many finished blocks of sound the game keeps ahead of XAudio.

EA's audio output (sub_8329CF70) makes a ring of 3 blocks of 5.33 ms: `li r23,3` ... `stw r23,220(r31)`. Everything else
(the memory, the descriptors, the loop that fills it) goes by that field. 16 ms ahead is
little when a thread comes late on the PS4 (it is not what made v00.06 crackle: see patch_sound_math.py). This stores the
number the port asks for instead:
fs_sound_blocks_ahead() in ps4/guest_threads.cpp (extern "C": so is the function around the call).
"""
import re
import sys

CALL = "{ extern uint32_t fs_sound_blocks_ahead(); REX_STORE_U32_B(%s, 220, fs_sound_blocks_ahead()); }"
found = done = 0
for path in sys.argv[1:]:
    text = open(path, encoding="utf-8").read()
    if "sub_8329CF70" not in text or "// stw r23,220(r31)" not in text:
        continue
    new, n = re.subn(r"(\t// stw r23,220\(r31\)\n\t)REX_STORE_U32_B\(((?:L_|ctx\.)r31\.u32), 220, (?:L_|ctx\.)r23\.u32\);",
                     lambda m: m[1] + CALL % m[2], text)
    done += text.count("fs_sound_blocks_ahead()); }")
    found += n
    if n:
        open(path, "w", encoding="utf-8", newline="").write(new)
if found + done != 1:
    sys.exit(f"patch_sound_ring: the store of the ring's size was found {found + done} times, not once")
print(f"patch_sound_ring: patched {found}" + (" (was there already)" if done else ""))
