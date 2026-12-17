#!/bin/sh
# Host test of src/webfull.c (the browser app over the whole TV) - Linux/WSL, gcc:
#   sh test/webfull/run.sh [folder with scripts read from a console, 00.hbc ...]
set -e
cd "$(dirname "$0")/../.."
OUT=${WEBFULLOUT:-$HOME/.cache/ps5tm-webfull}
mkdir -p "$OUT"
gcc -std=gnu11 -D_DEFAULT_SOURCE -DPS5TM_HOST_TEST -DPAGE_WAIT_MS=400 -DSTOP_WAIT_MS=100 -DSTOP_LATE_MS=3000 -DBACK_PAUSE_MS=30 -DSHUTDOWN_WAIT_MS=120 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Isrc -Isrc/third_party \
  -o "$OUT/test" test/webfull/webfull_test.c src/webfull.c -lpthread
"$OUT/test" "$@"
