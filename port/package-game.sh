#!/usr/bin/env bash
# Assembles the Eternal Sonata: Reprise PS5 title folder from the game build.
# Output: port/dist/PPSA99979 (upload to /data/homebrew/PPSA99979).
#
# The title is the game's eboot.bin, PS5_Vulkan's clean-room libc.prx (built
# and checked by setup.sh), PS5_Vulkan's title art and sce_sys/param.json.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
build="${1:-$HOME/es/port/out/game}"
pv="$here/../deps/PS5_Vulkan"
title_id=PPSA99979
out="$here/dist/$title_id"

eboot="$(find "$build" -maxdepth 2 -name eboot.bin -newer "$build/build.ninja" | head -1)"
[ -n "$eboot" ] || { echo "no eboot.bin in $build" >&2; exit 1; }
[ -f "$pv/runtime/libc.prx" ] || { echo "no libc.prx: run build.sh setup first" >&2; exit 1; }
(cd "$pv/runtime" && sha256sum --check --strict --quiet libc.prx.sha256)

rm -rf "$out"
mkdir -p "$out/sce_module" "$out/sce_sys"
cp "$eboot" "$out/eboot.bin"
cp "$pv/runtime/libc.prx" "$out/sce_module/"
cp "$pv/sce_sys/icon0.png" "$pv/sce_sys/pic0.dds" "$pv/sce_sys/pic1.dds" "$out/sce_sys/"
cp "$here/sce_sys/param.json" "$out/sce_sys/param.json"
ls -la "$out" "$out/sce_sys"
