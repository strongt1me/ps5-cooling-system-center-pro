#!/usr/bin/env bash
# How much of a package the console reads before it accepts it (21.12.2026): src/pkgparse.c on packages made in memory. Linux/WSL.
set -euo pipefail
cd "$(dirname "$0")/../.."
work=${TMPDIR:-/tmp}/ps5tm-pkgindex
rm -rf "$work"
mkdir -p "$work"
gcc -std=gnu11 -O1 -w -Isrc/third_party -c -o "$work/cJSON.o" src/third_party/cJSON.c
gcc -std=gnu11 -D_DEFAULT_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Wno-format-truncation -DPS5TM_HOST_TEST \
  -DPS5TM_NO_THREAD_WRAP -Isrc -Isrc/third_party -Itest/include -o "$work/test" test/pkgindex/test.c "$work/cJSON.o" -lpthread -lm
timeout 60 "$work/test"
