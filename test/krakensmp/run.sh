#!/bin/sh
# Host test of src/krakensmp.h (Kraken Mount's old stamps and the tiles of ShadowMountPlus) - Linux/WSL, gcc:
#   sh test/krakensmp/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${KRAKENSMPOUT:-$HOME/.cache/ps5tm-krakensmp}
mkdir -p "$OUT"
if [ ! -f "$OUT/cjson.o" ] || [ src/third_party/cJSON.c -nt "$OUT/cjson.o" ]; then
  gcc -O2 -w -Isrc/third_party -c -o "$OUT/cjson.o" src/third_party/cJSON.c
fi
gcc -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Isrc -o "$OUT/test" test/krakensmp/krakensmp_test.c "$OUT/cjson.o" -lm
TMPDIR="$OUT" "$OUT/test"
