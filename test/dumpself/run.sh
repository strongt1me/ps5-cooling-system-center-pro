#!/bin/sh
# Host test of the files src/dump_self.c and src/dump_fself.c write (decrypting a dump) - Linux/WSL, gcc:
#   sh test/dumpself/run.sh
# The room a file leaves between its pieces holds leftovers here, as on the console's own drive (test/include/oldblocks.h).
set -e
cd "$(dirname "$0")/../.."
OUT=${DUMPSELFOUT:-$HOME/.cache/ps5tm-dumpself}
rm -rf "$OUT"
mkdir -p "$OUT"
gcc -std=gnu11 -D_GNU_SOURCE -DPS5TM_HOST_TEST -DPS5TM_NO_THREAD_WRAP -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Wno-format-truncation \
  -include test/include/oldblocks.h -Isrc -Isrc/third_party -o "$OUT/test" test/dumpself/dumpself_test.c src/dump_self.c src/dump_fself.c src/sha256.c -lpthread
"$OUT/test" "$OUT"
