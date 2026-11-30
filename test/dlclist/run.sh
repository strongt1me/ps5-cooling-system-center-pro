#!/bin/sh
# Host test of src/dlclist.h (the DLC of a game's dlc_emu.ini, as Dump Forge 0.6.1 reads it) - Linux/WSL, gcc:
#   sh test/dlclist/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${DLCLISTOUT:-$HOME/.cache/ps5tm-dlclist}
mkdir -p "$OUT"
gcc -std=gnu11 -D_DEFAULT_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Isrc -o "$OUT/test" test/dlclist/test.c
"$OUT/test"
