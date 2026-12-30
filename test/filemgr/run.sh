#!/usr/bin/env bash
# Builds src/filemgr.c for the PC with real cJSON and runs conflict_test.c on a scratch folder (needs clang, Linux/WSL).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
work=${TMPDIR:-/tmp}/fmtest
rm -rf "$work"
mkdir -p "$work"
. "$repo/test/smb/objs.sh"                     # network shares (tested in test/smb)
. "$repo/test/archive/objs.sh"                 # ZIP and 7z (tested in test/archive and test/ntfsfm)
clang -g -fsanitize=address,undefined -Wall -Wextra -DPS5TM_HOST_TEST -DPS5TM_NO_THREAD_WRAP \
  -DFM_TEST_HOOK=fm_slow -DFM_TEST_HOOK_COUNT=fm_count_slow -DFM_DELPLAN_BUDGET_MS='fm_delplan_ms()' -DFM_UNDO_MAX=20u -DFM_TEST_HOOK_READ=fm_read_probe -DFM_TEST_FSTYPE=fm_fstype -DFM_TEST_GONE=fm_gone -DFM_ROOT="\"$work/root\"" -DPS5TM_SMB_FILE="\"$work/root/data/PS5-Cooling-Center/files-network.json\"" -I"$repo/src" -I"$repo/src/third_party" -I"$repo/src/third_party/miniz" -I"$repo/test/include" $SMB_INC \
  "$here/conflict_test.c" "$repo/src/filemgr.c" "$repo/src/ntfsvol.c" "$repo/src/third_party/cJSON.c" \
  "$repo/src/third_party/ntfsb/ntfs.c" "$repo/src/third_party/ntfsb/ntfs_write.c" "$repo/src/third_party/ntfsb/bdev.c" "$repo/src/third_party/ntfsb/part.c" "$repo/src/third_party/ntfsb/utf.c" \
  "$repo/src/archive.c" "$repo/src/arcstream.c" "$repo/src/smbvol.c" "$repo/src/ftpvol.c" "$repo/src/davvol.c" $ARC_OBJS $SMB_OBJS -lpthread -Wl,--wrap=lstat -Wl,--wrap=stat -o "$work/conflict_test"
"$work/conflict_test"
