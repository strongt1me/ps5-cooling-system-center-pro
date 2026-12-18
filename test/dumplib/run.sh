#!/bin/sh
# Host test of the list of dumps (src/dump_lib.c): which folders the search looks into - on the console's own storage "homebrew" and the folder of the
# dump settings, on a stick everything. The drives are folders of the test's own; the rest of the app is stubs - Linux/WSL, gcc:
#   sh test/dumplib/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${DUMPLIBOUT:-$HOME/.cache/ps5tm-dumplib}
ROOT=${DUMPLIBROOT:-/tmp/ps5tm-dumplib-root}
mkdir -p "$OUT"
rm -rf "$ROOT"
gcc -std=gnu11 -D_GNU_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-format-truncation -Wno-unknown-pragmas -Isrc -Isrc/third_party \
  -DPS5TM_HOST_TEST "-DDL_ROOT=\"$ROOT\"" "-DPS5TM_DATA_DIR=\"$ROOT/appdata\"" \
  -o "$OUT/test" test/dumplib/dumplib_test.c src/third_party/cJSON.c -lpthread -lm
"$OUT/test"
rm -rf "$ROOT"
