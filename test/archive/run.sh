#!/bin/sh
# Host test of src/archive.c and src/arcstream.c (ZIP and 7z for the file manager) - Linux/WSL, gcc, python3. The 7z archives are made by
# 7-Zip: SEVENZIP=<program>, else the one of Windows (WSL can start it); without it only the ZIP part runs.
set -e
cd "$(dirname "$0")/../.."
OUT=${TMPDIR:-/tmp}/ps5tm-archive
mkdir -p "$OUT"
repo=$(pwd)
. test/archive/objs.sh
gcc -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Isrc -Isrc/third_party -Isrc/third_party/miniz \
  -o "$OUT/arccli" test/archive/cli.c src/archive.c src/arcstream.c $ARC_OBJS
python3 -I test/archive/run.py "$OUT/arccli" "$OUT/work"
