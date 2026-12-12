#!/bin/sh
# Host test of src/reqstats.c (the counters behind GET /api/v1/diag/requests) - Linux/WSL, gcc:
#   sh test/reqstats/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${REQSTATSOUT:-$HOME/.cache/ps5tm-reqstats}
mkdir -p "$OUT"
# cJSON once, quiet (the test is about our code)
if [ ! -f "$OUT/cjson.o" ] || [ src/third_party/cJSON.c -nt "$OUT/cjson.o" ]; then
  gcc -O2 -w -Isrc/third_party -c -o "$OUT/cjson.o" src/third_party/cJSON.c
fi
gcc -std=gnu11 -D_DEFAULT_SOURCE -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wextra -Werror -Isrc -Isrc/third_party \
  -o "$OUT/test" test/reqstats/reqstats_test.c src/reqstats.c "$OUT/cjson.o"
"$OUT/test"
