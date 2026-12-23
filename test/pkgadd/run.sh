#!/usr/bin/env bash
# Packages the file manager adds to the list of packages (21.12.2026): src/pkgscan.c on a scratch folder. Linux/WSL.
set -euo pipefail
cd "$(dirname "$0")/../.."
repo=$(pwd)
# always below /tmp: the folders here stand for drives, and a drive has room for 39 characters in the list ("/mnt/usb0"); a long TMPDIR was cut
work=/tmp/ps5tm-pkgadd
rm -rf "$work"
mkdir -p "$work"
gcc -std=gnu11 -O1 -w -Isrc/third_party -c -o "$work/cJSON.o" src/third_party/cJSON.c
gcc -std=gnu11 -D_DEFAULT_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Wno-format-truncation -DPS5TM_HOST_TEST \
  -DPS5TM_NO_THREAD_WRAP -Isrc -Isrc/third_party -Itest/include -o "$work/test" test/pkgadd/test.c "$work/cJSON.o" -lpthread -lm
cd "$work"
timeout 60 ./test
