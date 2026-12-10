#!/bin/sh
# Which AMPR EMU NG Kraken Mount gets from the app (src/krakenampr.h).
set -e
cd "$(dirname "$0")/../.."
OUT=${KRAKENAMPROUT:-$HOME/.cache/ps5tm-krakenampr}
mkdir -p "$OUT"
gcc -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Isrc -o "$OUT/test" test/krakenampr/krakenampr_test.c
"$OUT/test"
