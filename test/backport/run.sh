#!/bin/sh
# Host test of the backport folder: which libraries a game gets from it, before and since ShadowMountPlus 1.7beta14 (23.12.2026), what the
# window "APR-EMU im Spiel" says about it and where a file is put - Linux/WSL, gcc:
#   sh test/backport/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${BACKPORTOUT:-$HOME/.cache/ps5tm-backport}
ROOT="$OUT/console"
mkdir -p "$OUT"
rm -rf "$OUT/console"
mkdir -p "$ROOT/data" "$ROOT/shadowmount" "$ROOT/homebrew"
# the marks of a game in the list, out of src/library.c as they stand there
{
  sed -n '/^#define MOD_LIB_NAMES/p' src/library.c
  awk '/^typedef struct \{/ { b = "" } { b = b $0 "\n" } /^} lib_mods_t;/ { printf "%s", b; exit }' src/library.c
  echo 'typedef struct { char title_id[12], source[256], real_path[256]; int kraken_held; lib_mods_t mods; } lib_game_t;'
  sed -n '/^\/\* A library name found in fakelib: what it is counted as/,/^stat_mtime(/p' src/library.c | sed '$d' | sed '$d'
} > "$OUT/library.inc"
grep -q "^overlay_backports" "$OUT/library.inc"
FLAGS="-std=gnu11 -D_GNU_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-function -Wno-format-truncation -Isrc -Isrc/third_party -I$OUT"
gcc $FLAGS -Werror -DROOT="\"$ROOT\"" -c -o "$OUT/test.o" test/backport/test.c
# src/amprlib.c whole, with folders of its own; what it needs of the rest of the app and this test never reaches stays open (--unresolved-symbols)
gcc $FLAGS -DPS5TM_DATA_DIR="\"$ROOT/data\"" -DAL_SM_DIR="\"$ROOT/shadowmount\"" -DAL_BP_FALLBACK="\"$ROOT/homebrew\"" -c -o "$OUT/amprlib.o" src/amprlib.c
for f in src/smpcfg.c src/sha256.c src/third_party/cJSON.c; do [ -f "$f" ] && gcc $FLAGS -w -DPS5TM_DATA_DIR="\"$ROOT/data\"" -c -o "$OUT/$(basename "$f" .c).o" "$f"; done
gcc -fsanitize=address,undefined -no-pie -Wl,--unresolved-symbols=ignore-all -o "$OUT/test" "$OUT"/test.o "$OUT"/amprlib.o "$OUT"/s*.o "$OUT"/cJSON.o -lpthread -lm
"$OUT/test"
