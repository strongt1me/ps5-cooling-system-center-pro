/* Host test driver of src/emuzip.c: emuzip <zip> <title id> <empty folder> [stop after N bytes]. Prints one line:
 * "ok <content version> <total> <files>", "stopped" or "error <sentence>". See run.py. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "emuzip.h"

/* fsync is wrapped (run.sh): every file written has to be waited for once. FAIL_SMALL_SYNC makes that fail for the small ones. */
static uint32_t g_synced;
int __real_fsync(int fd);
int __wrap_fsync(int fd);
int
__wrap_fsync(int fd) {
  struct stat st;
  if(fstat(fd, &st) == 0 && S_ISREG(st.st_mode)) {
    if(st.st_size < (256 << 10) && getenv("FAIL_SMALL_SYNC")) { errno = EIO; return -1; }
    g_synced++;
  }
  return __real_fsync(fd);
}

static uint64_t g_stop;

static int
tick(void *ctx, uint64_t done) {
  (void)ctx;
  return g_stop && done >= g_stop;
}

int
main(int argc, char **argv) {
  if(argc < 4) return 2;
  if(argc > 4) g_stop = strtoull(argv[4], NULL, 10);
  emuzip_t *z = NULL;
  char err[200] = "", cv[16] = "";
  uint64_t total = 0;
  uint32_t files = 0;
  if(emuzip_open(argv[1], &z, err, sizeof err) != 0) { printf("error %s\n", err); return 0; }
  if(emuzip_find_app(z, argv[2], cv, sizeof cv, &total, &files, err, sizeof err) != 0) {
    printf("error %s\n", err);
    emuzip_close(z);
    return 0;
  }
  int rc = emuzip_extract(z, argv[3], tick, NULL, err, sizeof err);
  emuzip_close(z);
  if(rc == 1) printf("stopped\n");
  else if(rc != 0) printf("error %s\n", err);
  else if(g_synced != files) printf("error %u of %u files waited for\n", g_synced, files);
  else printf("ok %s %llu %u\n", cv, (unsigned long long)total, files);
  return 0;
}
