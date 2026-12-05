#!/bin/sh
# Host test of src/fskind.c (FAT32 behind the console's exFAT driver: the first sector, what is remembered, the rules of the eject) - Linux/WSL, gcc:
#   sh test/fskind/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${FSKINDOUT:-$HOME/.cache/ps5tm-fskind}
rm -rf "$OUT"; mkdir -p "$OUT"
gcc -std=gnu11 -D_DEFAULT_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -DPS5TM_HOST_TEST -Isrc -Isrc/third_party \
  -o "$OUT/test" test/fskind/fskind_test.c src/fskind.c src/drivegate.c -lpthread
"$OUT/test"
# the same under the thread sanitizer: two requests for one drive read it once
gcc -std=gnu11 -D_DEFAULT_SOURCE -O1 -g -fsanitize=thread -Wall -Wextra -DPS5TM_HOST_TEST -Isrc -Isrc/third_party \
  -o "$OUT/test_tsan" test/fskind/fskind_test.c src/fskind.c src/drivegate.c -lpthread
"$OUT/test_tsan"
