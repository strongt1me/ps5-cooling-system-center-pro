#!/bin/sh
# Host test of src/emuzip.c (unpacking an emulator's archive) - Linux/WSL, gcc, python3:
#   sh test/emuzip/run.sh
set -e
cd "$(dirname "$0")/../.."
OUT=${EMUZIPOUT:-$HOME/.cache/ps5tm-emuzip}
mkdir -p "$OUT/obj"
for f in src/third_party/cJSON.c src/third_party/miniz/miniz_tinfl.c src/third_party/libdeflate/lib/crc32.c \
         src/third_party/libdeflate/lib/utils.c src/third_party/libdeflate/lib/x86/cpu_features.c; do
  o="$OUT/obj/$(echo "$f" | tr '/' '_').o"
  if [ ! -f "$o" ] || [ "$f" -nt "$o" ]; then
    gcc -std=gnu11 -O1 -w -DMINIZ_NO_ARCHIVE_APIS -DMINIZ_NO_DEFLATE_APIS -DMINIZ_NO_ZLIB_APIS -DMINIZ_NO_TIME \
        -Isrc/third_party -Isrc/third_party/libdeflate -Isrc/third_party/miniz -c -o "$o" "$f"
  fi
done
gcc -std=gnu11 -D_DEFAULT_SOURCE -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror -Isrc -Isrc/third_party -Wl,--wrap=fsync \
  -o "$OUT/emuzip" test/emuzip/cli.c src/emuzip.c "$OUT/obj"/*.o
python3 -I test/emuzip/run.py "$OUT/emuzip" "$OUT/work"
