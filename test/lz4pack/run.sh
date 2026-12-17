#!/bin/sh
# Host test of src/lz4pack.c (LZ4 asset packs) - Linux/WSL, gcc:
#   sh test/lz4pack/run.sh
# Packs a made-up game folder, interrupts the removal of the originals, goes on with it, unpacks again.
set -e
cd "$(dirname "$0")/../.."
OUT=${LZ4PACKOUT:-$HOME/.cache/ps5tm-lz4pack}
mkdir -p "$OUT/obj"
LIBS=""
for f in src/third_party/lz4/lz4.c src/third_party/lz4/lz4hc.c src/third_party/libdeflate/lib/crc32.c src/third_party/libdeflate/lib/adler32.c \
         src/third_party/libdeflate/lib/utils.c src/third_party/libdeflate/lib/x86/cpu_features.c src/lz4cfg.c src/sha256.c; do
  o="$OUT/obj/$(echo "$f" | tr '/' '_').o"
  gcc -O2 -w -DPS5TM_HOST_TEST -Isrc -Isrc/third_party -Isrc/third_party/libdeflate -c -o "$o" "$f"
  LIBS="$LIBS $o"
done
gcc -std=gnu11 -D_GNU_SOURCE -DPS5TM_HOST_TEST -DPS5TM_NO_THREAD_WRAP -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Wno-format-truncation -include test/include/oldblocks.h -Isrc -Isrc/third_party \
  -o "$OUT/test" test/lz4pack/test.c src/lz4pack.c $LIBS -lpthread
"$OUT/test" "$OUT/work"
