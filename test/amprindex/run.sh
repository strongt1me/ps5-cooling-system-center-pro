#!/bin/sh
# Host test of the AMPR index of a game folder (src/amprindex.c): a game with a backport folder gets the files of that folder into its index
# too, for ShadowMountPlus shows them to the game and AMPR EMU NG takes what the index does not name for missing (23.12.2026) - Linux/WSL, gcc:
#   sh test/amprindex/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${AMPRINDEXOUT:-$HOME/.cache/ps5tm-amprindex}
ROOT="$OUT/console"
mkdir -p "$OUT"
rm -rf "$OUT/console"
mkdir -p "$ROOT"
# the rule for the backport folder out of src/library.c as it stands there
sed -n '/^\/\* The backport folder of a title under <scan_root>/,/^}/p' src/library.c > "$OUT/library.inc"
grep -q "^ps5tm_backport_dir" "$OUT/library.inc"
FLAGS="-std=gnu11 -D_GNU_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-function -Wno-format-truncation -Isrc -Isrc/third_party -I$OUT"
gcc $FLAGS -Werror -DROOT="\"$ROOT\"" -c -o "$OUT/test.o" test/amprindex/test.c
# src/amprindex.c whole; what it needs of the rest of the app and this test never reaches stays open (--unresolved-symbols)
gcc $FLAGS -DPS5TM_DATA_DIR="\"$ROOT/data\"" -DAI_BP_FALLBACK="\"$ROOT/homebrew\"" -c -o "$OUT/amprindex.o" src/amprindex.c
gcc $FLAGS -w -c -o "$OUT/cJSON.o" src/third_party/cJSON.c
gcc -fsanitize=address,undefined -no-pie -Wl,--unresolved-symbols=ignore-all -o "$OUT/test" "$OUT/test.o" "$OUT/amprindex.o" "$OUT/cJSON.o" -lpthread -lm
"$OUT/test"
