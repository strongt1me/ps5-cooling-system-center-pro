/* Host test of src/tilekeep.c: the empty blocker file that keeps the tile of a helper program away only while the app starts it.
   Time is faked (ps5tm_mono_ms), the folder is a temporary one (-DPS5TM_TILE_BASE). Needs gcc and pthreads on Linux/WSL. */
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ps5tm.h"

#undef pthread_create
int ps5tm_thread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start)(void *), void *arg) { return pthread_create(thread, attr, start, arg); }
void ps5tm_log(const char *level, const char *code, const char *fmt, ...) { (void)level; (void)code; (void)fmt; }
static volatile uint64_t g_now = 1000000;
uint64_t ps5tm_mono_ms(void) { return g_now; }

static int g_fail, g_n;
#define CHECK(c) do { g_n++; if(!(c)) { g_fail++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while(0)

static char g_base[400];
static const char *K = "KRKN00001";

static char *P(const char *id) { static char b[600]; snprintf(b, sizeof b, "%s/%s", g_base, id); return b; }
static int is_empty_file(const char *id) { struct stat st; return lstat(P(id), &st) == 0 && S_ISREG(st.st_mode) && st.st_size == 0; }
static int gone(const char *id) { struct stat st; return lstat(P(id), &st) != 0; }
static void touch(const char *id, const char *content) { FILE *f = fopen(P(id), "w"); if(f) { fputs(content, f); fclose(f); } }
static void make_tile(const char *id) {
  char b[700];
  mkdir(P(id), 0755);
  snprintf(b, sizeof b, "%s/sce_sys", P(id)); mkdir(b, 0755);
  snprintf(b, sizeof b, "%s/sce_sys/param.json", P(id)); FILE *f = fopen(b, "w"); if(f) { fputs("{}", f); fclose(f); }
}
static void clean(const char *id) { char b[900]; snprintf(b, sizeof b, "rm -rf '%s'", P(id)); if(system(b)) {} }
/* the waiting thread polls once a second: let real time pass (it is short) and move the fake time on */
static void wait_for_worker(void) { for(int i = 0; i < 30; i++) { usleep(100 * 1000); } }

int
main(int argc, char **argv) {
  if(argc < 2) return 2;
  snprintf(g_base, sizeof g_base, "%s", argv[1]);

  /* 1. no tile: an empty file takes the place */
  clean(K);
  ps5tm_tile_keep_away(K, "Kraken Mount");
  CHECK(is_empty_file(K));
  /* 2. release takes only an empty regular file */
  ps5tm_tile_release(K);
  CHECK(gone(K));
  /* 3. a file with content is never taken away */
  touch(K, "x");
  ps5tm_tile_release(K);
  CHECK(!gone(K));
  clean(K);
  /* 4. a real tile (folder with param.json) stays, no file beside it, release does not touch it */
  make_tile(K);
  ps5tm_tile_keep_away(K, "Kraken Mount");
  { struct stat st; CHECK(lstat(P(K), &st) == 0 && S_ISDIR(st.st_mode)); }
  ps5tm_tile_release(K);
  { struct stat st; CHECK(lstat(P(K), &st) == 0 && S_ISDIR(st.st_mode)); }
  clean(K);
  /* 5. an empty folder is no tile: it is replaced by the file */
  mkdir(P(K), 0755);
  ps5tm_tile_keep_away(K, "Kraken Mount");
  CHECK(is_empty_file(K));
  ps5tm_tile_release(K);
  CHECK(gone(K));
  /* 6. a folder with something but no param.json (not empty) is left alone: no file, no removal */
  { char b[700]; mkdir(P(K), 0755); snprintf(b, sizeof b, "%s/other", P(K)); FILE *f = fopen(b, "w"); if(f) fclose(f); }
  ps5tm_tile_keep_away(K, "Kraken Mount");
  { struct stat st; CHECK(lstat(P(K), &st) == 0 && S_ISDIR(st.st_mode)); }
  clean(K);
  /* 7. release_later: the file is there before the time, gone after it */
  ps5tm_tile_keep_away(K, "Kraken Mount");
  ps5tm_tile_release_later(K, 2);
  CHECK(is_empty_file(K));
  g_now += 3000;
  wait_for_worker();
  CHECK(gone(K));
  /* 8. a second start within the wait of the first moves the time: the file of the second start is not taken by the first one's thread */
  ps5tm_tile_keep_away(K, "Kraken Mount");
  ps5tm_tile_release_later(K, 5);
  g_now += 4000;                                   /* nearly due */
  ps5tm_tile_keep_away(K, "Kraken Mount");         /* the second start: the time is held */
  g_now += 2000;                                   /* past the first time, a thread of the first start would release now */
  wait_for_worker();
  CHECK(is_empty_file(K));
  ps5tm_tile_release_later(K, 5);                  /* the second one's own time */
  g_now += 6000;
  wait_for_worker();
  CHECK(gone(K));
  /* 9. release_stale takes the leftovers of both tiles once, and not again within the same run */
  touch("PDFG00001", ""); touch(K, "");
  ps5tm_tile_release_stale();
  CHECK(gone(K) && gone("PDFG00001"));
  touch(K, "");
  ps5tm_tile_release_stale();                      /* second call of the run: no-op */
  CHECK(is_empty_file(K));
  clean(K);

  printf("tilekeep: %d checks, %d failed\n", g_n, g_fail);
  return g_fail ? 1 : 0;
}
