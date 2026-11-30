#!/bin/sh
# Host test of src/klog.c (where a read of the kernel log continues the last one) - Linux/WSL, gcc:
#   sh test/klog/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${KLOGOUT:-$HOME/.cache/ps5tm-klog}
mkdir -p "$OUT"
gcc -std=gnu11 -D_DEFAULT_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Wno-unused-function -Isrc -Isrc/third_party \
  -o "$OUT/test" test/klog/test.c -lpthread
"$OUT/test"
