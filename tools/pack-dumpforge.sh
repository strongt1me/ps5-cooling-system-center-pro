#!/usr/bin/env bash
# Makes the zstd frame of Dump Forge that goes into the app ELF (21.11.2026; src/dumpforge.c, tools/gen_zstd_blob.py, Makefile DF_ZST).
#
#   tools/pack-dumpforge.sh
#
# Since 01.01.2027 the app embeds the release again: v0.7.4 writes the trophy entries of a PS4 package itself. From 14.12. to 31.12.2026 it was an own
# build with them (tools/build-dumpforge-own.sh, third_party/dump_forge/ORIGIN.md); never pack a release older than 0.7.4 with this script.
# The start-up code of the release must know every firmware the app supports: tools/check_sdk_firmware.py elf <file> $FW_NEED (step 2 below does it).
#
# 1. tools/fetch-dumpforge.sh downloads the pinned release file (ps5-dump-forge-<version>-ps5.elf) and checks its SHA-256 against the pin.
# 2. tools/patch_dumpforge.py takes the name of the console maker out of its texts (since 03.12.2026; same length, gen/dumpforge/<name>-patched.elf).
#    It also changes the compressed copy of the program that Dump Forge carries (zstd frame, level 22). It needs the python modules zopfli and
#    zstandard: PYTHON=<interpreter that has them> (default python3; pip install zopfli zstandard).
# 3. zstd -19 packs the patched file from the FILE (not through a pipe: the frame must carry the size of the program, gen_zstd_blob.py reads it
#    from there) into third_party/dump_forge/ps5-dump-forge-<version>-ps5.elf.zst (17.7 MiB -> 8.0 MiB for 0.5.6 and 0.5.7, 18.0 MiB -> 8.2 MiB for 0.6.0).
# 4. The frame is unpacked again and compared with the patched file (SHA-256), the patch check runs on it; the SHA-256 of the patched file goes
#    into the .sha256 beside the frame (the app compares the program it unpacks with that sum); the sum of the
#    release stays pinned in tools/fetch-dumpforge.sh.
# 5. Frames of other versions in that folder are removed (the Makefile names exactly one: DF_ZST).
# Needs the zstd tool (WSL: apt install zstd). Afterwards: change DF_ZST in the Makefile, third_party/dump_forge/ORIGIN.md, tools/upstream.json.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
command -v zstd >/dev/null || { echo "pack-dumpforge: the zstd tool is missing" >&2; exit 2; }
elf="$(bash "$root/tools/fetch-dumpforge.sh")"
name="$(basename "$elf")"
patched="${elf%.elf}-patched.elf"
need="$(sed -n 's/^FW_NEED ?= *//p' "$root/Makefile")"
# shellcheck disable=SC2086  # a list of versions
"${PYTHON:-python3}" "$root/tools/check_sdk_firmware.py" elf "$elf" $need >/dev/null || { echo "pack-dumpforge: built with an SDK that is too old" >&2; exit 2; }
"${PYTHON:-python3}" "$root/tools/patch_dumpforge.py" "$elf" "$patched" >&2
pin="$(sha256sum "$patched" | cut -d' ' -f1)"
dest="$root/third_party/dump_forge/$name.zst"
zstd -19 -q -f -o "$dest" "$patched"
back="$(zstd -d -q -c "$dest" | sha256sum | cut -d' ' -f1)"
[[ "$back" == "$pin" ]] || { echo "pack-dumpforge: the unpacked frame does not match the patched file" >&2; rm -f "$dest"; exit 2; }
"${PYTHON:-python3}" "$root/tools/patch_dumpforge.py" --check "$patched" >&2 || { rm -f "$dest"; exit 2; }
printf '%s  %s\n' "$pin" "$name" > "${dest%.zst}.sha256"   # <name>.elf.sha256: the name the Makefile (DF_ZST:.zst=.sha256) and gen_zstd_blob.py read
for f in "$root"/third_party/dump_forge/ps5-dump-forge-*-ps5.elf.zst; do
  [[ "$f" == "$dest" ]] || { rm -f -- "$f" "${f%.zst}.sha256"; echo "removed $(basename "$f")" >&2; }
done
ls -l "$elf" "$patched" "$dest" | awk '{print $5, $9}'
