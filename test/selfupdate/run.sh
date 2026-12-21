#!/bin/sh
# Host test of src/selfupdate.c (self-update from the GitHub releases) - Linux/WSL, gcc, python3:
#   sh test/selfupdate/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${SELFUPDOUT:-$HOME/.cache/ps5tm-selfupdate}
rm -rf "$OUT"
mkdir -p "$OUT/data/update" "$OUT/zips" "$OUT/homebrew/FAKE86921/sce_sys"
printf 'OLD' > "$OUT/homebrew/FAKE86921/eboot.bin"
printf 'keep' > "$OUT/homebrew/FAKE86921/keep.txt"
python3 - "$OUT/zips" <<'PYEOF'
import sys, zipfile, os
d = sys.argv[1]
def mk(name, entries, method=zipfile.ZIP_STORED):
    with zipfile.ZipFile(os.path.join(d, name), "w", method) as z:
        for n, data in entries: z.writestr(n, data)
eb = b"NEW-EBOOT PS5CC-VERSION:9.9.9:"
mk("good.zip", [("FAKE86921/eboot.bin", eb), ("FAKE86921/sce_sys/param.json", b"{}")])
mk("evil.zip", [("FAKE86922/eboot.bin", eb), ("FAKE86922/../../evil.txt", b"x")])
mk("abs.zip", [("FAKE86922/eboot.bin", eb), ("/FAKE86922/x", b"x")])
mk("other.zip", [("FAKE86921/eboot.bin", eb)])
mk("deflated.zip", [("FAKE86922/eboot.bin", eb * 50)], zipfile.ZIP_DEFLATED)
mk("noeboot.zip", [("FAKE86922/sce_sys/param.json", b"{}")])
mk("crc.zip", [("FAKE86922/eboot.bin", eb)])
b = bytearray(open(os.path.join(d, "crc.zip"), "rb").read())
i = b.find(eb); b[i] ^= 1
open(os.path.join(d, "crc.zip"), "wb").write(b)
PYEOF
gcc -std=gnu11 -D_DEFAULT_SOURCE -DPS5TM_HOST_TEST -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Isrc -Isrc/third_party -Isrc/third_party/bearssl/inc \
  -DPS5TM_DATA_DIR=\"$OUT/data\" -DSU_HOMEBREW=\"$OUT/homebrew\" -DSU_HOMEBREW_TEST=\"$OUT/homebrew\" -DSU_STAGE_TEST=\"$OUT/data/update/stage\" \
  -Wno-unknown-pragmas -o "$OUT/test" test/selfupdate/test.c src/selfupdate.c src/selfcopies.c src/sha256.c src/third_party/cJSON.c -lpthread
timeout 120 "$OUT/test" "$OUT/zips"
