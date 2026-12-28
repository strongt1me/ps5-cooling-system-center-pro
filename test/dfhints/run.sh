#!/bin/sh
# Host test of src/dfhints.h (what Dump Forge says in its job log that the person should hear) - Linux/WSL, gcc:
#   sh test/dfhints/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${DFHINTSOUT:-$HOME/.cache/ps5tm-dfhints}
mkdir -p "$OUT"
gcc -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Isrc -o "$OUT/test" test/dfhints/dfhints_test.c
"$OUT/test"
