#ifndef PS5TM_SANDBOXREST_H
#define PS5TM_SANDBOXREST_H

#include <stdint.h>

/* What a finished title leaves behind in /mnt/sandbox is cleared away (sandboxrest.c). One line of the mount table: */
typedef struct {
  const char *from, *on, *type;
} ps5tm_sr_mount_t;

void ps5tm_sandboxrest_start(void);
void ps5tm_sandboxrest_step(uint64_t now, const ps5tm_sr_mount_t *m, int n);      /* one look; the host test calls it */

#endif
