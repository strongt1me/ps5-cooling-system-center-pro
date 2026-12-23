#!/bin/sh
# The ops of a conversion that Dump Forge writes as a package, and what hangs on them (22.12.2026): src/cvops.h. Also that the four places that carry the
# names agree: src/cvops.h, tvapp/src/ps5cc/plans.hpp, web/app.js, tools/konsolentest.py. Linux/WSL.
set -eu
cd "$(dirname "$0")/../.."
work=${TMPDIR:-/tmp}/ps5tm-cvops
rm -rf "$work"
mkdir -p "$work"
gcc -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Isrc -o "$work/test" test/cvops/test.c
"$work/test"
# the names of the PS4 levels, wherever they are written out
for op in ps4pkg ps4pkg-bal ps4pkg-min ps4pkg-raw; do
  for f in src/cvops.h tvapp/src/ps5cc/plans.hpp web/app.js tools/konsolentest.py; do
    grep -q "\"$op\"" "$f" || { echo "FAIL: $f does not know the op $op"; exit 1; }
  done
done
for f in tvapp/src/ps5cc/plans.hpp web/app.js tools/konsolentest.py; do
  for op in $(grep -o '"ps4pkg-[a-z0-9-]*"' "$f" | tr -d '"' | sort -u); do
    grep -q "\"$op\"" src/cvops.h || { echo "FAIL: $f has the op $op, which the app does not know"; exit 1; }
  done
done
echo "cvops: the names agree in all four places"
