/* SPDX-License-Identifier: GPL-3.0-or-later
 * PS5 Cooling & System Center - Pro: the games PS4Mount registered, after PS4Mount left the app (13.12.2026; see ps4m.h).
 *
 * PS4Mount (gasb07) kept, for every game it registered:
 *   /system_data/ps4mount/app/<TID>/app.pkg      a symlink to the game's package on the drive (the files of the registration beside it),
 *   /system_data/ps4mount/patch/<TID>/patch.pkg  the update it chose, the same way,
 *   /system_data/ps4mount/addcont/<ATID>/<label>/ac.pkg   every add-on it mounted,
 *   /data/ps4mount/<TID>.src, .addcont, .removed   its records (.addcont: the add-on title ids, one a line; .removed: taken out by hand),
 * and mounted the hold folders over /user/app/<TID>, /user/patch/<TID> and /user/addcont/<ATID>. Nothing mounts them any more after a restart
 * of the console, so the tiles stay and do not start; and Kraken Mount 0.5.0 fake-installs no title another tool has in the app database.
 *
 * The hand-over (wish of the user, 13.12.2026), for each such game: the registration is released as PS4Mount itself did (unmount, then the
 * system uninstalls the title), the game's package, its updates and its add-ons are moved on their drive into <drive>/Kraken-Games/<name> [<TID>]/
 * (a rename, done at once), and then PS4Mount's hold folders and records of the game go. Kraken Mount takes the game in at its next pass and
 * lists the update and add-on packages on its tab "Install". The updates and add-ons are the ones PS4Mount linked and every other update or
 * add-on package of the same title in the folders PS4Mount searched (the drive's root, its folder "pkg", the folders of its settings), in its
 * own folder <drive>/ps4/<TID> of older versions and beside the linked packages. Kraken Mount's scanning is held for the whole job, so it never
 * takes a package in from where it is about to leave.
 *
 * Every look at a drive is inside the drive gate (drivegate.c); the hand-over is a job (jobreg.c) taken before its checks, so nothing else and
 * no eject starts beside it; nothing is taken out while the stand-alone PS4Mount runs, and nothing is handed to an older Kraken Mount
 * (review 13.12.2026). */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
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

#include "ps4m.h"

/* ------------------------------------------------------------------ the pure rules (host test: test/ps4old) */

#ifndef PS4OLD_MAX_NAME
#define PS4OLD_MAX_NAME 80        /* bytes of the game's name in its folder name */
#endif

#ifdef PS5TM_PS4OLD_TEST
#define P4O_API
#else
#define P4O_API static
#endif

/* "/mnt/usb0".."/mnt/usb7" or "/mnt/ext0" when path lies on one of them (PS4Mount searched only those: never the M.2 drive, which plays no such
   game), else 0. A path with a "/../" or a "/./" step is on none. */
P4O_API int
ps4old_drive_of(const char *path, char *out, size_t n) {
  if(!path || strstr(path, "/../") || strstr(path, "/./")) return 0;
  size_t l = strlen(path);
  if(l >= 3 && !strcmp(path + l - 3, "/..")) return 0;
  int ok = (!strncmp(path, "/mnt/usb", 8) && path[8] >= '0' && path[8] <= '7' && path[9] == '/' && path[10]) ||
           (!strncmp(path, "/mnt/ext0/", 10) && path[10]);
  if(!ok) return 0;
  if(out && n) snprintf(out, n, "%.9s", path);
  return 1;
}

/* "<name> [<TID>]": characters exFAT, FAT32 or NTFS refuse (and control characters) become spaces, runs of spaces one, no space or dot at the
   ends, at most PS4OLD_MAX_NAME bytes of the name and never cut inside a UTF-8 character. An empty name leaves "<TID>". */
P4O_API void
ps4old_folder_name(const char *name, const char *tid, char *out, size_t n) {
  char clean[PS4OLD_MAX_NAME + 8];
  size_t k = 0;
  int space = 1;                                   /* nothing yet: a leading space is dropped */
  for(const unsigned char *c = (const unsigned char *)(name ? name : ""); *c && k < PS4OLD_MAX_NAME; c++) {
    unsigned char ch = *c;
    if(ch < 0x20 || ch == 0x7F || strchr("/\\:*?\"<>|", ch)) ch = ' ';
    if(ch == '.' && k == 0) continue;              /* no leading dot either: a dot folder is hidden (review 14.12.2026) */
    if(ch == ' ') {
      if(space) continue;
      space = 1;
    } else space = 0;
    clean[k++] = (char)ch;
  }
  /* cut inside a character: the bytes of the unfinished one go */
  if(k == PS4OLD_MAX_NAME) {
    size_t s = k;
    while(s > 0 && ((unsigned char)clean[s - 1] & 0xC0) == 0x80) s--;
    if(s > 0 && ((unsigned char)clean[s - 1] & 0x80)) {
      unsigned char lead = (unsigned char)clean[s - 1];
      size_t need = (lead & 0xE0) == 0xC0 ? 2 : (lead & 0xF0) == 0xE0 ? 3 : (lead & 0xF8) == 0xF0 ? 4 : 1;
      if(k - (s - 1) < need) k = s - 1;
    }
  }
  while(k > 0 && (clean[k - 1] == ' ' || clean[k - 1] == '.')) k--;
  clean[k] = 0;
  if(k) snprintf(out, n, "%s [%s]", clean, tid);
  else snprintf(out, n, "%s", tid);
}

/* dir/file when free, else dir/<stem> (1).<ext>, (2) ... up to (99). 0 when a free name was found. */
P4O_API int
ps4old_free_name(const char *dir, const char *file, int (*exists)(const char *), char *out, size_t n) {
  if((size_t)snprintf(out, n, "%s/%s", dir, file) >= n) return -1;
  if(!exists(out)) return 0;
  const char *dot = strrchr(file, '.');
  int stem = dot && dot != file ? (int)(dot - file) : (int)strlen(file);
  for(int i = 1; i < 100; i++) {
    if((size_t)snprintf(out, n, "%s/%.*s (%d)%s", dir, stem, file, i, dot && dot != file ? dot : "") >= n) return -1;
    if(!exists(out)) return 0;
  }
  return -1;
}

#ifndef PS5TM_PS4OLD_TEST

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/socket.h>

#include "ps5tm.h"
#include "vercmp.h"
#include "third_party/cJSON.h"

#define HOLD        "/system_data/ps4mount"
#define STATE       "/data/ps4mount"
#define KRAKEN_HOLD "/system_data/krakenmount/app"
#define KRAKEN_PS4  "0.5.0"            /* the first Kraken Mount that plays PS4 packages */
#define P4O_TITLES  64                 /* games looked at and handed over in one go */
#define P4O_FILES   64                 /* packages of one game counted for the list (what PS4Mount linked) */
#define P4O_JOB_FILES 1024             /* packages of one game moved in a hand-over */
#define P4O_SCAN    2048               /* packages of one drive looked at in one walk */
#define P4O_DEPTH   8                  /* as deep as PS4Mount searched */
#define P4O_VISIT   20000              /* folder entries of one walk at most */
#define P4O_DRIVES  9                  /* /mnt/usb0../mnt/usb7, /mnt/ext0 */
#define P4O_RUNNING 128                         /* sandboxes of running titles, system apps too (review 14.12.2026: 32 could drop one) */
#define P4O_ADDONS  17                          /* add-on title ids of one game, the same cap everywhere (review 14.12.2026) */
#define P4O_LIST_TTL_MS 60000          /* the list is looked at again at most once a minute (the page asks every 5 s) */
#define UNINSTALL_WAIT 60
#define UNINSTALL_KEEP_MS (10u * 60u * 1000u)   /* an uninstall that ended late answers the next call for its title within this time only */
#define HANDOVER_WAIT_S 300            /* a hand-over waits this long for an uninstall that still runs */
#define P4M_PANEL_PORT 8770            /* the stand-alone PS4Mount's web panel */
#define P4M_LOCK_PORT  9032            /* its single-instance lock */

int sceAppInstUtilAppUnInstall(const char *) __attribute__((weak));

typedef struct {
  char     path[PS5TM_PKG_PATH];
  char     kind[8];                /* "base", "update", "dlc" */
  uint64_t size;
} p4o_file_t;

typedef struct {
  char        tid[12];
  char        name[160];
  char        drive[16];
  char        pkg[PS5TM_PKG_PATH];  /* the game's package */
  char        target[PS5TM_PKG_PATH];
  int         nfiles, updates, dlc, ready, more;   /* more: packages beyond cap */
  int         cut;                  /* a walk stopped at its limit (P4O_SCAN, P4O_VISIT): not every folder was looked at */
  uint64_t    size;
  char        why[240];
  p4o_file_t *files;                /* cap entries, given by the caller */
  int         cap;
} p4o_title_t;

typedef struct {
  char     path[PS5TM_PKG_PATH];
  char     tid[12];
  char     kind[8];
  uint64_t size;
} p4o_seen_t;

/* ---------------------------------------------------------------- small helpers */

static int
exists_l(const char *p) {
  struct stat st;
  return lstat(p, &st) == 0;
}

static int
tid_ok(const char *t) {
  if(!t || strlen(t) != 9) return 0;
  for(int i = 0; i < 4; i++) if(t[i] < 'A' || t[i] > 'Z') return 0;
  for(int i = 4; i < 9; i++) if(t[i] < '0' || t[i] > '9') return 0;
  return 1;
}

static int
under(const char *path, const char *dir) {
  size_t l = strlen(dir);
  return !strncmp(path, dir, l) && path[l] == '/';
}

/* below <its drive>/Kraken-Games: Kraken Mount's already */
static int
in_kraken_games(const char *path) {
  char drive[16], kg[48];
  if(!ps4old_drive_of(path, drive, sizeof drive)) return 0;
  snprintf(kg, sizeof kg, "%s/" PS5TM_KRAKEN_GAMES, drive);
  return under(path, kg);
}

/* The target of a hold link: an absolute path, or 0 when there is no link (or it is not one). */
static int
hold_link(const char *link, char *out, size_t n) {
  struct stat st;
  if(lstat(link, &st) || !S_ISLNK(st.st_mode)) return 0;
  ssize_t r = readlink(link, out, n - 1);
  if(r <= 0 || (size_t)r >= n - 1) return 0;
  out[r] = 0;
  return out[0] == '/';
}

static int
game_link(const char *tid, char *out, size_t n) {
  char l[96];
  snprintf(l, sizeof l, HOLD "/app/%s/app.pkg", tid);
  return hold_link(l, out, n);
}

/* something (any file system, from anywhere) is mounted right at path */
static int
mounted_at(const char *path) {
  struct statfs sf;
  return !statfs(path, &sf) && !strcmp(sf.f_mntonname, path);
}

static int
mounted_from_hold(const char *mountpoint) {
  struct statfs sf;
  return !statfs(mountpoint, &sf) && !strcmp(sf.f_mntonname, mountpoint) && !strcmp(sf.f_fstypename, "nullfs") &&
         !strncmp(sf.f_mntfromname, HOLD "/", sizeof(HOLD));
}

/* installed on the console or on extended storage (as PS4Mount, kraken.c and library.c count it): never ours to take out.
   1 installed, 0 not, -1 unknown right now (the extended storage is being ejected; never a reason to take anything out) */
static int
installed_for_real(const char *tid) {
  char p[64];
  snprintf(p, sizeof p, "/user/app/%s", tid);
  if(!mounted_at(p)) {
    snprintf(p, sizeof p, "/user/app/%s/app.pkg", tid);
    struct stat st;
    if(!lstat(p, &st) && S_ISREG(st.st_mode)) return 1;
  }
  /* /mnt/ext0 is a removable drive: looked at inside the drive gate; refused while it is being ejected (review 14.12.2026) */
  snprintf(p, sizeof p, "/mnt/ext0/user/app/%s/app.pkg", tid);
  const int tok = ps5tm_drive_enter(p);
  if(tok == 0) return -1;
  const int on_ext0 = exists_l(p);
  ps5tm_drive_leave(tok);
  if(on_ext0) return 1;
  snprintf(p, sizeof p, "/mnt/ext1/user/app/%s/app.pkg", tid);
  return exists_l(p);
}

/* Kraken Mount's own fake install of the title (0.5.0): the title is its own now */
static int
kraken_owns(const char *tid) {
  char p[96];
  snprintf(p, sizeof p, KRAKEN_HOLD "/%s/app.pkg", tid);
  return exists_l(p);
}

static int
marked_removed(const char *tid) {
  char p[64];
  snprintf(p, sizeof p, STATE "/%s.removed", tid);
  return exists_l(p);
}

/* The titles played right now: their sandbox has the game's app0 mounted (/mnt/sandbox/pfsmnt/<TID>-app0). One look at the mount table. */
static int
running_tids(char (*out)[12], int max) {
  int n = getfsstat(NULL, 0, MNT_NOWAIT);
  if(n <= 0) return 0;
  struct statfs *list = malloc(sizeof(*list) * (size_t)(n + 16));
  if(!list) return 0;
  n = getfsstat(list, (long)(sizeof(*list) * (size_t)(n + 16)), MNT_NOWAIT);
  static const char prefix[] = "/mnt/sandbox/pfsmnt/";
  int k = 0;
  for(int i = 0; i < n && k < max; i++) {
    const char *on = list[i].f_mntonname;
    if(strncmp(on, prefix, sizeof(prefix) - 1)) continue;
    on += sizeof(prefix) - 1;
    if(strlen(on) != 14 || strcmp(on + 9, "-app0")) continue;
    snprintf(out[k], 12, "%.9s", on);
    if(tid_ok(out[k])) k++;
  }
  free(list);
  return k;
}

static int
in_ids(char (*ids)[12], int n, const char *tid) {
  for(int i = 0; i < n; i++) if(!strcmp(ids[i], tid)) return 1;
  return 0;
}

static int
title_running(const char *tid) {
  char run[P4O_RUNNING][12];
  const int n = running_tids(run, P4O_RUNNING);
  return in_ids(run, n, tid);
}

/* ---------------------------------------------------------------- the stand-alone PS4Mount */

/* 1 when something accepts a connection on 127.0.0.1:port within 300 ms */
static int
port_answers(int port) {
  int s = socket(AF_INET, SOCK_STREAM, 0);
  if(s < 0) return 0;
  int fl = fcntl(s, F_GETFL, 0);
  if(fl >= 0) fcntl(s, F_SETFL, fl | O_NONBLOCK);
  struct sockaddr_in a;
  memset(&a, 0, sizeof a);
  a.sin_family = AF_INET;
  a.sin_port = htons((uint16_t)port);
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  int ok = 0;
  if(!connect(s, (struct sockaddr *)&a, sizeof a)) {
    ok = 1;
  } else if(errno == EINPROGRESS) {
    struct pollfd pf = { .fd = s, .events = POLLOUT };     /* poll: a descriptor beyond FD_SETSIZE is no problem (review 13.12.2026) */
    if(poll(&pf, 1, 300) == 1) {
      int err = 0;
      socklen_t l = sizeof err;
      ok = !getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &l) && !err;
    }
  }
  close(s);
  return ok;
}

/* "ps4mount" in a process name, any case */
static int
name_is_ps4mount(const char *name) {
  char low[sizeof(((ps5tm_process_t *)0)->name)];
  size_t i = 0;
  for(; name[i] && i + 1 < sizeof low; i++) low[i] = (char)((name[i] >= 'A' && name[i] <= 'Z') ? name[i] + 32 : name[i]);
  low[i] = 0;
  return strstr(low, "ps4mount") != NULL;
}

/* 1, the reason in why, when the stand-alone PS4Mount (ps4mount.elf) runs: it registers, mounts and unmounts the same games and would mount a
   title again while the app takes it out (review 13.12.2026). The old module's three signs: its web panel answers on 8770, something holds its
   lock on 9032 (the app holds neither any more), or a process is named like it. The app itself may answer on 8770 (its port is free to
   choose): then that sign says nothing. */
static int
standalone_seen(char *why, size_t n) {
  ps5tm_config_lock();
  const unsigned own = g_config.http_port;
  ps5tm_config_unlock();
  if(own != P4M_PANEL_PORT && port_answers(P4M_PANEL_PORT)) {
    snprintf(why, n, "Sein Web-Panel antwortet auf Port 8770.");
    return 1;
  }
  if(port_answers(P4M_LOCK_PORT)) {
    snprintf(why, n, "Es hält die Sperre auf Port 9032.");
    return 1;
  }
  ps5tm_process_t *procs = calloc(96, sizeof *procs);
  if(!procs) return 0;
  const unsigned np = ps5tm_procmgr_list(procs, 96);
  int seen = 0;
  for(unsigned i = 0; i < np && !seen; i++) {
    if(procs[i].is_self || !name_is_ps4mount(procs[i].name)) continue;
    char shown[48];
    size_t k = 0;
    for(const char *c = procs[i].name; *c && k + 1 < sizeof shown; c++)   /* for the page's JSON: no quotes, no control characters */
      shown[k++] = (*c == '"' || *c == '\\' || (unsigned char)*c < 0x20) ? '?' : *c;
    shown[k] = 0;
    snprintf(why, n, "Es läuft als Prozess „%s“ (PID %d).", shown, procs[i].pid);
    seen = 1;
  }
  free(procs);
  return seen;
}

/* ---------------------------------------------------------------- PS4Mount's records of a game */

/* the add-on title ids PS4Mount recorded for the game, and the game's own id last */
static int
addon_tids(const char *tid, char (*out)[12], int max) {
  int n = 0;
  char p[64], line[64];
  snprintf(p, sizeof p, STATE "/%s.addcont", tid);
  FILE *f = fopen(p, "r");
  if(f) {
    while(n < max - 1 && fgets(line, sizeof line, f)) {
      line[strcspn(line, "\r\n")] = 0;
      if(!tid_ok(line) || !strcmp(line, tid)) continue;
      int dup = 0;
      for(int i = 0; i < n; i++) dup |= !strcmp(out[i], line);
      if(!dup) snprintf(out[n++], 12, "%s", line);
    }
    fclose(f);
  }
  snprintf(out[n++], 12, "%s", tid);
  return n;
}

/* another game's record names the add-on title too: its folder stays */
static int
addon_shared(const char *atid, const char *game) {
  DIR *d = opendir(STATE);
  if(!d) return 0;
  struct dirent *e;
  int shared = 0;
  while(!shared && (e = readdir(d))) {
    size_t l = strlen(e->d_name);
    if(l != 17 || strcmp(e->d_name + 9, ".addcont") || !strncmp(e->d_name, game, 9)) continue;
    char g[12];
    snprintf(g, sizeof g, "%.9s", e->d_name);
    char ids[P4O_ADDONS][12];
    int n = addon_tids(g, ids, P4O_ADDONS);
    for(int i = 0; i < n; i++) shared |= !strcmp(ids[i], atid);
  }
  closedir(d);
  return shared;
}

/* Deletes a folder of PS4Mount's below HOLD: links and files are unlinked (a link is never followed), folders removed. */
static void
rm_hold_tree(const char *path, int depth) {
  if(strncmp(path, HOLD "/", sizeof(HOLD)) || strstr(path, "/../") || depth > 6) return;
  struct stat st;
  if(lstat(path, &st)) return;
  if(!S_ISDIR(st.st_mode)) {
    unlink(path);
    return;
  }
  DIR *d = opendir(path);
  if(d) {
    struct dirent *e;
    char sub[PATH_MAX];
    while((e = readdir(d))) {
      if(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
      if((size_t)snprintf(sub, sizeof sub, "%s/%s", path, e->d_name) >= sizeof sub) continue;
      rm_hold_tree(sub, depth + 1);
    }
    closedir(d);
  }
  rmdir(path);
}

static int
registered(const char *tid) {
  enum { MAXIDS = 4096 };
  char (*ids)[12] = malloc(sizeof(*ids) * MAXIDS);
  if(!ids) return -1;
  int n = ps5tm_library_installed_ids(ids, MAXIDS), hit = 0;
  for(int i = 0; i < n && i < MAXIDS; i++) hit |= !strcmp(ids[i], tid);
  free(ids);
  return n < 0 ? -1 : hit;
}

/* ---------------------------------------------------------------- the system uninstall, at most UNINSTALL_WAIT s */

static pthread_mutex_t g_take_mu = PTHREAD_MUTEX_INITIALIZER;   /* one take-out at a time: the game delete and the hand-over */
static volatile int g_un_busy, g_un_rc, g_un_unreported;
static volatile uint64_t g_un_done_ms;
static char g_un_tid[12];

static void *
uninstall_thread(void *arg) {
  (void)arg;
  g_un_rc = sceAppInstUtilAppUnInstall ? sceAppInstUtilAppUnInstall(g_un_tid) : -1;
  g_un_done_ms = ps5tm_mono_ms();
  g_un_busy = 0;
  return NULL;
}

/* 0 or the system's error; -2 while an earlier call still runs or this one timed out (its result goes to the next call for the title, within
   UNINSTALL_KEEP_MS of its end: a result from long ago is never taken for a new call) */
static int
uninstall_title(const char *tid) {
  if(g_un_busy) return -2;
  if(g_un_unreported && !strcmp(g_un_tid, tid) && ps5tm_mono_ms() - g_un_done_ms < UNINSTALL_KEEP_MS) {
    g_un_unreported = 0;
    return g_un_rc;
  }
  g_un_unreported = 0;
  snprintf(g_un_tid, sizeof g_un_tid, "%s", tid);
  g_un_busy = 1;
  pthread_t th;
  if(pthread_create(&th, NULL, uninstall_thread, NULL)) {
    g_un_busy = 0;
    return -1;
  }
  pthread_detach(th);
  for(int i = 0; i < UNINSTALL_WAIT * 10 && g_un_busy; i++) usleep(100000);
  if(g_un_busy) {
    g_un_unreported = 1;
    return -2;
  }
  return g_un_rc;
}

/* Step one of taking a registration out, as PS4Mount's own "remove" did: unmount, then the system uninstall. The uninstall never runs while
   anything at all is mounted over the title's folders (it would delete what lies below) and only for a title of PS4Mount's: its hold folder is
   there, Kraken Mount does not own it, it is not installed, not played, and the stand-alone PS4Mount does not run (review 13.12.2026).
   0 done (the system's answer in *un_rc); -1 msg says why (nothing was uninstalled); -3 the uninstall still runs. Called with g_take_mu held. */
static int
release_title(const char *tid, int *un_rc, char *msg, size_t n) {
  char p[96], why[120];
  struct stat st;
  *un_rc = 0;
  snprintf(p, sizeof p, HOLD "/app/%s", tid);
  if(lstat(p, &st) || !S_ISDIR(st.st_mode)) {
    snprintf(msg, n, "%s ist kein Spiel von PS4Mount (mehr); es wurde nichts entfernt.", tid);
    return -1;
  }
  if(kraken_owns(tid)) {
    snprintf(msg, n, "%s gehört jetzt Kraken Mount; die App nimmt es nicht heraus.", tid);
    return -1;
  }
  const int inst = installed_for_real(tid);
  if(inst < 0) {
    snprintf(msg, n, "%s: Die Erweiterung wird gerade ausgeworfen; die App nimmt jetzt nichts heraus.", tid);
    return -1;
  }
  if(inst) {
    snprintf(msg, n, "%s ist fest auf der Konsole installiert; die App nimmt es nicht heraus.", tid);
    return -1;
  }
  if(title_running(tid)) {
    snprintf(msg, n, "Das Spiel läuft gerade. Bitte erst beenden.");
    return -1;
  }
  if(standalone_seen(why, sizeof why)) {
    snprintf(msg, n, "Das eigenständige PS4Mount (ps4mount.elf) läuft noch: %s Bitte es zuerst beenden; es meldet dieselben Spiele an.", why);
    return -1;
  }
  char ids[P4O_ADDONS][12];
  const int nids = addon_tids(tid, ids, P4O_ADDONS);
  char t[64];
  snprintf(t, sizeof t, "/user/app/%s", tid);
  for(int k = 0; k < 8 && mounted_from_hold(t); k++) unmount(t, MNT_FORCE);
  snprintf(t, sizeof t, "/user/patch/%s", tid);
  for(int k = 0; k < 8 && mounted_from_hold(t); k++) unmount(t, MNT_FORCE);
  for(int i = 0; i < nids; i++) {
    if(strcmp(ids[i], tid) && addon_shared(ids[i], tid)) continue;   /* another game's add-on too: it stays mounted for that one */
    snprintf(t, sizeof t, "/user/addcont/%s", ids[i]);
    for(int k = 0; k < 8 && mounted_from_hold(t); k++) unmount(t, MNT_FORCE);
  }
  /* nothing mounted over the title any more, whatever the source */
  int left = 0;
  snprintf(t, sizeof t, "/user/app/%s", tid);
  left |= mounted_at(t);
  snprintf(t, sizeof t, "/user/patch/%s", tid);
  left |= mounted_at(t);
  for(int i = 0; i < nids && !left; i++) {
    if(strcmp(ids[i], tid) && addon_shared(ids[i], tid)) continue;
    snprintf(t, sizeof t, "/user/addcont/%s", ids[i]);
    left |= mounted_at(t);
  }
  if(left) {
    snprintf(msg, n, "%s ließ sich nicht aushängen; es wurde nichts entfernt.", tid);
    return -1;
  }
  if(registered(tid) != 0) {
    const int irc = ps5tm_appinst_init();
    if(irc) {
      snprintf(msg, n, "Der Installationsdienst der Konsole ist nicht bereit (0x%08x). Es wurde nichts entfernt.", (unsigned)irc);
      return -1;
    }
    const int rc = uninstall_title(tid);
    if(rc == -2) {
      snprintf(msg, n, "Die Konsole hat %s noch nicht fertig entfernt; bitte gleich noch einmal versuchen.", tid);
      return -3;
    }
    if(rc && registered(tid) != 0) {                      /* still there, or the app database unreadable (-1): not taken as done */
      snprintf(msg, n, "Die Konsole hat %s nicht deinstalliert (0x%08x).", tid, (unsigned)rc);
      return -1;
    }
    *un_rc = rc;
  }
  return 0;
}

/* Step two: PS4Mount's folders and records of the title go; nothing of PS4Mount is left for it. Called with g_take_mu held. */
static void
forget_title(const char *tid, int un_rc) {
  char ids[P4O_ADDONS][12], p[96];
  const int nids = addon_tids(tid, ids, P4O_ADDONS);
  snprintf(p, sizeof p, HOLD "/app/%s", tid);
  rm_hold_tree(p, 0);
  snprintf(p, sizeof p, HOLD "/patch/%s", tid);
  rm_hold_tree(p, 0);
  for(int i = 0; i < nids; i++) {
    if(addon_shared(ids[i], tid)) continue;
    snprintf(p, sizeof p, HOLD "/addcont/%s", ids[i]);
    rm_hold_tree(p, 0);
  }
  static const char *const ext[] = { "src", "addcont", "removed" };
  for(size_t i = 0; i < sizeof ext / sizeof ext[0]; i++) {
    snprintf(p, sizeof p, STATE "/%s.%s", tid, ext[i]);
    unlink(p);
  }
  PS5TM_INFO("ps4old_out", "Alte PS4Mount-Anmeldung von %s entfernt (Deinstallieren 0x%08x).", tid, (unsigned)un_rc);
}

/* ---------------------------------------------------------------- the packages of a game */

static int
is_pkg_name(const char *name) {
  size_t l = strlen(name);
  return l > 4 && !strcasecmp(name + l - 4, ".pkg") && name[0] != '.';
}

/* stat() inside the drive gate; -1 while the drive is being ejected */
static int
stat_on_drive(const char *path, struct stat *st) {
  const int tok = ps5tm_drive_enter(path);
  if(tok == 0) return -1;
  const int rc = stat(path, st);
  ps5tm_drive_leave(tok);
  return rc;
}

/* the folders PS4Mount searched on each drive, relative to it: "" (the root), "pkg" (its default beside the root), those of its settings */
static int
search_folders(char (*out)[128], int max) {
  int n = 0;
  snprintf(out[n++], 128, "%s", "");
  snprintf(out[n++], 128, "%s", "pkg");
  FILE *f = fopen(STATE "/config.txt", "r");
  if(f) {
    char line[200];
    while(n < max && fgets(line, sizeof line, f)) {
      line[strcspn(line, "\r\n")] = 0;
      if(strncmp(line, "path=", 5)) continue;
      const char *v = line + 5;
      while(*v == '/') v++;
      if(strstr(v, "..") || strlen(v) >= 128) continue;
      int dup = 0;
      for(int i = 0; i < n; i++) dup |= !strcmp(out[i], v);
      if(!dup) snprintf(out[n++], 128, "%s", v);
    }
    fclose(f);
  }
  return n;
}

typedef struct {
  p4o_seen_t *seen;
  int         n, max, visited;
  int         cut;                /* stopped at max or P4O_VISIT (review 13.12.2026: reported, not silent) */
  int         skip_replaced;      /* the folder "replaced" of PS4Mount's own folder: updates it set aside, not in use */
  char        kg[48];             /* <drive>/Kraken-Games: never walked into (what lies there is Kraken Mount's already) */
} p4o_walk_t;

static void
note_pkg(p4o_walk_t *w, const char *path) {
  for(int i = 0; i < w->n; i++) if(!strcmp(w->seen[i].path, path)) return;
  if(w->n >= w->max) {
    w->cut = 1;
    return;
  }
  ps5tm_pkg_t *pk = malloc(sizeof *pk);
  if(!pk) return;
  if(ps5tm_pkg_parse(path, pk) == 0 && pk->valid && pk->plat == 4 && tid_ok(pk->title_id) && !pk->parts) {
    p4o_seen_t *s = &w->seen[w->n++];
    snprintf(s->path, sizeof s->path, "%s", path);
    snprintf(s->tid, sizeof s->tid, "%s", pk->title_id);
    snprintf(s->kind, sizeof s->kind, "%s", pk->kind);
    s->size = pk->size;
  }
  free(pk);
}

/* Called inside the drive gate of dir. */
static void
walk(p4o_walk_t *w, const char *dir, int depth, int deep) {
  if(depth > P4O_DEPTH || ps5tm_usbeject_active()) return;
  if(w->visited > P4O_VISIT) {
    w->cut = 1;
    return;
  }
  if(!strcmp(dir, w->kg)) return;
  DIR *d = opendir(dir);
  if(!d) return;
  struct dirent *e;
  char p[PS5TM_PKG_PATH];
  while((e = readdir(d))) {
    if(w->visited++ > P4O_VISIT) {
      w->cut = 1;
      break;
    }
    if(e->d_name[0] == '.') continue;
    if((size_t)snprintf(p, sizeof p, "%s/%s", dir, e->d_name) >= sizeof p) continue;
    struct stat st;
    if(lstat(p, &st)) continue;
    if(S_ISREG(st.st_mode) && is_pkg_name(e->d_name)) note_pkg(w, p);
    else if(S_ISDIR(st.st_mode) && deep && !(w->skip_replaced && !strcmp(e->d_name, "replaced"))) walk(w, p, depth + 1, deep);
  }
  closedir(d);
}

/* a walk of dir (on one of PS4Mount's drives) inside that drive's gate; nothing while the drive is being ejected */
static void
walk_gated(p4o_walk_t *w, const char *dir, int depth, int deep) {
  if(ps5tm_drive_slot(dir) < 0) return;
  snprintf(w->kg, sizeof w->kg, "%.9s/" PS5TM_KRAKEN_GAMES, dir);
  const int tok = ps5tm_drive_enter(dir);
  if(tok == 0) return;
  walk(w, dir, depth, deep);
  ps5tm_drive_leave(tok);
}

/* PS4Mount's folders of one drive, walked once in a job (every game of the job looks at the same walk): the root (only its own files: it holds
   everything else of the drive), "pkg" and the folders of its settings all the way down - never <drive>/Kraken-Games. */
typedef struct {
  char        drive[16];
  p4o_seen_t *seen;
  int         n, cut;
} p4o_drive_scan_t;

typedef struct {
  p4o_drive_scan_t d[P4O_DRIVES];
  int              nd;
} p4o_cache_t;

static const p4o_drive_scan_t *
drive_scan(p4o_cache_t *c, const char *drive) {
  for(int i = 0; i < c->nd; i++) if(!strcmp(c->d[i].drive, drive)) return &c->d[i];
  if(c->nd >= P4O_DRIVES) return NULL;
  p4o_walk_t w = { .seen = calloc(P4O_SCAN, sizeof(p4o_seen_t)), .max = P4O_SCAN };
  if(!w.seen) return NULL;
  char folders[18][128], dir[PS5TM_PKG_PATH];
  const int nf = search_folders(folders, 18);
  for(int i = 0; i < nf; i++) {
    if(folders[i][0]) snprintf(dir, sizeof dir, "%s/%s", drive, folders[i]);
    else snprintf(dir, sizeof dir, "%s", drive);
    walk_gated(&w, dir, 0, folders[i][0] != 0);
  }
  p4o_drive_scan_t *d = &c->d[c->nd++];
  snprintf(d->drive, sizeof d->drive, "%s", drive);
  d->seen = w.seen;
  d->n = w.n;
  d->cut = w.cut;
  return d;
}

static void
cache_free(p4o_cache_t *c) {
  if(!c) return;
  for(int i = 0; i < c->nd; i++) free(c->d[i].seen);
  c->nd = 0;
}

static void
dirname_of(const char *path, char *out, size_t n) {
  snprintf(out, n, "%s", path);
  char *s = strrchr(out, '/');
  if(s && s != out) *s = 0;
}

static void
add_file(p4o_title_t *t, const char *path, const char *kind, uint64_t size) {
  for(int i = 0; i < t->nfiles; i++) if(!strcmp(t->files[i].path, path)) return;
  if(!t->files || t->nfiles >= t->cap) {
    t->more++;
    return;
  }
  p4o_file_t *f = &t->files[t->nfiles++];
  snprintf(f->path, sizeof f->path, "%s", path);
  snprintf(f->kind, sizeof f->kind, "%s", kind);
  f->size = size;
  t->size += size;
  if(!strcmp(kind, "update")) t->updates++;
  else if(!strcmp(kind, "dlc")) t->dlc++;
}

/* the updates and add-ons of the title among what a walk saw */
static void
add_seen(p4o_title_t *t, const p4o_seen_t *seen, int n) {
  for(int i = 0; i < n; i++)
    if(!strcmp(seen[i].tid, t->tid) && (!strcmp(seen[i].kind, "update") || !strcmp(seen[i].kind, "dlc")) && !in_kraken_games(seen[i].path))
      add_file(t, seen[i].path, seen[i].kind, seen[i].size);
}

/* What of a game there is: its package (ready when it is there), the update and the add-ons PS4Mount linked. With a cache (the hand-over) also
   every other update and add-on of the title in PS4Mount's folders of each drive a linked package lies on, in PS4Mount's own folder of the title
   (<drive>/ps4/<TID>) and beside each linked package. Every look at a drive is inside its gate (review 13.12.2026); the list (no cache) reads only
   the links, the game's package and its header - cheap enough for a page that asks every 5 s. */
static void
collect(p4o_title_t *t, p4o_cache_t *cache) {
  char game[PS5TM_PKG_PATH];
  t->nfiles = t->updates = t->dlc = t->ready = t->more = t->cut = 0;
  t->size = 0;
  t->why[0] = t->drive[0] = t->target[0] = t->pkg[0] = 0;
  if(!game_link(t->tid, game, sizeof game)) {
    snprintf(t->why, sizeof t->why, "PS4Mount hat für dieses Spiel kein Paket hinterlegt.");
    return;
  }
  snprintf(t->pkg, sizeof t->pkg, "%s", game);
  if(!ps4old_drive_of(game, t->drive, sizeof t->drive)) {
    snprintf(t->why, sizeof t->why, "Das Spielpaket liegt an einem Ort, an dem die App nichts verschiebt: %.180s", game);
    return;
  }
  if(ps5tm_usbeject_active()) {
    snprintf(t->why, sizeof t->why, "Ein Laufwerk wird gerade ausgeworfen. Gleich noch einmal ansehen.");
    return;
  }
  const int tok = ps5tm_drive_enter(game);
  if(tok == 0) {
    snprintf(t->why, sizeof t->why, "Das Laufwerk wird gerade ausgeworfen.");
    return;
  }
  struct stat st;
  ps5tm_pkg_t *pk = malloc(sizeof *pk);
  if(stat(game, &st) || !S_ISREG(st.st_mode) || !pk) {
    snprintf(t->why, sizeof t->why, "Das Spielpaket ist nicht erreichbar. Ist das Laufwerk angeschlossen?");
    free(pk);
    ps5tm_drive_leave(tok);
    return;
  }
  if(ps5tm_pkg_parse(game, pk) == 0 && pk->name[0] && strcmp(pk->name, "Unbekanntes Paket")) snprintf(t->name, sizeof t->name, "%s", pk->name);
  free(pk);
  ps5tm_drive_leave(tok);
  t->ready = 1;
  add_file(t, game, "base", (uint64_t)st.st_size);

  /* what PS4Mount linked: the update it chose, the add-ons it mounted (each looked at inside its own drive's gate) */
  char link[PATH_MAX], target[PS5TM_PKG_PATH], dl[16];
  snprintf(link, sizeof link, HOLD "/patch/%s/patch.pkg", t->tid);
  if(hold_link(link, target, sizeof target) && ps4old_drive_of(target, dl, sizeof dl) && !stat_on_drive(target, &st) && S_ISREG(st.st_mode))
    add_file(t, target, "update", (uint64_t)st.st_size);
  char ids[P4O_ADDONS][12];
  const int nids = addon_tids(t->tid, ids, P4O_ADDONS);
  for(int i = 0; i < nids; i++) {
    char adir[96];
    snprintf(adir, sizeof adir, HOLD "/addcont/%s", ids[i]);
    DIR *d = opendir(adir);
    if(!d) continue;
    struct dirent *e;
    while((e = readdir(d))) {
      if(e->d_name[0] == '.') continue;
      if((size_t)snprintf(link, sizeof link, "%s/%s/ac.pkg", adir, e->d_name) >= sizeof link) continue;
      if(hold_link(link, target, sizeof target) && ps4old_drive_of(target, dl, sizeof dl) && !stat_on_drive(target, &st) && S_ISREG(st.st_mode))
        add_file(t, target, "dlc", (uint64_t)st.st_size);
    }
    closedir(d);
  }

  if(cache) {
    const int linked = t->nfiles;
    for(int i = 0; i < linked; i++) {
      if(!ps4old_drive_of(t->files[i].path, dl, sizeof dl)) continue;
      const p4o_drive_scan_t *ds = drive_scan(cache, dl);
      if(ds) {
        add_seen(t, ds->seen, ds->n);
        t->cut |= ds->cut;
      }
    }
    p4o_walk_t w = { .seen = calloc(P4O_FILES * 4, sizeof(p4o_seen_t)), .max = P4O_FILES * 4, .skip_replaced = 1 };
    if(w.seen) {
      char dir[PS5TM_PKG_PATH];
      snprintf(dir, sizeof dir, "%s/ps4/%s", t->drive, t->tid);
      walk_gated(&w, dir, 0, 1);
      for(int i = 0; i < linked; i++) {
        dirname_of(t->files[i].path, dir, sizeof dir);
        if(!ps4old_drive_of(dir, dl, sizeof dl) || in_kraken_games(t->files[i].path)) continue;   /* a drive's root: in the drive's walk */
        walk_gated(&w, dir, P4O_DEPTH, 0);
      }
      add_seen(t, w.seen, w.n);
      t->cut |= w.cut;
      free(w.seen);
    }
  }
  char folder[PS4OLD_MAX_NAME + 24];
  ps4old_folder_name(t->name[0] ? t->name : NULL, t->tid, folder, sizeof folder);
  snprintf(t->target, sizeof t->target, "%s/" PS5TM_KRAKEN_GAMES "/%s", t->drive, folder);
}

/* The games PS4Mount registered that nobody took over: a hold link, not installed, not Kraken Mount's, not taken out. Also one the console no
   longer has in its database: a hand-over that uninstalled it and could not move its package yet picks it up again (review 13.12.2026). */
static int
find_titles(char (*out)[12], int max) {
  DIR *d = opendir(HOLD "/app");
  if(!d) return 0;
  struct dirent *e;
  int n = 0;
  while(n < max && (e = readdir(d)))
    if(ps4m_title_managed(e->d_name)) snprintf(out[n++], 12, "%s", e->d_name);
  closedir(d);
  return n;
}

/* ---------------------------------------------------------------- the list and the job */

typedef struct {
  char tid[12];
  int  ok;
  char message[400];
} p4o_result_t;

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;     /* everything below */
static pthread_mutex_t g_list_mu = PTHREAD_MUTEX_INITIALIZER; /* one look for the list at a time */
static p4o_title_t *g_list;                                   /* files NULL: the list only counts them */
static int g_nlist;
static uint64_t g_list_ms;
static int g_list_valid;
static int g_job, g_job_total, g_job_done, g_nresults;
static char g_job_current[12], g_job_drive[16];
static p4o_result_t g_results[P4O_TITLES];
static char g_job_ids[P4O_TITLES][12];

int
ps5tm_ps4old_busy(void) {
  pthread_mutex_lock(&g_mu);
  const int b = g_job;
  pthread_mutex_unlock(&g_mu);
  return b;
}

/* looks at the list again (on a thread with a big stack: a title holds two paths; the files of one title are counted in a heap array) */
static void *
refresh_main(void *arg) {
  (void)arg;
  char ids[P4O_TITLES][12];
  const int n = find_titles(ids, P4O_TITLES);
  p4o_title_t *list = n ? calloc((size_t)n, sizeof *list) : NULL;
  p4o_file_t *files = n ? calloc(P4O_FILES, sizeof *files) : NULL;
  int m = 0;
  for(int i = 0; i < n && list && files; i++) {
    snprintf(list[m].tid, sizeof list[m].tid, "%s", ids[i]);
    list[m].files = files;
    list[m].cap = P4O_FILES;
    collect(&list[m], NULL);
    list[m].files = NULL;
    list[m].cap = 0;
    m++;
  }
  free(files);
  pthread_mutex_lock(&g_mu);
  free(g_list);
  g_list = list;
  g_nlist = list ? m : 0;
  g_list_ms = ps5tm_mono_ms();
  g_list_valid = 1;
  pthread_mutex_unlock(&g_mu);
  return NULL;
}

static void
refresh_list(int force) {
  pthread_mutex_lock(&g_list_mu);
  pthread_mutex_lock(&g_mu);
  const int fresh = g_list_valid && ps5tm_mono_ms() - g_list_ms < P4O_LIST_TTL_MS;
  pthread_mutex_unlock(&g_mu);
  if(force || !fresh) {
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 1024 * 1024);
    if(!pthread_create(&th, &at, refresh_main, NULL)) pthread_join(th, NULL);
    pthread_attr_destroy(&at);
  }
  pthread_mutex_unlock(&g_list_mu);
}

static void
job_result(const char *tid, int ok, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void
job_result(const char *tid, int ok, const char *fmt, ...) {
  pthread_mutex_lock(&g_mu);
  if(g_nresults < P4O_TITLES) {
    p4o_result_t *r = &g_results[g_nresults++];
    snprintf(r->tid, sizeof r->tid, "%s", tid);
    r->ok = ok;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(r->message, sizeof r->message, fmt, ap);
    va_end(ap);
  }
  pthread_mutex_unlock(&g_mu);
}

static int
mkdir_tree(const char *dir) {
  char p[PS5TM_PKG_PATH];
  snprintf(p, sizeof p, "%s", dir);
  for(char *s = p + 1; *s; s++) {
    if(*s != '/') continue;
    *s = 0;
    mkdir(p, 0777);
    *s = '/';
  }
  if(mkdir(p, 0777) && errno != EEXIST) return -1;
  chmod(p, 0777);
  return 0;
}

/* the drive's root, its folder "pkg" and the folders of PS4Mount's settings: never removed */
static int
kept_folder(const char *drive, const char *dir) {
  if(!under(dir, drive)) return 1;
  char folders[18][128], f[PS5TM_PKG_PATH];
  const int nf = search_folders(folders, 18);
  for(int i = 0; i < nf; i++) {
    if(folders[i][0]) snprintf(f, sizeof f, "%s/%s", drive, folders[i]);
    else snprintf(f, sizeof f, "%s", drive);
    if(!strcmp(f, dir)) return 1;
  }
  return 0;
}

/* After a move (inside the drive's gate): the package's folder goes when it is empty now, and so on upwards - never a kept folder. */
static void
tidy_source(const char *drive, const char *dir) {
  char d[PS5TM_PKG_PATH];
  snprintf(d, sizeof d, "%s", dir);
  for(int up = 0; up <= P4O_DEPTH + 2 && !kept_folder(drive, d); up++) {
    if(rmdir(d)) return;                                   /* not empty: it stays, and so does everything above it */
    char *s = strrchr(d, '/');
    if(!s || s == d) return;
    *s = 0;
  }
}

/* Folders below dir left empty go (dir itself when depth > 0); the packages still in there are counted. Links are never followed. */
static int
prune_tree(const char *dir, int depth) {
  if(depth > P4O_DEPTH) return 0;
  DIR *d = opendir(dir);
  if(!d) return 0;
  int pkgs = 0;
  struct dirent *e;
  char p[PS5TM_PKG_PATH];
  while((e = readdir(d))) {
    if(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    if((size_t)snprintf(p, sizeof p, "%s/%s", dir, e->d_name) >= sizeof p) continue;
    struct stat st;
    if(lstat(p, &st)) continue;
    if(S_ISDIR(st.st_mode)) pkgs += prune_tree(p, depth + 1);
    else if(S_ISREG(st.st_mode) && is_pkg_name(e->d_name)) pkgs++;
  }
  closedir(d);
  if(depth > 0) rmdir(dir);                                /* not empty: it stays */
  return pkgs;
}

/* PS4Mount's own folder of the title (<drive>/ps4/<TID>: an older PS4Mount sorted the packages in there and noted where they came from in
   origin.txt). Folders the moves emptied go; the note and the folder go when nothing else is left in it, <drive>/ps4 when it is empty then.
   The number of packages still in there (updates it set aside in "replaced"). */
static int
prune_ps4_folder(const char *drive, const char *tid) {
  char dir[64], f[96];
  snprintf(dir, sizeof dir, "%s/ps4/%s", drive, tid);
  const int tok = ps5tm_drive_enter(dir);
  if(tok == 0) return 0;
  struct stat st;
  int left = 0;
  if(!lstat(dir, &st) && S_ISDIR(st.st_mode)) {
    left = prune_tree(dir, 0);
    int others = 0;
    DIR *d = opendir(dir);
    if(d) {
      struct dirent *e;
      while((e = readdir(d)))
        if(strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && strcmp(e->d_name, "origin.txt")) others++;
      closedir(d);
    }
    if(!others) {
      snprintf(f, sizeof f, "%s/origin.txt", dir);
      unlink(f);
      rmdir(dir);
      snprintf(f, sizeof f, "%s/ps4", drive);
      rmdir(f);
    }
  }
  ps5tm_drive_leave(tok);
  return left;
}

/* One game: look at it again, release the registration, move the packages, then forget PS4Mount's records of it. The records go only when the
   game's own package is in Kraken-Games: otherwise the game stays in the list (the console no longer has it registered) and the next hand-over
   moves it (review 13.12.2026). */
static void
hand_over(const char *tid, p4o_cache_t *cache) {
  p4o_title_t *t = calloc(1, sizeof *t);
  p4o_file_t *files = calloc(P4O_JOB_FILES, sizeof *files);
  if(!t || !files) {
    job_result(tid, 0, "Kein Speicher frei.");
    free(t);
    free(files);
    return;
  }
  t->files = files;
  t->cap = P4O_JOB_FILES;
  snprintf(t->tid, sizeof t->tid, "%s", tid);
  collect(t, cache);
  if(!t->ready) {
    job_result(tid, 0, "%s", t->why);
    goto out;
  }
  pthread_mutex_lock(&g_mu);
  snprintf(g_job_drive, sizeof g_job_drive, "%s", t->drive);
  pthread_mutex_unlock(&g_mu);

  /* Before the registration goes (review 13.12.2026): Kraken Mount searches the Kraken-Games of every drive a package goes to (else the game
     would lie there unregistered, as copy and convert check too), and the game's folder can be made (a read-only or full drive fails here). */
  char drives[P4O_DRIVES][16];
  int nd = 0;
  for(int i = 0; i < t->nfiles; i++) {
    char drive[16], kdir[48];
    if(!ps4old_drive_of(t->files[i].path, drive, sizeof drive) || in_kraken_games(t->files[i].path)) continue;
    int dup = 0;
    for(int k = 0; k < nd; k++) dup |= !strcmp(drives[k], drive);
    if(dup || nd >= P4O_DRIVES) continue;
    snprintf(drives[nd++], sizeof drives[0], "%s", drive);
    snprintf(kdir, sizeof kdir, "%s/" PS5TM_KRAKEN_GAMES, drive);
    if(ps5tm_kraken_searches(kdir) == 0) {                 /* -1 (no answer): not known, as copy and convert take it */
      job_result(tid, 0, "Kraken Mount sucht in %s nicht. Den Ordner auf der Seite von Kraken Mount (Port 8097) bei den Suchordnern eintragen; am Spiel wurde nichts geändert.", kdir);
      goto out;
    }
  }
  const int gate = ps5tm_drive_enter(t->target);
  if(gate == 0) {
    job_result(tid, 0, "Das Laufwerk wird gerade ausgeworfen.");
    goto out;
  }
  const int made = mkdir_tree(t->target) == 0;
  const int merr = errno;
  ps5tm_drive_leave(gate);
  if(!made) {
    job_result(tid, 0, "Der Zielordner %s ließ sich nicht anlegen (%s). Am Spiel wurde nichts geändert.", t->target, strerror(merr));
    goto out;
  }

  char msg[300] = "";
  int urc = 0;
  pthread_mutex_lock(&g_take_mu);
  int rc = release_title(tid, &urc, msg, sizeof msg);
  for(int waited = 0; rc == -3 && waited < HANDOVER_WAIT_S; waited += 5) {   /* the uninstall still runs: waited for, up to five minutes */
    pthread_mutex_unlock(&g_take_mu);
    sleep(5);
    pthread_mutex_lock(&g_take_mu);
    rc = release_title(tid, &urc, msg, sizeof msg);
  }
  pthread_mutex_unlock(&g_take_mu);
  if(rc != 0) {
    const int g2 = ps5tm_drive_enter(t->target);
    if(g2) {
      rmdir(t->target);                                    /* the empty folder made above; one with something in it stays */
      ps5tm_drive_leave(g2);
    }
    job_result(tid, 0, "%s", msg);
    goto out;
  }

  /* the packages: each on its own drive into <drive>/Kraken-Games/<folder> */
  int moved = 0, failed = t->more, base_done = 0;
  char first_err[160] = "";
  if(t->more) snprintf(first_err, sizeof first_err, "zu viele Pakete");
  const char *folder = strrchr(t->target, '/') + 1;
  for(int i = 0; i < t->nfiles; i++) {
    const p4o_file_t *f = &t->files[i];
    const int base = !strcmp(f->kind, "base");
    char drive[16], dest_dir[PS5TM_PKG_PATH], dest[PS5TM_PKG_PATH];
    if(!ps4old_drive_of(f->path, drive, sizeof drive)) continue;
    if(in_kraken_games(f->path)) {                         /* already in Kraken-Games */
      base_done |= base;
      continue;
    }
    snprintf(dest_dir, sizeof dest_dir, "%s/" PS5TM_KRAKEN_GAMES "/%s", drive, folder);
    const int tok = ps5tm_drive_enter(f->path);
    if(tok == 0) {
      if(!failed++) snprintf(first_err, sizeof first_err, "Das Laufwerk wird gerade ausgeworfen.");
      continue;
    }
    const char *name = strrchr(f->path, '/') + 1;
    int err = 0;
    if(mkdir_tree(dest_dir)) err = errno;
    else if(ps4old_free_name(dest_dir, name, exists_l, dest, sizeof dest)) err = EEXIST;
    else if(rename(f->path, dest)) err = errno;
    if(err) {
      if(!failed++) snprintf(first_err, sizeof first_err, "%.60s: %s", name, strerror(err));
      PS5TM_WARN("ps4old_move", "%s: %.200s nicht verschoben: %s", tid, f->path, strerror(err));
    } else {
      moved++;
      base_done |= base;
      char src_dir[PS5TM_PKG_PATH];
      dirname_of(f->path, src_dir, sizeof src_dir);
      tidy_source(drive, src_dir);
    }
    ps5tm_drive_leave(tok);
  }
  const int left = prune_ps4_folder(t->drive, tid);
  if(base_done) {
    pthread_mutex_lock(&g_take_mu);
    forget_title(tid, urc);
    pthread_mutex_unlock(&g_take_mu);
  }
  if(!base_done)
    job_result(tid, 0, "Die alte Anmeldung ist entfernt, aber das Spielpaket ließ sich nicht verschieben (%s). Die nächste Übergabe versucht es wieder.",
               first_err);
  else if(failed)
    job_result(tid, 0, "Die alte Anmeldung ist entfernt, aber %d von %d Paketen ließen sich nicht verschieben (%s). Bitte von Hand nach %s legen.",
               failed, moved + failed, first_err, t->target);
  else if(t->cut)
    job_result(tid, 1, "%d Paket(e) nach %s verschoben. Kraken Mount meldet das Spiel gleich an. Auf dem Laufwerk liegen sehr viele Dateien; die App hat nicht alle Ordner nach Updates und Zusatzinhalten durchsucht.",
               moved, t->target);
  else if(left)
    job_result(tid, 1, "%d Paket(e) nach %s verschoben. Kraken Mount meldet das Spiel gleich an. In %s/ps4/%s liegen noch %d Paket(e), die PS4Mount beiseitegelegt hatte.",
               moved, t->target, t->drive, tid, left);
  else
    job_result(tid, 1, "%d Paket(e) nach %s verschoben. Kraken Mount meldet das Spiel gleich an.", moved, t->target);
  if(t->cut) PS5TM_WARN("ps4old_cut", "%s: Nicht alle Ordner wurden nach Updates und Zusatzinhalten durchsucht (zu viele Dateien).", tid);
  PS5TM_INFO("ps4old_handover", "%s an Kraken Mount übergeben: %d Paket(e) nach %.200s verschoben, %d nicht.", tid, moved, t->target, failed);
out:
  free(files);
  free(t);
}

static void *
job_main(void *arg) {
  (void)arg;
  ps5tm_powerguard_hold();                                 /* no rest mode between uninstall and move (review 14.12.2026), as every long job */
  char hold_msg[200] = "";
  /* Held means Kraken Mount really does not look: a switch that did not answer while no pass ran is not enough, its next pass could
     find a package half moved (review 14.12.2026) */
  int scan_off = 0;
  const int held = ps5tm_kraken_scan_hold_ex(30000, hold_msg, sizeof hold_msg, &scan_off) == 0 && scan_off;
  pthread_mutex_lock(&g_mu);
  const int total = g_job_total;
  pthread_mutex_unlock(&g_mu);
  if(!held) {
    for(int i = 0; i < total; i++) job_result(g_job_ids[i], 0, "Kraken Mount ist gerade beschäftigt. Bitte gleich noch einmal übergeben.");
  } else {
    p4o_cache_t *cache = calloc(1, sizeof *cache);          /* each drive walked once for the whole job; without memory only what PS4Mount linked */
    for(int i = 0; i < total; i++) {
      pthread_mutex_lock(&g_mu);
      snprintf(g_job_current, sizeof g_job_current, "%s", g_job_ids[i]);
      pthread_mutex_unlock(&g_mu);
      hand_over(g_job_ids[i], cache);
      pthread_mutex_lock(&g_mu);
      g_job_done = i + 1;
      g_job_drive[0] = 0;
      pthread_mutex_unlock(&g_mu);
    }
    cache_free(cache);
    free(cache);
    ps5tm_kraken_scan_release_now();                       /* on again before the new pass is asked for (review 13.12.2026) */
    ps5tm_kraken_rescan();
  }
  ps5tm_library_forget();
  ps5tm_smp_forget();
  refresh_list(1);
  pthread_mutex_lock(&g_mu);
  g_job = 0;
  g_job_current[0] = g_job_drive[0] = 0;
  pthread_mutex_unlock(&g_mu);
  ps5tm_powerguard_release();
  return NULL;
}

static void
unreserve(void) {
  pthread_mutex_lock(&g_mu);
  g_job = 0;
  pthread_mutex_unlock(&g_mu);
}

int
ps5tm_ps4old_start(const cJSON *body, char *msg, size_t n) {
  const cJSON *all = cJSON_GetObjectItem(body, "all"), *ids = cJSON_GetObjectItem(body, "ids");
  if(!cJSON_IsTrue(all) && !cJSON_IsArray(ids)) {
    snprintf(msg, n, "Bitte die Spiele angeben.");
    return 400;
  }
  /* the job is taken first, the checks after: no other job and no eject starts in between (they see this one); review 13.12.2026 */
  pthread_mutex_lock(&g_mu);
  if(g_job) {
    pthread_mutex_unlock(&g_mu);
    snprintf(msg, n, "Die Übergabe läuft schon.");
    return 409;
  }
  g_job = 1;
  g_job_total = g_job_done = 0;                            /* the last job's results stay until a new one really starts (review 13.12.2026) */
  g_job_current[0] = g_job_drive[0] = 0;
  pthread_mutex_unlock(&g_mu);
  char why[200], kv[32];
  if(ps5tm_jobs_busy_except(PS5TM_JOB_PS4OLD, 0, why, sizeof why)) {
    snprintf(msg, n, "%s. Bitte danach noch einmal.", why);
    unreserve();
    return 409;
  }
  if(standalone_seen(why, sizeof why)) {
    snprintf(msg, n, "Das eigenständige PS4Mount (ps4mount.elf) läuft noch: %s Bitte es zuerst beenden; es meldet dieselben Spiele an.", why);
    unreserve();
    return 409;
  }
  const int kr = ps5tm_kraken_running_version(kv, sizeof kv);
  if(kr == -2) {                                           /* it listens and is busy (a scan): not off */
    snprintf(msg, n, "Kraken Mount ist gerade beschäftigt. Bitte gleich noch einmal übergeben.");
    unreserve();
    return 409;
  }
  if(!kr) {
    snprintf(msg, n, "Zuerst Kraken Mount einschalten.");
    unreserve();
    return 409;
  }
  /* an older Kraken Mount still running after an update of the app: it would not take the games in (review 13.12.2026) */
  if(!ps5tm_ver_known(kv) || ps5tm_ver_newer(KRAKEN_PS4, kv)) {
    snprintf(msg, n, "Das laufende Kraken Mount (%s) spielt noch keine PS4-Pakete. Bitte Kraken Mount im Reiter KrakenMount aus- und wieder einschalten; die App bringt eine neuere Fassung mit.",   /* no number: it went stale with each new embedded version (review 14.12.2026) */
             kv[0] ? kv : "?");
    unreserve();
    return 409;
  }
  char found[P4O_TITLES][12], run[P4O_RUNNING][12];
  const int nf = find_titles(found, P4O_TITLES), nr = running_tids(run, P4O_RUNNING);
  int k = 0;
  pthread_mutex_lock(&g_mu);
  for(int i = 0; i < nf && k < P4O_TITLES; i++) {
    int wanted = cJSON_IsTrue(all);
    if(!wanted) {
      const cJSON *it;
      cJSON_ArrayForEach(it, ids) wanted |= cJSON_IsString(it) && !strcmp(it->valuestring, found[i]);
    }
    if(wanted && !in_ids(run, nr, found[i])) snprintf(g_job_ids[k++], 12, "%s", found[i]);
  }
  g_job_total = k;
  if(k) g_nresults = 0;
  pthread_mutex_unlock(&g_mu);
  if(!k) {
    snprintf(msg, n, "Kein Spiel lässt sich gerade übergeben (Paket nicht erreichbar oder Spiel läuft).");
    unreserve();
    return 409;
  }
  pthread_t th;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setstacksize(&at, 1024 * 1024);
  const int rc = pthread_create(&th, &at, job_main, NULL);
  pthread_attr_destroy(&at);
  if(rc) {
    snprintf(msg, n, "Die Übergabe ließ sich nicht starten.");
    unreserve();
    return 409;
  }
  pthread_detach(th);
  PS5TM_INFO("ps4old_start", "Übergabe von %d alten PS4Mount-Spiel(en) an Kraken Mount gestartet.", k);
  snprintf(msg, n, "Die Übergabe läuft.");
  return 202;
}

cJSON *
ps5tm_ps4old_json(void) {
  if(!ps5tm_ps4old_busy()) refresh_list(0);
  char run[P4O_RUNNING][12];
  const int nr = running_tids(run, P4O_RUNNING);           /* running is looked at now, not a minute ago; one look for all */
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON *arr = cJSON_AddArrayToObject(o, "titles");
  pthread_mutex_lock(&g_mu);
  const int nlist = g_nlist;
  pthread_mutex_unlock(&g_mu);
  /* asked only when there is something to show: a console without old games never wakes Kraken Mount for it */
  cJSON_AddBoolToObject(o, "kraken_running", nlist || ps5tm_ps4old_busy() ? ps5tm_kraken_alive() : 0);
  pthread_mutex_lock(&g_mu);
  for(int i = 0; i < g_nlist; i++) {
    const p4o_title_t *t = &g_list[i];
    if(g_job && g_job_total) {                            /* done in this job already: not listed again */
      int done = 0;
      for(int r = 0; r < g_nresults; r++) done |= g_results[r].ok && !strcmp(g_results[r].tid, t->tid);
      if(done) continue;
    }
    cJSON *e = cJSON_CreateObject();
    cJSON_AddStringToObject(e, "title_id", t->tid);
    cJSON_AddStringToObject(e, "name", t->name[0] ? t->name : t->tid);
    cJSON_AddStringToObject(e, "pkg", t->pkg);
    cJSON_AddStringToObject(e, "drive", t->drive);
    char dname[24];
    if(ps5tm_drive_label(t->drive, dname, sizeof dname)) cJSON_AddStringToObject(e, "drive_label", dname);   /* also while Kraken Mount is off */
    cJSON_AddNumberToObject(e, "size", (double)t->size);
    cJSON_AddNumberToObject(e, "files", t->nfiles);
    cJSON_AddNumberToObject(e, "updates", t->updates);
    cJSON_AddNumberToObject(e, "dlc", t->dlc);
    cJSON_AddBoolToObject(e, "patch", t->updates > 0);
    cJSON_AddBoolToObject(e, "ready", t->ready);
    cJSON_AddStringToObject(e, "why", t->why);
    cJSON_AddStringToObject(e, "target", t->target);
    cJSON_AddBoolToObject(e, "running", in_ids(run, nr, t->tid));
    cJSON_AddItemToArray(arr, e);
  }
  cJSON *j = cJSON_AddObjectToObject(o, "job");
  cJSON_AddBoolToObject(j, "running", g_job);
  cJSON_AddNumberToObject(j, "total", g_job_total);
  cJSON_AddNumberToObject(j, "done", g_job_done);
  cJSON_AddStringToObject(j, "current", g_job_current);
  cJSON *res = cJSON_AddArrayToObject(j, "results");
  for(int r = 0; r < g_nresults; r++) {
    cJSON *e = cJSON_CreateObject();
    cJSON_AddStringToObject(e, "title_id", g_results[r].tid);
    cJSON_AddBoolToObject(e, "ok", g_results[r].ok);
    cJSON_AddStringToObject(e, "message", g_results[r].message);
    cJSON_AddItemToArray(res, e);
  }
  pthread_mutex_unlock(&g_mu);
  return o;
}

/* ---------------------------------------------------------------- what the rest of the app asks */

int
ps4m_title_managed(const char *tid) {
  char pkg[PS5TM_PKG_PATH];
  return tid_ok(tid) && game_link(tid, pkg, sizeof pkg) && !marked_removed(tid) && !kraken_owns(tid) && installed_for_real(tid) <= 0;   /* unknown while ext0 is ejected: still PS4Mount's, so no plan treats it as installed */
}

int
ps4m_game_running_from(const char *tid, const char *mount) {
  char pkg[PS5TM_PKG_PATH], drive[16];
  if(!tid_ok(tid) || !mount || !game_link(tid, pkg, sizeof pkg) || !ps4old_drive_of(pkg, drive, sizeof drive) || strcmp(drive, mount)) return 0;
  return title_running(tid);
}

int
ps4m_wait_drive_free(const char *mount, int ms) {
  for(int waited = 0;; waited += 50) {
    pthread_mutex_lock(&g_mu);
    const int busy = g_job && g_job_drive[0] && mount && !strcmp(g_job_drive, mount);
    pthread_mutex_unlock(&g_mu);
    if(!busy) return 0;
    if(waited >= ms) return -1;
    usleep(50 * 1000);
  }
}

int
ps4m_remove_title(const char *tid, int wait_ms, int *pkg_left, char *msg, size_t n) {
  if(pkg_left) *pkg_left = 0;
  if(!tid_ok(tid)) {
    snprintf(msg, n, "Unbekannte Titel-ID");
    return -1;
  }
  if(ps5tm_ps4old_busy()) {
    snprintf(msg, n, "Die Übergabe an Kraken Mount läuft gerade.");
    return -2;
  }
  int got = 0;
  for(int waited = 0; !(got = !pthread_mutex_trylock(&g_take_mu)) && waited < wait_ms; waited += 50) usleep(50 * 1000);
  if(!got) {
    snprintf(msg, n, "Die App nimmt gerade ein anderes altes PS4Mount-Spiel heraus.");
    return -2;
  }
  char pkg[PS5TM_PKG_PATH];
  struct stat st;
  if(pkg_left) *pkg_left = game_link(tid, pkg, sizeof pkg) && !stat_on_drive(pkg, &st) && S_ISREG(st.st_mode);
  int urc = 0;
  const int rc = release_title(tid, &urc, msg, n);
  if(rc == 0) forget_title(tid, urc);
  pthread_mutex_unlock(&g_take_mu);
  if(rc == 0) {
    pthread_mutex_lock(&g_mu);
    g_list_valid = 0;
    pthread_mutex_unlock(&g_mu);
  }
  return rc;
}

#endif /* !PS5TM_PS4OLD_TEST */
