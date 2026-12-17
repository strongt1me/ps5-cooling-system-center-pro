/* Images a change left half written are looked for after a start of the app (17.12.2026, wish of the user).
 *
 * imgundo.c takes a change that broke off back before the app itself touches the image. A game started from the home screen does not go through the
 * app: after a crash or a power cut it would run from the half-written image. So the app looks on its own: for every .ffpkg and .ffpfs that
 * ShadowMountPlus knows, whether a .undo lies beside it, and plays it back when the image is free.
 *
 * How little is read: each image is looked at once (two lstat) when it appears on the list of ShadowMountPlus, and again only after it was gone, for
 * example with its drive. The list is asked for in the first two minutes after the start, until it names the first game, and for a while after a drive
 * was plugged in; else the one others asked for is used. Nothing happens while a drive is being ejected or in the quiet time after it, and every look at a
 * drive goes through the drive gate. Only an image with something beside it that cannot be taken back yet (mounted, a job runs) is tried again. */
#include "ps5tm.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifndef PS5TM_HOST_TEST
#include <sys/param.h>
#include <sys/mount.h>
#endif

#define IS_STEP_MS        5000u
#define IS_ASK_START_MS   (2u * 60u * 1000u)     /* after the start: ShadowMountPlus may come up later than the app, and names its games bit by bit */
#define IS_ASK_FIRST_MS   (15u * 60u * 1000u)    /* at most this long for the first game of the list */
#define IS_ASK_DRIVE_MS   (90u * 1000u)          /* after a drive was plugged in */
#define IS_WAIT_MAX_MS    40000u
#define IS_PENDING        16

typedef struct {
  char     path[256];
  uint64_t at;                       /* the next try */
  unsigned wait;
  int      told;
} is_pend_t;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;     /* g_seen: again() comes from a job */
static uint64_t *g_seen;                                       /* the images that were looked at, by a hash of their path */
static int       g_nseen;
static is_pend_t g_pend[IS_PENDING];
static int       g_npend;
static uint64_t  g_begin, g_ask_until;
static unsigned  g_drives;
static int       g_listed;

static uint64_t
hash_of(const char *s) {
  uint64_t h = 1469598103934665603ull;
  for(; *s; s++) h = (h ^ (uint8_t)*s) * 1099511628211ull;
  return h;
}

static int
was_seen(uint64_t h) {
  for(int i = 0; i < g_nseen; i++)
    if(g_seen[i] == h) return 1;
  return 0;
}

static int
pending_index(const char *path) {
  for(int i = 0; i < g_npend; i++)
    if(!strcmp(g_pend[i].path, path)) return i;
  return -1;
}

void
ps5tm_imgsearch_again(const char *path) {
  const uint64_t h = hash_of(path);
  pthread_mutex_lock(&g_lock);
  for(int i = 0; i < g_nseen; i++)
    if(g_seen[i] == h) { g_seen[i] = g_seen[--g_nseen]; break; }
  pthread_mutex_unlock(&g_lock);
}

/* The list of now: what is new on it is looked at once, what is gone from it is forgotten (and looked at afresh when it comes back). */
static void
take_list(char (*paths)[256], int n, uint64_t now) {
  uint64_t *seen = malloc(sizeof(*seen) * (size_t)(n ? n : 1));
  if(!seen) return;
  int k = 0, np = 0;
  pthread_mutex_lock(&g_lock);
  for(int i = 0; i < g_npend; i++) {
    int there = 0;
    for(int j = 0; j < n && !there; j++) there = !strcmp(paths[j], g_pend[i].path);
    if(there) { if(np != i) g_pend[np] = g_pend[i]; np++; }
  }
  g_npend = np;
  for(int i = 0; i < n; i++) {
    const uint64_t h = hash_of(paths[i]);
    if(was_seen(h)) { seen[k++] = h; continue; }
    if(pending_index(paths[i]) >= 0) continue;
    const int gate = ps5tm_drive_enter(paths[i]);
    const int left = gate != 0 && ps5tm_image_undo_there(paths[i]);
    ps5tm_drive_leave(gate);
    if(gate == 0) continue;                                    /* not now: the drive is being ejected */
    if(!left) { seen[k++] = h; continue; }
    if(g_npend == IS_PENDING) continue;                        /* at the next look, when one of the others is done */
    is_pend_t *p = &g_pend[g_npend++];
    memset(p, 0, sizeof(*p));
    snprintf(p->path, sizeof(p->path), "%s", paths[i]);
    p->at = now;
    p->wait = IS_STEP_MS;
  }
  free(g_seen);
  g_seen = seen;
  g_nseen = k;
  pthread_mutex_unlock(&g_lock);
}

/* One image with something beside it. 1 when it is done with (it is looked at once more on the next list, then nothing is there). */
static int
try_one(is_pend_t *p, uint64_t now) {
  char why[400] = "";
  const char *name = strrchr(p->path, '/') ? strrchr(p->path, '/') + 1 : p->path;
  switch(ps5tm_image_settle_search(p->path, why, sizeof(why))) {
    case PS5TM_IMG_BACK:
      ps5tm_notify_plain("„%s“ ist wieder in Ordnung: Eine abgebrochene Änderung am Abbild wurde zurückgenommen.", name);
      ps5tm_library_forget();
      return 1;
    case PS5TM_IMG_DEFECT:
      ps5tm_notify_plain("Abbild „%s“ ist vielleicht beschädigt: Eine abgebrochene Änderung ließ sich nicht zurücknehmen.", name);
      return 1;
    case PS5TM_IMG_MOUNTED:
      if(!p->told) {
        PS5TM_WARN("image_undo_waits", "%s: %s", p->path, why);
        ps5tm_notify_plain("Abbild „%s“ ist nur halb geschrieben. Die App stellt es wieder her, sobald es nicht mehr eingehängt ist.", name);
      }
      p->told = 1;
      break;
    case PS5TM_IMG_LATER: break;
    default: return 1;
  }
  p->at = now + p->wait;
  p->wait = p->wait * 2 > IS_WAIT_MAX_MS ? IS_WAIT_MAX_MS : p->wait * 2;
  return 0;
}

/* One look. drives: a bit for every drive that is mounted. Not static: the host test calls it. */
void
ps5tm_imgsearch_step(uint64_t now, unsigned drives) {
  if(!g_begin) { g_begin = now ? now : 1; g_ask_until = now + IS_ASK_START_MS; g_drives = drives; }
  if(ps5tm_usbeject_quiet()) { g_drives = 0; return; }         /* what is mounted after it counts as new */
  if(drives & ~g_drives) {                                      /* a drive came: the list names its games in a moment, and every image is looked at once more */
    if(g_ask_until < now + IS_ASK_DRIVE_MS) g_ask_until = now + IS_ASK_DRIVE_MS;
    pthread_mutex_lock(&g_lock);
    g_nseen = 0;
    pthread_mutex_unlock(&g_lock);
  }
  g_drives = drives;

  char (*paths)[256] = NULL;
  const int ask = now < g_ask_until || (!g_listed && now - g_begin < IS_ASK_FIRST_MS);
  const int n = ps5tm_smp_images(ask, &paths);
  if(n > 0) g_listed = 1;
  if(n >= 0) take_list(paths, n, now);
  free(paths);

  for(int i = 0; i < g_npend; i++) {
    if(g_pend[i].at > now) continue;
    if(try_one(&g_pend[i], now)) {
      const uint64_t h = hash_of(g_pend[i].path);
      pthread_mutex_lock(&g_lock);
      uint64_t *more = realloc(g_seen, sizeof(*more) * (size_t)(g_nseen + 1));
      if(more) { g_seen = more; g_seen[g_nseen++] = h; }       /* a failed one is not tried for ever: only after the next start, or when its drive comes back */
      g_pend[i] = g_pend[--g_npend];
      pthread_mutex_unlock(&g_lock);
    }
    break;                                                     /* one per look */
  }
}

#ifndef PS5TM_HOST_TEST
static int g_up;

/* The mount table as the kernel has it (MNT_NOWAIT: no drive is asked). */
static unsigned
mounted_drives(void) {
  unsigned bits = 0;
  int n = getfsstat(NULL, 0, MNT_NOWAIT);
  struct statfs *list = n > 0 ? malloc(sizeof(*list) * (size_t)(n + 16)) : NULL;
  if(list) n = getfsstat(list, (long)(sizeof(*list) * (size_t)(n + 16)), MNT_NOWAIT);
  for(int i = 0; list && i < n; i++) {
    const char *on = list[i].f_mntonname;
    const int slot = strlen(on) == 9 ? ps5tm_drive_slot(on) : -1;
    if(slot >= 0) bits |= 1u << slot;
    else if(!strcmp(on, "/mnt/ext1")) bits |= 1u << 15;
  }
  free(list);
  return bits;
}

static void *
search_thread(void *arg) {
  (void)arg;
  for(;;) {
    ps5tm_imgsearch_step(ps5tm_mono_ms(), mounted_drives());
    sleep(IS_STEP_MS / 1000);
  }
  return NULL;
}

void
ps5tm_imgsearch_start(void) {
  if(g_up) return;
  pthread_t th;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setstacksize(&at, 512 * 1024);
  pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
  if(pthread_create(&th, &at, search_thread, NULL) == 0) g_up = 1;
  else PS5TM_WARN("image_undo_thread", "Die Suche nach halb geschriebenen Abbildern ließ sich nicht starten.");
  pthread_attr_destroy(&at);
}
#endif
