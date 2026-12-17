#!/bin/sh
# Host test of the jail part of src/platform.c (no reference to the console's root folder is given back that nobody took) - Linux/WSL, gcc:
#   sh test/unjail/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${UNJAILOUT:-$HOME/.cache/ps5tm-unjail}
mkdir -p "$OUT"
gcc -std=gnu11 -D_GNU_SOURCE -DPS5TM_HOST_TEST -DPS5TM_TEST_KERNEL_LOCK -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-function -ffunction-sections -Wl,--gc-sections \
  -Itest/include -Isrc -Isrc/third_party -o "$OUT/test" test/unjail/unjail_test.c src/platform.c -lpthread -lm
"$OUT/test"
