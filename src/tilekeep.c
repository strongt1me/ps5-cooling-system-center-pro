/* Keeps the home-screen tile of a helper program away while THIS app starts it (14.11.2026, wish of the user: Dump Forge "ohne Kachel, wie bei
 * Kraken Mount und PS4Mount"; 03.12.2026: only while the app starts it, not for good).
 *
 * Kraken Mount (kraken.c) and Dump Forge (dumpforge.c) are programs of their own, and each makes a tile of its own at every start:
 * /user/app/<title id> with sce_sys/param.json, registered with the system. When the app starts one of them it wants only its page or its
 * format, no tile. Both programs leave the place alone when /user/app/<title id> exists and is not a folder (Kraken Mount: ensure_tile,
 * when its marker is missing, up to 0.3.1; from 0.3.2 its mkdir of <title id>/sce_sys fails on the file; Dump Forge: tile.rs, "is not a
 * folder"), so before the start the app puts an empty file there (an empty folder in its place is taken away first).
 *
 * The empty file is only for the start: some time after the program has been sent, the app takes it away again (ps5tm_tile_release_later),
 * and at its own start it takes away what an earlier run left (ps5tm_tile_release_stale). Left in place for good it kept the tile away from
 * the people who start Kraken Mount or Dump Forge by themselves (report of users, 03.12.2026). A tile that exists (a real folder with a
 * param.json: the program's own start made it) is left as it is: the app does not uninstall it. */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ps5tm.h"

/* Where the titles live; the host test (test/tilekeep) puts it into a folder of its own. */
#ifndef PS5TM_TILE_BASE
#define PS5TM_TILE_BASE "/user/app"
#endif

#define TILE_ID_KRAKEN "KRKN00001"
#define TILE_ID_DUMPFORGE "PDFG00001"

/* One due time per tile and at most one waiting thread for it: a second start of the program within the first one's wait moves the due
   time (the thread of the first start must not take away the file the second start put there, audit round 2, 03.12.2026). */
#define RELEASE_SLOTS 4
static pthread_mutex_t g_release_mu = PTHREAD_MUTEX_INITIALIZER;
static struct { char id[16]; uint64_t due_ms; int active; } g_release[RELEASE_SLOTS];

/* A start is under way for this tile: a wait that is still running for an earlier start of it must not take the file away now (the new start
   relies on it until its own release_later sets the real time). Before the file is made. */
static void
hold_release(const char *tile_id) {
  pthread_mutex_lock(&g_release_mu);
  for(int i = 0; i < RELEASE_SLOTS; i++)
    if(g_release[i].active && !strcmp(g_release[i].id, tile_id)) g_release[i].due_ms = ps5tm_mono_ms() + 10 * 60 * 1000ull;
  pthread_mutex_unlock(&g_release_mu);
}

void
ps5tm_tile_keep_away(const char *tile_id, const char *name) {
  char path[64], param[96];
  snprintf(path, sizeof path, PS5TM_TILE_BASE "/%s", tile_id);
  snprintf(param, sizeof param, "%s/sce_sys/param.json", path);
  struct stat st;
  hold_release(tile_id);
  int present = lstat(path, &st) == 0;
  /* a tile that exists is the person's to keep: nothing is uninstalled, no file is put beside it */
  if(present && S_ISDIR(st.st_mode) && stat(param, &st) == 0) return;
  /* An empty folder is no app's tile (an uninstall that left it, or a start that stopped after its mkdir). Kraken Mount 0.3.2 and later no longer
     leave a folder without their marker alone: they fill it and register the tile. rmdir takes only an empty folder. */
  if(present && S_ISDIR(st.st_mode) && rmdir(path) == 0) present = 0;
  if(!present) {
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0644);
    if(fd >= 0) close(fd);
    else PS5TM_WARN("tile_keep_away", "%s ließ sich für %s nicht anlegen: %s", path, name, strerror(errno));
  }
}

/* Takes the empty file of ps5tm_tile_keep_away away again; only a regular file of size 0 (never a folder, never a file with content). */
void
ps5tm_tile_release(const char *tile_id) {
  char path[64];
  snprintf(path, sizeof path, PS5TM_TILE_BASE "/%s", tile_id);
  struct stat st;
  if(lstat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size == 0 && unlink(path) == 0)
    PS5TM_INFO("tile_release", "Die Sperrdatei für die Kachel %s ist entfernt: das Programm darf seine Kachel wieder anlegen.", tile_id);
}

static void *
release_worker(void *p) {
  const int idx = (int)(intptr_t)p;
  for(;;) {
    pthread_mutex_lock(&g_release_mu);
    if(ps5tm_mono_ms() >= g_release[idx].due_ms) {
      /* the file goes under the lock: a start (hold_release) either came before, and moved the time, or comes after the file is gone */
      ps5tm_tile_release(g_release[idx].id);
      g_release[idx].active = 0;
      pthread_mutex_unlock(&g_release_mu);
      return NULL;
    }
    pthread_mutex_unlock(&g_release_mu);
    sleep(1);
  }
}

/* After the program has had the time to start (it makes its tile at the start, or leaves it): a detached thread of its own. */
void
ps5tm_tile_release_later(const char *tile_id, unsigned delay_s) {
  pthread_mutex_lock(&g_release_mu);
  int idx = -1;
  for(int i = 0; i < RELEASE_SLOTS; i++)
    if(g_release[i].id[0] && !strcmp(g_release[i].id, tile_id)) { idx = i; break; }
  if(idx < 0)
    for(int i = 0; i < RELEASE_SLOTS; i++)
      if(!g_release[i].active) { idx = i; break; }
  if(idx < 0) { pthread_mutex_unlock(&g_release_mu); return; }
  snprintf(g_release[idx].id, sizeof g_release[idx].id, "%s", tile_id);
  g_release[idx].due_ms = ps5tm_mono_ms() + (uint64_t)delay_s * 1000;
  if(!g_release[idx].active) {
    g_release[idx].active = 1;
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 64 * 1024);
    if(pthread_create(&th, &at, release_worker, (void *)(intptr_t)idx) != 0) g_release[idx].active = 0;
    pthread_attr_destroy(&at);
  }
  pthread_mutex_unlock(&g_release_mu);
}

/* At the start of the app: what an earlier run (or an older version of the app, which left the file for good) left behind. Once only: the
   start of the web server may run again within the wait of a start (main.c), and the file of that start must stay until its time is up. */
void
ps5tm_tile_release_stale(void) {
  static int done;
  pthread_mutex_lock(&g_release_mu);
  const int again = done;
  done = 1;
  pthread_mutex_unlock(&g_release_mu);
  if(again) return;
  ps5tm_tile_release(TILE_ID_KRAKEN);
  ps5tm_tile_release(TILE_ID_DUMPFORGE);
}
