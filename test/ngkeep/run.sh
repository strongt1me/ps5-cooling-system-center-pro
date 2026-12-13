#!/bin/sh
# Host test of src/ngkeep.h (does the original stay after the newest AMPR EMU NG failed to go into the image?) - Linux/WSL, gcc:
#   sh test/ngkeep/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${NGKEEPOUT:-$HOME/.cache/ps5tm-ngkeep}
mkdir -p "$OUT"
gcc -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Isrc -o "$OUT/test" test/ngkeep/ngkeep_test.c
"$OUT/test"
