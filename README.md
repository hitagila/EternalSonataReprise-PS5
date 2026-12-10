# Eternal Sonata Reprise: native PS5 port

A native PlayStation 5 build of [EternalSonataReprise](https://github.com/birabittoh/EternalSonataReprise),
the static recompilation of the Xbox 360 game. It is for a jailbroken PS5 that runs homebrew through
an ELF loader, and runs as a real PS5 title, PPSA99979, with no Wine and no emulator layer.
Rendering goes through RADV, Mesa's Vulkan driver, built for the console by PS5_Vulkan.

**You must own the game.** This repository holds no game code, data or assets. At build time the
game is recompiled from your own copy of the Xbox 360 PAL `default.xex`. At run time the game data
is read from the console.

## Repository layout

```
build.sh                    builds everything into port/dist/PPSA99979
EternalSonataReprise/       the game project, with the PS5 changes
    ext/                    its libraries (plume, the renderer, carries PS5 changes)
rexglue-sdk/                the ReXGlue runtime SDK, with the PS5 platform port
    thirdparty/             its libraries (FFmpeg and SDL3 carry PS5 changes)
port/                       the PS5 port's own files
    setup.sh                one-time toolchain setup (build.sh setup)
    build-game.sh           codegen and the game build (build.sh game)
    package-game.sh         assembles the title folder (build.sh package)
    cmake/                  the PS5 title toolchain file
    tools/                  compiler and linker wrappers, the clock, path and libc shims
    sce_sys/param.json      the title's ID, name and version
deps/
    PS5_Vulkan/             RADV for the PS5: build scripts, the clean-room libc.prx, the ELF converter
    PS5_PayloadSDK/         the payload SDK fork with the PS5 platform layer
    PS5_Mesa/               the Mesa fork with the PS5 winsys
LICENSE                     GPL-3.0-or-later (this port's license)
LICENSES/                   every component's license texts, by component
```

Everything the build compiles is in this repository as plain files, with no submodules, and only
the files the PS5 build uses are kept. This is the exact source of the published release, and
building it produces that release's `PPSA99979` title. The title's `libc.prx` and art come from
PS5_Vulkan. Each dependency is the upstream project at the exact commit the release was built
with: its `.vendored-revision` file or the [component list](#license) names that commit.

## Building

Builds run as root in WSL (Ubuntu 24.04) on Windows; a plain Ubuntu 24.04 machine works the same way.

1. Clone the repository, or download and extract it:

   ```sh
   git clone https://github.com/hitagila/EternalSonataReprise-PS5.git
   ```

2. Create the folder `EternalSonataReprise/assets/` and put your Xbox 360 PAL `default.xex` in it.

3. Build everything:

   ```sh
   wsl -u root -e bash "/mnt/<drive>/<path to repo>/build.sh"
   ```

   The title folder is `port/dist/PPSA99979`.

   The first run sets up the toolchain: it installs the compilers and libraries the build needs,
   sets up the payload SDK, and builds RADV, the title converter, the clean-room `libc.prx` the
   title ships, and the host `rexglue` tool. Then it runs codegen on your `default.xex`, compiles
   the result and packages the title. `build.sh setup`, `build.sh game` and `build.sh package` run
   one step at a time.

   The scripts bind-mount the repository at `~/es`, because the payload SDK's tools break on spaces
   in paths. Set `ES_ROOT` to use a different root. Setup downloads only toolchain pieces:
   - Ubuntu and apt.llvm.org packages;
   - meson;
   - the payload SDK's v0.42 toolchain release and zlib 1.3.1, both checked against a pinned SHA-256;
   - the zlib wrap that RADV's meson build fetches.

## Installing on the console

1. Copy `PPSA99979` to `/data/homebrew/PPSA99979`.
2. Copy the extracted Xbox 360 PAL game data to `/data/eternalsonata/360-pal`.
3. Launch the title from the home screen. Use with ShadowMountPlus.

## PS5-specific notes

- **Frame pacing.** RADV calls `sceAgcSuspendPoint` after every GPU submission. In this game that call blocked for about 1.5 ms each time, twice a frame, which held the game at 55–58 fps. `port/tools/ps5_clock_wrap.c` wraps the call and runs it on a helper thread, so the GPU still starts promptly and the game holds 60 fps.
- **Clocks.** `clock_gettime` and `gettimeofday` are answered from the TSC instead of a system call (`ps5_clock_wrap.c`).
- **Threads.** The frame thread is pinned to cpu 4, and the SDK's threads stay off that core and its SMT sibling (`rexglue-sdk/src/core/threading_posix.cpp`).
- **Logging.** Writes to the kernel log are queued to a writer thread, so logging never stalls a frame. Warnings and errors are still written at once.

## License

This port is free software under the **GNU General Public License, version 3 or later**: see
[`LICENSE`](LICENSE). That covers this port's own files, `port/` and `build.sh`. The PS5 changes inside the
game, the SDK, plume, FFmpeg and SDL3 are under the license of the component they change. Every
component keeps its own license, listed below. Its license files stay in its folder, and
copies of all of them are in [`LICENSES/`](LICENSES).

The PS5 title (`eboot.bin`) links GPL-3.0-or-later code (PS5_Vulkan and the payload SDK) and
GPL-2.0-or-later code (the binutils PowerPC disassembler in the SDK). It is therefore distributed
as a whole under GPL-3.0-or-later; the MIT, BSD, Zlib, Apache-2.0, BSL and LGPL components
below are compatible with that. recomp-companion states no license upstream.

### The game

Eternal Sonata is © Bandai Namco Entertainment and tri-Crescendo. No part of it is in this
repository. At build time the title is recompiled from your own copy of the game's executable, so
the release's `eboot.bin` contains code derived from the game: use it only with a copy of the game
you own. The game's data is never distributed; you copy it from your own disc.

### Main components

| Component | License | Copyright and notes |
|---|---|---|
| This port (`port/`, `build.sh`) | GPL-3.0-or-later | [`LICENSE`](LICENSE) |
| [EternalSonataReprise](https://github.com/birabittoh/EternalSonataReprise) | MIT | Copyright Marco Andronaco. [`EternalSonataReprise/LICENSE`](EternalSonataReprise/LICENSE) |
| [rexglue-sdk](https://github.com/birabittoh/rexglue-sdk) | BSD-3-Clause | Copyright Tom Clay; portions from [Xenia](https://xenia.jp), copyright Ben Vanik and the Xenia contributors. [`rexglue-sdk/LICENSE`](rexglue-sdk/LICENSE) |
| [PS5_Vulkan](https://github.com/mpereiraesaa/PS5_Vulkan) | GPL-3.0-or-later | Copyright Mihawk-99 and BlackBearReloaded. Includes the clean-room `libc.prx` and the title converter from [ps5-native-app-boilerplate](https://github.com/blackbearreloaded/ps5-native-app-boilerplate). See its `LICENSE` and `NOTICE.md`. |
| [PS5_PayloadSDK](https://github.com/mihawk-99/PS5_PayloadSDK) @ `b83202be` | GPL-3.0-or-later; `include/freebsd` under BSD licenses | Based on [ps5-payload-dev/sdk](https://github.com/ps5-payload-dev/sdk), copyright John Törnblom. |
| [PS5_Mesa](https://github.com/mpereiraesaa/PS5_Mesa) @ `01d70579` | MIT for RADV, ACO and NIR; some other Mesa parts use other licenses | See `deps/PS5_Mesa/docs/license.rst` and `deps/PS5_Mesa/licenses/`. |

### Libraries in `EternalSonataReprise/ext/`

| Library | License |
|---|---|
| [plume](https://github.com/birabittoh/plume) (with PS5 changes) | MIT |
| [KryptonRecomp](https://github.com/birabittoh/KryptonRecomp) | MIT |
| [recomp-companion](https://github.com/birabittoh/recomp-companion) | No license stated upstream; it bundles [QR Code generator](https://www.nayuki.io/page/qr-code-generator-library) (MIT) and stb (public domain or MIT) |
| [VulkanMemoryAllocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator) | MIT |
| [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) | Apache-2.0 or MIT |
| [volk](https://github.com/zeux/volk) | MIT |

### Libraries in `rexglue-sdk/thirdparty/`

| Library | License |
|---|---|
| [FFmpeg](https://ffmpeg.org) (with PS5 changes) | LGPL-2.1-or-later as built here: no GPL or non-free components are enabled |
| [SDL3](https://libsdl.org) (with PS5 changes) | Zlib |
| [libmspack](https://github.com/kyz/libmspack) | LGPL-2.1 |
| PowerPC disassembler (`disasm`, from GNU binutils) | GPL-2.0-or-later |
| [fmt](https://github.com/fmtlib/fmt), [spdlog](https://github.com/gabime/spdlog), [Dear ImGui](https://github.com/ocornut/imgui), [inja](https://github.com/pantor/inja), [toml++](https://github.com/marzer/tomlplusplus), [o1heap](https://github.com/pavel-kirienko/o1heap), [SIMDe](https://github.com/simd-everywhere/simde), [VulkanMemoryAllocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator), [miniz](https://github.com/richgel999/miniz), [RenderDoc API header](https://github.com/baldurk/renderdoc), aes_128, picosha2, DES (`crypto/des`) | MIT |
| [disruptorplus](https://github.com/lewissbaker/disruptorplus) | MIT (upstream; no license file in this copy) |
| [CLI11](https://github.com/CLIUtils/CLI11), [Tracy](https://github.com/wolfpld/tracy) | BSD-3-Clause |
| [xxHash](https://github.com/Cyan4973/xxHash) | BSD-2-Clause |
| [glslang](https://github.com/KhronosGroup/glslang) | BSD-3-Clause and other permissive licenses (see its `LICENSE.txt`) |
| [SPIRV-Tools](https://github.com/KhronosGroup/SPIRV-Tools) | Apache-2.0 |
| [SPIRV-Headers](https://github.com/KhronosGroup/SPIRV-Headers) | MIT (Khronos) |
| [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) | Apache-2.0 or MIT |
| [utfcpp](https://github.com/nemtrif/utfcpp) | BSL-1.0 |
| [tiny-AES-c](https://github.com/kokke/tiny-AES-c) | Unlicense (public domain; upstream) |
| [stb](https://github.com/nothings/stb), Rijndael reference code (`crypto/rijndael-alg-fst.c`) | Public domain (stb: or MIT) |
| SHA-256 (`crypto/sha256.cpp`, Stephan Brumme) | Zlib |
| TinySHA1 (`crypto/TinySHA1.hpp`) | Permissive, as stated in the file |
| `pe` (PE image format header), carried over from Xenia | As stated in the file |
