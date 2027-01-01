#!/usr/bin/env bash
# Builds the app's own Dump Forge from the fork and packs it into third_party/dump_forge (15.12.2026).
#
# Not needed since 01.01.2027: the app embeds the release again (v0.7.4 has the trophy entries; tools/pack-dumpforge.sh). Kept for a fix that has to go in
# before quer3q releases it: then put a new branch on the release and change the branch below.
# From 14.12. to 31.12.2026 the app embedded its own build of Dump Forge, not the release: last v0.7.3 plus the trophy entries of the PS4 writer,
# branch ps4-pkg-trophies-073 of github.com/strongt1me/ps5-dump-forge (before: v0.7.2 and branch ps4-pkg-trophies-072; third_party/dump_forge/ORIGIN.md).
# A folder of its own in WSL: FORGE_OWN_DIR=/home/<name>/<folder> WSLENV=FORGE_OWN_DIR bash tools/build-dumpforge-own.sh ...
# tools/pack-dumpforge.sh would put the release back and lose that format. This script makes the frame from the fork instead, in one go and repeatably:
#
#   tools/build-dumpforge-own.sh [--commit <sha>] [--branch <name>] [--repo <url>] [--distro <WSL distribution>] [--no-pack]
#
# 1. In WSL (tools/lib/dumpforge-own-wsl.sh build): clone or update the fork in ~/forge-own, check out the commit (default: the head of the
#    branch on GitHub, so the source of the build is a pushed commit, as the GPL wants it), build the web UI and the PS5 program as
#    ps5/build.sh does in Docker. The program lands in build/dumpforge-own/.
# 2. Here: tools/patch_dumpforge.py takes the name of the console maker out of its texts, then --check (python with zopfli and zstandard:
#    PYTHON=…, default python).
# 3. In WSL (… pack): zstd -19, unpacked again and compared, .sha256 beside the frame; frames of other versions are removed.
# 4. The summary names commit, both SHA-256 and the size of the frame, and says which of Makefile (DF_ZST), ORIGIN.md and
#    THIRD_PARTY_NOTICES.md do not name them yet (those texts are written by hand). Then build the app and the tiles as always.
#
# Runs in Git Bash on Windows (wsl.exe, the Windows python). --no-pack stops after step 1 (a build to compare, nothing in the repo changes).
# Exit codes: 0 done (the summary may still list texts to update), 1 a step failed, 2 wrong call.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
repo=https://github.com/strongt1me/ps5-dump-forge.git
branch=ps4-pkg-trophies-073
commit=HEAD
distro=Ubuntu-26.04
pack=1
python=${PYTHON:-python}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --commit) commit=${2:?--commit needs a commit}; shift 2 ;;
    --branch) branch=${2:?--branch needs a name}; shift 2 ;;
    --repo)   repo=${2:?--repo needs a URL}; shift 2 ;;
    --distro) distro=${2:?--distro needs a name}; shift 2 ;;
    --no-pack) pack=0; shift ;;
    -h|--help) sed -n '2,22p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "build-dumpforge-own: unknown argument $1 (--help)" >&2; exit 2 ;;
  esac
done
command -v wsl >/dev/null || { echo "build-dumpforge-own: wsl is missing (run it in Git Bash on Windows)" >&2; exit 2; }

# C:/Users/… -> /mnt/c/Users/…
to_wsl() { local w; w=$(cd "$1" && pwd -W); printf '/mnt/%s%s\n' "$(printf '%s' "${w:0:1}" | tr 'A-Z' 'a-z')" "${w:2}"; }
wroot=$(to_wsl "$root")
out="$root/build/dumpforge-own"
mkdir -p "$out"
rm -f "$out"/*.elf "$out/commit.txt" "$out/name.txt"
wsl_run() { MSYS_NO_PATHCONV=1 wsl -d "$distro" --exec bash "$wroot/tools/lib/dumpforge-own-wsl.sh" "$@"; }

echo "== 1. Build in WSL ($distro): $repo $branch $commit" >&2
wsl_run build "$repo" "$branch" "$commit" "$wroot/build/dumpforge-own" || { echo "build-dumpforge-own: the build failed" >&2; exit 1; }
name=$(tr -d '\r\n' < "$out/name.txt")
built=$(tr -d '\r\n' < "$out/commit.txt")
elf="$out/$name"
sha_build=$(sha256sum "$elf" | cut -d' ' -f1)
echo "   $name, commit ${built:0:7}, SHA-256 $sha_build" >&2
# The start-up code comes from the SDK the program was built with: one that is too old gives a Dump Forge that does not start on newer firmware.
need=$(sed -n 's/^FW_NEED ?= *//p' "$root/Makefile")
# shellcheck disable=SC2086  # a list of versions
"$python" "$root/tools/check_sdk_firmware.py" elf "$elf" $need >/dev/null || { echo "build-dumpforge-own: built with an SDK that is too old" >&2; exit 1; }
if [[ $pack == 0 ]]; then
  echo "--no-pack: nothing in the repo changed. Program: $elf" >&2
  exit 0
fi

echo "== 2. Take the name of the console maker out (tools/patch_dumpforge.py)" >&2
patched="${elf%.elf}-patched.elf"
"$python" "$root/tools/patch_dumpforge.py" "$elf" "$patched" >&2 || exit 1
"$python" "$root/tools/patch_dumpforge.py" --check "$patched" >&2 || exit 1
sha_patched=$(sha256sum "$patched" | cut -d' ' -f1)

echo "== 3. Pack (zstd -19) into third_party/dump_forge" >&2
dest="$root/third_party/dump_forge/$name.zst"
wsl_run pack "$(to_wsl "$out")/$(basename "$patched")" "$(to_wsl "$root/third_party/dump_forge")/$name.zst" || exit 1
for f in "$root"/third_party/dump_forge/ps5-dump-forge-*-ps5.elf.zst; do
  [[ "$f" == "$dest" ]] || { rm -f -- "$f" "${f%.zst}.sha256"; echo "   removed $(basename "$f")" >&2; }
done
size=$(stat -c %s "$dest")
size_de=$(printf '%d' "$size" | sed ':a;s/\B[0-9]\{3\}\>/ &/;ta')   # 9093073 -> 9 093 073, as ORIGIN.md writes it

echo "== 4. Summary"
echo "   commit:          $built"
echo "   build SHA-256:   $sha_build"
echo "   patched SHA-256: $sha_patched (in $(basename "${dest%.zst}").sha256)"
echo "   frame:           $(basename "$dest"), $size_de bytes"
todo=0
grep -q "^DF_ZST := third_party/dump_forge/$name.zst" "$root/Makefile" || { echo "   to update: Makefile DF_ZST ($name.zst)"; todo=1; }
for doc in third_party/dump_forge/ORIGIN.md THIRD_PARTY_NOTICES.md; do
  for want in "$sha_patched" "$size_de"; do
    grep -q -- "$want" "$root/$doc" || { echo "   to update: $doc ($want)"; todo=1; }
  done
done
grep -q -- "$sha_build" "$root/third_party/dump_forge/ORIGIN.md" || { echo "   to update: third_party/dump_forge/ORIGIN.md (build SHA-256 $sha_build)"; todo=1; }
grep -q -- "\`${built:0:7}\`" "$root/third_party/dump_forge/ORIGIN.md" || { echo "   to update: third_party/dump_forge/ORIGIN.md (commit ${built:0:7})"; todo=1; }
[[ $todo == 0 ]] && echo "   Makefile, ORIGIN.md and THIRD_PARTY_NOTICES.md name this build."
echo "   Next: bash tools/build-windows.sh, then bash tools/make_starter.sh (the ELF and both tiles carry the frame)."
