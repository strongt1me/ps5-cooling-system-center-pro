/* The name of a finished file forced to the disk (30.12.2026, until then only in imgedit.c). A result is written under a name of its own, synced and
 * renamed; the new name stays in memory until the folder is synced too. What replaces an original is only safe once that is done: after a power cut
 * the original could be deleted and the result still have its temporary name, which the app clears away as a rest. */
#ifndef PS5TM_SYNCDIR_H
#define PS5TM_SYNCDIR_H

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* the folder that holds the file or folder `path`; nothing is said when the file system does not know it */
static inline void
ps5tm_sync_dir_of(const char *path) {
  char d[1100];
  if(snprintf(d, sizeof(d), "%s", path) >= (int)sizeof(d)) return;
  char *s = strrchr(d, '/');
  if(!s) return;
  if(s == d) s[1] = 0; else *s = 0;
  const int fd = open(d, O_RDONLY);
  if(fd >= 0) { (void)fsync(fd); close(fd); }
}

/* a finished game folder: the files that make it a game got their names last (sce_sys/param.json, param.sfo), and then the folder itself */
static inline void
ps5tm_sync_game_names(const char *folder) {
  char p[1100];
  if(snprintf(p, sizeof(p), "%s/sce_sys/param.json", folder) < (int)sizeof(p)) ps5tm_sync_dir_of(p);
  ps5tm_sync_dir_of(folder);
}

#endif
