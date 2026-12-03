/* Host test shim: the BSD <sys/mount.h> pieces that src/usbeject.c uses (struct statfs with the mount names and the file system id, getfsstat); Linux has
   other ones. */
#ifndef PS5TM_SHIM_SYS_MOUNT_H
#define PS5TM_SHIM_SYS_MOUNT_H
#include <stdint.h>
#include <sys/types.h>
struct statfs {
  char     f_mntfromname[88];
  char     f_mntonname[88];
  char     f_fstypename[16];
  uint64_t f_fsid;                                  /* fsid_t on the console: 8 bytes, read through ps5tm_usb_filesystem_id */
};
#define MNT_NOWAIT 2
int getfsstat(struct statfs *buf, long bufsize, int mode);
#endif
