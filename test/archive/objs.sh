# The third-party objects src/archive.c and src/arcstream.c need, built once with AddressSanitizer: sets ARC_OBJS ($repo: the project's folder).
arc_o=${TMPDIR:-/tmp}/ps5tm-arcobj
mkdir -p "$arc_o"
ARC_OBJS=
for f in "$repo"/src/third_party/miniz/miniz_tinfl.c "$repo"/src/third_party/libdeflate/lib/crc32.c "$repo"/src/third_party/libdeflate/lib/utils.c \
         "$repo"/src/third_party/libdeflate/lib/x86/cpu_features.c "$repo"/src/third_party/lzma/*.c; do
  o="$arc_o/$(basename "$f").o"
  ARC_OBJS="$ARC_OBJS $o"
  if [ ! -f "$o" ] || [ "$f" -nt "$o" ]; then
    { gcc -std=gnu11 -O1 -g -fsanitize=address -w -DMINIZ_NO_ARCHIVE_APIS -DMINIZ_NO_DEFLATE_APIS -DMINIZ_NO_ZLIB_APIS -DMINIZ_NO_TIME -DZ7_PPMD_SUPPORT \
        -I"$repo/src/third_party" -I"$repo/src/third_party/libdeflate" -I"$repo/src/third_party/miniz" -c -o "$o.$$" "$f" && mv "$o.$$" "$o"; } &
  fi
done
wait
