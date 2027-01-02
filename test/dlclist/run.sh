#!/bin/sh
# Host test of src/dlclist.h (the DLC of a game's dlc_emu.ini, as Dump Forge 0.6.1 reads it) - Linux/WSL, gcc:
#   sh test/dlclist/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${DLCLISTOUT:-$HOME/.cache/ps5tm-dlclist}
mkdir -p "$OUT"
gcc -std=gnu11 -D_DEFAULT_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Isrc -o "$OUT/test" test/dlclist/test.c
"$OUT/test"
awk '/^dlc_installed\(const char \*title_id, const char \*content_id\) \{$/{f=1; print "static int"} f{print} f&&/^}/{exit}' src/pkginstall.c > "$OUT/dlc_installed.inc"
grep -q "ps5tm_drive_enter" "$OUT/dlc_installed.inc"
gcc -std=gnu11 -D_DEFAULT_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$OUT" -o "$OUT/gate_test" test/dlclist/gate_test.c
"$OUT/gate_test"
