#!/bin/sh
# Host test of the download and update of the "Emulatoren" area (src/emustore.c) - Linux/WSL, gcc and python3:
#   sh test/emuupdate/run.sh
# The console and the network are stubbed; the exchange of the folders runs for real, in a scratch folder.
set -e
cd "$(dirname "$0")/../.."
OUT=${EMUUPDATEOUT:-$HOME/.cache/ps5tm-emuupdate}
chmod -R u+rwx "$OUT/work" 2>/dev/null || true
rm -rf "$OUT/work"
mkdir -p "$OUT/work/new/sce_sys"
for f in src/third_party/cJSON.c src/third_party/miniz/miniz_tinfl.c src/third_party/libdeflate/lib/crc32.c src/third_party/libdeflate/lib/utils.c \
         src/third_party/libdeflate/lib/x86/cpu_features.c src/third_party/monocypher/monocypher.c src/third_party/monocypher/monocypher-ed25519.c; do
  o="$OUT/$(basename "$f" .c).o"
  if [ ! -f "$o" ] || [ "$f" -nt "$o" ]; then
    gcc -std=gnu11 -O1 -w -DMINIZ_NO_ARCHIVE_APIS -DMINIZ_NO_DEFLATE_APIS -DMINIZ_NO_ZLIB_APIS -DMINIZ_NO_TIME \
        -Isrc/third_party -Isrc/third_party/libdeflate -Isrc/third_party/miniz -Isrc/third_party/monocypher -c -o "$o" "$f"
  fi
done
echo NEW > "$OUT/work/new/eboot.bin"
echo '{"titleId":"PPSA99999","contentVersion":"01.001.000"}' > "$OUT/work/new/sce_sys/param.json"
(cd "$OUT/work/new" && python3 -I -c 'import zipfile; z = zipfile.ZipFile("../new.zip", "w"); z.write("eboot.bin"); z.write("sce_sys/param.json"); z.close()')
gcc -std=gnu11 -D_GNU_SOURCE -DPS5TM_DATA_DIR="\"$OUT/work/appdata\"" -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror \
    -Wno-unused-parameter -Isrc -Isrc/third_party -Wl,--wrap=rename \
    -o "$OUT/test" test/emuupdate/test.c src/emucat.c src/emuzip.c src/sha256.c "$OUT/cJSON.o" "$OUT/miniz_tinfl.o" "$OUT/crc32.o" "$OUT/utils.o" \
    "$OUT/cpu_features.o" "$OUT/monocypher.o" "$OUT/monocypher-ed25519.o" -lm -lpthread
ASAN_OPTIONS=detect_leaks=0 "$OUT/test" "$OUT/work"
