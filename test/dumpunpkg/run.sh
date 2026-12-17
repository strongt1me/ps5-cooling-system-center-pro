#!/bin/sh
# Host test of src/dump_unpkg.c (the sce_sys files of a PS4 game and of its update, dumped into one folder) and of the version in param.sfo
# (src/dump_image.c) - Linux/WSL, gcc:
#   sh test/dumpunpkg/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${DUMPUNPKGOUT:-$HOME/.cache/ps5tm-dumpunpkg}
rm -rf "$OUT"
mkdir -p "$OUT"
gcc -std=gnu11 -D_GNU_SOURCE -DPS5TM_HOST_TEST -DPS5TM_NO_THREAD_WRAP -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Wno-format-truncation \
  -Isrc -Isrc/third_party -o "$OUT/test" test/dumpunpkg/dumpunpkg_test.c src/dump_unpkg.c src/dump_image.c
"$OUT/test" "$OUT"
