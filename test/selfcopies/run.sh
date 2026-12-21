#!/bin/sh
# Host test of src/selfcopies.c (older copies of the app in the autoloader folders and in the Payload Manager) - Linux/WSL, gcc:
#   sh test/selfcopies/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${SELFCOPIESOUT:-$HOME/.cache/ps5tm-selfcopies}
rm -rf "$OUT"
mkdir -p "$OUT/root/usbtest/ps5_autoloader" "$OUT/root/datatest/ps5_autoloader" "$OUT/data"
gcc -std=gnu11 -D_DEFAULT_SOURCE -DPS5TM_HOST_TEST -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Isrc -Isrc/third_party -Isrc/third_party/bearssl/inc \
  -DPS5TM_DATA_DIR=\"$OUT/data\" -Wno-unknown-pragmas -o "$OUT/test" test/selfcopies/test.c src/selfcopies.c src/selfupdate.c src/sha256.c src/third_party/cJSON.c -lpthread
timeout 120 "$OUT/test" "$OUT/root"
