#!/bin/sh
# Host test of the undo journal of the in-place image editor (src/imgedit.c, 08.12.2026), of what the app asks before it touches an image
# (src/imgundo.c) and of the search after a start (src/imgsearch.c): a run that broke off is played back, one that was
# written through keeps its image, a journal that does not fit or is damaged is set aside, one that cannot be read just now stays where it is.
# Linux/WSL, gcc (the work folder has to allow chmod: not /mnt/c):
#   sh test/imgjournal/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${IMGJOURNALOUT:-$HOME/.cache/ps5tm-imgjournal}
ROOT=${IMGJOURNALROOT:-/tmp/ps5tm-imgjournal-root}
mkdir -p "$OUT/obj"
DL=src/third_party/libdeflate/lib
LIBS=""
for f in $DL/adler32.c $DL/crc32.c $DL/utils.c $DL/x86/cpu_features.c; do
  o="$OUT/obj/$(echo "$f" | tr '/' '_').o"
  if [ ! -f "$o" ] || [ "$f" -nt "$o" ]; then
    gcc -O2 -w -Isrc -Isrc/third_party -Isrc/third_party/libdeflate -c -o "$o" "$f"
  fi
  LIBS="$LIBS $o"
done
gcc -std=gnu11 -D_DEFAULT_SOURCE -D_GNU_SOURCE -DPS5TM_HOST_TEST -DIMGEDIT_TEST -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-function \
  -Isrc -Isrc/third_party -Isrc/third_party/libdeflate "-DIJ_ROOT=\"$ROOT\"" -o "$OUT/test" test/imgjournal/test.c $LIBS -lpthread
rm -rf "$ROOT"
mkdir -p "$ROOT"
"$OUT/test"
rm -rf "$ROOT"
