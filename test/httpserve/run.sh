#!/bin/sh
# Host test of src/http.c: bind address taken over at run time, refusals over the limit, chunked bodies, long error
# messages (audit 03.12.2026, H-1 to H-4). Linux/WSL, gcc:
#   sh test/httpserve/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${HTTPSERVEOUT:-$HOME/.cache/ps5tm-httpserve}
mkdir -p "$OUT"
gcc -std=gnu11 -D_GNU_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-function -Wno-format-truncation -Wno-unknown-pragmas \
  -Isrc -Isrc/third_party -DPS5TM_HOST_TEST \
  -o "$OUT/test" test/httpserve/test.c -lpthread
timeout 60 "$OUT/test"
