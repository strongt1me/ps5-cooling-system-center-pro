# libsmb2 for the host tests, built once with AddressSanitizer: sets SMB_OBJS and SMB_INC ($repo: the project's folder; the path of the project
# must hold no spaces for SMB_INC, so the headers are linked into the object folder).
smb_o=${TMPDIR:-/tmp}/ps5tm-smbobj
smb_l="$repo/src/third_party/libsmb2"
mkdir -p "$smb_o"
ln -sfn "$smb_l/include" "$smb_o/include"
SMB_INC="-I$smb_o/include"
SMB_OBJS=
smb_new=
[ -f "$smb_o/built" ] && smb_new=$(find "$smb_l" "$repo/test/smb/config.h" -name "*.h" -newer "$smb_o/built" | head -1)
[ -f "$smb_o/built" ] || smb_new=all
for f in "$smb_l"/lib/*.c; do
  o="$smb_o/$(basename "$f").o"
  SMB_OBJS="$SMB_OBJS $o"
  if [ -n "$smb_new" ] || [ ! -f "$o" ] || [ "$f" -nt "$o" ]; then
    { gcc -std=gnu11 -O1 -g -fsanitize=address -w -DHAVE_CONFIG_H '-D_U_=__attribute__((unused))' -D_FILE_OFFSET_BITS=64 \
        -I"$repo/test/smb" -I"$smb_l/include" -I"$smb_l/include/smb2" -I"$smb_l/lib" -c -o "$o.$$" "$f" && mv "$o.$$" "$o"; } &
  fi
done
wait
touch "$smb_o/built"
