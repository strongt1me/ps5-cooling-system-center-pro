#!/bin/sh
# Host test of ps5tm_payload_copy in src/payloads.c (a USB file into the internal folder, with and without replacing) - Linux/WSL, gcc:
#   sh test/paycopy/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${PAYCOPYOUT:-$HOME/.cache/ps5tm-paycopy}
mkdir -p "$OUT"
if [ ! -f "$OUT/cJSON.o" ] || [ src/third_party/cJSON.c -nt "$OUT/cJSON.o" ]; then
  gcc -std=gnu11 -O1 -w -Isrc/third_party -c -o "$OUT/cJSON.o" src/third_party/cJSON.c
fi
gcc -std=gnu11 -D_DEFAULT_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Wno-unused-function -Wno-format-truncation -Isrc -Isrc/third_party \
  -DPS5TM_HOST_TEST -DPS5TM_DATA_DIR=\"$OUT/data\" -o "$OUT/test" test/paycopy/test.c "$OUT/cJSON.o" -lpthread -lm
# the stick is a folder beside the test, named relative to it: a mount point has room for 39 characters
rm -rf "$OUT/data" "$OUT/usb0"
mkdir -p "$OUT/data" "$OUT/usb0/payloads"
cd "$OUT"
PS5TM_TEST_USB=usb0 timeout 60 ./test
