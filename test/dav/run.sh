#!/usr/bin/env bash
# WebDAV servers in the file manager (21.12.2026): src/filemgr.c (fm_net.inc, fm_ntfs.inc), src/smbvol.c and src/davvol.c against a small WebDAV
# server written for this test (server.py) that behaves like Apache, IIS, a cloud behind a proxy, an old one, and in ways a server should not.
# Needs clang, gcc, python3; Linux/WSL.
[ -n "${BASH_VERSION:-}" ] || exec bash "$0" "$@"      # the list of tests starts every run.sh with sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
work=${TMPDIR:-/tmp}/davtest
rm -rf "$work"
mkdir -p "$work"
. "$repo/test/smb/objs.sh"
. "$repo/test/archive/objs.sh"
build() {   # <binary> <root>
  clang -std=gnu11 -g -fsanitize=address,undefined -Wall -Wextra -Werror -DPS5TM_HOST_TEST -DPS5TM_NO_THREAD_WRAP -DPS5TM_SMB_CONNECT_S=3 -DPS5TM_SMB_REPLY_S=3 \
    -DPS5TM_SMB_FILE="\"$2/netz.json\"" -DFM_ROOT="\"$2/root\"" -I"$repo/src" -I"$repo/src/third_party" -I"$repo/src/third_party/miniz" -I"$repo/test/include" $SMB_INC \
    "$here/test.c" "$repo/src/filemgr.c" "$repo/src/ntfsvol.c" "$repo/src/smbvol.c" "$repo/src/ftpvol.c" "$repo/src/davvol.c" "$repo/src/third_party/cJSON.c" "$repo"/src/third_party/ntfsb/{ntfs,ntfs_write,bdev,part,utf}.c \
    "$repo/src/archive.c" "$repo/src/arcstream.c" $ARC_OBJS $SMB_OBJS -lpthread -o "$1"
}
python3 -c 'print(1)' >/dev/null
srv="$work/srv"
mkdir -p "$srv/Spiele/Ordner/tief" "$srv/Spiele/leer" "$srv/Bilder & mehr" "$srv/Musik"
python3 - "$srv/Spiele" <<'P'
import os, sys
r = sys.argv[1]
open(r + "/gross.bin", "wb").write(bytes((i * 131 + (i >> 9)) & 255 for i in range(5 * 1024 * 1024 + 12345)))
open(r + "/notiz.txt", "w").write("Hallo Netz")
open(r + "/leer.txt", "w").close()
open(r + "/Ordner/Übung ä #1.txt", "w").write("Umlaut")
open(r + "/Ordner/tief/ende.txt", "w").write("Ende")
open(r + "/paket.pkg", "w").write("x")
open(r + "/archiv.zip", "w").write("x")
os.utime(r + "/notiz.txt", (1700000000, 1700000000))
P
pids=()
trap 'for p in "${pids[@]}"; do kill "$p" 2>/dev/null || true; done' EXIT
start() {   # <name> <args>: a server; its port in $port
  local n=$1
  shift
  python3 "$here/server.py" "$srv" "$@" > "$work/$n.out" 2> "$work/$n.err" &
  pids+=($!)
  for _ in $(seq 100); do grep -q port "$work/$n.out" 2>/dev/null && break; sleep 0.05; done
  port=$(sed -n 's/^port //p' "$work/$n.out")
}
fail=0
run() {     # <name> <mode> <server args>: each in a folder of its own, all at the same time
  local n=$1 m=$2
  shift 2
  start "$n" "$@"
  mkdir -p "$work/$n"
  { local rc=0; { build "$work/$n/test" "$work/$n" && timeout 170 "$work/$n/test" "$m" "127.0.0.1:$port"; } > "$work/$n.log" 2>&1 || rc=$?; echo "$rc" > "$work/$n.rc"; } &
  jobs_+=($!)
}
jobs_=()
names="apache iis cloud old basic both digestold guest ntlm ssh tls https web web404 silent"
run apache full --auth digest --idle 3
run iis style --style iis --auth basic
run cloud style --style cloud
run old style --style old --auth digest
run basic login --auth basic
wait "${jobs_[@]}"
jobs_=()
one() {     # <name> <mode> <server args>: with a program that is there already, one after the other
  local n=$1 m=$2 rc=0
  shift 2
  start "$n" "$@"
  timeout 100 "$work/basic/test" "$m" "127.0.0.1:$port" > "$work/$n.log" 2>&1 || rc=$?
  echo "$rc" > "$work/$n.rc"
}
rm -rf "$work/basic/root" "$work/basic/netz.json"
one both login --auth both
rm -rf "$work/basic/root" "$work/basic/netz.json"
one digestold login --auth digest-old
one guest guest
one ntlm ntlm --auth ntlm
for g in ssh tls https web web404 silent; do one "$g" "$g" --greet "$g"; done
for n in $names; do
  sed "s/^/   $n: /" "$work/$n.log" | tail -25
  [ "$(cat "$work/$n.rc")" = 0 ] || { echo "FAIL $n (exit $(cat "$work/$n.rc"))"; fail=1; }
  if [ -s "$work/$n.err" ]; then echo "FAIL $n, the server says:"; head -5 "$work/$n.err"; fail=1; fi
done
[ ! -e "$srv/.geschrieben" ] || { echo "FAIL something asked the server to write"; fail=1; }
[ "$fail" = 0 ] || exit 1
echo "ok: dav (file manager on WebDAV servers: Apache, IIS, behind a proxy, HTTP/1.0, Basic, Digest, and servers that refuse)"
