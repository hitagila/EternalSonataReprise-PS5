#!/usr/bin/env bash
# Eternal Sonata Reprise PS5 port - one-time toolchain setup in WSL (Ubuntu 24.04).
#
#   run through ../build.sh setup, or directly:
#   wsl -u root -e bash "/mnt/<drive>/<project root>/port/setup.sh"
#
# 1. bind-mounts the project root at ~/es (the payload SDK's tools break on
#    a space in the path; see tools/mount-es.sh)
# 2. installs LLVM/Clang 22 from apt.llvm.org with libclc and the SPIR-V
#    translator (RADV's build-time OpenCL kernels need them; the game needs
#    C++23 and a newer clang than 18), plus meson, mako and glslang
# 3. installs the pinned PS5 payload SDK fork (PS5_Vulkan/.deps/native)
# 4. builds the RADV release archive the title links, the title converter
#    (ps5-native-tool) and the clean-room libc.prx the title ships
# 5. builds the host rexglue tool (codegen) from this tree's SDK, whose
#    templates carry the PS5 changes, into rexglue-sdk/out/linux-amd64
#
# Downloads: Ubuntu and apt.llvm.org packages, meson (pipx), the payload SDK's
# pinned v0.42 toolchain release and zlib 1.3.1 (both checked by sha256 in
# deps), and the zlib wrap RADV's meson build fetches.
set -euo pipefail

source "$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)/tools/mount-es.sh"
deps="$HOME/es/deps"

export DEBIAN_FRONTEND=noninteractive
if ! command -v clang-22 >/dev/null; then
    install -d /etc/apt/keyrings
    wget -qO /etc/apt/keyrings/apt.llvm.org.asc https://apt.llvm.org/llvm-snapshot.gpg.key
    echo "deb [signed-by=/etc/apt/keyrings/apt.llvm.org.asc] http://apt.llvm.org/noble/ llvm-toolchain-noble-22 main" \
        > /etc/apt/sources.list.d/llvm-22.list
    apt-get update
fi
# clang-22 builds the game (C++23). RADV's host-only OpenCL tools (mesa_clc,
# vtn_bindgen2) use LLVM 20: the SPIR-V LLVM translator stops at 20 on noble.
# clang 18 is the PS5 target's compiler (tools/ps5-clang) and the payload
# SDK's LLVM. The X11, Wayland, audio and curl headers are for the host rexglue
# tool: its runtime links SDL3, which the SDK builds with them on Linux.
apt-get install -y clang-22 lld-22 clang-18 lld-18 llvm-18 llvm-18-dev \
    llvm-20-dev clang-20 libclang-20-dev libclang-cpp20-dev libclc-20-dev \
    libllvmspirvlib-20-dev llvm-spirv-20 spirv-tools glslang-tools python3-mako python3-yaml \
    gcc pipx bison flex pkg-config unzip rsync ninja-build cmake git wget python3 \
    libx11-dev libx11-xcb-dev libxcb1-dev libxext-dev libxrandr-dev libxcursor-dev \
    libxfixes-dev libxi-dev libxss-dev libxtst-dev libxkbcommon-dev libwayland-dev \
    wayland-protocols libdecor-0-dev libegl-dev libgl-dev libdrm-dev libgbm-dev \
    libcurl4-openssl-dev libasound2-dev libpulse-dev libudev-dev libdbus-1-dev
pipx install meson || pipx upgrade meson
# LLVM 20 reaches RADV's host tools through tools/llvm20-native.ini only: the
# payload SDK's wrappers take the first llvm-config on PATH and stay on 18.
export PATH="$HOME/.local/bin:$PATH"
# prospero-llvm-config otherwise takes the newest of llvm-config-15..21 (now
# 20, which has no lld here); every PS5 project was validated with clang 18.
export LLVM_CONFIG=/usr/bin/llvm-config-18

cd "$deps/PS5_Vulkan"
bash tools/setup-native-dependencies.sh
clc=.deps/work/radv-clc-build      # a host-tool tree configured against another LLVM starts again
grep -qs "llvm-20" "$clc/meson-info/intro-buildoptions.json" "$clc/meson-logs/meson-log.txt" || rm -rf "$clc"
MESON="$HOME/es/port/tools/meson-llvm20" bash tools/build-radv.sh release
ls -l .deps/native/radv-release/lib/

# The title tooling. ps5-native-tool turns the linked game into a signed PS5
# executable (tools/ps5-title-link uses it). libc.prx is PS5_Vulkan's
# clean-room libc, which the title ships: rebuilt reproducibly from source and
# checked against its recorded digest.
tool=build/host/ps5-native-tool
if [[ ! -x $tool ]]; then
    zlib_root=.deps/native/zlib/root
    mkdir -p "$(dirname "$tool")"
    clang++-18 -std=c++20 -O2 -I "$zlib_root/usr/include" \
        tooling/native/native_app_builder.cpp tooling/native/self_container.cpp \
        tooling/native/elf_object.cpp tooling/native/sce_module_writer.cpp \
        "$zlib_root/usr/lib/libz.a" -o "$tool"
fi
[[ -f runtime/libc.prx ]] || bash tools/rebuild-libc.sh
(cd runtime && sha256sum --check --strict --quiet libc.prx.sha256)

# The host rexglue tool runs codegen (the recompiled game is generated from
# your default.xex). Built from ../rexglue-sdk rather than downloaded, because
# its codegen templates are compiled in and carry the PS5 changes.
host="$HOME/es/port/out/host-tool"
cmake -S "$HOME/es/rexglue-sdk" -B "$host" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER=clang-22 -DCMAKE_CXX_COMPILER=clang++-22 -DCMAKE_CXX_STANDARD=23 \
    -DCMAKE_C_FLAGS=-march=x86-64-v2 -DCMAKE_CXX_FLAGS=-march=x86-64-v2 \
    -DREXGLUE_ENABLE_TRACY=OFF -DREXGLUE_ENABLE_PERF_COUNTERS=OFF
cmake --build "$host" --target rexglue --parallel "$(nproc)"
echo "setup done: now run  bash ~/es/build.sh game"
