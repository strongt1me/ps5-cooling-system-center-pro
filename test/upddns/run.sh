#!/bin/sh
# Host test of src/upd_dns.c (the console's own DNS servers after the public ones) - Linux/WSL, gcc:
#   sh test/upddns/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${UPDDNSOUT:-$HOME/.cache/ps5tm-upddns}
mkdir -p "$OUT/data"
gcc -std=gnu11 -D_DEFAULT_SOURCE -DPS5TM_HOST_TEST -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Isrc -Isrc/third_party -Isrc/third_party/bearssl/inc \
  -DPS5TM_DATA_DIR=\"$OUT/data\" -o "$OUT/test" test/upddns/test.c src/upd_dns.c -lpthread
rm -f "$OUT/data/updates/dns_cache.txt"
timeout 120 "$OUT/test"
