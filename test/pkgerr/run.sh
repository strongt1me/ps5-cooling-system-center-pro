#!/usr/bin/env bash
# Cuts describe_native() out of src/pkginstall.c and tests it on the PC (needs clang or gcc).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
work=${TMPDIR:-/tmp}/pkgerrtest
rm -rf "$work"; mkdir -p "$work"
{ echo '#include <stdint.h>'; echo '#include <stdio.h>'
  awk '/^describe_native\(int code/{f=1; print "static void"} f{print} f&&/^}/{exit}' "$repo/src/pkginstall.c"; } > "$work/describe_native.inc"
cc=$(command -v clang || command -v gcc)
"$cc" -g -fsanitize=address,undefined -Wall -Wextra -I"$work" "$here/pkgerr_test.c" -o "$work/t"
"$work/t"
