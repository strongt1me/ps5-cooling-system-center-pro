#!/bin/sh
# Host test of the "Emulatoren" area's catalog logic (src/emucat.c) - Linux/WSL, gcc:
#   sh test/emustore/run.sh
# EMUCAT_INDEX=/path/to/index.json also reads a real catalog index (not part of the repository).
set -e
cd "$(dirname "$0")/../.."
OUT=${EMUSTOREOUT:-$HOME/.cache/ps5tm-emustore}
mkdir -p "$OUT"
for f in cJSON:src/third_party/cJSON.c mono:src/third_party/monocypher/monocypher.c monoed:src/third_party/monocypher/monocypher-ed25519.c; do
  o="$OUT/${f%%:*}.o"; s="${f#*:}"
  if [ ! -f "$o" ] || [ "$s" -nt "$o" ]; then gcc -std=gnu11 -O1 -w -Isrc/third_party -Isrc/third_party/monocypher -c -o "$o" "$s"; fi
done
gcc -std=gnu11 -D_DEFAULT_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Isrc -Isrc/third_party \
  -o "$OUT/test" test/emustore/test.c src/emucat.c src/sha256.c "$OUT/cJSON.o" "$OUT/mono.o" "$OUT/monoed.o" -lm
"$OUT/test" test/emustore/fixtures
