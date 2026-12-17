/* For host tests, gcc -include: the room that ftruncate and lseek leave in a file holds leftovers here (0xA5), as the blocks of the console's own
 * drive do; on a PC it reads as zeros and nothing would be noticed (17.12.2026, src/zerofill.h). */
#ifndef PS5TM_TEST_OLDBLOCKS_H
#define PS5TM_TEST_OLDBLOCKS_H

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define OLDBLOCKS_BYTE 0xA5

static inline int
oldblocks_grow(int fd, off_t to) {
  struct stat st;
  char b[4096];
  if(fstat(fd, &st) != 0) return -1;
  memset(b, OLDBLOCKS_BYTE, sizeof(b));
  for(off_t at = st.st_size; at < to;) {
    const size_t n = to - at < (off_t)sizeof(b) ? (size_t)(to - at) : sizeof(b);
    const ssize_t w = pwrite(fd, b, n, at);
    if(w <= 0) return -1;
    at += w;
  }
  return 0;
}

static inline int
oldblocks_ftruncate(int fd, off_t len) {
  struct stat st;
  if(fstat(fd, &st) != 0) return -1;
  return len > st.st_size ? oldblocks_grow(fd, len) : ftruncate(fd, len);
}

/* the room shows up once something is written behind it; a test file always gets that */
static inline off_t
oldblocks_lseek(int fd, off_t off, int whence) {
  const off_t at = lseek(fd, off, whence);
  if(at >= 0 && whence == SEEK_SET && oldblocks_grow(fd, at) != 0) return -1;
  return at;
}

#define ftruncate oldblocks_ftruncate
#define lseek     oldblocks_lseek

#endif
