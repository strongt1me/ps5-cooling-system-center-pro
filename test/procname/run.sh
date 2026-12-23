#!/bin/sh
# Host tests of src/procmgr.c: which process is a payload, and what stopping one that hangs says - Linux/WSL, gcc:
#   sh test/procname/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${PROCNAMEOUT:-$HOME/.cache/ps5tm-procname}
mkdir -p "$OUT"
gcc -std=gnu11 -D_GNU_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-function -Wno-unused-variable -DPS5TM_HOST_TEST -ffunction-sections -Wl,--gc-sections \
  -Itest/include -Isrc -Isrc/third_party -o "$OUT/test" test/procname/procname_test.c -lpthread
"$OUT/test"
# the console's own code this time (no PS5TM_HOST_TEST), with stand-ins for the kernel's headers
gcc -std=gnu11 -D_GNU_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-function -Wno-unused-variable -ffunction-sections -Wl,--gc-sections \
  -Itest/procname/bsd -Itest/include -Isrc -Isrc/third_party -o "$OUT/kill" test/procname/kill_test.c -lpthread
"$OUT/kill"
