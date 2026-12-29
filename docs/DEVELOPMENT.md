# How the port works

For building it, see [Getting started](../README.md#getting-started). The scripts' headers list their settings.

## The parts

The disc has three PowerPC modules, and all three are recompiled: the launcher (`default.xex`), the game
(`fifadllzf.xex.dll`) and the competition engine (`FootballCompEngzf.xex.dll`). `ps4/codegen.sh` checks them against
`ps4/modules.sha256`, turns them into C++ and applies the PS4 passes in `ps4/tools/`; each pass explains itself in its
header.

- **Exports.** The launcher finds the game's entry through the DLL's export table, which the code generator doesn't
  read. v00.01 gave a black screen because of that. `tools/coverage_check.py` now stops the build when an exported
  function wasn't recompiled; the ones only the table points to are in `ps4/functions-*.toml`.
- **The launcher's dispatch table** is moved to `0x8A000000`: its usual place covers the game DLL's image.
- **Threads.** The launcher starts a thread before it has stored what that thread reads. On the Xbox 360 the creator
  wins that race; on the PS4 it sometimes didn't, and v00.04 crashed 3 seconds after the start. New threads now wait
  until their creator first waits (`patches/sdk/0003`), and that one place has a hook of its own
  (`ps4/guest_threads.cpp`).
- **Waiting.** The game's own waits are busy loops that keep a core occupied. Here they sleep, so its other threads
  get the core.

## Sound

The game mixes its sound in blocks of 5.33 ms: one job per block, on one thread, and the mixer waits for it. In a match
with about 60 voices that job took about 5.2 ms on a PS4 Pro, so one block in ten came too late and the sound crackled,
however many blocks were kept in reserve (v00.06 tried 12 instead of 3).

The job was slow because of what the recompiled code did with PowerPC's vector and single-precision instructions: four
library calls for one vector logarithm, a conversion to double and back around nearly every step, and switches of the
floating-point mode. `ps4/tools/patch_sound_math.py` moves the 118 functions of the mixer's effects into a file of their
own, does their steps in single precision and the logarithms four at a time (largest error 3.9e-6).

Measured:

| | v00.06 | v00.07 |
| --- | --- | --- |
| A block in a match, PS4 Pro | about 5.2 ms | 3.1-3.4 ms |
| Empty blocks in 10 seconds of a match (of about 1,876) | 64 to 184 | 0 |
| Difference between the two sounds, on a match's own data | | about -140 dB |

Both are from logs of a PS4 Pro in Boost Mode; the v00.07 one is a short session, about 40 seconds of it in a match. The
difference between the sounds was measured on a PC.

## Frame generation

It is the FF Resonance PS4 port's, after AMD FSR 3.1: the optical flow between two of the game's frames gives the
movement, and each pixel of the generated frame comes from the movement both frames agree on. FF Resonance also uses the
game's own motion vectors and its picture without the interface. FIFA Street gives neither, so fast or hidden movement
can smear, and the interface is recognised only where it stands still. It rests when the game runs above 40 frames a
second or below about 13.

## Button symbols

The game's menus, tips and trick list show PlayStation buttons and a DualShock 4 (`ps4/button_art.cpp`). Start on the
Xbox 360 is Options, Back is a click on the touch pad. `tools/ps4_buttons/make.py` draws the symbols during the build
(Python with numpy and Pillow); the trick pictures are the disc's own PlayStation 3 set, and the screens with lines to a
controller's buttons are its PlayStation 3 ones. The files of the disc are not changed.

"Press START" becomes "Press OPTIONS" and "Xbox 360" becomes "PS4" in every language; "right trigger" and the like only
in English. The voice and the pictures in the tutorial videos, and the texts about Xbox LIVE, stay as they are.

## Testing without a console

- `tools/host_run/run.sh build`, then `start 60`: the same recompiled code on Linux with Mesa's software Vulkan and a
  scripted controller; it saves pictures and a log. `HOST_MIX_COMPARE=12` runs the old and the new sound code on the same
  jobs and compares them (`tools/host_run/sound_compare.cpp`).
- `tools/balance_test/run.sh`: how the SDK spreads the game's threads over the PS4's cores.
- `tools/framegen_test/run.sh` (Git Bash, MinGW and the Vulkan SDK): the frame generation on a PC, with test pictures
  whose in-between frames are known.
- `tools/find_missing_functions.py` finds function pointers the code generator missed.
