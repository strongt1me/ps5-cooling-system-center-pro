#!/usr/bin/env bash
# Network shares in the file manager (21.12.2026): src/filemgr.c (fm_net.inc, fm_ntfs.inc), src/smbvol.c and libsmb2 against a small SMB 2 server
# written for this test (server.py, nothing of libsmb2 in it) in five ways: SMB 2.1, SMB 2.1 with required signing, SMB 2.0.2 with small reads,
# SMB 3.0.2, and one that wants a login. With Samba installed (smbd, pdbedit) also against that. Needs clang, gcc, python3; Linux/WSL.
[ -n "${BASH_VERSION:-}" ] || exec bash "$0" "$@"      # the list of tests starts every run.sh with sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
work=${TMPDIR:-/tmp}/smbtest
PATH="$PATH:/usr/sbin:/sbin"
rm -rf "$work"
mkdir -p "$work"
. "$here/objs.sh"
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
os.symlink("notiz.txt", r + "/verweis")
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
run() {     # <name> <mode> <server args>
  local n=$1 m=$2
  shift 2
  start "$n" "$@"
  mkdir -p "$work/$n"
  build "$work/$n/test" "$work/$n"
  { local rc=0; timeout 170 "$work/$n/test" "$m" "127.0.0.1:$port" > "$work/$n.log" 2>&1 || rc=$?; echo "$rc" > "$work/$n.rc"; } &
  jobs_+=($!)
}
jobs_=()
run smb21 full --dialect 0210
run signed login --dialect 0210 --sign --no-guest --no-anonymous
run smb202 short --dialect 0202 --max-read 65536
run smb302 short --dialect 0302
run anon anon --no-guest
run odd odd --no-guest --no-anonymous --odd-anonymous
run smb1 smb1 --smb1
wait "${jobs_[@]}"
for n in smb21 signed smb202 smb302 anon odd smb1; do
  sed "s/^/   $n: /" "$work/$n.log" | tail -25
  [ "$(cat "$work/$n.rc")" = 0 ] || { echo "FAIL $n (exit $(cat "$work/$n.rc"))"; fail=1; }
  if [ -s "$work/$n.err" ]; then echo "FAIL $n, the server says:"; head -5 "$work/$n.err"; fail=1; fi
done
[ ! -e "$srv/.geschrieben" ] || { echo "FAIL something asked the server to write"; fail=1; }

# Samba itself, when it is there (tests.yml installs it): a share as usual and one with required encryption, once with SMB 3.1.1 and required signing, once
# with SMB 3.0.2 and Samba's own signing settings. Both encrypted shares failed until 24.12.2026 (two bugs in libsmb2, see its ORIGIN.md).
if command -v smbd >/dev/null; then
  sm="$work/samba"
  mkdir -p "$sm"/{state,cache,lock,pid,priv,ncalrpc,log}
  me=$(id -un)
  cat > "$sm/smb.conf" <<C
[global]
  smb ports = 4455
  interfaces = lo
  bind interfaces only = yes
  server role = standalone server
  security = user
  passdb backend = tdbsam:$sm/passdb.tdb
  state directory = $sm/state
  cache directory = $sm/cache
  lock directory = $sm/lock
  pid directory = $sm/pid
  private dir = $sm/priv
  ncalrpc dir = $sm/ncalrpc
  log file = $sm/log/smbd.log
  disable spoolss = yes
  load printers = no
  server min protocol = SMB2_02
  server signing = mandatory
[Spiele]
  path = $srv/Spiele
  read only = yes
[Tresor]
  path = $srv/Spiele
  read only = yes
  smb encrypt = required
[Versteckt\$]
  path = $srv/Musik
C
  if printf 'geheim 42ü\ngeheim 42ü\n' | pdbedit -s "$sm/smb.conf" -a -t -u "$me" >"$sm/pw.log" 2>&1; then   # smbpasswd wants root
    build "$work/samba/test" "$work/samba"
    for v in 3.1.1 3.0.2; do
      if [ $v = 3.0.2 ]; then sed -i 's/^  server signing = mandatory$/  server signing = default\n  server max protocol = SMB3_02/' "$sm/smb.conf"; fi
      rm -rf "$sm/netz.json" "$sm/root"
      smbd -F -s "$sm/smb.conf" --debug-stdout > "$sm/out" 2>&1 &
      pid=$!
      pids+=("$pid")
      for _ in $(seq 100); do (exec 3<>/dev/tcp/127.0.0.1/4455) 2>/dev/null && break; sleep 0.1; done
      if timeout 170 "$work/samba/test" samba 127.0.0.1:4455 "$me" > "$work/samba.log" 2>&1; then tail -3 "$work/samba.log" | sed "s/^/   samba $v: /"
      else echo "FAIL samba $v:"; tail -25 "$work/samba.log"; tail -15 "$sm/out"; fail=1; fi
      kill "$pid" 2>/dev/null || true
      wait "$pid" 2>/dev/null || true
    done
  else
    echo "   samba: pdbedit does not work for this user, not tested"; tail -3 "$sm/pw.log"
  fi
else
  echo "   samba: no smbd here, not tested"
fi
[ "$fail" = 0 ] || exit 1
echo "ok: smb (file manager on network shares: SMB 2.0.2, 2.1, 2.1 signed, 3.0.2, guest, anonymous, SMB 1 only)"
