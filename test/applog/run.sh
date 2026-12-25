#!/bin/sh
# Host test of the file writer and the stdout mirror in src/log.c - Linux/WSL, gcc:
#   sh test/applog/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${APPLOGOUT:-$HOME/.cache/ps5tm-applog}
rm -rf "$OUT"
mkdir -p "$OUT/data"
gcc -std=gnu11 -D_DEFAULT_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Isrc -Isrc/third_party -DPS5TM_HOST_TEST \
  -DPS5TM_DATA_DIR="\"$OUT/data\"" -o "$OUT/test" test/applog/test.c src/log.c -lpthread
"$OUT/test"
