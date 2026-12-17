/* SPDX-License-Identifier: GPL-3.0-or-later
 * Places of a new file that nothing is written to (17.12.2026).
 *
 * A hole that ftruncate or lseek leaves reads as zeros on the drives of a PC. On the console's own drive (/data) it does not: the blocks come
 * back with what an older, deleted file had in them. Found in the decrypted files of a dump: the room between their segments held such leftovers,
 * and they would have gone along with the dump. So whoever leaves room in a file writes the zeros itself. */

#ifndef PS5TM_ZEROFILL_H
#define PS5TM_ZEROFILL_H

#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>

typedef struct {
  uint64_t from, to;       /* to is the first byte behind */
} ps5tm_span_t;

/* Writes zeros over [from, to). 0, or -1 with errno. */
static inline int
ps5tm_zero_range(int fd, uint64_t from, uint64_t to) {
  static const char zero[16384];
  while(from < to) {
    const size_t n = to - from < sizeof(zero) ? (size_t)(to - from) : sizeof(zero);
    const ssize_t w = pwrite(fd, zero, n, (off_t)from);
    if(w < 0 && errno == EINTR) continue;
    if(w <= 0) {
      if(w == 0) errno = EIO;
      return -1;
    }
    from += (uint64_t)w;
  }
  return 0;
}

static inline int
ps5tm_span_cmp(const void *a, const void *b) {
  const uint64_t x = ((const ps5tm_span_t *)a)->from, y = ((const ps5tm_span_t *)b)->from;
  return x < y ? -1 : x > y;
}

/* Writes zeros over everything below size that none of the n written spans covers (they get sorted; they may overlap). 0, or -1 with errno. */
static inline int
ps5tm_zero_gaps(int fd, ps5tm_span_t *span, size_t n, uint64_t size) {
  uint64_t at = 0;
  if(n > 1) qsort(span, n, sizeof(*span), ps5tm_span_cmp);
  for(size_t i = 0; i < n && at < size; i++) {
    if(span[i].from > at && ps5tm_zero_range(fd, at, span[i].from < size ? span[i].from : size) != 0) return -1;
    if(span[i].to > at) at = span[i].to;
  }
  return at < size ? ps5tm_zero_range(fd, at, size) : 0;
}

#endif
