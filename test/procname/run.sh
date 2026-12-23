#!/bin/sh
# Host test of the rules in src/procmgr.c that say which process is a payload - Linux/WSL, gcc:
#   sh test/procname/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${PROCNAMEOUT:-$HOME/.cache/ps5tm-procname}
mkdir -p "$OUT"
gcc -std=gnu11 -D_GNU_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-function -Wno-unused-variable -DPS5TM_HOST_TEST -ffunction-sections -Wl,--gc-sections \
  -Itest/include -Isrc -Isrc/third_party -o "$OUT/test" test/procname/procname_test.c -lpthread
"$OUT/test"
