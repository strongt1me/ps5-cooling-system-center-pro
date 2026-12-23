#!/bin/sh
# A PS4 param.sfo that can power the console off (22.12.2026): src/sfosafe.h, what src/pkgparse.c says of a package that carries one, and the blanked file
# src/dump_image.c lays over a PS4 folder. Linux/WSL.
set -eu
cd "$(dirname "$0")/../.."
work=${TMPDIR:-/tmp}/ps5tm-sfosafe
rm -rf "$work"
mkdir -p "$work"
gcc -std=gnu11 -O1 -w -Isrc/third_party -c -o "$work/cJSON.o" src/third_party/cJSON.c
gcc -std=gnu11 -D_DEFAULT_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Wno-format-truncation -DPS5TM_HOST_TEST \
  -DPS5TM_NO_THREAD_WRAP -Isrc -Isrc/third_party -Itest/include -o "$work/test" test/sfosafe/test.c src/dump_image.c "$work/cJSON.o" -lpthread -lm
timeout 60 "$work/test" "$work"
