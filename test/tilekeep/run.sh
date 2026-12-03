#!/bin/sh
# Host test of src/tilekeep.c (the blocker file for the tile of Kraken Mount / Dump Forge, audit 03.12.2026) - Linux/WSL, gcc:
#   sh test/tilekeep/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${TILEKEEPOUT:-$HOME/.cache/ps5tm-tilekeep}
rm -rf "$OUT"
mkdir -p "$OUT/apps"
gcc -std=gnu11 -D_DEFAULT_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Isrc -Isrc/third_party   -DPS5TM_TILE_BASE="\"$OUT/apps\""   -o "$OUT/test" test/tilekeep/tilekeep_test.c src/tilekeep.c -lpthread
timeout 60 "$OUT/test" "$OUT/apps"
