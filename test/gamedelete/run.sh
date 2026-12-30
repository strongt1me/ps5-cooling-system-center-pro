#!/bin/sh
# Host test of src/gamedelete.c: what is left on the drive when a delete is broken off (a power cut, a drive pulled out) - Linux/WSL, gcc:
#   sh test/gamedelete/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${GAMEDELOUT:-$HOME/.cache/ps5tm-gamedelete}
rm -rf "$OUT/root"
mkdir -p "$OUT/root/data/PS5-Sicherung/Spiele"
[ -f "$OUT/cJSON.o" ] && [ "$OUT/cJSON.o" -nt src/third_party/cJSON.c ] || gcc -O1 -w -Isrc/third_party -c -o "$OUT/cJSON.o" src/third_party/cJSON.c
# the unit is included; what the test never reaches (Kraken Mount, ShadowMountPlus, the system's uninstall) stays unresolved on purpose
gcc -std=gnu11 -D_GNU_SOURCE -O1 -g -Wall -Wextra -Werror -Wno-unused-function -Wno-format-truncation -DPS5TM_HOST_TEST -Isrc -Isrc/third_party \
  "-DDL_ROOT=\"$OUT/root\"" "-DDL_TRUNC_STEP=(1ll << 20)" -no-pie -Wl,--unresolved-symbols=ignore-all \
  -Wl,--wrap=unlink -Wl,--wrap=ftruncate -Wl,--wrap=rename -o "$OUT/test" test/gamedelete/test.c "$OUT/cJSON.o" -lpthread -lm
"$OUT/test"
rm -rf "$OUT/root"
