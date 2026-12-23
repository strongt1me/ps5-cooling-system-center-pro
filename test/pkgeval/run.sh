#!/bin/sh
# What the installer says of a package before it is given to the console (22.12.2026): evaluate() of src/pkginstall.c, cut out of the source with the few
# lines it needs; the search, the parts, the console's lists and the drives are the test's own. Linux/WSL.
set -eu
cd "$(dirname "$0")/../.."
work=${TMPDIR:-/tmp}/ps5tm-pkgeval
rm -rf "$work"
mkdir -p "$work"
{
  grep -E '^#define (PI_MAX_SLICES|PI_SPACE_NEED)\b' src/pkginstall.c
  awk '/^typedef struct \{$/{b=""; f=1} f{b=b $0 "\n"} f&&/^\} eval_t;$/{printf "%s", b; exit} f&&/^\}/{f=0}' src/pkginstall.c
  awk '/^add_warn\(eval_t \*e, const char \*fmt, \.\.\.\) \{$/{f=1; print "static void"} f{print} f&&/^}/{exit}' src/pkginstall.c
  awk '/^evaluate\(const char \*id, eval_t \*e\) \{$/{f=1; print "static void"} f{print} f&&/^}/{exit}' src/pkginstall.c
} > "$work/evaluate.inc"
grep -q "PI_SPACE_NEED(t)" "$work/evaluate.inc"
grep -q "} eval_t;" "$work/evaluate.inc"
grep -q "sfo_bad" "$work/evaluate.inc"
gcc -std=gnu11 -D_DEFAULT_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Wno-format-truncation -DPS5TM_HOST_TEST \
  -DPS5TM_NO_THREAD_WRAP -I"$work" -Isrc -Isrc/third_party -Itest/include -o "$work/test" test/pkgeval/test.c
timeout 60 "$work/test"
