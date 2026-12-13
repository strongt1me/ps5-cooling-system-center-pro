#!/bin/sh
# The pure rules of the hand-over of old PS4Mount games (src/ps4old.c, 13.12.2026): which drive a package is on, the folder name in
# Kraken-Games, a free file name there. Linux/WSL, gcc.
#   sh test/ps4old/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${P4OOUT:-$HOME/.cache/ps5tm-ps4old}
mkdir -p "$OUT"
gcc -std=c11 -D_DEFAULT_SOURCE -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -DPS5TM_PS4OLD_TEST -Isrc \
  -o "$OUT/ps4old_test" test/ps4old/ps4old_test.c src/ps4old.c
"$OUT/ps4old_test"
