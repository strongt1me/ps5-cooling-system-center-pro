/* Where ShadowMountPlus mounts an image (its sm_image.c, build_image_mount_point_for_fs, 1.7beta12): /mnt/shadowmnt/<file name without its ending,
   cut when it is too long>_<FNV-1a of the whole path, eight hex digits>. So the mount table of the kernel alone says whether exactly this image is
   mounted - also while ShadowMountPlus holds it for a moment to register a new game, before its list names it (17.12.2026). */
#ifndef PS5TM_SMPMOUNT_H
#define PS5TM_SMPMOUNT_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* 1 when `on`, a name of the mount table, is the place of the image `path` (a path as ShadowMountPlus knows it). */
static inline int
smp_mount_is_of(const char *on, const char *path) {
  static const char base[] = "/mnt/shadowmnt/";
  const char *file = strrchr(path, '/');
  if(!file || strncmp(on, base, sizeof(base) - 1)) return 0;
  on += sizeof(base) - 1;
  file++;
  const char *dot = strrchr(file, '.');
  const size_t stem = dot ? (size_t)(dot - file) : strlen(file), n = strlen(on);
  uint32_t h = 2166136261u;
  for(const char *p = path; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
  char tail[16];
  snprintf(tail, sizeof(tail), "_%08x", (unsigned)h);
  return n > 9 && n - 9 <= stem && !strcmp(on + n - 9, tail) && !strncmp(on, file, n - 9);
}

#endif
