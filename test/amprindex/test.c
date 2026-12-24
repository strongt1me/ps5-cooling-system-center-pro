/* Host test, see run.sh. */
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "ps5tm.h"
#include "third_party/cJSON.h"

static int g_checks, g_fails, g_packed;
#define CHECK(c, ...) do { g_checks++; if(!(c)) { g_fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

#define ID   "PPSA99998"
#define GAME ROOT "/games/" ID
#define BP   ROOT "/games/backports/" ID

/* ---------------------------------------------------------------- stand-ins for the rest of the app */

void ps5tm_log(const char *level, const char *code, const char *fmt, ...) { (void)level; (void)code; (void)fmt; }
int
ps5tm_thread_create(pthread_t *t, const pthread_attr_t *a, void *(*fn)(void *), void *arg) {
  return (pthread_create)(t, a, fn, arg);              /* in brackets: the C library's, not the macro of ps5tm.h */
}
uint64_t ps5tm_mono_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000; }
int  ps5tm_procmgr_title_running(const char *id) { (void)id; return 0; }
int  ps5tm_jobs_busy_except(int self, int file_only, char *what, size_t n) { (void)self; (void)file_only; if(n) what[0] = 0; return 0; }
void ps5tm_powerguard_hold(void) {}
void ps5tm_powerguard_release(void) {}
void ps5tm_library_forget_at(const char *at) { (void)at; }
const char *ps5tm_amprlib_smp_key(void) { return "update_emulators"; }
int  ps5tm_lz4_packed_dir(const char *dir) { (void)dir; return g_packed; }
void ps5tm_hist_add(const char *kind, const char *title, const char *detail, const char *result, const char *error, uint64_t bytes, uint64_t ms) {
  (void)kind; (void)title; (void)detail; (void)result; (void)error; (void)bytes; (void)ms;
}

#include "library.inc"                       /* ps5tm_backport_dir of src/library.c */

int
ps5tm_library_delete_info(const char *id, ps5tm_libdel_t *out) {
  if(strcmp(id, ID)) return -1;
  memset(out, 0, sizeof(*out));
  snprintf(out->path, sizeof(out->path), "%s", GAME);
  snprintf(out->format, sizeof(out->format), "folder");
  snprintf(out->name, sizeof(out->name), "Test");
  return 0;
}

/* ---------------------------------------------------------------- files and the index as the game's APR-EMU reads it */

static void
put(const char *path, size_t size) {
  char p[1024];
  snprintf(p, sizeof(p), "%s", path);
  for(char *s = p + 1; *s; s++) if(*s == '/') { *s = 0; (void)mkdir(p, 0777); *s = '/'; }
  FILE *f = fopen(p, "wb");
  if(!f) { perror(p); exit(2); }
  for(size_t i = 0; i < size; i++) fputc('x', f);
  fclose(f);
}

static int is_file(const char *path) { struct stat st; return lstat(path, &st) == 0 && S_ISREG(st.st_mode); }

static uint64_t le(const uint8_t *p, int n) { uint64_t v = 0; for(int i = n; i-- > 0;) v = v << 8 | p[i]; return v; }

/* The size the index at path names for /app0/<rel>, looked up through its hash table as the runtime does it; -1: not named, -2: no index. */
static long long
named(const char *path, const char *rel, uint64_t *count) {
  static uint8_t b[1 << 20];
  FILE *f = fopen(path, "rb");
  if(!f) return -2;
  const size_t n = fread(b, 1, sizeof(b), f);
  fclose(f);
  if(n < 48 || memcmp(b, "AMPRIDX3", 8)) return -2;
  const uint64_t cnt = le(b + 16, 8), hoff = le(b + 32, 8), slots = le(b + 44, 4);
  if(count) *count = cnt;
  char key[1024];
  snprintf(key, sizeof(key), "/app0/%s", rel);
  for(char *c = key; *c; c++) if(*c >= 'A' && *c <= 'Z') *c = (char)(*c + 32);
  uint64_t h = 1469598103934665603ull;
  for(const char *c = key; *c; c++) { h ^= (uint8_t)*c; h *= 1099511628211ull; }
  for(uint64_t i = 0; i < slots; i++) {
    const uint8_t *s = b + hoff + ((h + i) & (slots - 1)) * 16;
    if(s + 16 > b + n) return -2;
    if(!le(s, 8)) return -1;
    if(le(s, 8) != h) continue;
    /* the record's number, from 0 or 1 on: both are tried, the name decides */
    for(int d = 0; d < 2; d++) {
      const uint64_t r = le(s + 8, 4) - (uint64_t)d;
      if(r >= cnt) continue;
      const uint8_t *rec = b + 48 + r * 24;
      const uint64_t po = le(rec, 4), pl = le(rec + 4, 4);
      if(pl == strlen(key) && !strncasecmp((const char *)b + 48 + cnt * 24 + po, key, pl)) return (long long)le(rec + 8, 8);
    }
  }
  return -1;
}

/* The app's own job for the index, up to its end: 1 done, 0 failed. */
static int
job(char *err, size_t n) {
  err[0] = 0;
  if(ps5tm_ampr_start(ID, err, n) != 200) return 0;
  for(int i = 0; i < 1000 && ps5tm_ampr_busy(); i++) usleep(10 * 1000);
  cJSON *o = ps5tm_ampr_status();
  const cJSON *st = cJSON_GetObjectItem(o, "state"), *e = cJSON_GetObjectItem(o, "error");
  const int done = cJSON_IsString(st) && !strcmp(st->valuestring, "done");
  if(cJSON_IsString(e)) snprintf(err, n, "%s", e->valuestring);
  cJSON_Delete(o);
  return done;
}

int
main(void) {
  char err[600] = "";
  uint64_t cnt = 0;
  unsigned files = 0, coll = 0;
  const char *idx = GAME "/ampr_emu.index", *bidx = BP "/ampr_emu.index";

  /* a game without a backport folder */
  put(GAME "/eboot.bin", 100);
  put(GAME "/data/both.pak", 1000);
  put(GAME "/data/game.pak", 2000);
  CHECK(job(err, sizeof(err)), "job: %s", err);
  CHECK(named(idx, "data/game.pak", &cnt) == 2000 && cnt == 3, "plain: %llu files", (unsigned long long)cnt);
  CHECK(named(idx, "data/new.pak", NULL) == -1, "a file that is nowhere is named");

  /* the backport folder brings a file, replaces one, and spells it in another case */
  put(BP "/data/new.pak", 333);
  put(BP "/data/BOTH.pak", 77);
  put(BP "/fakelib/libSceAmpr.sprx", 50);
  put(BP "/apr_emu.log", 5);
  CHECK(job(err, sizeof(err)), "job: %s", err);
  CHECK(named(idx, "data/new.pak", &cnt) == 333, "the file that is only in the backport folder is missing: the game would not start");
  CHECK(named(idx, "data/both.pak", NULL) == 77, "size of the replaced file: %lld", named(idx, "data/both.pak", NULL));
  CHECK(named(idx, "data/game.pak", NULL) == 2000 && named(idx, "eboot.bin", NULL) == 100, "the game's own files");
  CHECK(named(idx, "fakelib/libSceAmpr.sprx", NULL) == 50, "the APR-EMU file of the backport folder");
  CHECK(named(idx, "apr_emu.log", NULL) == -1, "APR-EMU's own log is named");
  CHECK(cnt == 5, "%llu files", (unsigned long long)cnt);
  CHECK(!is_file(bidx), "the index went to the backport folder: the packers look for it in the game");
  CHECK(is_file(GAME "/ampr_emu.index.bak"), "the old index was not kept");

  /* an index in the backport folder hides the game's: set aside, not lost */
  put(BP "/ampr_emu.index.bak", 3);
  CHECK(rename(idx, bidx) == 0, "rename");
  int http = 0;
  cJSON *o = ps5tm_ampr_info(ID, &http);
  CHECK(cJSON_IsTrue(cJSON_GetObjectItem(o, "has_index")) && cJSON_GetObjectItem(o, "files")->valueint == 5, "the index the game sees is not shown");
  CHECK(cJSON_IsString(cJSON_GetObjectItem(o, "backport_dir")) && !strcmp(cJSON_GetObjectItem(o, "backport_dir")->valuestring, BP), "the backport folder is not named");
  cJSON_Delete(o);
  put(BP "/data/later.pak", 9);
  CHECK(job(err, sizeof(err)), "job: %s", err);
  CHECK(!is_file(bidx), "the old index still hides the new one");
  CHECK(named(BP "/ampr_emu.index.bak", "data/new.pak", NULL) == 333, "the old index is gone");
  CHECK(named(idx, "data/later.pak", &cnt) == 9 && cnt == 6, "%llu files", (unsigned long long)cnt);

  /* converting: the backport folder over the finished image counts, and nothing in it is touched */
  put(ROOT "/other/backports/" ID " Name/data/only.pak", 12);
  put(ROOT "/other/backports/" ID " Name/ampr_emu.index", 4);
  CHECK(ps5tm_ampr_build_game(GAME, ROOT "/other/" ID ".exfat", ID, &files, &coll, NULL, err, sizeof(err)) == 0, "%s", err);
  CHECK(named(idx, "data/only.pak", NULL) == 12 && named(idx, "data/new.pak", NULL) == -1 && files == 4 && coll == 0, "%u files, %u collisions", files, coll);
  CHECK(is_file(ROOT "/other/backports/" ID " Name/ampr_emu.index") && is_file(BP "/data/new.pak"), "a file of a backport folder is gone");

  /* without an id (a folder that is no game of the list): that folder alone */
  CHECK(ps5tm_ampr_build_game(GAME, NULL, NULL, &files, &coll, NULL, err, sizeof(err)) == 0 && files == 3, "%u files", files);

  /* the common folder of the console, when there is none beside the game */
  CHECK(rename(ROOT "/games/backports", ROOT "/games/away") == 0, "rename");
  put(ROOT "/homebrew/backports/" ID "/data/common.pak", 21);
  CHECK(job(err, sizeof(err)), "job: %s", err);
  CHECK(named(idx, "data/common.pak", &cnt) == 21 && cnt == 4, "%llu files", (unsigned long long)cnt);

  /* a packed game keeps its index */
  g_packed = 1;
  CHECK(!job(err, sizeof(err)) && strstr(err, "LZ4-Paketen"), "packed: %s", err);

  printf("amprindex: %d checks, %d failed\n", g_checks, g_fails);
  return g_fails ? 1 : 0;
}
