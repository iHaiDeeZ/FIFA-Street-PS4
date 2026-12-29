# Credits and licences

This repository holds the port's own code, build scripts, and patches to other projects.

| Part | Where | Licence |
|---|---|---|
| This port: the app, the quick menu, the hooks, the build and test scripts, the pictures drawn by `tools/make_art.py` | `ps4/`, `tools/`, `docs/` | GPL-3.0 (`LICENSE`) |
| The quick menu and achievements, from [Gears-of-War-2-PS4](https://github.com/iHaiDeeZ/Gears-of-War-2-PS4) and the ports before it | `ps4/quick_menu.*`, `ps4/achievements.*` | GPL-3.0 |
| The code generation passes of [mp3-nx](https://github.com/VasilkovND/mp3-nx) and [gears2-nx](https://github.com/VasilkovND/gears2-nx) (VasilkovND), with the PS4 passes of [MP3-PS4](https://github.com/iHaiDeeZ/MP3-PS4), [MGR-PS4](https://github.com/iHaiDeeZ/MGR-PS4) and Gears-of-War-2-PS4 | `ps4/tools/` | GPL-3.0 |
| `patch_switch_traps.py`, adapted from [gears-judgement-recomp](https://github.com/OverkillLabs3/gears-judgement-recomp) (its contributors) | `ps4/tools/` | BSD-3-Clause (`ps4/tools/THIRD_PARTY_NOTICES.md`) |
| [AMD FidelityFX](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK): optical flow and frame interpolation, as [FF-Resonance-PS4](https://github.com/iHaiDeeZ/FF-Resonance-PS4) adapted them | `ps4/framegen/` | MIT (`ps4/framegen/frame_interpolation/LICENSE-FidelityFX.txt`) |
| [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk) v0.10.0 (Tom Clay), with portions from [Xenia](https://xenia.jp) (Ben Vanik and the Xenia contributors), as [rexglue-sdk-nx](https://github.com/nx-mod/rexglue-sdk-nx) (nx-mod) and the PS4 ports before this one changed it | fetched by Gears-of-War-2-PS4's scripts; the changes for this game are in `patches/` | BSD-3-Clause |
| [Lato](https://www.latofonts.com) (Łukasz Dziedzic) | `ps4/fonts/` | SIL Open Font License 1.1 (`ps4/LICENSE-Lato.txt`) |
| [FFmpeg](https://ffmpeg.org) (the XMA decoder), [libmspack](https://www.cabextract.org.uk/libmspack/), Dear ImGui, fmt, spdlog and the SDK's other libraries | fetched with the SDK | their own licences, listed in the SDK's `THIRD_PARTY_NOTICES.md` |
| [ps4-kit](https://github.com/iHaiDeeZ/ps4-kit) (iHaiDeeZ): toolchain setup, runtime, swapchain, crash log, profiler, packaging | linked at build time | MIT |
| [Mesa](https://mesa3d.org) RADV | built by ps4-kit | MIT |
| [OpenOrbis](https://github.com/OpenOrbis) toolchain ([PacBrew](https://github.com/PacBrew)) | build host | GPL-3.0 (tools), the C library under its own licences |

The game itself (code, art, sound, text) belongs to its owners. Nothing from it is in this repository: the build reads
your own disc on your own machine. `ps4/functions-*.toml`, the hooks and the passes only name addresses in it. The
banner and the plain icon are original art.
