#!/bin/sh
# Host test of the dump's destination folder (src/dump_job.c, dump_run): it is made only once the dump is measured and has room, so a dump that is
# refused leaves no empty folder on the drive. The game, the sandbox and the drive are folders of the test's own; the rest of the app is stubs -
# Linux/WSL, gcc:
#   sh test/dumpdest/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${DUMPDESTOUT:-$HOME/.cache/ps5tm-dumpdest}
ROOT=${DUMPDESTROOT:-/tmp/ps5tm-dumpdest-root}
mkdir -p "$OUT"
rm -rf "$ROOT"
gcc -std=gnu11 -D_GNU_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-format-truncation -Wno-restrict -Wno-unknown-pragmas -Isrc -Isrc/third_party \
  -DPS5TM_HOST_TEST "-DDD_ROOT=\"$ROOT\"" "-DDJ_SANDBOX=\"$ROOT/sandbox\"" "-DPS5TM_DATA_DIR=\"$ROOT/data\"" "-DDJ_TROPHY_CONF=\"$ROOT/conf\"" \
  -o "$OUT/test" test/dumpdest/dumpdest_test.c src/third_party/cJSON.c -lpthread -lm
"$OUT/test"
rm -rf "$ROOT"
