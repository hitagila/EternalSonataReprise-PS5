#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds Eternal Sonata Reprise for the PS5 into port/dist/PPSA99979. See README.md.
# Run as root in WSL (Ubuntu 24.04) or on Ubuntu 24.04:
#   wsl -u root -e bash "/mnt/<drive>/<path to repo>/build.sh" [setup|game|package|all]
#   setup    compilers and libraries, the payload SDK, RADV, the title tools,
#            the clean-room libc.prx and the host rexglue tool (once; reruns are quick)
#   game     codegen from EternalSonataReprise/assets/default.xex, then the game
#   package  assembles port/dist/PPSA99979
#   all      setup, game and package (the default)
# Environment:
#   ES_ROOT          the project root bind-mounted at ~/es (default: this folder)
#   ES_VERSION_NAME  the version shown in game (default: 1.4.0)
set -euo pipefail
ROOT=$(cd "$(dirname "$0")" && pwd)
what=${1:-all}
case $what in
    setup)   bash "$ROOT/port/setup.sh" ;;
    game)    shift; bash "$ROOT/port/build-game.sh" all "$@" ;;
    package) bash "$ROOT/port/package-game.sh" ;;
    all)     bash "$ROOT/port/setup.sh"
             bash "$ROOT/port/build-game.sh"
             bash "$ROOT/port/package-game.sh" ;;
    *) sed -n '3,13p' "$0" >&2; exit 2 ;;
esac
