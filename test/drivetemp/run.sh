#!/bin/sh
# Host test of src/drivetemp.c (the temperature of a USB drive through SCSI LOG SENSE) - Linux/WSL, gcc:
#   sh test/drivetemp/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${DRIVETEMPOUT:-$HOME/.cache/ps5tm-drivetemp}
rm -rf "$OUT"; mkdir -p "$OUT"
gcc -std=gnu11 -D_DEFAULT_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-function -DPS5TM_HOST_TEST -Isrc -Isrc/third_party \
  -o "$OUT/test" test/drivetemp/drivetemp_test.c src/drivetemp.c src/drivegate.c -lpthread
"$OUT/test"
