#!/usr/bin/env bash
# Cuts helper_install() out of src/pkginstall.c and tests on the PC how long it waits (needs clang or gcc).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
work=${TMPDIR:-/tmp}/pkgwaittest
rm -rf "$work"; mkdir -p "$work"
awk '/^helper_install\(helper_t/{f=1; print "static int"} f{print} f&&/^}/{exit}' "$repo/src/pkginstall.c" > "$work/helper_install.inc"
grep -q "quiet_ms" "$work/helper_install.inc"
cc=$(command -v clang || command -v gcc)
"$cc" -g -fsanitize=address,undefined -Wall -Wextra -Werror -I"$work" -I"$repo/src" "$here/test.c" -o "$work/t"
"$work/t"
