#!/bin/sh
# Host test of the loader connection in src/payloads.c (retries while elfldr replaces itself) - Linux/WSL, gcc:
#   sh test/loaderretry/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${LOADERRETRYOUT:-$HOME/.cache/ps5tm-loaderretry}
mkdir -p "$OUT"
if [ ! -f "$OUT/cJSON.o" ] || [ src/third_party/cJSON.c -nt "$OUT/cJSON.o" ]; then
  gcc -std=gnu11 -O1 -w -Isrc/third_party -c -o "$OUT/cJSON.o" src/third_party/cJSON.c
fi
# a port nothing else uses, so the fake loader never meets a real one
gcc -std=gnu11 -D_DEFAULT_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Wno-unused-function -Wno-format-truncation -Isrc -Isrc/third_party \
  -DPS5TM_DATA_DIR=\"$OUT/data\" -DPS5TM_LOADER_PORT=29021 -o "$OUT/test" test/loaderretry/test.c "$OUT/cJSON.o" -lpthread -lm
mkdir -p "$OUT/data"
timeout 60 "$OUT/test"
