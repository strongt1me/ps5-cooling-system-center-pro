#!/bin/sh
# Host test of src/sandboxrest.c (what a finished title leaves behind in /mnt/sandbox) - Linux/WSL, gcc:
#   sh test/sandboxrest/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${SANDBOXRESTOUT:-$HOME/.cache/ps5tm-sandboxrest}
mkdir -p "$OUT"
gcc -std=gnu11 -D_DEFAULT_SOURCE -DPS5TM_HOST_TEST -O1 -g -fsanitize=address,undefined -Wall -Wextra -Isrc -Isrc/third_party \
  -o "$OUT/test" test/sandboxrest/sandboxrest_test.c src/sandboxrest.c -lpthread
"$OUT/test"
