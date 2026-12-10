#!/usr/bin/env bash
# Eternal Sonata Reprise PS5 port - configures and builds the game as a native
# PS5 title, with the ReXGlue SDK built from source in the same tree.
#
#   run through ../build.sh game, or directly:
#   wsl -u root -e bash "/mnt/<drive>/<project root>/port/build-game.sh" [configure|build|all] [ninja targets...]
#
# Needs ../setup.sh once (it builds RADV, the title tooling and the host
# rexglue tool) and assets/default.xex. The first run
# generates the recompiled game from default.xex (codegen) into generated/.
set -euo pipefail
export LLVM_CONFIG=${LLVM_CONFIG:-/usr/bin/llvm-config-18}
source "$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)/tools/mount-es.sh"

es="$HOME/es"
game="$es/EternalSonataReprise"
build="$es/port/out/game"
# The game's version, shown in game and also the SDK's here. Upstream reads it
# from its v1.4.0 tag, which a copy of this tree without that history lacks.
version=${ES_VERSION_NAME:-1.4.0}
step=${1:-all}
shift || true

# Codegen: rexglue turns default.xex into generated/, which CMake includes. It
# runs again when the manifest, its config or the xex is newer than its stamp.
rexglue="$es/rexglue-sdk/out/linux-amd64/rexglue"
[[ -x $rexglue ]] || { echo "missing $rexglue: run build.sh setup first" >&2; exit 1; }
[[ -f $game/assets/default.xex ]] || { echo "put your default.xex in $game/assets/" >&2; exit 1; }
stamp="$game/generated/codegen.stamp"
if [[ ! -f $game/generated/sources.cmake || ! -f $stamp ]] ||
   [[ -n $(find "$game/eternalsonata_manifest.toml" "$game/config" "$game/assets/default.xex" -newer "$stamp" -print -quit) ]]; then
    # codegen re-stamps sdk_version into the manifest; keep the file as shipped.
    manifest=$(cat "$game/eternalsonata_manifest.toml")
    (cd "$game" && "$rexglue" codegen eternalsonata_manifest.toml)
    printf '%s\n' "$manifest" > "$game/eternalsonata_manifest.toml"
    touch "$stamp"
fi

# Host tools built during configure (Plume's file_to_c) use these; the
# toolchain file sets the PS5 compilers for everything else.
export CC=clang-18 CXX=clang++-18

if [[ $step == configure || $step == all || ! -f $build/build.ninja ]]; then
    cmake -S "$game" -B "$build" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="$es/port/cmake/ps5-title.toolchain.cmake" \
        -DCMAKE_BUILD_TYPE=Release \
        -DREXSDK_DIR="$es/rexglue-sdk" \
        -DREXGLUE_HOST_TOOL="$rexglue" \
        -DREXGLUE_ENABLE_PERF_COUNTERS=OFF \
        -DETERNALSONATA_VERSION_OVERRIDE="$version" \
        -DREXGLUE_VERSION_OVERRIDE="$version" \
        -DPython3_EXECUTABLE=/usr/bin/python3
fi
if [[ $step == build || $step == all ]]; then
    cmake --build "$build" --parallel "$(nproc)" ${1:+--target "$@"}
fi
