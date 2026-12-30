/* Deleting a game, cleanly (06.10.2026). The user's words: a delete function "für alle Spiele (saubere
 * Deinstallation bzw. sauberes Löschen)", and "bevor ein Spiel gelöscht oder deinstalliert wird, muss zuerst
 * bestätigt werden".
 *
 * Three kinds of thing can be deleted:
 *   installed  any other title on the system's list (a package, a fake package, one without app.pkg, one mounted by a
 *              link without ShadowMountPlus): the system's own uninstall, the way the console's menu does it, made by
 *              the install helper (ps5tm_pkginst_uninstall): the game, then its updates and add-ons. Then the app
 *              waits until the title has left the list and its folder is gone. Data a link points at stays (keeps).
 *   smp        a game ShadowMountPlus mounts from an image or a folder on a drive: SMP takes it off first (its own
 *              uninstall, which unmounts it; alone it would mount the file again at its next scan), then the image or
 *              the folder is deleted, and the checksum file next to it if there is one.
 *   kraken     a game Kraken Mount registered (a .pkg, a game folder or an image, 28.11.2026): Kraken Mount's own delete, which
 *              unmounts it, deletes the data, uninstalls the tile and empties its cache. The console's uninstall alone was undone at
 *              Kraken Mount's next pass (0.4.2 registers a title again that was uninstalled behind its back). While Kraken Mount is off,
 *              a title its cache names is not deleted: the plan asks to switch it on first.
 *   ps4mount   a PS4 game PS4Mount registered before it left the app (22.11.2026; since 13.12.2026 ps4old.c): the old
 *              registration out as PS4Mount's own "remove" did - unmount, then the system uninstalls it, then its hold
 *              folders go. The system's uninstall alone was refused while the title was still mounted (0x80AF5002, Slim).
 *              The pkgs on the drive stay; the plan says so (to play it on, it is handed over to Kraken Mount instead).
 *   backup     a copy or conversion this app made (PS5-Sicherung/Spiele on a drive): the file or the folder, and its
 *              checksum file.
 * Saved games are never touched: they are not part of any of these.
 *
 * Confirmation. A deletion starts only with the token its plan handed out: one use, ten minutes, for exactly that game
 * or backup. The page shows the plan, has the person tick that it is final and click twice, and sends the token back.
 * A running game is never deleted, and nothing is while another job of the app runs.
 *
 * Deleting files never follows a link, never leaves the drive it started on, and removes only below a drive's mount
 * point or /data (never the mount point itself, never the app's own folder). */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "checkfile.h"
#include "ioerr.h"
#include "origafter.h"
#include "ps4m.h"
#include "smpunreg.h"
#include "ps5tm.h"
#include "emustore.h"
#include "titleid.h"
#include "third_party/cJSON.h"

#ifndef DL_WAIT_GONE_S
#define DL_WAIT_GONE_S    180          /* how long the system may take to take a title off after it said yes */
#endif
#ifndef DL_TOKEN_MS
#define DL_TOKEN_MS       600000       /* a plan's token is good for ten minutes */
#endif
#ifndef DL_TILE_WAIT_S
#define DL_TILE_WAIT_S    600          /* how long a delete waits for the app's own tile to close */
#endif
#define DL_MAX_DEPTH      64
#define DL_SIZE_FILES_MAX 400000       /* a folder's size is counted up to this many entries */
#define DL_BACKUPS_MAX    200
/* A big file is shortened in steps of this much before it is removed, so the bar moves while a single image of many
   gigabytes is freed (one unlink would jump from 0 to 100 %). */
#ifndef DL_TRUNC_STEP
#define DL_TRUNC_STEP     (512ll << 20)
#endif
/* A file that is being shortened carries this at the end of its name: what a power cut leaves of an image is then taken neither for the game (no
   scanner knows the ending) nor for a whole backup (the list calls names with ".ps5cc-" unfinished). */
#define DL_GONE_SUFFIX    ".ps5cc-geloescht"
#define DL_UNFINISHED     "/.ps5cc-kopie-unfertig"     /* gamecopy.c's mark of a backup folder that is not whole */
#define BACKUP_DIR        "PS5-Sicherung/Spiele"
/* Where the console's drives hang: "" on the console; a host test sets a folder of its own, and nothing outside it is
   then looked at or deleted. */
#ifndef DL_ROOT
#define DL_ROOT           ""
#endif
#define APP_DATA_DIR      DL_ROOT "/data/PS5-Cooling-Center"

enum { DL_IDLE, DL_RUNNING, DL_DONE, DL_FAILED };
static const char *const k_state[] = { "idle", "deleting", "done", "failed" };

typedef struct {
  int      state;
  char     kind[12];
  char     id[320];
  char     name[160];
  char     phase[96];
  char     error[640];
  char     note[400];
  uint64_t files, bytes;
  uint64_t started_ms, finished_ms;
  /* progress: of total bytes, done are gone; that maps onto pct_lo..pct_hi of the bar (the steps before and after
     have the rest). total 0: nothing to count, the bar stands at pct_lo. */
  uint64_t total, done;
  int      pct_lo, pct_hi;
  char     wait_tile[16];             /* the app's own tile the job waits for ("" when it does not) */
  int      waited_tile;               /* it did wait: the tile is closed, so the result comes as a notification */
} dl_job_t;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static dl_job_t        g_job;
static int             g_thread_live;   /* the worker still reads g_job for its history line after job_end (review of 23.11.2026); under g_lock */
static struct {
  char     token[33];
  char     kind[12];
  char     id[320];
  char     path[320];                 /* where the plan said the data lies: the deletion must find the same */
  dev_t    dev;                       /* and what lay there (review 31.10.2026): the same name with other data is refused */
  ino_t    ino;
  int      known;                     /* dev/ino were read */
  uint64_t until_ms;
} g_tok;

typedef struct {
  char kind[12];
  char id[320];
  char path[320];
  int  orig;                  /* the original of a game (origafter.c): exactly this path */
  char rename_to[320];        /* orig: not deleted but renamed to this path (a move inside one file system) */
} dl_args_t;


/* ------------------------------------------------------------------ small things */

/* ShadowMountPlus refused with "a game is active" and the only title running is one of the app's own tiles. Up to
   1.7beta5fix1 it counts every title it mounted (PPSA, CUSA, LAPY, FAKE) as a game and refuses every uninstall while one
   runs; the tiles are mounted by it from /data/homebrew, so an open tile blocks it (console test 28.10.2026). */
static int
blocked_by_own_tile(const char *err, char *tile, size_t tile_len) {
  char game[16];
  return strstr(err, "game is active") && ps5tm_procmgr_own_tile_running(tile, tile_len) &&
         ps5tm_procmgr_game_title(0, game, sizeof(game)) != 0;
}

static int
title_id_ok(const char *s) {
  if(!s || strlen(s) != 9) return 0;
  for(int i = 0; i < 4; i++) if(s[i] < 'A' || s[i] > 'Z') return 0;
  for(int i = 4; i < 9; i++) if(s[i] < '0' || s[i] > '9') return 0;
  return 1;
}

static int
ends_with(const char *s, const char *tail) {
  size_t a = strlen(s), b = strlen(tail);
  return a >= b && !strcmp(s + a - b, tail);
}

static void
job_phase(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void
job_phase(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  pthread_mutex_lock(&g_lock);
  vsnprintf(g_job.phase, sizeof(g_job.phase), fmt, ap);
  pthread_mutex_unlock(&g_lock);
  va_end(ap);
}

/* The next part of the bar: pct_lo..pct_hi for total bytes, none done yet. */
static void
job_stage(int lo, int hi, uint64_t total) {
  pthread_mutex_lock(&g_lock);
  g_job.pct_lo = lo;
  g_job.pct_hi = hi;
  g_job.total = total;
  g_job.done = 0;
  pthread_mutex_unlock(&g_lock);
}

#ifdef DL_TEST_HOOK
void DL_TEST_HOOK(uint64_t done, uint64_t total);    /* host test only: sees every step of the bar */
#endif

static void
job_done_bytes(uint64_t done) {
  pthread_mutex_lock(&g_lock);
  g_job.done = done;
#ifdef DL_TEST_HOOK
  DL_TEST_HOOK(done, g_job.total);
#endif
  pthread_mutex_unlock(&g_lock);
}

static void
job_end(int state, const char *error, const char *note) {
  pthread_mutex_lock(&g_lock);
  g_job.state = state;
  snprintf(g_job.error, sizeof(g_job.error), "%s", error ? error : "");
  snprintf(g_job.note, sizeof(g_job.note), "%s", note ? note : "");
  g_job.finished_ms = ps5tm_mono_ms();
  pthread_mutex_unlock(&g_lock);
}

static void
make_token(char out[33]) {
  unsigned char r[16];
  int fd = open("/dev/urandom", O_RDONLY);
  ssize_t got = fd >= 0 ? read(fd, r, sizeof(r)) : -1;
  if(fd >= 0) close(fd);
  if(got != (ssize_t)sizeof(r)) {
    uint64_t t = ps5tm_mono_ms() * 6364136223846793005ull + (uint64_t)getpid();
    for(size_t i = 0; i < sizeof(r); i++) { t = t * 6364136223846793005ull + 1442695040888963407ull; r[i] = (unsigned char)(t >> 33); }
  }
  static const char hex[] = "0123456789abcdef";
  for(size_t i = 0; i < sizeof(r); i++) { out[2 * i] = hex[r[i] >> 4]; out[2 * i + 1] = hex[r[i] & 15]; }
  out[32] = 0;
}

/* A game that is running, by the kernel where it can tell, by the cached reading otherwise (a paused game counts). */
static int
game_running(char *id, size_t n) {
  id[0] = 0;
  if(ps5tm_procmgr_appinfo_ready()) {
    char t[16] = {0};
    if(ps5tm_procmgr_game_title(0, t, sizeof(t)) == 0 && t[0]) { snprintf(id, n, "%s", t); return 1; }
  }
  ps5tm_gamestate_t gs;
  ps5tm_gamestate_get(&gs);
  if(gs.title_id[0]) { snprintf(id, n, "%s", gs.title_id); return 1; }
  return 0;
}

static int
other_job_active(char *err, size_t err_len) {
  char w[160];
  if(ps5tm_jobs_busy_except(PS5TM_JOB_GAMEDELETE, 0, w, sizeof(w))) {
    snprintf(err, err_len, "%s. Gelöscht wird erst danach.", w);
    return 1;
  }
  return 0;
}


/* ------------------------------------------------------------------ where deleting is allowed */

/* Below which mount point a path lies: /mnt/usbN, /mnt/ext0, /mnt/ext1 or /data; NULL for anything else. The path
   must have a name below that point, must be absolute and plain (no "." or ".." parts, no doubled slashes), and must
   not be the app's own folder or lie in it. */
static const char *
deletable_root(const char *p) {
  static const char *const fixed[] = { DL_ROOT "/mnt/ext0", DL_ROOT "/mnt/ext1", DL_ROOT "/data" };
  if(!p || p[0] != '/' || strlen(p) >= 300 || strstr(p, "//") || strstr(p, "/./") || strstr(p, "/../") ||
     ends_with(p, "/.") || ends_with(p, "/..") || ends_with(p, "/"))
    return NULL;
  if(!strncmp(p, APP_DATA_DIR, strlen(APP_DATA_DIR)) && (p[strlen(APP_DATA_DIR)] == 0 || p[strlen(APP_DATA_DIR)] == '/'))
    return NULL;
  for(size_t i = 0; i < sizeof(fixed) / sizeof(fixed[0]); i++) {
    size_t l = strlen(fixed[i]);
    if(!strncmp(p, fixed[i], l) && p[l] == '/' && p[l + 1]) return fixed[i];
  }
  const size_t ul = strlen(DL_ROOT "/mnt/usb");
  if(!strncmp(p, DL_ROOT "/mnt/usb", ul) && p[ul] >= '0' && p[ul] <= '9') {
    size_t l = ul + 1;
    while(p[l] >= '0' && p[l] <= '9') l++;
    if(p[l] == '/' && p[l + 1]) return DL_ROOT "/mnt/usb";
  }
  return NULL;
}

typedef struct {
  dev_t    dev;
  uint64_t files, bytes;
  int      err;
  int      count_only;
  uint64_t seen;
  int      live;            /* removing: tell the job how far it is (bytes gone) */
  unsigned steps;           /* every 256 entries the CPU is given up once: a game runs on the same five cores */
} walk_t;

/* A big regular file, shortened from its end in steps, each step reported; it is removed afterwards by the caller.
   Only a file with a single name (a second name elsewhere would lose its content too) that is still the one looked
   at. A step that fails just ends the shortening: the unlink that follows frees the rest. */
static void
shrink_big(const char *path, const struct stat *st, walk_t *w) {
  if(st->st_nlink != 1 || st->st_size <= (off_t)DL_TRUNC_STEP) return;
  int fd = open(path, O_WRONLY | O_NOFOLLOW);
  if(fd < 0) return;
  struct stat fs;
  if(fstat(fd, &fs) == 0 && fs.st_dev == st->st_dev && fs.st_ino == st->st_ino && S_ISREG(fs.st_mode)) {
    off_t left = fs.st_size;
    while(left > (off_t)DL_TRUNC_STEP) {
      left -= (off_t)DL_TRUNC_STEP;
      if(ftruncate(fd, left) != 0) break;
      if(w->live) job_done_bytes(w->bytes + (uint64_t)(fs.st_size - left));
      sched_yield();
    }
  }
  close(fd);
}

/* Counts (count_only) or removes path and all below it: no link is followed (a link is removed as a link), nothing on
   another drive is entered, and the depth is bounded. */
#define DL_PATH 1024

/* `path` is one buffer of DL_PATH bytes shared by all levels: a child's name is appended in place and cut off again after
   the call, so a level costs a few dozen bytes of stack, not a path (the delete worker and the request threads that count
   sizes have small stacks, and the depth goes to DL_MAX_DEPTH). */
static void
walk(char *path, size_t plen, int depth, walk_t *w) {
  if(w->err) return;
  if(depth > DL_MAX_DEPTH) { w->err = ELOOP; return; }
  struct stat st;
  if(lstat(path, &st) != 0) { w->err = errno; return; }
  if(w->count_only && ++w->seen > DL_SIZE_FILES_MAX) { w->err = E2BIG; return; }
  if((++w->steps & 255) == 0) sched_yield();
  if(S_ISDIR(st.st_mode)) {
    if(st.st_dev != w->dev) { w->err = EXDEV; return; }
    DIR *d = opendir(path);
    if(!d) { w->err = errno; return; }
    struct dirent *e;
    while(!w->err && (e = readdir(d)) != NULL) {
      if(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
      if(depth == 0 && !w->count_only && !strcmp(e->d_name, &DL_UNFINISHED[1])) continue;     /* the last to go: until then the rest is known as one */
      size_t nl = strlen(e->d_name);
      if(plen + 1 + nl >= DL_PATH) { w->err = ENAMETOOLONG; break; }
      path[plen] = '/';
      memcpy(path + plen + 1, e->d_name, nl + 1);
      walk(path, plen + 1 + nl, depth + 1, w);
      path[plen] = 0;
    }
    closedir(d);
    if(!w->err && !w->count_only && depth == 0 && plen + strlen(DL_UNFINISHED) < DL_PATH) {
      strcpy(path + plen, DL_UNFINISHED);
      (void)unlink(path);
      path[plen] = 0;
    }
    if(!w->err && !w->count_only && rmdir(path) != 0) w->err = errno;
    return;
  }
  if(!w->count_only && S_ISREG(st.st_mode)) shrink_big(path, &st, w);
  if(!w->count_only && unlink(path) != 0) { w->err = errno; return; }
  w->files++;
  if(S_ISREG(st.st_mode)) w->bytes += (uint64_t)st.st_size;
  if(w->live) job_done_bytes(w->bytes);
}

static void
walk_top(const char *path, walk_t *w) {
  char buf[DL_PATH];
  size_t n = strlen(path);
  if(n >= sizeof(buf)) { w->err = ENAMETOOLONG; return; }
  memcpy(buf, path, n + 1);
  walk(buf, n, 0, w);
}

/* The size of a file or a folder; -1 when it could not be counted (too many entries, unreadable). */
static int64_t
size_of(const char *path) {
  struct stat st;
  if(lstat(path, &st) != 0) return -1;
  if(!S_ISDIR(st.st_mode)) return (int64_t)st.st_size;
  walk_t w = { st.st_dev, 0, 0, 0, 1, 0, 0, 0 };
  walk_top(path, &w);
  return w.err ? -1 : (int64_t)w.bytes;
}

/* size_of for the delete plan, through the drive gate like ps5tm_gamecopy_measure and list_backups: an eject waits for the walk, or the walk is not
   made while the drive is being ejected or settles (review of 03.12.2026, D-1). *refused is set to 1 then (and -1 returned). */
static int64_t
size_of_gated(const char *path, int *refused) {
  int gate = ps5tm_drive_enter(path);
  if(gate == 0) { *refused = 1; return -1; }
  int64_t s = size_of(path);
  ps5tm_drive_leave(gate);
  return s;
}

/* The backups list measured every folder backup in full on every request (and on every delete plan): sizes of folders
   are kept here by path and change time of the folder (review 19.10.2026). A backup is a finished copy; one that is
   still being written shows the size from when it was last measured until its folder changes. */
#define SIZE_CACHE 64
static struct { char path[400]; int64_t mtime, size; } g_size_cache[SIZE_CACHE];
static unsigned g_size_next;
static pthread_mutex_t g_size_lock = PTHREAD_MUTEX_INITIALIZER;

static int64_t
size_of_cached(const char *path) {
  struct stat st;
  if(lstat(path, &st) != 0) return -1;
  if(!S_ISDIR(st.st_mode) || strlen(path) >= sizeof(g_size_cache[0].path)) return size_of(path);
  pthread_mutex_lock(&g_size_lock);
  for(unsigned i = 0; i < SIZE_CACHE; i++)
    if(g_size_cache[i].mtime == (int64_t)st.st_mtime && !strcmp(g_size_cache[i].path, path)) {
      int64_t s = g_size_cache[i].size;
      pthread_mutex_unlock(&g_size_lock);
      return s;
    }
  pthread_mutex_unlock(&g_size_lock);
  int64_t s = size_of(path);
  if(s < 0) return s;
  pthread_mutex_lock(&g_size_lock);
  unsigned k = g_size_next++ % SIZE_CACHE;
  snprintf(g_size_cache[k].path, sizeof(g_size_cache[k].path), "%s", path);
  g_size_cache[k].mtime = (int64_t)st.st_mtime;
  g_size_cache[k].size = s;
  pthread_mutex_unlock(&g_size_lock);
  return s;
}

/* No folder on the way to path is a link, and path itself is not another file system hung in below its parent. The
   walk below refuses links and other file systems inside the target, but a link further up would carry the whole
   delete somewhere else (a link in /data pointing at /system), and a drive mounted at the target would be emptied. */
static int
path_is_plain(const char *path, const char *root) {
  char part[300];
  size_t l = strlen(path);
  if(l >= sizeof(part)) return 0;
  struct stat st, up;
  int have_up = 0;
  /* From the root itself: its device is what the first folder below it is compared with, so a drive mounted
     directly below the root is caught too. */
  for(size_t i = strlen(root); i <= l; i++) {
    if(path[i] != '/' && path[i] != 0) continue;
    memcpy(part, path, i);
    part[i] = 0;
    if(lstat(part, &st) != 0) return 0;
    if(S_ISLNK(st.st_mode)) return 0;
    if(path[i] != 0 && !S_ISDIR(st.st_mode)) return 0;
    if(path[i] == 0 && have_up && st.st_dev != up.st_dev) return 0;
    up = st;
    have_up = 1;
  }
  return 1;
}

/* Deletes path (a file or a folder) and, next to it, its checksum file, moving the bar from lo to hi as the bytes go.
   0, or an errno with the reason in why. */
static int
delete_path(const char *path, int lo, int hi, uint64_t *files, uint64_t *bytes, char *why, size_t why_len) {
  const char *root = deletable_root(path);
  if(!root) { snprintf(why, why_len, "Dieser Ort ist zum Löschen nicht erlaubt: %s", path); return EPERM; }
  struct stat st;
  if(lstat(path, &st) != 0) { snprintf(why, why_len, "%s ist nicht (mehr) da: %s", path, ps5tm_io_strerror(errno)); return errno ? errno : ENOENT; }
  if(!path_is_plain(path, root)) {
    snprintf(why, why_len, "%s liegt hinter einer Verknüpfung oder ist ein eingehängtes Laufwerk und wird nicht gelöscht.", path);
    return EPERM;
  }
  if(S_ISLNK(st.st_mode) || !(S_ISDIR(st.st_mode) || S_ISREG(st.st_mode))) {
    snprintf(why, why_len, "%s ist weder Datei noch Ordner (eine Verknüpfung wird nicht gelöscht).", path);
    return EPERM;
  }
  int64_t total = size_of(path);                        /* -1 (not countable): the bar stays at lo until the end */
  job_stage(lo, hi, total > 0 ? (uint64_t)total : 0);
  /* a big image is shortened step by step (shrink_big): out of its name first (review 30.12.2026: half an image kept the game's or the backup's name
     when the power went). A drive that refuses the new name gets the deletion as before. */
  char gone[DL_PATH];
  const char *at = path;
  struct stat gs;
  if(S_ISREG(st.st_mode) && st.st_nlink == 1 && st.st_size > (off_t)DL_TRUNC_STEP && !ends_with(path, DL_GONE_SUFFIX) &&
     snprintf(gone, sizeof(gone), "%s" DL_GONE_SUFFIX, path) < (int)sizeof(gone) && lstat(gone, &gs) != 0 && errno == ENOENT && rename(path, gone) == 0)
    at = gone;
  walk_t w = { st.st_dev, 0, 0, 0, 0, 0, 1, 0 };
  walk_top(at, &w);
  if(w.err && at == gone && lstat(gone, &gs) == 0 && gs.st_size == st.st_size) (void)rename(gone, path);   /* untouched: its name back */
  *files += w.files;
  *bytes += w.bytes;
  if(w.err) {
    /* the name what is left of it has now: the file manager can delete it */
    snprintf(why, why_len, "Beim Löschen von %s: %s (%llu Dateien waren schon gelöscht).", lstat(at, &gs) == 0 ? at : path,
             w.err == EXDEV ? "Ein Teil liegt auf einem anderen Laufwerk und wurde nicht angefasst" : ps5tm_io_strerror(w.err),
             (unsigned long long)w.files);
    return w.err;
  }
  char sums[1100];
  struct stat ss;
  if(snprintf(sums, sizeof(sums), "%s" PS5TM_SUMS_EXT, path) < (int)sizeof(sums) && lstat(sums, &ss) == 0 && S_ISREG(ss.st_mode)) {
    if(unlink(sums) == 0) (*files)++;
  }
  ps5tm_image_undo_delete(path);
  return 0;
}


/* ------------------------------------------------------------------ the app's backups */

typedef struct {
  char    path[320];
  char    name[200];
  char    drive[40];
  char    type[12];
  int64_t size;
  int64_t mtime;
  int     unfinished;
  int     sums;
} backup_t;

/* Every backup in PS5-Sicherung/Spiele on /data and on every drive the console has now. */
static int
list_backups(backup_t *out, int max) {
  ps5tm_sysinfo_t info;
  ps5tm_sysinfo_get(&info);
  char bases[PS5TM_MAX_VOLUMES + 1][48];
  char labels[PS5TM_MAX_VOLUMES + 1][40];
  int nb = 0;
  snprintf(bases[nb], sizeof(bases[nb]), DL_ROOT "/data");
  snprintf(labels[nb++], sizeof(labels[0]), "Interne SSD");
  for(unsigned i = 0; i < info.volume_count && nb < PS5TM_MAX_VOLUMES + 1; i++) {
    if(!strcmp(info.volumes[i].path, DL_ROOT "/user") || !strcmp(info.volumes[i].path, DL_ROOT "/data")) continue;
    snprintf(bases[nb], sizeof(bases[nb]), "%s", info.volumes[i].path);
    snprintf(labels[nb++], sizeof(labels[0]), "%s", info.volumes[i].label[0] ? info.volumes[i].label : info.volumes[i].path);
  }
  int n = 0;
  for(int b = 0; b < nb && n < max; b++) {
    char dir[160];
    snprintf(dir, sizeof(dir), "%s/" BACKUP_DIR, bases[b]);
    int gate = ps5tm_drive_enter(bases[b]);       /* a drive that is being ejected is not listed (review F2) */
    if(gate == 0) continue;
    DIR *d = opendir(dir);
    if(!d) { ps5tm_drive_leave(gate); continue; }
    struct dirent *e;
    while(n < max && (e = readdir(d)) != NULL) {
      const char *nm = e->d_name;
      if(nm[0] == '.' || ends_with(nm, PS5TM_SUMS_EXT)) continue;
      backup_t *k = &out[n];
      memset(k, 0, sizeof(*k));
      if(snprintf(k->path, sizeof(k->path), "%s/%s", dir, nm) >= (int)sizeof(k->path)) continue;
      struct stat st;
      if(lstat(k->path, &st) != 0 || S_ISLNK(st.st_mode) || !(S_ISDIR(st.st_mode) || S_ISREG(st.st_mode))) continue;
      snprintf(k->name, sizeof(k->name), "%s", nm);
      snprintf(k->drive, sizeof(k->drive), "%s", labels[b]);
      k->mtime = (int64_t)st.st_mtime;
      if(S_ISDIR(st.st_mode)) {
        snprintf(k->type, sizeof(k->type), "Ordner");
        char mark[400];
        struct stat ms;
        snprintf(mark, sizeof(mark), "%s" DL_UNFINISHED, k->path);
        k->unfinished = lstat(mark, &ms) == 0;
      } else {
        const char *dot = strrchr(nm, '.');
        snprintf(k->type, sizeof(k->type), "%s", dot && strlen(dot) < sizeof(k->type) ? dot + 1 : "Datei");
        k->unfinished = strstr(nm, ".ps5cc-") != NULL;
      }
      k->size = size_of_cached(k->path);
      char sums[400];
      struct stat ss;
      snprintf(sums, sizeof(sums), "%s" PS5TM_SUMS_EXT, k->path);
      k->sums = lstat(sums, &ss) == 0 && S_ISREG(ss.st_mode);
      n++;
    }
    closedir(d);
    ps5tm_drive_leave(gate);
  }
  return n;
}

cJSON *
ps5tm_gamedelete_backups_json(void) {
  backup_t *v = calloc(DL_BACKUPS_MAX, sizeof(*v));
  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "ok", v != NULL);
  cJSON *arr = cJSON_AddArrayToObject(root, "backups");
  if(!v) return root;
  int n = list_backups(v, DL_BACKUPS_MAX);
  for(int i = 0; i < n; i++) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "path", v[i].path);
    cJSON_AddStringToObject(o, "name", v[i].name);
    cJSON_AddStringToObject(o, "drive", v[i].drive);
    cJSON_AddStringToObject(o, "type", v[i].type);
    cJSON_AddNumberToObject(o, "size_bytes", (double)v[i].size);
    cJSON_AddNumberToObject(o, "modified", (double)v[i].mtime);
    cJSON_AddBoolToObject(o, "unfinished", v[i].unfinished);
    cJSON_AddBoolToObject(o, "sums", v[i].sums);
    cJSON_AddItemToArray(arr, o);
  }
  free(v);
  return root;
}

/* The backup with this path, from a fresh listing: the path is never taken from the request alone. */
static int
find_backup(const char *path, backup_t *out) {
  backup_t *v = calloc(DL_BACKUPS_MAX, sizeof(*v));
  if(!v) return -1;
  int n = list_backups(v, DL_BACKUPS_MAX), rc = -1;
  for(int i = 0; i < n; i++)
    if(!strcmp(v[i].path, path)) { *out = v[i]; rc = 0; break; }
  free(v);
  return rc;
}


/* ------------------------------------------------------------------ the plan */

typedef struct {
  char    kind[12];         /* "installed", "smp", "kraken", "ps4mount", "backup" */
  char    name[160];
  char    path[320];
  char    format[12];
  char    version[16];
  int64_t size;
  char    why[400];         /* why it cannot be deleted; empty when it can */
  char    keeps[320];       /* data that stays where it is (a title mounted by a link without ShadowMountPlus) */
  char    note[300];        /* one more sentence for the page (what stays, for a PS4Mount game) */
} plan_t;

/* Is title id a game of Kraken Mount? 1 when it is: then p is its plan (kind "kraken", the data that goes: the image file of an image game, else
   the folder or the .pkg its list names), or p->why says why it cannot be deleted now - Kraken Mount switched off, busy, or not listing the title
   at this moment while its cache stamp names it (review 28.11.2026: "busy" and "not listed yet" fell through to the console's uninstall, which
   Kraken Mount undid at its next pass). 0: not its game. *kr: the answer of ps5tm_kraken_game_of. */
static int
kraken_owns(const char *id, int *kr, char *ksrc, size_t ksrc_len, plan_t *p) {
  ps5tm_kraken_entry_t *kg = malloc(sizeof(*kg));                  /* 2 KB of paths: not on the request thread's stack */
  if(!kg) return 0;
  *kr = ps5tm_kraken_game_of(id, kg);
  if(*kr != 1 && !ps5tm_kraken_source_of(id, ksrc, ksrc_len)) { free(kg); return 0; }
  snprintf(p->kind, sizeof(p->kind), "kraken");
  if(*kr != 1) {
    snprintf(p->path, sizeof(p->path), "%s", ksrc);
    if(*kr == -1)
      snprintf(p->why, sizeof(p->why), "Das Spiel gehört zu Kraken Mount, und Kraken Mount ist gerade aus. Schalte es im Reiter KrakenMount ein; dann lässt sich das Spiel hier löschen (sonst meldete Kraken Mount es beim nächsten Start wieder an).");
    else if(*kr == -2)
      snprintf(p->why, sizeof(p->why), "Kraken Mount antwortet gerade nicht (es sucht oder baut auf). Bitte gleich noch einmal versuchen.");
    else
      snprintf(p->why, sizeof(p->why), "Das Spiel gehört zu Kraken Mount, steht aber gerade nicht in seiner Liste (es sucht vielleicht noch). Bitte gleich noch einmal versuchen; sonst im Dateimanager löschen.");
    free(kg);
    return 1;
  }
  const char *data = kg->image[0] ? kg->image : kg->path;
  if(kg->too_long || strlen(data) >= sizeof(p->path)) {
    snprintf(p->why, sizeof(p->why), "Der Pfad des Spiels ist zu lang zum Löschen über die Spieleliste. Lösche es im Reiter KrakenMount.");
    free(kg);
    return 1;
  }
  snprintf(p->path, sizeof(p->path), "%s", data);
  free(kg);
  if(!deletable_root(p->path)) {
    snprintf(p->why, sizeof(p->why), "Die Spieldaten liegen an einem Ort, an dem die App nichts löscht: %.200s", p->path);
    return 1;
  }
  int refused = 0;
  int64_t sz = size_of_gated(p->path, &refused);
  if(refused) snprintf(p->why, sizeof(p->why), "Das Laufwerk wird gerade ausgeworfen. Bitte gleich noch einmal.");
  if(sz >= 0) p->size = sz;
  return 1;
}

/* ShadowMountPlus asked now, not from the list of up to 10 s ago: a game it registered a moment ago is on the console's list already (the
   app reads it as soon as app.db changes) but may not be on the one the app keeps of ShadowMountPlus (Slim, 11.12.2026). */
static int
smp_knows_now(const char *id) {
  ps5tm_smp_forget();
  ps5tm_smp_game_t s;
  return ps5tm_smp_find(id, &s) == 0;
}

/* ShadowMountPlus 1.7-beta4+ lists the console's installed packages too (source "pkg", its path <drive>/user/app/<TID>/app.pkg): from a disc,
   the store or a package installed by hand. They are not its games, and the console uninstalls them, as its own menu "Löschen" does. Taken for
   ShadowMountPlus games, they were refused on the internal SSD ("a place where the app deletes nothing"), and on the M.2 its way would have
   deleted only the app.pkg behind the console's back (Slim, 19.12.2026: a PS4 disc game). gamemove.c, smpremount.c and origafter.c leave
   such entries out already. */
static int
smp_lists_install(const char *id) {
  ps5tm_smp_game_t s;
  return ps5tm_smp_find(id, &s) == 0 && !strcmp(s.source_type, "pkg");
}

/* What deleting kind/id would do. 0 when there is such a thing (why says if it cannot be deleted now), 404 when
   there is not, 400 for a request that names nothing. */
static int
make_plan(const char *kind, const char *id, plan_t *p) {
  memset(p, 0, sizeof(*p));
  p->size = -1;
  if(!kind || !id) return 400;
  if(!strcmp(kind, "game")) {
    if(!title_id_ok(id)) return 400;
    char ksrc[320];
    int kr = 0;
    ps5tm_libdel_t li;
    if(ps5tm_library_delete_info(id, &li) != 0) return 404;
    snprintf(p->name, sizeof(p->name), "%s", li.name);
    snprintf(p->format, sizeof(p->format), "%s", li.format);
    snprintf(p->version, sizeof(p->version), "%s", li.version);
    p->size = li.size;
    if(ps4m_title_managed(id)) {
      /* A game PS4Mount registered (its hold folder links the package; ps4old.c). The app takes the old registration out; the pkgs on the drive
         are not touched. First: ShadowMountPlus lists these games as well (with /user/app/<TID>/app.pkg as their data), and its way refused
         them (Slim, 22.11.2026). */
      snprintf(p->kind, sizeof(p->kind), "ps4mount");
      snprintf(p->note, sizeof(p->note), "Die PKG-Dateien auf dem USB-Laufwerk bleiben liegen. Wer das Spiel weiter spielen will, übergibt es stattdessen im Reiter KrakenMount an Kraken Mount.");
    } else if(li.kraken_pkg && !strcmp(li.format, "pkg") && kraken_owns(id, &kr, ksrc, sizeof(ksrc), p)) {
      /* Kraken Mount's PS4 fake install (library.c kraken_pkg_mark: format "pkg", app.pkg a link into its hold dir). ShadowMountPlus lists it as an
         installed package with /user/app/<TID> as its data, and its way said "a place where the app deletes nothing" (Slim, 15.12.2026, PS4 package
         with trophies): Kraken Mount deletes it itself, as in its own tab. */
      if(p->why[0]) return 0;
    } else if((li.smp || smp_knows_now(id)) && !smp_lists_install(id)) {
      snprintf(p->kind, sizeof(p->kind), "smp");
      ps5tm_smp_game_t s;
      if(ps5tm_smp_find(id, &s) != 0) {
        snprintf(p->why, sizeof(p->why), "ShadowMountPlus antwortet nicht oder kennt das Spiel gerade nicht. Bitte ShadowMountPlus prüfen.");
        return 0;
      }
      snprintf(p->path, sizeof(p->path), "%s", s.path);
      if(!ps5tm_smp_can("uninstall_game")) {
        snprintf(p->why, sizeof(p->why), "Diese Fassung von ShadowMountPlus kann Spiele nicht abmelden. Ohne Abmelden würde es die Datei wieder einbinden.");
        return 0;
      }
      if(!s.available) {
        snprintf(p->why, sizeof(p->why), "Die Spieldaten sind gerade nicht erreichbar (Laufwerk nicht angeschlossen?).");
        return 0;
      }
      if(!deletable_root(s.path)) {
        snprintf(p->why, sizeof(p->why), "Die Spieldaten liegen an einem Ort, an dem die App nichts löscht: %.200s", s.path);
        return 0;
      }
      int refused = 0;
      int64_t sz = size_of_gated(s.path, &refused);
      if(refused) {
        snprintf(p->why, sizeof(p->why), "Das Laufwerk wird gerade ausgeworfen. Bitte gleich noch einmal.");
        return 0;
      }
      if(sz >= 0) p->size = sz;
    } else if(kraken_owns(id, &kr, ksrc, sizeof(ksrc), p)) {
      /* A game of Kraken Mount (28.11.2026): it deletes it itself (kraken_owns filled the plan, or why it cannot be done now). */
      if(p->why[0]) return 0;
    } else {
      /* Everything else on the list the system uninstalls itself, as its own menu "Löschen" does: an installed
         package, a title without app.pkg (06.10.2026: Styx, a PS4 title with no file the app recognised), and one
         mounted by a link without ShadowMountPlus. In that last case the system takes the title off and its own
         folder, but the data the link points at stays where it is: the app does not guess which files belong to
         it, and says so. */
      snprintf(p->kind, sizeof(p->kind), "installed");
      /* A folder or image registered a moment ago that ShadowMountPlus does not list (yet): it is still busy with it. Uninstalling it through
         the console now would take it off past ShadowMountPlus, which registers it again (Slim, 11.12.2026). */
      if(li.new_title && li.format[0] && strcmp(li.format, "pkg")) {
        snprintf(p->why, sizeof(p->why), "Das Spiel wurde gerade erst angemeldet, und ShadowMountPlus nennt es noch nicht. Bitte in ein paar Sekunden noch einmal.");
        return 0;
      }
      if(!strcmp(li.format, "pkg") || !li.format[0]) {
        snprintf(p->path, sizeof(p->path), "%s", li.path);
      } else if(li.path[0]) {
        snprintf(p->keeps, sizeof(p->keeps), "%s", li.path);
      }
    }
    char run[16];
    if(game_running(run, sizeof(run)) && !strcmp(run, id)) {
      snprintf(p->why, sizeof(p->why), "Das Spiel läuft gerade. Bitte erst beenden.");
      return 0;
    }
  } else if(!strcmp(kind, "backup")) {
    backup_t b;
    if(!deletable_root(id) || find_backup(id, &b) != 0) return 404;
    snprintf(p->kind, sizeof(p->kind), "backup");
    snprintf(p->name, sizeof(p->name), "%s", b.name);
    snprintf(p->path, sizeof(p->path), "%s", b.path);
    snprintf(p->format, sizeof(p->format), "%s", b.type);
    p->size = b.size;
  } else {
    return 400;
  }
  if(ps5tm_gamedelete_busy()) snprintf(p->why, sizeof(p->why), "Es wird gerade schon etwas gelöscht.");
  else other_job_active(p->why, sizeof(p->why));
  return 0;
}

cJSON *
ps5tm_gamedelete_plan(const char *kind, const char *id, int *http) {
  plan_t p;
  *http = make_plan(kind, id, &p);
  if(*http != 0) return NULL;
  *http = 200;
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "kind", p.kind);
  cJSON_AddStringToObject(o, "id", id);
  cJSON_AddStringToObject(o, "name", p.name);
  cJSON_AddStringToObject(o, "path", p.path);
  cJSON_AddStringToObject(o, "format", p.format);
  cJSON_AddStringToObject(o, "version", p.version);
  cJSON_AddNumberToObject(o, "size_bytes", (double)p.size);
  cJSON_AddBoolToObject(o, "saves_kept", 1);
  cJSON *items = cJSON_AddArrayToObject(o, "items");
  if(!strcmp(p.kind, "installed")) {
    cJSON_AddItemToArray(items, cJSON_CreateString("das Spiel, deinstalliert über die Konsole (wie im Menü „Löschen“)"));
    cJSON_AddItemToArray(items, cJSON_CreateString("seine Updates und Zusatzinhalte"));
  } else if(!strcmp(p.kind, "ps4mount")) {
    cJSON_AddItemToArray(items, cJSON_CreateString("die alte PS4Mount-Anmeldung: die App hängt das Spiel aus, dann deinstalliert es die Konsole"));
    cJSON_AddItemToArray(items, cJSON_CreateString("die Updates und Zusatzinhalte, die PS4Mount dafür eingehängt hat"));
  } else if(!strcmp(p.kind, "kraken")) {
    cJSON_AddItemToArray(items, cJSON_CreateString("der Eintrag bei Kraken Mount (das Spiel wird ausgehängt und abgemeldet)"));
    char t[400];
    snprintf(t, sizeof(t), "die Spieldaten: %s", p.path);
    cJSON_AddItemToArray(items, cJSON_CreateString(t));
    cJSON_AddItemToArray(items, cJSON_CreateString("eine Prüfsummen-Datei daneben, falls vorhanden"));
    cJSON_AddItemToArray(items, cJSON_CreateString("der Zwischenspeicher, den Kraken Mount für das Spiel angelegt hat"));
  } else if(!strcmp(p.kind, "smp")) {
    cJSON_AddItemToArray(items, cJSON_CreateString("der Eintrag bei ShadowMountPlus (das Spiel wird ausgehängt und abgemeldet)"));
    char t[400];
    snprintf(t, sizeof(t), "die Spieldaten: %s", p.path);
    cJSON_AddItemToArray(items, cJSON_CreateString(t));
    cJSON_AddItemToArray(items, cJSON_CreateString("eine Prüfsummen-Datei daneben, falls vorhanden"));
  } else if(!strcmp(p.kind, "backup")) {
    char t[400];
    snprintf(t, sizeof(t), "die Sicherung: %s", p.path);
    cJSON_AddItemToArray(items, cJSON_CreateString(t));
    cJSON_AddItemToArray(items, cJSON_CreateString("ihre Prüfsummen-Datei, falls vorhanden"));
  }
  if(p.keeps[0]) cJSON_AddStringToObject(o, "keeps", p.keeps);
  if(p.note[0]) cJSON_AddStringToObject(o, "note", p.note);
  int can = p.why[0] == 0;
  cJSON_AddBoolToObject(o, "can_delete", can);
  if(!can) cJSON_AddStringToObject(o, "why", p.why);
  else {
    pthread_mutex_lock(&g_lock);
    make_token(g_tok.token);
    snprintf(g_tok.kind, sizeof(g_tok.kind), "%s", kind);
    snprintf(g_tok.id, sizeof(g_tok.id), "%s", id);
    snprintf(g_tok.path, sizeof(g_tok.path), "%s", p.path);
    struct stat ts;
    g_tok.known = lstat(p.path, &ts) == 0;
    g_tok.dev = g_tok.known ? ts.st_dev : 0;
    g_tok.ino = g_tok.known ? ts.st_ino : 0;
    g_tok.until_ms = ps5tm_mono_ms() + DL_TOKEN_MS;
    cJSON_AddStringToObject(o, "confirm", g_tok.token);
    pthread_mutex_unlock(&g_lock);
  }
  return o;
}


/* ------------------------------------------------------------------ the job */

/* Gone from the system: no folder in any of its app places, and not on the list any more. */
static int
title_gone(const char *tid) {
  static const char *const roots[] = { DL_ROOT "/user/app", DL_ROOT "/mnt/ext0/user/app", DL_ROOT "/mnt/ext1/user/app" };
  char p[96];
  struct stat st;
  for(size_t i = 0; i < sizeof(roots) / sizeof(roots[0]); i++) {
    snprintf(p, sizeof(p), "%s/%s", roots[i], tid);
    if(lstat(p, &st) == 0) return 0;
  }
  ps5tm_library_forget();
  ps5tm_libdel_t li;
  return ps5tm_library_delete_info(tid, &li) != 0;
}

/* How much of the title is still on the system: its folders for the game, its updates and its add-ons, on the internal
   SSD and the extended storages. -1 when a folder could not be counted (the system may be removing it right now). */
static int64_t
title_bytes(const char *tid) {
  static const char *const roots[] = {
    DL_ROOT "/user/app", DL_ROOT "/user/patch", DL_ROOT "/user/addcont",
    DL_ROOT "/mnt/ext0/user/app", DL_ROOT "/mnt/ext0/user/patch", DL_ROOT "/mnt/ext0/user/addcont",
    DL_ROOT "/mnt/ext1/user/app", DL_ROOT "/mnt/ext1/user/patch", DL_ROOT "/mnt/ext1/user/addcont" };
  int64_t sum = 0;
  char p[96];
  struct stat st;
  for(size_t i = 0; i < sizeof(roots) / sizeof(roots[0]); i++) {
    snprintf(p, sizeof(p), "%s/%s", roots[i], tid);
    if(lstat(p, &st) != 0) continue;
    int64_t s = size_of(p);
    if(s < 0) return -1;
    sum += s;
  }
  return sum;
}

/* While the system uninstalls (the call blocks, the cleanup goes on after it), once a second: how much is gone. */
typedef struct {
  char     id[16];
  uint64_t initial;
  int      stop;
  char     path[320];         /* when set: this folder or file is measured, not the title's folders (Kraken Mount deletes it) */
} sampler_t;

static void *
sampler_thread(void *arg) {
  sampler_t *s = arg;
  const int ticks = s->path[0] ? 30 : 10;            /* a folder Kraken Mount deletes: walked every 3 s, it competes with the delete for the drive */
  for(;;) {
    for(int i = 0; i < ticks; i++) {
      if(__atomic_load_n(&s->stop, __ATOMIC_ACQUIRE)) return NULL;
      usleep(100 * 1000);
    }
    struct stat st;
    int64_t left = !s->path[0] ? title_bytes(s->id) : lstat(s->path, &st) != 0 && errno == ENOENT ? 0 : size_of(s->path);
    if(left >= 0 && (uint64_t)left <= s->initial) job_done_bytes(s->initial - (uint64_t)left);
  }
}

static void
run_installed(const dl_args_t *a) {
  job_phase("Die Konsole deinstalliert das Spiel");
  /* the bar: 5 % to start, then as the title's folders shrink up to 99 %; when they cannot be counted, 5 % until the
     system said yes, 60 % while it cleans up */
  int64_t initial = title_bytes(a->id);
  sampler_t smp = { "", initial > 0 ? (uint64_t)initial : 0, 0, "" };
  snprintf(smp.id, sizeof(smp.id), "%s", a->id);
  job_stage(5, 99, smp.initial);
  pthread_t sth;
  /* (review 24.11.2026) a stack of its own: title_bytes walks the title's folders recursively (up to 64 levels, a struct stat each),
     and a thread without a size gets only 64 KiB from the console's libkernel (thr_init, upstream PS5-NTFS-BROWSER PR #13) */
  pthread_attr_t sat;
  pthread_attr_init(&sat);
  pthread_attr_setstacksize(&sat, 256 * 1024);
  int sampling = smp.initial > 0 && pthread_create(&sth, &sat, sampler_thread, &smp) == 0;
  pthread_attr_destroy(&sat);
  int pat = 0, add = 0;
  char why[600];
  int rc = ps5tm_pkginst_uninstall(a->id, &pat, &add, why, sizeof(why));
  if(rc == 0 && !sampling) job_stage(60, 60, 0);
  if(rc != 0) {
    if(sampling) { __atomic_store_n(&smp.stop, 1, __ATOMIC_RELEASE); pthread_join(sth, NULL); }
    char e[640];
    snprintf(e, sizeof(e), "Die Konsole hat das Deinstallieren abgelehnt: %s", why[0] ? why : "ohne Angabe.");
    PS5TM_WARN("game_delete_failed", "Löschen von %s: %.150s", a->id, e);
    job_end(DL_FAILED, e, NULL);
    return;
  }
  job_phase("Die Konsole räumt auf");
  uint64_t t0 = ps5tm_mono_ms();
  int gone = 0;
  while(!(gone = title_gone(a->id)) && ps5tm_mono_ms() - t0 < (uint64_t)DL_WAIT_GONE_S * 1000)
    usleep(2000 * 1000);
  if(sampling) { __atomic_store_n(&smp.stop, 1, __ATOMIC_RELEASE); pthread_join(sth, NULL); }
  char note[400] = "";
  if(!gone) snprintf(note, sizeof(note), "Die Konsole hat das Deinstallieren angenommen, ist aber noch nicht fertig. Bitte gleich in der Spieleliste nachsehen.");
  ps5tm_smp_forget();
  ps5tm_library_forget();
  /* two whole sentences: the log page translated the inserted ", Aufräumen noch nicht fertig" only in part (review of 22.11.2026) */
  if(gone) PS5TM_INFO("game_delete_done", "%s über die Konsole deinstalliert (Updates 0x%08X, Zusatzinhalte 0x%08X).", a->id, (unsigned)pat, (unsigned)add);
  else     PS5TM_INFO("game_delete_done", "%s über die Konsole deinstalliert, Aufräumen noch nicht fertig (Updates 0x%08X, Zusatzinhalte 0x%08X).",
                      a->id, (unsigned)pat, (unsigned)add);
  job_end(DL_DONE, NULL, note);
}

/* An old PS4Mount game: its registration out (ps4old.c: unmount, then the system uninstalls it). A hand-over to Kraken Mount may run for a
   while, so it is asked again until it lets the delete in, for two minutes at most. */
static void
run_ps4mount(const dl_args_t *a) {
  job_phase("Die App hängt das Spiel aus, die Konsole deinstalliert es");
  job_stage(5, 5, 0);
  char msg[400] = "";
  int pkg_left = 0, rc;
  const uint64_t t0 = ps5tm_mono_ms();
  /* -2: a hand-over is busy; -3: the system uninstall is still running (the game is unmounted already, asking again is safe and only
     asks the system again). Both are tried again for two minutes (review of 22.11.2026: a retry by hand found no PS4Mount game any more). */
  while(((rc = ps4m_remove_title(a->id, 3000, &pkg_left, msg, sizeof(msg))) == -2 || rc == -3) && ps5tm_mono_ms() - t0 < 120000)
    usleep(2000 * 1000);
  if(rc != 0) {
    char e[640];
    snprintf(e, sizeof(e), "Die alte PS4Mount-Anmeldung wurde nicht entfernt: %s", msg[0] ? msg : "ohne Angabe.");
    PS5TM_WARN("game_delete_failed", "Löschen von %s: %.150s", a->id, e);
    job_end(DL_FAILED, e, NULL);
    return;
  }
  job_phase("Die Konsole räumt auf");
  job_stage(60, 60, 0);
  const uint64_t t1 = ps5tm_mono_ms();
  int gone = 0;
  while(!(gone = title_gone(a->id)) && ps5tm_mono_ms() - t1 < (uint64_t)DL_WAIT_GONE_S * 1000)
    usleep(2000 * 1000);
  char note[400];
  if(!gone) snprintf(note, sizeof(note), "Die Konsole hat das Deinstallieren angenommen, ist aber noch nicht fertig. Bitte gleich in der Spieleliste nachsehen.");
  else if(pkg_left) snprintf(note, sizeof(note), "Die PKG-Dateien liegen weiter auf dem USB-Laufwerk.");
  else note[0] = '\0';
  ps5tm_smp_forget();
  ps5tm_library_forget();
  const char *pkg = pkg_left ? "bleibt auf dem Laufwerk" : "nicht gefunden";   /* not found: deleted, or the drive is not plugged in */
  if(gone) PS5TM_INFO("game_delete_done", "%s (alte PS4Mount-Anmeldung) aus der Bibliothek entfernt (PKG %s).", a->id, pkg);
  else     PS5TM_INFO("game_delete_done", "%s (alte PS4Mount-Anmeldung) aus der Bibliothek entfernt, Aufräumen noch nicht fertig (PKG %s).", a->id, pkg);
  job_end(DL_DONE, NULL, note[0] ? note : NULL);
}

/* The one ask for ShadowMountPlus's uninstall, with the wait for the app's own tile: refused only because one of the tiles is open, it waits until
   that has closed (the full-screen app closes itself when it sees "waiting_for":"tile") and asks again. 0 when ShadowMountPlus took the title off,
   else -1 and its refusal in err. */
static int
unreg_uninstall(void *ctx, char *err, size_t err_len) {
  const dl_args_t *a = ctx;
  cJSON *body = cJSON_CreateObject();
  cJSON_AddStringToObject(body, "title_id", a->id);
  cJSON *r = ps5tm_smp_call("/games/uninstall", body, 30000, err, err_len);
  char tile[16];
  if(!r && blocked_by_own_tile(err, tile, sizeof(tile))) {
    pthread_mutex_lock(&g_lock);
    snprintf(g_job.wait_tile, sizeof(g_job.wait_tile), "%s", tile);
    pthread_mutex_unlock(&g_lock);
    job_phase("Wartet, bis die Vollbild-App geschlossen ist");
    PS5TM_INFO("game_delete_wait_tile", "Löschen von %s wartet, bis %s geschlossen ist (ShadowMountPlus sperrt solange).", a->id, tile);
    uint64_t t0 = ps5tm_mono_ms();
    while(!r && ps5tm_mono_ms() - t0 < (uint64_t)DL_TILE_WAIT_S * 1000) {
      usleep(2000 * 1000);
      if(ps5tm_procmgr_own_tile_running(tile, sizeof(tile))) continue;
      err[0] = '\0';
      r = ps5tm_smp_call("/games/uninstall", body, 30000, err, err_len);
      if(!r && !strstr(err, "game is active")) break;   /* another reason: report it */
    }
    pthread_mutex_lock(&g_lock);
    g_job.wait_tile[0] = '\0';
    g_job.waited_tile = 1;
    pthread_mutex_unlock(&g_lock);
    if(!r && !err[0]) snprintf(err, err_len, "die Vollbild-App wurde nicht geschlossen");
    job_phase("ShadowMountPlus meldet das Spiel ab");
  }
  cJSON_Delete(body);
  if(!r) return -1;
  cJSON_Delete(r);
  return 0;
}

/* 1 when ShadowMountPlus lists the title as mounted now (a fresh list: the cached one may be old). */
static int
unreg_mounted(void *ctx) {
  const dl_args_t *a = ctx;
  ps5tm_smp_game_t s;
  ps5tm_smp_forget();
  return ps5tm_smp_find(a->id, &s) == 0 && s.mounted;
}

/* Takes a mounted title out through ShadowMountPlus (not through ps5tm_smpremount: that refuses while a job of the app runs, and this delete is one).
   Never a title that runs: its files would go from under it. */
static int
unreg_unmount(void *ctx, char *err, size_t err_len) {
  const dl_args_t *a = ctx;
  char run[16];
  if(game_running(run, sizeof(run)) && !strcmp(run, a->id)) { snprintf(err, err_len, "the title runs");   /* not shown: ps5tm_unreg_run ignores the unmount's own words */ return -1; }
  if(!ps5tm_smp_can("unmount_game")) { snprintf(err, err_len, "unmount_game is not offered"); return -1; }
  cJSON *body = cJSON_CreateObject();
  cJSON_AddStringToObject(body, "title_id", a->id);
  cJSON *r = ps5tm_smp_call("/games/unmount", body, 30000, err, err_len);
  cJSON_Delete(body);
  if(!r) return -1;
  cJSON_Delete(r);
  PS5TM_INFO("game_delete_unmount", "Löschen von %s: Das Spiel war eingehängt und wurde vor dem Abmelden ausgehängt.", a->id);
  return 0;
}

static void
unreg_pause(void *ctx, int seconds) {
  (void)ctx;
  sleep((unsigned)seconds);
}

/* ShadowMountPlus lets the title go: its own uninstall, which unmounts it (alone it would mount the file again at its next scan). A mounted title is
   taken out first, and a refusal that says the mount is still busy is tried again (smpunreg.h). 0 when it let go; otherwise the job has ended as
   failed ("Es wurde nichts gelöscht.") and -1 is returned. */
static int
smp_unregister(const dl_args_t *a) {
  job_phase("ShadowMountPlus meldet das Spiel ab");
  job_stage(3, 3, 0);
  char err[300] = "";
  ps5tm_unreg_ops_t ops = { unreg_mounted, unreg_unmount, unreg_uninstall, unreg_pause, (void *)a };
  if(ps5tm_unreg_run(&ops, PS5TM_UNREG_TRIES, NULL, err, sizeof(err)) != 0) {
    char e[640];
    snprintf(e, sizeof(e), "ShadowMountPlus hat das Abmelden abgelehnt (%s). Es wurde nichts gelöscht.", err[0] ? err : "ohne Angabe");
    PS5TM_WARN("game_delete_failed", "Löschen von %s: %.150s", a->id, e);
    job_end(DL_FAILED, e, NULL);
    return -1;
  }
  ps5tm_smp_forget();
  ps5tm_library_forget();
  return 0;
}

/* A game folder that is about to be emptied loses what a scanner knows a game by first, so that neither a scan that comes in between nor a look after a
   power cut takes the half-deleted rest for a game (audit F-35). The paths are fixed, below the folder. 1 when the folder is one the delete will
   go ahead with (the same checks): one that is a mount point or lies behind a link is refused there, and its markers must not be gone then. */
static int
drop_game_marks(const char *path) {
  static const char *const marks[] = { "/sce_sys/param.json", "/sce_sys/param.sfo" };
  char mp[1100];
  const char *root = deletable_root(path);
  struct stat gs, ss;
  if(!root || !path_is_plain(path, root) || lstat(path, &gs) != 0 || !S_ISDIR(gs.st_mode)) return 0;
  /* sce_sys itself must be a plain folder on the game's own drive: a link there would carry the unlink into another game (audit N-1) */
  int plain = snprintf(mp, sizeof(mp), "%s/sce_sys", path) < (int)sizeof(mp) && lstat(mp, &ss) == 0 && S_ISDIR(ss.st_mode) && ss.st_dev == gs.st_dev;
  for(size_t i = 0; plain && i < sizeof(marks) / sizeof(marks[0]); i++) {
    if(snprintf(mp, sizeof(mp), "%s%s", path, marks[i]) >= (int)sizeof(mp)) continue;
    struct stat ms;
    if(lstat(mp, &ms) == 0 && S_ISREG(ms.st_mode)) (void)unlink(mp);
  }
  return 1;
}

/* The game's data at path (a folder or an image file), and the checksum file next to it. rc as delete_path (0 = gone). */
static int
delete_game_folder(const char *path, uint64_t *files, uint64_t *bytes, char *why, size_t why_len) {
  job_phase("Die Spieldaten werden gelöscht");
  (void)drop_game_marks(path);              /* ShadowMountPlus has let the game go */
  int rc = delete_path(path, 10, 99, files, bytes, why, why_len);
  pthread_mutex_lock(&g_lock);
  g_job.files = *files;
  g_job.bytes = *bytes;
  pthread_mutex_unlock(&g_lock);
  return rc;
}

static void
run_smp(const dl_args_t *a) {
  ps5tm_smp_game_t s;
  if(ps5tm_smp_find(a->id, &s) != 0 || !deletable_root(s.path) || strcmp(s.path, a->path)) {
    job_end(DL_FAILED, "ShadowMountPlus kennt das Spiel nicht mehr oder die Spieldaten liegen an einem unerlaubten Ort. Es wurde nichts gelöscht.", NULL);
    return;
  }
  if(smp_unregister(a) != 0) return;
  uint64_t files = 0, bytes = 0;
  char why[640] = "";
  int rc = delete_game_folder(s.path, &files, &bytes, why, sizeof(why));
  if(rc != 0) {
    char e[640];
    snprintf(e, sizeof(e), "ShadowMountPlus hat das Spiel abgemeldet, aber die Spieldaten ließen sich nicht ganz löschen. %s", why);
    PS5TM_WARN("game_delete_failed", "Löschen von %s: %.150s", a->id, e);
    job_end(DL_FAILED, e, NULL);
    return;
  }
  PS5TM_INFO("game_delete_done", "%s abgemeldet und gelöscht: %s (%llu Dateien, %llu MB).", a->id, s.path,
             (unsigned long long)files, (unsigned long long)(bytes >> 20));
  ps5tm_kraken_forget_source(a->id, s.path);
  job_end(DL_DONE, NULL, NULL);
}

/* A game of Kraken Mount (28.11.2026): Kraken Mount deletes it as its own page does. The bar follows the data shrinking while it works. */
static void
run_kraken(const dl_args_t *a) {
  ps5tm_kraken_entry_t *kg = malloc(sizeof(*kg));
  const int kr = kg ? ps5tm_kraken_game_of(a->id, kg) : 0;
  if(kr == -2) {
    free(kg);
    job_end(DL_FAILED, "Kraken Mount antwortet gerade nicht (es sucht oder baut auf). Bitte gleich noch einmal versuchen.", NULL);
    return;
  }
  if(kr != 1 || strcmp(kg->image[0] ? kg->image : kg->path, a->path)) {
    free(kg);
    job_end(DL_FAILED, "Kraken Mount führt das Spiel nicht mehr so oder läuft nicht. Es wurde nichts gelöscht.", NULL);
    return;
  }
  char kpath[sizeof(kg->path)];
  snprintf(kpath, sizeof(kpath), "%s", kg->path);
  free(kg);
  job_phase("Kraken Mount löscht das Spiel");
  const int64_t initial = size_of(a->path);
  sampler_t smp = { "", initial > 0 ? (uint64_t)initial : 0, 0, "" };
  snprintf(smp.path, sizeof(smp.path), "%s", a->path);
  job_stage(5, 99, smp.initial);
  pthread_t sth;
  pthread_attr_t sat;
  pthread_attr_init(&sat);
  pthread_attr_setstacksize(&sat, 256 * 1024);              /* size_of walks the folder recursively (as run_installed's sampler) */
  const int sampling = smp.initial > 0 && pthread_create(&sth, &sat, sampler_thread, &smp) == 0;
  pthread_attr_destroy(&sat);
  char msg[400];
  const int rc = ps5tm_kraken_delete_game(a->id, kpath, msg, sizeof(msg));
  if(sampling) { __atomic_store_n(&smp.stop, 1, __ATOMIC_RELEASE); pthread_join(sth, NULL); }
  ps5tm_library_forget();
  if(rc != 200) {
    PS5TM_WARN("game_delete_failed", "Löschen von %s über Kraken Mount: %.150s", a->id, msg);
    job_end(DL_FAILED, msg, NULL);
    return;
  }
  /* the checksum file next to it, as the delete through ShadowMountPlus takes it (Kraken Mount deletes only its source; test at the Pro, 28.11.2026) */
  char sums[400];
  struct stat sb;
  if(snprintf(sums, sizeof(sums), "%s" PS5TM_SUMS_EXT, a->path) < (int)sizeof(sums) && lstat(sums, &sb) == 0 && S_ISREG(sb.st_mode)) unlink(sums);
  ps5tm_image_undo_delete(a->path);
  pthread_mutex_lock(&g_lock);
  g_job.bytes = smp.initial;
  pthread_mutex_unlock(&g_lock);
  PS5TM_INFO("game_delete_done", "%s über Kraken Mount gelöscht: %s.", a->id, a->path);
  job_end(DL_DONE, NULL, NULL);
}

/* The folders of path, made as far as they are not there (mode 0777 like every folder this app makes for a copy). path is changed and put back. */
static int
mkdirs(char *path) {
  for(char *p = path + 1; *p; p++) {
    if(*p != '/') continue;
    *p = '\0';
    const int r = mkdir(path, 0777), e = errno;
    *p = '/';
    if(r != 0 && e != EEXIST) return -1;
  }
  return mkdir(path, 0777) != 0 && errno != EEXIST ? -1 : 0;
}

/* A move inside one file system (origafter.c): the original is renamed into a->rename_to, nothing is copied. ShadowMountPlus has let the title go already (run_orig). The
   target must not be there; a rename onto an existing file would replace it silently, so it is looked at first (what is left is the moment between that and the rename). */
static void
orig_rename(const dl_args_t *a) {
  job_phase("Das Original wird verschoben");
  struct stat ss, ts;
  if(lstat(a->path, &ss) != 0 || (!S_ISDIR(ss.st_mode) && !S_ISREG(ss.st_mode))) {
    job_end(DL_FAILED, "Das Original ist nicht mehr da. Es wurde nichts verschoben.", NULL);
    return;
  }
  if(lstat(a->rename_to, &ts) == 0) {
    job_end(DL_FAILED, "Am Ziel gibt es schon etwas. Es wurde nichts verschoben.", NULL);
    return;
  }
  char parent[320];
  snprintf(parent, sizeof(parent), "%s", a->rename_to);
  char *sl = strrchr(parent, '/');
  if(!sl || sl == parent || mkdirs((*sl = '\0', parent)) != 0) {
    job_end(DL_FAILED, "Der Zielordner ließ sich nicht anlegen.", NULL);
    return;
  }
  /* another file system below the target's folder: no rename, and the title is not let go for nothing (the copy takes over) */
  struct stat ps;
  if(lstat(parent, &ps) != 0 || ps.st_dev != ss.st_dev) {
    job_end(DL_FAILED, "Das Verschieben geht zwischen diesen Orten nicht ohne Kopie (EXDEV).", NULL);
    return;
  }
  /* everything that can be known beforehand is known: only now ShadowMountPlus lets the title go (as for a delete) */
  ps5tm_smp_game_t sg;
  if(ps5tm_smp_find(a->id, &sg) == 0 && !strcmp(sg.path, a->path) && smp_unregister(a) != 0) return;
  if(rename(a->path, a->rename_to) != 0) {
    const int e = errno;
    char msg[400];
    if(e == EXDEV) snprintf(msg, sizeof(msg), "Das Verschieben geht zwischen diesen Orten nicht ohne Kopie (EXDEV).");
    else snprintf(msg, sizeof(msg), "Das Verschieben ist fehlgeschlagen: %s. Das Original liegt unverändert.", strerror(e));
    PS5TM_WARN("game_delete_failed", "Verschieben des Originals von %s: %.150s", a->id, msg);
    job_end(DL_FAILED, msg, NULL);
    return;
  }
  /* the checksum file of the original goes with it (a copy would have written one next to its result) */
  {
    char s1[400], s2[400];
    struct stat sb;
    if(snprintf(s1, sizeof(s1), "%s" PS5TM_SUMS_EXT, a->path) < (int)sizeof(s1) && snprintf(s2, sizeof(s2), "%s" PS5TM_SUMS_EXT, a->rename_to) < (int)sizeof(s2) &&
       lstat(s1, &sb) == 0 && S_ISREG(sb.st_mode) && lstat(s2, &sb) != 0)
      (void)rename(s1, s2);
  }
  ps5tm_image_undo_follow(a->path, a->rename_to);
  ps5tm_smp_forget();
  ps5tm_library_forget();
  PS5TM_INFO("game_delete_done", "%s: Original verschoben: %s -> %s.", a->id, a->path, a->rename_to);
  job_end(DL_DONE, NULL, NULL);
}

/* The original of a game after a conversion, a copy or an unpack (origafter.c): exactly a->path, whatever ShadowMountPlus lists for the title now
   (it may list the new copy). When ShadowMountPlus knows the title it lets it go first, so that nothing stays mounted from the data that goes. */
static void
run_orig(const dl_args_t *a) {
  if(a->rename_to[0]) {                                       /* it looks first and lets ShadowMountPlus go only when the rename is really tried */
    orig_rename(a);
    return;
  }
  ps5tm_smp_game_t s;
  const int smp_has = ps5tm_smp_find(a->id, &s) == 0 && !strcmp(s.path, a->path);
  /* only when it lists exactly this data: for the title's new copy it lists, the uninstall would take that one off instead */
  if(smp_has && smp_unregister(a) != 0) return;
  /* Kraken Mount plays it (it has ShadowMountPlus's folders while that does not run, or the original lies in Kraken-Games): it deletes it itself, so
     that nothing of it stays mounted from data that is gone (review 28.11.2026). Its delete of a duplicate takes only that copy. */
  /* Not when ShadowMountPlus lists the title at all (its new copy, say): Kraken Mount's delete takes the tile too, the one they share then. */
  ps5tm_smp_game_t any;
  if(!smp_has && a->id[0] && ps5tm_smp_find(a->id, &any) != 0) {
    char kp[1024];
    const int kf = ps5tm_kraken_find_source(a->id, a->path, kp, sizeof(kp));
    if(kf == -2) { job_end(DL_FAILED, "Kraken Mount antwortet gerade nicht (es sucht oder baut auf). Bitte gleich noch einmal versuchen.", NULL); return; }
    if(kf == -3) { job_end(DL_FAILED, "Der Pfad des Spiels ist zu lang zum Löschen über die Spieleliste. Lösche es im Reiter KrakenMount.", NULL); return; }
    if(kf == 1) {
      job_phase("Kraken Mount löscht das Original");
      char msg[400];
      if(ps5tm_kraken_delete_game(a->id, kp, msg, sizeof(msg)) != 200) {
        PS5TM_WARN("game_delete_failed", "Löschen des Originals von %s über Kraken Mount: %.150s", a->id, msg);
        job_end(DL_FAILED, msg, NULL);
        return;
      }
      char sums[400];                                         /* the checksum file next to it, as the app's own delete takes it */
      struct stat sb;
      if(snprintf(sums, sizeof(sums), "%s" PS5TM_SUMS_EXT, a->path) < (int)sizeof(sums) && lstat(sums, &sb) == 0 && S_ISREG(sb.st_mode)) unlink(sums);
      ps5tm_image_undo_delete(a->path);
      ps5tm_library_forget();
      PS5TM_INFO("game_delete_done", "%s: Original über Kraken Mount gelöscht: %s.", a->id, a->path);
      job_end(DL_DONE, NULL, NULL);
      return;
    }
  }
  uint64_t files = 0, bytes = 0;
  char why[640] = "";
  int rc = delete_game_folder(a->path, &files, &bytes, why, sizeof(why));
  if(rc != 0) {
    char e[640];
    snprintf(e, sizeof(e), "Das Original ließ sich nicht ganz löschen. %s", why);
    PS5TM_WARN("game_delete_failed", "Löschen des Originals von %s: %.150s", a->id, e);
    job_end(DL_FAILED, e, NULL);
    return;
  }
  PS5TM_INFO("game_delete_done", "%s: Original gelöscht: %s (%llu Dateien, %llu MB).", a->id, a->path,
             (unsigned long long)files, (unsigned long long)(bytes >> 20));
  job_end(DL_DONE, NULL, NULL);
}

static void
run_backup(const dl_args_t *a) {
  backup_t b;
  if(find_backup(a->id, &b) != 0) {
    job_end(DL_FAILED, "Die Sicherung ist nicht mehr da. Es wurde nichts gelöscht.", NULL);
    return;
  }
  job_phase("Die Sicherung wird gelöscht");
  uint64_t files = 0, bytes = 0;
  char why[640] = "";
  /* a backup folder is marked unfinished before the first file goes: broken off, its rest was listed as a whole backup (review 30.12.2026) */
  if(drop_game_marks(b.path)) {
    char mark[400];
    snprintf(mark, sizeof(mark), "%s" DL_UNFINISHED, b.path);
    const int mfd = open(mark, O_WRONLY | O_CREAT | O_NOFOLLOW, 0666);
    if(mfd >= 0) close(mfd);
  }
  int rc = delete_path(b.path, 2, 99, &files, &bytes, why, sizeof(why));
  pthread_mutex_lock(&g_lock);
  g_job.files = files;
  g_job.bytes = bytes;
  pthread_mutex_unlock(&g_lock);
  if(rc != 0) {
    PS5TM_WARN("game_delete_failed", "Löschen der Sicherung %s: %.150s", b.path, why);
    job_end(DL_FAILED, why, NULL);
    return;
  }
  PS5TM_INFO("game_delete_done", "Sicherung gelöscht: %s (%llu Dateien, %llu MB).", b.path,
             (unsigned long long)files, (unsigned long long)(bytes >> 20));
  job_end(DL_DONE, NULL, NULL);
}

static void *
delete_thread(void *arg) {
  dl_args_t *a = arg;
  ps5tm_powerguard_hold();
  pthread_mutex_lock(&g_lock);
  char kind[12];
  snprintf(kind, sizeof(kind), "%s", g_job.kind);
  pthread_mutex_unlock(&g_lock);
  const int orig = a->orig;
  const int ren = a->rename_to[0] != 0;
  if(orig) run_orig(a);
  else if(!strcmp(kind, "installed")) run_installed(a);
  else if(!strcmp(kind, "smp")) run_smp(a);
  else if(!strcmp(kind, "kraken")) run_kraken(a);
  else if(!strcmp(kind, "ps4mount")) run_ps4mount(a);
  else run_backup(a);
  /* the "Emulatoren" area kept the old version and its record of an emulator: gone with the game */
  pthread_mutex_lock(&g_lock);
  const int deleted = g_job.state == DL_DONE;
  pthread_mutex_unlock(&g_lock);
  if(deleted && !orig && strcmp(kind, "backup")) ps5tm_emustore_forget(a->id);
  ps5tm_powerguard_release();
  /* one line in the history (jobhist.c) */
  pthread_mutex_lock(&g_lock);
  int st = g_job.state;
  char name[160], error[640];
  snprintf(name, sizeof(name), "%s", g_job.name);
  snprintf(error, sizeof(error), "%s", g_job.error);
  uint64_t bytes = g_job.bytes, dur = g_job.finished_ms > g_job.started_ms ? g_job.finished_ms - g_job.started_ms : 0;
  int waited = g_job.waited_tile;
  g_thread_live = 0;                    /* read: the next delete may take the place */
  pthread_mutex_unlock(&g_lock);
  if(waited && st == DL_DONE) ps5tm_notify("„%s“ ist gelöscht.", name);
  else if(waited && st == DL_FAILED) ps5tm_notify("„%s“ wurde nicht gelöscht: %.120s", name, error);
  if((st == DL_DONE || st == DL_FAILED) && !(ren && st == DL_FAILED && strstr(error, "EXDEV")))
    ps5tm_hist_add("delete", name, orig ? (ren ? "Original verschoben" : "Original") : !strcmp(kind, "backup") ? "Sicherung" : !strcmp(kind, "installed") ? "installiertes Spiel" : !strcmp(kind, "ps4mount") ? "Spiel von PS4Mount" : !strcmp(kind, "kraken") ? "Spiel von Kraken Mount" : "Spiel",
                   st == DL_DONE ? "done" : "failed", error, bytes, dur);
  free(a);
  return NULL;
}

/* Starts the job a prepared a (allocated by the caller, taken over here) describes: the checks that hold for every kind of delete, the state, the thread.
   An HTTP status: 200 when it runs, else err says why (a was freed). */
static int
launch_job(dl_args_t *a, const char *name, char *err, size_t err_len) {
  pthread_mutex_lock(&g_lock);
  /* the last worker has ended its job and only reads it for the history: that takes a moment, which is waited for (the next original of a
     queue comes right after) */
  for(int i = 0; i < 40 && g_thread_live && g_job.state != DL_RUNNING; i++) {
    pthread_mutex_unlock(&g_lock);
    usleep(50 * 1000);
    pthread_mutex_lock(&g_lock);
  }
  if(g_job.state == DL_RUNNING || g_thread_live) {
    pthread_mutex_unlock(&g_lock);
    free(a);
    snprintf(err, err_len, "Es wird gerade schon etwas gelöscht.");
    return 409;
  }
  memset(&g_job, 0, sizeof(g_job));
  g_job.state = DL_RUNNING;
  snprintf(g_job.kind, sizeof(g_job.kind), "%s", a->kind);
  snprintf(g_job.id, sizeof(g_job.id), "%s", a->id);
  snprintf(g_job.name, sizeof(g_job.name), "%s", name);
  snprintf(g_job.phase, sizeof(g_job.phase), "Wird vorbereitet");
  g_job.started_ms = ps5tm_mono_ms();
  pthread_mutex_unlock(&g_lock);

  /* the others may have started in the same moment: they look at this job as well, so one of the two stands down */
  if(other_job_active(err, err_len)) {
    pthread_mutex_lock(&g_lock);
    g_job.state = DL_IDLE;
    pthread_mutex_unlock(&g_lock);
    free(a);
    return 409;
  }

  PS5TM_INFO("game_delete_start", "Löschen beginnt: %.40s „%.80s“ (%s).", a->id, name, a->orig ? "orig" : a->kind);
  pthread_t th;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
  pthread_attr_setstacksize(&at, 512 * 1024);       /* like every other worker: the default is not ours to rely on */
  pthread_mutex_lock(&g_lock);
  g_thread_live = 1;                                /* cleared by the worker once it has read its result */
  pthread_mutex_unlock(&g_lock);
  int rc = pthread_create(&th, &at, delete_thread, a);
  pthread_attr_destroy(&at);
  if(rc != 0) {
    pthread_mutex_lock(&g_lock);
    g_thread_live = 0;
    pthread_mutex_unlock(&g_lock);
    free(a);
    job_end(DL_FAILED, "Das Löschen ließ sich nicht starten.", NULL);
    snprintf(err, err_len, "Das Löschen ließ sich nicht starten.");
    return 500;
  }
  return 200;
}


int
ps5tm_gamedelete_start(const char *kind, const char *id, const char *token, char *err, size_t err_len) {
  err[0] = 0;
  if(!kind || !id || !token) { snprintf(err, err_len, "Es fehlt, was gelöscht werden soll, oder die Bestätigung."); return 400; }
  /* the token first: without the confirmation of exactly this plan, nothing is even looked at */
  pthread_mutex_lock(&g_lock);
  int tok_ok = g_tok.token[0] && strlen(token) == 32 && !strcmp(token, g_tok.token) && !strcmp(kind, g_tok.kind) &&
               !strcmp(id, g_tok.id) && ps5tm_mono_ms() < g_tok.until_ms;
  char planned[sizeof(g_tok.path)] = "";
  int planned_known = 0;
  dev_t planned_dev = 0;
  ino_t planned_ino = 0;
  if(tok_ok) {
    snprintf(planned, sizeof(planned), "%s", g_tok.path);
    planned_known = g_tok.known;
    planned_dev = g_tok.dev;
    planned_ino = g_tok.ino;
    memset(&g_tok, 0, sizeof(g_tok));                              /* one use */
  }
  pthread_mutex_unlock(&g_lock);
  if(!tok_ok) { snprintf(err, err_len, "Die Bestätigung fehlt oder ist abgelaufen. Bitte das Löschen noch einmal öffnen und bestätigen."); return 403; }

  plan_t p;
  int http = make_plan(kind, id, &p);
  if(http != 0) { snprintf(err, err_len, http == 404 ? "Das gibt es nicht (mehr)." : "Ungültige Angabe."); return http; }
  if(p.why[0]) { snprintf(err, err_len, "%s", p.why); return 409; }
  /* the data must still lie where the confirmed plan said: ShadowMountPlus can list a title from another source by now */
  if(strcmp(p.path, planned)) {
    snprintf(err, err_len, "Die Spieldaten liegen inzwischen an einem anderen Ort als bestätigt. Bitte das Löschen noch einmal öffnen.");
    return 409;
  }
  {
    struct stat now;
    int known = lstat(p.path, &now) == 0;
    if(known != planned_known || (known && (now.st_dev != planned_dev || now.st_ino != planned_ino))) {
      snprintf(err, err_len, "Seit der Bestätigung wurde an dieser Stelle etwas ausgetauscht. Es wurde nichts gelöscht; bitte das Löschen noch einmal öffnen.");
      return 409;
    }
  }

  dl_args_t *a = calloc(1, sizeof(*a));
  if(!a) { snprintf(err, err_len, "Kein Speicher."); return 500; }
  snprintf(a->kind, sizeof(a->kind), "%s", p.kind);
  snprintf(a->id, sizeof(a->id), "%s", id);
  snprintf(a->path, sizeof(a->path), "%s", p.path);
  return launch_job(a, p.name, err, err_len);
}

int
ps5tm_gamedelete_busy(void) {
  pthread_mutex_lock(&g_lock);
  int b = g_job.state == DL_RUNNING;
  pthread_mutex_unlock(&g_lock);
  return b;
}

/* The original of a game that was converted, copied or unpacked (origafter.c): may the data at path (a folder or an image file) go now? 0 when it
   may; else -1 and why in German. */
int
ps5tm_gamedelete_original_ok(const char *id, const char *path, char *why, size_t why_len) {
  why[0] = 0;
  const char *root = path ? deletable_root(path) : NULL;
  if(!root) {
    snprintf(why, why_len, "Das Original liegt an einem Ort, an dem die App nichts löscht: %.200s", path ? path : "");
    return -1;
  }
  struct stat st;
  if(lstat(path, &st) != 0) { snprintf(why, why_len, "Das Original ist nicht mehr da."); return -1; }
  if(!path_is_plain(path, root)) {
    snprintf(why, why_len, "Das Original liegt hinter einer Verknüpfung oder ist ein eingehängtes Laufwerk.");
    return -1;
  }
  if(!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode)) { snprintf(why, why_len, "Das Original ist weder Datei noch Ordner."); return -1; }
  /* It must be a game: a folder with its sce_sys/param.json (or param.sfo), or an image file. The data of a title without ShadowMountPlus is wherever its mount.lnk
     points (library.c), and that may be a folder that holds more than one game, or none (audit 18.11.2026, F-305). */
  if(S_ISDIR(st.st_mode)) {
    static const char *const marks[] = { "/sce_sys/param.json", "/sce_sys/param.sfo" };
    int game = 0;
    for(size_t i = 0; i < sizeof(marks) / sizeof(marks[0]); i++) {
      char mk[1100];
      struct stat ms;
      if(snprintf(mk, sizeof(mk), "%s%s", path, marks[i]) < (int)sizeof(mk) && lstat(mk, &ms) == 0 && S_ISREG(ms.st_mode)) game = 1;
    }
    if(!game) { snprintf(why, why_len, "Das Original ist kein Spielordner: Es fehlt sce_sys/param.json (oder param.sfo)."); return -1; }
  } else {
    static const char *const exts[] = { ".exfat", ".ffpkg", ".ffpfs", ".ffpfsc" };
    int image = 0;
    for(size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); i++) {
      const size_t pl = strlen(path), el = strlen(exts[i]);
      if(pl > el && !strcasecmp(path + pl - el, exts[i])) image = 1;
    }
    if(!image && title_id_ok(id)) {                           /* a name without the usual ending: ShadowMountPlus says what kind of image it is (library.c) */
      ps5tm_smp_game_t sg;
      if(ps5tm_smp_find(id, &sg) == 0 && !strcmp(sg.path, path) &&
         (!strcmp(sg.image_type, "exfatfs") || !strcmp(sg.image_type, "ufs") || !strcmp(sg.image_type, "pfs") || !strcmp(sg.image_type, "pfsc")))
        image = 1;
    }
    if(!image) { snprintf(why, why_len, "Das Original ist kein Spiel-Abbild (.exfat, .ffpkg, .ffpfs oder .ffpfsc)."); return -1; }
  }
  /* what the console installed itself (packages, patches, add-ons) is its own business, never a game's original that this deletes */
  if(strstr(path, "/user/app/") || strstr(path, "/user/patch/") || strstr(path, "/user/addcont/") || ends_with(path, "/app.pkg")) {
    snprintf(why, why_len, "Das Original liegt im Installationsbereich der Konsole und wird von der App nicht gelöscht.");
    return -1;
  }
  if(title_id_ok(id)) {
    char run[16];
    if(game_running(run, sizeof(run)) && !strcmp(run, id)) { snprintf(why, why_len, "Das Spiel läuft gerade. Bitte erst beenden."); return -1; }
    ps5tm_smp_game_t s;
    ps5tm_libdel_t li;
    /* ShadowMountPlus manages the title but does not answer: it may have this data mounted, and deleting it under the mount is not for guessing */
    if(ps5tm_smp_find(id, &s) != 0 && ps5tm_library_delete_info(id, &li) == 0 && li.smp) {
      snprintf(why, why_len, "ShadowMountPlus antwortet nicht oder kennt das Spiel gerade nicht. Bitte ShadowMountPlus prüfen.");
      return -1;
    }
    if(ps5tm_smp_find(id, &s) == 0 && !strcmp(s.path, path) && !ps5tm_smp_can("uninstall_game")) {
      snprintf(why, why_len, "Diese Fassung von ShadowMountPlus kann Spiele nicht abmelden. Ohne Abmelden würde es die Datei wieder einbinden.");
      return -1;
    }
  }
  return 0;
}

/* Deletes exactly that path as the original of title id (name for the messages): ShadowMountPlus lets the title go first when it lists this data.
   was: what lay there when the choice was made (NULL: not compared); a different thing at the same name is refused. rename_to: not deleted but renamed there (a move
   inside one file system), NULL for the delete. An HTTP status: 200 when it runs, else err says why. Nothing is deleted without its checks (_ok) having passed a
   moment ago. */
static int
original_start(const char *id, const char *name, const char *path, const struct stat *was, const char *rename_to, char *err, size_t err_len) {
  err[0] = 0;
  if(ps5tm_gamedelete_original_ok(id, path, err, err_len) != 0) return 409;
  if(was) {
    struct stat now;
    if(lstat(path, &now) != 0 || now.st_dev != was->st_dev || now.st_ino != was->st_ino) {
      snprintf(err, err_len, "An dieser Stelle liegt inzwischen etwas anderes als vorher. Es wurde nichts gelöscht.");
      return 409;
    }
  }
  if(rename_to && (rename_to[0] != '/' || strlen(rename_to) >= sizeof(((dl_args_t *)0)->rename_to) || !deletable_root(rename_to))) {
    snprintf(err, err_len, "Das Ziel gibt es nicht.");
    return 400;
  }
  /* A move under Kraken Mount's mount: it would keep the title registered on a path that is gone (review 28.11.2026). Deleting goes through it. */
  if(rename_to && id && id[0]) {
    char kp[1024];
    const int kf = ps5tm_kraken_find_source(id, path, kp, sizeof(kp));
    if(kf == 1) { snprintf(err, err_len, "Kraken Mount spielt das Original gerade; verschieben lässt es sich so nicht. Löschen geht."); return 409; }
    if(kf == -2) { snprintf(err, err_len, "Kraken Mount antwortet gerade nicht (es sucht oder baut auf). Bitte gleich noch einmal versuchen."); return 409; }
    if(kf == -3) { snprintf(err, err_len, "Kraken Mount spielt das Original gerade; verschieben lässt es sich so nicht. Löschen geht."); return 409; }
  }
  if(other_job_active(err, err_len)) return 409;
  dl_args_t *a = calloc(1, sizeof(*a));
  if(!a) { snprintf(err, err_len, "Kein Speicher."); return 500; }
  snprintf(a->kind, sizeof(a->kind), "%s", "orig");
  snprintf(a->id, sizeof(a->id), "%s", id ? id : "");
  snprintf(a->path, sizeof(a->path), "%s", path);
  if(rename_to) snprintf(a->rename_to, sizeof(a->rename_to), "%s", rename_to);
  a->orig = 1;
  return launch_job(a, name && name[0] ? name : ps5tm_orig_basename(path), err, err_len);
}

int
ps5tm_gamedelete_original(const char *id, const char *name, const char *path, const struct stat *was, char *err, size_t err_len) {
  return original_start(id, name, path, was, NULL, err, err_len);
}

int
ps5tm_gamedelete_original_rename(const char *id, const char *name, const char *path, const struct stat *was, const char *target, char *err, size_t err_len) {
  if(!target) { snprintf(err, err_len, "Das Ziel gibt es nicht."); return 400; }
  return original_start(id, name, path, was, target, err, err_len);
}

cJSON *
ps5tm_gamedelete_status(void) {
  pthread_mutex_lock(&g_lock);
  dl_job_t j = g_job;
  pthread_mutex_unlock(&g_lock);
  uint64_t now = ps5tm_mono_ms();
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "state", k_state[j.state]);
  cJSON_AddBoolToObject(o, "active", j.state == DL_RUNNING);
  cJSON_AddStringToObject(o, "kind", j.kind);
  cJSON_AddStringToObject(o, "id", j.id);
  cJSON_AddStringToObject(o, "name", j.name);
  cJSON_AddStringToObject(o, "phase", j.phase);
  cJSON_AddStringToObject(o, "error", j.error);
  cJSON_AddStringToObject(o, "note", j.note);
  cJSON_AddStringToObject(o, "waiting_for", j.wait_tile[0] ? "tile" : "");
  cJSON_AddStringToObject(o, "tile", j.wait_tile);
  cJSON_AddNumberToObject(o, "files", (double)j.files);
  cJSON_AddNumberToObject(o, "bytes", (double)j.bytes);
  double pct = 0;
  if(j.state == DL_DONE) pct = 100;
  else if(j.state != DL_IDLE) {
    uint64_t d = j.done < j.total ? j.done : j.total;
    pct = j.pct_lo + (j.total ? (double)(j.pct_hi - j.pct_lo) * (double)d / (double)j.total : 0);
  }
  cJSON_AddNumberToObject(o, "percent", (double)(int)pct);
  cJSON_AddNumberToObject(o, "bytes_total", (double)j.total);
  cJSON_AddNumberToObject(o, "bytes_done", (double)(j.done < j.total ? j.done : j.total));
  cJSON_AddNumberToObject(o, "elapsed_s", j.started_ms ? (double)(((j.finished_ms ? j.finished_ms : now) - j.started_ms) / 1000) : 0);
  cJSON_AddNumberToObject(o, "finished_ago_s", j.finished_ms ? (double)((now - j.finished_ms) / 1000) : -1);
  return o;
}
