/* What a finished title leaves behind in /mnt/sandbox is cleared away (17.12.2026, wish of the user).
 *
 * The console gives every started title a folder of its own, /mnt/sandbox/<title id>_<three digits>, mounts the title's world into it and takes it all
 * away again at the end. A title that Kraken Mount gives a fakelib keeps one thing: Kraken Mount (up to 0.5.1, src/launch.rs; 0.6.0 clears it itself, quer3q/kraken-mount#179) lays its own layer over
 * <folder>/<x>/common/lib and waits at the end for the console to take it away. The console unmounts that path once and hits the upper layer; its own
 * nullfs of /system/common/lib stays underneath, and with it the folder, until the next restart. On the Slim 18 of them had gathered in one day, with no
 * title running. ShadowMountPlus takes its own layer away at once, so its titles leave nothing.
 *
 * Who looks at these folders takes the title for a running one: ShadowMountPlus waits ten seconds after every end and refuses an eject meanwhile ("a
 * game is active"), the switch of games in this app waits for the folder to go (api.c, sw_wait_for_shell), other programs say a game still runs.
 *
 * Only what is certainly a rest is touched, and nothing is forced:
 *  - the one mount left in the folder is /system/common/lib on <folder>/<x>/common/lib. A title that starts, runs or is being ended has its /app0 and
 *    more in there: nobody may touch those while the console is at it (it can go down, quer3q/kraken-mount issue 156);
 *  - no process of that title id is alive, and the kernel could be asked;
 *  - both were true for SR_AGE_MS. The console is through with an end after about half a second;
 *  - a plain unmount: a rest that is in use stays, and is tried again a few times. The folders then go with rmdir, which takes empty ones only;
 *  - never the console's own programs (NPXS). One rest per look.
 * Nothing here reads or writes a drive: the mount table comes from the kernel (MNT_NOWAIT), the folders lie in the memory of the console. */
#include "sandboxrest.h"
#include "ps5tm.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifndef PS5TM_HOST_TEST
#include <sys/param.h>
#include <sys/mount.h>
#endif

#define SR_STEP_MS  2000u
#define SR_AGE_MS   3000u
#define SR_FULL_MS  30000u             /* a look at the whole table even when the number of mounts is the same */
#define SR_AGAIN_MS 10000u
#define SR_TRIES    5
#define SR_MAX      64
#define SR_PATH     96

static const char k_root[] = "/mnt/sandbox/";
static const char k_tail[] = "/common/lib";
static const char k_from[] = "/system/common/lib";

typedef struct {
  char     on[SR_PATH];
  uint64_t since, at;
  int      tries, there;
} sr_rest_t;

static sr_rest_t g_rest[SR_MAX];
static int       g_nrest;

#ifdef PS5TM_HOST_TEST
int sr_test_alive(const char *title_id);
int sr_test_unmount(const char *path);
int sr_test_rmdir(const char *path);
#define SR_ALIVE   sr_test_alive
#define SR_UNMOUNT sr_test_unmount
#define SR_RMDIR   sr_test_rmdir
void ps5tm_sandboxrest_test_reset(void) { g_nrest = 0; }
#else
static int sr_unmount(const char *path) { return unmount(path, 0); }
#define SR_ALIVE   ps5tm_procmgr_title_alive
#define SR_UNMOUNT sr_unmount
#define SR_RMDIR   rmdir
#endif

/* The length of "/mnt/sandbox/<title id>_<three digits>" when on lies in such a folder of a title that is none of the console's own, else 0. */
static size_t
box_len(const char *on) {
  const size_t r = sizeof(k_root) - 1;
  if(strncmp(on, k_root, r)) return 0;
  const char *s = on + r;
  for(int i = 0; i < 4; i++) if(s[i] < 'A' || s[i] > 'Z') return 0;
  for(int i = 4; i < 9; i++) if(s[i] < '0' || s[i] > '9') return 0;
  if(s[9] != '_') return 0;
  for(int i = 10; i < 13; i++) if(s[i] < '0' || s[i] > '9') return 0;
  if(s[13] != '/' || !strncmp(s, "NPXS", 4)) return 0;
  return r + 13;
}

/* /system/common/lib on <folder>/<x>/common/lib, with one single folder <x>. */
static int
is_rest(const ps5tm_sr_mount_t *m, size_t box) {
  static const char above[] = "<above>:";
  const char *from = strncmp(m->from, above, sizeof(above) - 1) ? m->from : m->from + sizeof(above) - 1;
  const size_t l = strlen(m->on), t = sizeof(k_tail) - 1;
  if(strcmp(m->type, "nullfs") || strcmp(from, k_from) || l >= SR_PATH || l <= box + 1 + t || strcmp(m->on + l - t, k_tail)) return 0;
  return !memchr(m->on + box + 1, '/', l - t - box - 1);
}

/* The only mount of its folder? */
static int
alone(const ps5tm_sr_mount_t *m, int n, int at, size_t box) {
  for(int i = 0; i < n; i++)
    if(i != at && !strncmp(m[i].on, m[at].on, box) && (m[i].on[box] == '/' || m[i].on[box] == 0)) return 0;
  return 1;
}

static void
clear(sr_rest_t *r, const char *id, size_t box, uint64_t now) {
  if(SR_UNMOUNT(r->on) != 0) {
    const int e = errno;
    r->at = now + SR_AGAIN_MS * (uint64_t)++r->tries;
    if(r->tries == 1 || r->tries == SR_TRIES)
      PS5TM_INFO("sandbox_rest_stays", "%s ist beendet, sein Rest %s lässt sich nicht aushängen (errno %d%s).", id, r->on, e,
                 r->tries == SR_TRIES ? "; kein weiterer Versuch" : "; gleich noch einmal");
    return;
  }
  /* <folder>/<x>/common/lib, .../common, <folder>/<x>, <folder> */
  char p[SR_PATH];
  snprintf(p, sizeof(p), "%s", r->on);
  while(strlen(p) >= box) {
    if(SR_RMDIR(p) != 0) {
      PS5TM_INFO("sandbox_rest_folder", "%s: Einhängung des Rests gelöst, der Ordner %s bleibt (errno %d).", id, p, errno);
      return;
    }
    *strrchr(p, '/') = 0;
  }
  PS5TM_INFO("sandbox_rest_gone", "%s ist beendet, sein Rest %.*s ist weggeräumt.", id, (int)box, r->on);
}

/* One look at the mount table. */
void
ps5tm_sandboxrest_step(uint64_t now, const ps5tm_sr_mount_t *m, int n) {
  int cleared = 0;
  for(int i = 0; i < g_nrest; i++) g_rest[i].there = 0;
  for(int i = 0; i < n; i++) {
    const size_t box = box_len(m[i].on);
    if(!box || !is_rest(&m[i], box) || !alone(m, n, i, box)) continue;
    char id[10];
    snprintf(id, sizeof(id), "%.9s", m[i].on + sizeof(k_root) - 1);
    sr_rest_t *r = NULL;
    for(int k = 0; k < g_nrest && !r; k++) if(!strcmp(g_rest[k].on, m[i].on)) r = &g_rest[k];
    if(r && r->tries >= SR_TRIES) { r->there = 1; continue; }
    if(SR_ALIVE(id) != 0) continue;                    /* it runs, or that is not to be known: the time starts anew */
    if(!r) {
      if(g_nrest == SR_MAX) continue;                  /* at a later look, when the others are gone */
      r = &g_rest[g_nrest++];
      memset(r, 0, sizeof(*r));
      snprintf(r->on, sizeof(r->on), "%s", m[i].on);
      r->since = now;
    }
    r->there = 1;
    if(cleared || now - r->since < SR_AGE_MS || now < r->at) continue;
    cleared = 1;
    clear(r, id, box, now);
  }
  int k = 0;
  for(int i = 0; i < g_nrest; i++)
    if(g_rest[i].there) { if(k != i) g_rest[k] = g_rest[i]; k++; }
  g_nrest = k;
}

#ifndef PS5TM_HOST_TEST
static void *
rest_thread(void *arg) {
  (void)arg;
  int last = -1;
  uint64_t full = 0;
  for(;; usleep(SR_STEP_MS * 1000)) {
    const uint64_t now = ps5tm_mono_ms();
    int n = getfsstat(NULL, 0, MNT_NOWAIT);
    if(n <= 0 || (n == last && !g_nrest && now < full)) continue;
    last = n;
    full = now + SR_FULL_MS;
    struct statfs *list = malloc(sizeof(*list) * (size_t)(n + 16));
    ps5tm_sr_mount_t *m = malloc(sizeof(*m) * (size_t)(n + 16));
    if(list && m) {
      n = getfsstat(list, (long)(sizeof(*list) * (size_t)(n + 16)), MNT_NOWAIT);
      for(int i = 0; i < n; i++) m[i] = (ps5tm_sr_mount_t){ list[i].f_mntfromname, list[i].f_mntonname, list[i].f_fstypename };
      if(n > 0) ps5tm_sandboxrest_step(now, m, n);
    }
    free(m);
    free(list);
  }
  return NULL;
}

void
ps5tm_sandboxrest_start(void) {
  static int up;
  if(up) return;
  pthread_t th;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setstacksize(&at, 256 * 1024);
  pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
  if(pthread_create(&th, &at, rest_thread, NULL) == 0) up = 1;
  else PS5TM_WARN("sandbox_rest_thread", "Das Aufräumen nach beendeten Spielen ließ sich nicht starten.");
  pthread_attr_destroy(&at);
}
#endif
