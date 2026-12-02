#!/bin/sh
# Host test of the over-temperature shutdown's settings in src/config.c (Linux/WSL, gcc):
#   sh test/configoverheat/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${CONFIGOVERHEATOUT:-$HOME/.cache/ps5tm-configoverheat}
rm -rf "$OUT"; mkdir -p "$OUT/data"
gcc -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-function -Wno-format-truncation -Wno-unknown-pragmas \
  -Isrc -Isrc/third_party -DPS5TM_HOST_TEST -DPS5TM_DATA_DIR="\"$OUT/data\"" \
  -o "$OUT/test" test/configoverheat/overheat_test.c src/config.c src/third_party/cJSON.c -lpthread -lm
"$OUT/test"
