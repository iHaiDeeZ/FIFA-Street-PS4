<p align="center">
  <img src="docs/images/banner.png" alt="FIFA Street, Xbox 360 recomp for PS4" width="100%">
</p>

<p align="center">
  <a href="https://github.com/iHaiDeeZ/FIFA-Street-PS4/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/iHaiDeeZ/FIFA-Street-PS4?label=release&color=7fb800"></a>
  <img alt="PS4 homebrew" src="https://img.shields.io/badge/PS4-homebrew-1f5fd6">
  <img alt="Xbox 360 recomp" src="https://img.shields.io/badge/Xbox%20360-static%20recomp-107c10">
  <img alt="Vulkan on Mesa RADV" src="https://img.shields.io/badge/Vulkan-Mesa%20RADV-d64545">
  <a href="LICENSE"><img alt="GPL-3.0" src="https://img.shields.io/badge/license-GPL--3.0-c4c6cc"></a>
  <a href="https://discord.gg/fqjMs9gDJh"><img alt="Discord" src="https://img.shields.io/badge/Discord-join-5865f2?logo=discord&logoColor=white"></a>
</p>

<h3 align="center">FIFA Street (2012), recompiled to run natively on the PS4.</h3>

<p align="center">
  <a href="#getting-started"><b>🛠 Build it yourself</b></a> ·
  <a href="#getting-started">Getting started</a> ·
  <a href="#controls">Controls</a> ·
  <a href="#the-quick-menu">Quick menu</a> ·
  <a href="#faq">FAQ</a> ·
  <a href="https://discord.gg/fqjMs9gDJh">Discord</a> ·
  <a href="CREDITS.md">Credits</a>
</p>

---

## Overview

This port brings the Xbox 360 version of **FIFA Street** (EA Sports, 2012, Europe) to jailbroken PS4 consoles. There's
no CPU emulator: [ReXGlue](https://github.com/rexglue/rexglue-sdk) turns the game's PowerPC code into C++ on your PC,
and that code is compiled for the PS4's Jaguar CPU. The game's Xbox 360 GPU commands are drawn by the SDK's Xenos layer
(derived from [Xenia](https://xenia.jp)) on **Vulkan**, through Mesa's RADV driver adapted to the PS4's GPU.

It installs as an app on the home screen, shows PlayStation buttons and plays with a DualShock 4. **L3 + R3** opens a
quick menu with the settings.

**You bring your own game.** Nothing from the game is in this repository: no game code, art or sound, and no packages.
The package you build holds code made from your game, so it's for your own console only.

## Highlights

**The game, natively**
- All three of its programs (the launcher, the game and the competition engine) recompiled ahead of time and built for
  the PS4's Jaguar cores: no interpreter, no JIT.
- **60 frames a second in matches** on a PS4 Pro; menus and cutscenes run at the game's own 30.
- **PlayStation buttons** in the menus, tips and trick list, and a DualShock 4 where the game shows a controller. You
  can switch back to the Xbox symbols.
- **Up to 4 local players**, each controller signed in as its own PS4 user.
- **Achievements**: the quick menu lists them, and a pop-up shows each unlock.

**Picture**
- **Frame generation** (off by default): AMD FSR 3's optical flow and frame interpolation put a generated frame between
  each two of the game's.
- AMD FSR 1 upscaling and sharpening, FXAA and v-sync.
- New GPU pipelines are compiled on worker threads while the game goes on, and kept for the next start.

**Sound**
- **The crackle in matches, fixed at its cause (v00.07).** Mixing the sound took nearly all of the time there was for
  it. The mixer's effects now do the same work in single precision and with vector maths:
  [how that works](docs/DEVELOPMENT.md#sound).

## Status

| | |
|---|---|
| Boots, menus, matches | yes |
| Frame rate | 60 in matches, 30 in menus and cutscenes (PS4 Pro, Boost Mode, v00.06) |
| Sound | v00.07: no sound missing in a match on a PS4 Pro, where v00.06 lost up to 1 block in 10. That was a short session (about 40 seconds of play); longer play isn't tested yet |
| Two to four players | built, not tested on a PS4 yet |
| Frame generation | tested with test pictures on a PC, not measured on a PS4 yet |
| Online | not tested |
| Base PS4 | not tested |
| Tested on | a PS4 Pro on firmware 14.00 with GoldHEN |

## Getting started

**You need:** a jailbroken PS4 with **GoldHEN** and an FTP connection to it; a PC with **WSL 2** (Ubuntu, 16 GB of RAM,
about 30 GB free); and your **own** copy of **FIFA Street** for Xbox 360: a disc image you made from your disc.

It has to be the **European** release (English, French, German, Spanish, Italian): `default.xex` with SHA-256
`f4902ab0a2515ca64675544852a0263ba429863dad13dc19b7c2d989c97aa2b1`. The build checks this and the game's two other
programs, and stops if yours differ.

> **Note:** this port shares its base with two others. [ps4-kit](https://github.com/iHaiDeeZ/ps4-kit) has the
> toolchain, Mesa for the PS4 and the packaging;
> [Gears-of-War-2-PS4](https://github.com/iHaiDeeZ/Gears-of-War-2-PS4) has the scripts that fetch the ReXGlue SDK with
> its PS4 layer. You don't need that game.

### Building the package

1. Install the host tools in WSL (clang 21 from [apt.llvm.org](https://apt.llvm.org) if your Ubuntu doesn't have it):

   ```bash
   sudo apt install clang-21 lld-21 cmake ninja-build git rsync curl patch python3 python3-numpy python3-pil
   ```

2. Get and set up **ps4-kit** in `~/ps4-kit`, as its README says.

3. Fetch the SDK and the code generator's sources:

   ```bash
   git clone https://github.com/iHaiDeeZ/Gears-of-War-2-PS4
   bash Gears-of-War-2-PS4/scripts/clone-gow2.sh
   bash Gears-of-War-2-PS4/scripts/build-gow2.sh host
   ```

4. Get this repository and extract your disc next to it, into `disc`:

   ```bash
   git clone https://github.com/iHaiDeeZ/FIFA-Street-PS4
   python3 FIFA-Street-PS4/tools/xdvdfs_extract.py "<your disc image>.iso" disc
   cd FIFA-Street-PS4
   ```

5. Build:

   ```bash
   bash ps4/host.sh          # the code generator with this port's changes
   bash ps4/sdk.sh           # the SDK copy with this port's changes
   bash ps4/codegen.sh       # the game's three programs to C++
   bash ps4/build.sh
   bash ps4/package.sh app   # or: full, with your game inside
   ```

   The package is in `out/app/`. For your own icon, put a picture in `art/cover.webp` first; without one, a plain icon
   is drawn.

### Installing it

1. Copy your game's files to the PS4, once (it checks each file):

   ```bash
   python3 tools/upload_game.py ../disc <your PS4's IP address>
   ```

   They go to `/data/FIFAStreet/game/`, with `default.xex` directly inside. A `full` package has them inside already.
2. Copy the package to `/data/pkg/` and install it with GoldHEN's **Package Installer**.
3. Start **FIFA Street** from the home screen.

**Updating:** install the newer package on top of the old one. The game's files, your settings and saves stay.

## Controls

The game's own controls, with each Xbox 360 button at its place on the DualShock 4:

| DualShock 4 | Xbox 360 |
|---|---|
| Cross / Circle / Square / Triangle | A / B / X / Y |
| L1 / R1 | LB / RB |
| L2 / R2 | LT / RT |
| Left / right stick, L3 / R3 | Left / right stick and their buttons |
| D-pad | D-pad |
| OPTIONS | START |
| Touchpad click | BACK |
| **L3 + R3** | The quick menu |

## The quick menu

**L3 + R3** opens and closes it. L1 / R1 switch tabs, the D-pad moves and changes, Circle closes and saves. Rows marked
*next start* apply when you start the game again.

| Tab | Row | What it does |
|---|---|---|
| Game | Upscaling, FSR 1 sharpness | Bilinear or AMD FSR 1, and how sharp FSR 1 makes the picture |
| | Local players *(next start)* | Up to 4 (the default), each with a PS4 user of their own; a guest will do. With 1, every controller moves the same player |
| | Button symbols | PlayStation (the default) or the original Xbox ones |
| | Sound buffer *(next start)* | How far ahead the game mixes its sound: 64 ms (the default), 43 ms or its own 16 ms. Shorter means less delay |
| | Anti-aliasing | Off or FXAA |
| | VSync | On by default, and always on with frame generation |
| | Frame generation | Off (the default) or on |
| | Motion detail | How closely frame generation looks for movement. Low takes less GPU time |
| | New shaders *(next start)* | Draw when ready (smooth), or wait for them (hitches) |
| | Frame pacing | Flip when ready, or wait for the 60 Hz tick |
| | GPU shortcuts, Repeat-draw shortcut | Speed-ups in the GPU layer, to switch off when a picture looks wrong |
| Overlay | Frame counter, Position | Off, FPS or detailed, and its corner |
| Diagnostics | Record a CPU profile, Profile slow gameplay | Records what every thread does for 8 seconds, now or at the first slow stretch |
| | While the game waits | Free the core (fast), or keep it busy |
| | Speed and sound log | Every 10 seconds, a line about each frame's spare time and the sound |
| | Long-wait log | Which game threads have waited 2 seconds or more: what to send when the game stops |
| | Frame generation view | Shows what frame generation worked out |
| Achievements | | The game's achievements, and *Unlock pop-ups* |
| About | | The version, the console and the CPU's speed |

## Your files

Everything is in **`/data/FIFAStreet/`** on the PS4: `game/` (your game), `fifa.toml` (the settings), `logs/`,
`profiles/`, `cache/` (compiled shaders) and your saves.

## FAQ

**Where's the package?**
There's none to download. It would hold EA's code, recompiled, so you build it from your own disc.

**Does the North American version work?**
Not with this build. The function lists and hooks are made for the European one.

**Why does it look a little blurry on my TV?**
The game draws at 1280x720. *Upscaling: AMD FSR 1* in the quick menu makes it sharper.

**The sound still crackles.**
Check that you have v00.07 or newer, and set *Sound buffer* to 64 ms. If it still does, turn on *Speed and sound log*,
play a match and send the newest file from `/data/FIFAStreet/logs/`.

**Should I turn frame generation on?**
Matches already run at 60, and it rests there. It's for the parts that run at 30; fast movement can smear.

## Good to know

- The tutorial videos and their voice still name Xbox buttons: they're films on the disc.
- "Press OPTIONS" and "PS4" are in all five languages; triggers and sticks are only renamed in English.
- On a PS4 Pro, use Boost Mode.
- Save in the game; there are no save states.

## Community

Join the **[Discord](https://discord.gg/fqjMs9gDJh)** for help, reports and news.

## Thanks

- **[ReXGlue](https://github.com/rexglue/rexglue-sdk)** by Tom Clay, with portions from **[Xenia](https://xenia.jp)**:
  the static recompiler and the Xbox 360 runtime, and **[rexglue-sdk-nx](https://github.com/nx-mod/rexglue-sdk-nx)**
- **[VasilkovND](https://github.com/VasilkovND/mp3-nx)**: the code generation passes of mp3-nx and gears2-nx
- **[gears-judgement-recomp](https://github.com/OverkillLabs3/gears-judgement-recomp)**: the jump table fixes
- **[AMD FidelityFX](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK)**: optical flow, frame interpolation
  and FSR 1
- **[Mesa](https://mesa3d.org)**: the RADV Vulkan driver that draws every frame
- **[Lato](https://www.latofonts.com)** by Łukasz Dziedzic: the quick menu's font
- **[OpenOrbis](https://github.com/OpenOrbis)** and **[PacBrew](https://github.com/PacBrew)**: the PS4 toolchains
- **GoldHEN**: the homebrew enabler the package runs under

Everyone involved, with licences, is listed in **[CREDITS.md](CREDITS.md)**. How the port works:
**[docs/DEVELOPMENT.md](docs/DEVELOPMENT.md)**.

## License and disclaimer

This repository is released under the **GNU GPL v3**. See [LICENSE](LICENSE). Parts from other projects keep their own
licences; see [CREDITS.md](CREDITS.md).

This is a fan-made project with no ties to Electronic Arts, FIFA, Microsoft, Sony Interactive Entertainment or the
authors of the projects it builds on. FIFA Street belongs to its owners; Xbox 360 is a trademark of Microsoft;
PlayStation and PS4 are trademarks of Sony Interactive Entertainment. Please only play games you own. This project won't
help you find or share game files.
