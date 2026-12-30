/* Backing up the console's saved games, and putting them back (04.10.2026).
 *
 * What is copied is the saves exactly as the console keeps them — encrypted
 * images, nothing is decrypted, nothing leaves the console. They are bound to
 * this console and its user accounts, so a backup is insurance for the same
 * console, not something to carry to another one (the restore refuses that).
 *
 * ── Where a save lives (read off the console, 04.10.2026; one user = one
 *    8-digit hex folder below /user/home):
 *
 *   <user>/savedata/<CUSA…>/                 PS4 titles: sdimg_<slot> + <slot>.bin
 *   <user>/savedata_prospero/<PPSA…>/        PS5 titles: sdimg_<slot>, and
 *                                            sdimg_sce_bu_… (the console's own copies)
 *   <user>/savedata_meta/user/<CUSA…>/       what the save list shows: icons
 *   <user>/savedata_prospero_meta/user/<PPSA…>/   … and the .sfo files
 *   /system_data/savedata/<user>/db/user/savedata.db, game_setting.dat
 *                                            the console's save database
 *
 * A title's save is its data folder plus its meta folder. The database is
 * copied with a backup (as a record) and never written back: it describes every
 * title at once, and an old one would roll them all back.
 *
 * ── A backup
 *
 *   <drive>/PS5-Sicherung/Spielstände/<date>/   (until 2.15 "Spielstaende": still read, renamed after a restore from it)
 *       manifest.json          every file with its size and SHA-256
 *       pruefsummen.sha256     the same, in the format of sha256sum
 *       home/<user>/…          the files, below the same names they have on the console
 *       system/<user>/…
 *
 * It is made under the mark ".ps5cc-unfertig" inside the folder, which goes
 * once everything is in and written back and checked; a folder with the mark is
 * not a backup and is not listed. Nothing is overwritten (O_EXCL), and a failed
 * or cancelled backup removes what it made. Every file is read again from the
 * drive right after it was written, and its CRC-32 must equal the one taken of
 * what was read from the console (checkfile.c, as for game copies).
 *
 * <drive> is /data for the internal SSD, else the drive's own mount point.
 *
 * ── Putting a title back
 *
 * Writes into the console's own save folders, so it is careful in this order:
 *   1. no game may be running — not even paused: a resident game may hold the
 *      save open. Refused otherwise, here and again before the first file is
 *      replaced;
 *   2. the backup must be complete and every file of the title must still match
 *      its SHA-256 (a stick that has been in a drawer for a year);
 *   3. the user must exist on this console, and the backup must come from this
 *      console (model and serial tail);
 *   4. the title's CURRENT save is backed up first, as a backup of its own
 *      (kind "undo", listed like any other, and can itself be put back);
 *   5. EVERY new file goes to "<name>.ps5cc-neu" beside the old one first, is read
 *      back and compared with the SHA-256 of the backup, and takes the old file's
 *      mode and owner. Nothing is replaced yet: a failure, a stop or a pulled plug
 *      here changes nothing on the console (the free room is checked first, and
 *      leftovers of an earlier run are swept);
 *   6. after a last look at the game state, the new files replace the old ones by
 *      rename, one after the other, a matter of milliseconds: a file is old or new,
 *      never half. From the first rename on no stop is taken. Files that only the
 *      console has are left as they are.
 * The database is not touched. A power cut in the moment of the renames can leave
 * some files new and some old; every slot is a file of its own, and the undo
 * backup holds what was there.
 *
 * ── The job
 *
 * One at a time, on a thread of its own, holding the console awake
 * (powerguard.c). It does not run beside a game copy, conversion or move.
 *
 * Titles are never written into the log, only their ids: the log is copied into
 * the kernel's message buffer, which the game probe scans for markers, and a
 * title named "SetControllerFocus(0x7)" would take the pad from the running game.
 */

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>

#include "checkfile.h"
#include "ioerr.h"
#include "ps5tm.h"
#include "savedb.h"
#include "saveimport.h"
#include "savexport.h"
#include "third_party/cJSON.h"
#include "third_party/libdeflate/libdeflate.h"

#ifndef PS5TM_SAVE_HOME
#define PS5TM_SAVE_HOME "/user/home"
#endif
#ifndef PS5TM_APPMETA_ROOTS
/* where the console keeps what describes an installed title (param.json, or param.sfo for a PS4 title); a host test names a folder of its own (-DPS5TM_APPMETA_ROOTS) */
#define PS5TM_APPMETA_ROOTS "/user/appmeta", "/system_data/priv/appmeta", "/mnt/ext0/user/appmeta", "/mnt/ext1/user/appmeta"
#endif
#ifndef PS5TM_SYS_DATA
#define PS5TM_SYS_DATA "/system_data"       /* the folder of the console's databases; below it savedata_prospero/<user>/db/user/savedata.db */
#endif
#ifndef PS5TM_SAVE_SYS
#define PS5TM_SAVE_SYS  "/system_data/savedata"
#endif

#define SV_DIR        "PS5-Sicherung/Spielst\xc3\xa4nde"   /* "Spielstände" (UTF-8), since 21.12.2026: the user's wish, the name as it is written */
#define SV_DIR_OLD    "PS5-Sicherung/Spielstaende"        /* the name until 2.15: its backups are listed and put back; after a restore from it it
                                                             becomes SV_DIR (sv_old_move) */
static const char *const k_sv_dirs[2] = { SV_DIR, SV_DIR_OLD };
#define SV_ZIPDIR     "PS5-Sicherung/Spielstand-ZIP"   /* on a drive: the ZIPs of saves that travel by drive (the fullscreen app, no PC) */
#define SV_MARK       ".ps5cc-unfertig"
#define SV_MANIFEST   "manifest.json"
#define SV_SUMS       "pruefsummen.sha256"
#define SV_NEW_SUFFIX ".ps5cc-neu"
#define SV_BUF        (1u << 20)
#define SV_RESERVE    (64ull << 20)           /* never fill a drive up           */
#define SV_MAX_FILES  5000
#define SV_MAX_TITLES 400
#define SV_TOO_MANY "Das sind mehr als %d Titel auf einmal. Bitte in mehreren Durchgängen sichern (Benutzer oder Titel einzeln wählen)."
#define SV_MAX_USERS  16               /* a PS5 has sixteen accounts                  */
#define SV_JOB_USERS  (SV_MAX_USERS + 1) /* a job's users: the accounts and the emulator  */
#define SV_MAX_DEPTH  6
#define SV_REL_MAX    240
#define SV_MANIFEST_MAX (8u << 20)
#define SV_MAX_BACKUPS 100              /* the page lists this many, the newest, of each kind: automatic ones, the states from before a change
                                           (vor-Zurueckspielen, vor-Loeschen, vor-Einspielen) and those made by hand. Automatic ones add up and must
                                           not push a backup made by hand out of the list (07.12.2026, 40 before; 08.12.2026), and neither must the
                                           states from before a change (30.12.2026) */
#define SV_NAMES_MAX   1024             /* folders looked at to find them: the newest by name (a UTC stamp), in any order of the folder */

/* ProsperoEden, an emulator (title PPSA99008, and PPSA99016, the same emulator under another title), keeps its saves as plain files,
   one folder per profile and game, in one place on the internal SSD, for no user of the console (learnt from Garlic SaveMgr 2.0, 07.12.2026; only
   the place, no code). The app treats that place as a third area of one made-up user, SV_PE_UID, with one title, SV_PE_ID: so a backup, its check,
   the restore with the copy of the state before it and the automatic backup take the same careful way as the console's own saves. Names in a backup:
   home/00000000/prosperoeden/PPSA99008/<profile>/<game>/<file>. */
#ifndef PS5TM_INTERNAL_BASE
#define PS5TM_INTERNAL_BASE "/data"        /* where a backup to the console's own drive ("/user") goes */
#endif
#ifndef PS5TM_PE_BASE
#define PS5TM_PE_BASE  "/data/prosperoeden"
#endif
#define SV_PE_ROOT     PS5TM_PE_BASE "/user/nand/user/save/0000000000000000"
#define SV_PE_UID      "00000000"
#define SV_PE_ID       "PPSA99008"
#define SV_PE_MIRROR   "PPSA99016"
#define SV_PE_AREA     2
#define SV_PE_NAME     "ProsperoEden"

/* The kinds of save: the two the console keeps, and the emulator's (above). */
#define SV_AREAS 3
typedef struct { const char *data; const char *meta; const char *plat; } area_t;
static const area_t k_area[SV_AREAS] = {
  { "savedata",          "savedata_meta/user",          "PS4" },
  { "savedata_prospero", "savedata_prospero_meta/user", "PS5" },
  { "prosperoeden",      "prosperoeden-meta",           "ProsperoEden" },
};

enum { J_IDLE, J_SCAN, J_COPY, J_VERIFY, J_APPLY, J_DONE, J_FAILED, J_CANCELLED };
static const char *const k_state[] = { "idle", "scanning", "copying", "verifying",
                                       "applying", "done", "failed", "cancelled" };

typedef struct {
  int      state;
  char     kind[12];             /* backup, verify, restore                      */
  char     phase[48];            /* what it is doing, for the page               */
  uint64_t work_total, work_done;/* of the phase                                 */
  uint64_t bytes_total;
  unsigned files_total, files_done;
  char     current[160];
  char     error[640];        /* room for PS5TM_IO_TEXT_MAX (ioerr.h) after a label and a path */
  int      note_full;            /* a note did not fit any more, and the sentence that says so stands at the end (note_add) */
  char     note[1280];           /* a sentence or two the person should read although it worked (the notes of a restore can add up: 7b and step 9) */
  char     path[320];            /* the backup made, or checked                  */
  char     undo[320];            /* the backup of the state before a restore     */
  unsigned ok_files, bad_files;
  unsigned part, parts;          /* a series (several titles in one job, 22.12.2026): which one runs, of how many; 0 0 for a single one */
  char     part_id[10];          /* ... and its title: the notes of a series name it ("[PPSA01234] ..."), the page shows the game's name */
  uint64_t started_ms, finished_ms;
} job_t;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static job_t           g_job;
static int             g_cancel;                    /* __atomic */
static int             g_nocancel;                  /* __atomic: replacing files, see restore_main */
static int             g_series;                    /* under g_lock: a series runs; a title of it never ends the job, see job_state */
static int             g_series_st;                 /* under g_lock: how the title of the running series that ran last ended (J_DONE, J_FAILED, J_CANCELLED) */
static unsigned        g_series_bare;               /* under g_lock: titles of the running series that had no state on the console (a restore) */
static char            g_series_move[48];           /* under g_lock: the drive whose folder of the old name moves when the series ends (restore_main) */

typedef struct { char rel[SV_REL_MAX]; uint64_t size; uint8_t sha[32]; uint32_t crc; } frec_t;
typedef struct { frec_t *v; size_t n, cap; uint64_t bytes; int err; unsigned skipped; } flist_t;
typedef struct { char uid[9]; char id[10]; int area; } tsel_t;


/* ---------------------------------------------------------------- helpers */

static int
uid_ok(const char *s) {
  if(!s || strlen(s) != 8) return 0;
  for(int i = 0; i < 8; i++)
    if(!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f'))) return 0;
  return 1;
}

/* A title id: four capitals and five digits, PPSA01650 or CUSA00775. */
static int
tid_ok(const char *s) {
  if(!s || strlen(s) != 9) return 0;
  for(int i = 0; i < 4; i++) if(s[i] < 'A' || s[i] > 'Z') return 0;
  for(int i = 4; i < 9; i++) if(s[i] < '0' || s[i] > '9') return 0;
  return 1;
}

static const char *
err_text(int e) {
  switch(e) {
    case ENOSPC:  return "Das Ziel ist voll.";
    case EROFS:   return "Das Ziel lässt sich nicht beschreiben.";
    case EIO:
    case ENXIO:
    case ENODEV:  return ps5tm_io_strerror(e);
    case EACCES:
    case EPERM:   return "Keine Berechtigung.";
    case EEXIST:  return "Dort liegt schon etwas mit diesem Namen.";
    case ENOENT:  return "Eine Datei oder ein Ordner ist verschwunden.";
    case ENAMETOOLONG: return "Ein Dateipfad ist zu lang.";
    case E2BIG:   return "Zu viele Dateien.";
    case ECANCELED: return "Abgebrochen.";
    default:      return strerror(e);
  }
}

static int
cancelled(void) {
  return !__atomic_load_n(&g_nocancel, __ATOMIC_ACQUIRE) &&
         __atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE);
}

/* What ps5tm_digest_fd() is given to watch: nothing while a cancel is not taken. */
static const int *
cancel_flag(void) {
  return __atomic_load_n(&g_nocancel, __ATOMIC_ACQUIRE) ? NULL : &g_cancel;
}

static int
job_active_locked(void) {
  return g_job.state >= J_SCAN && g_job.state <= J_APPLY;
}

/* The end of the last job as the history is to hear of it, taken under the lock at the moment the job ends: the thread that writes the history line comes a little later,
   and a next job may have started (and cleared g_job) in between. */
/* One record per job, by its number (audit 26.11.2026): with a single record, a next job that started and ended before the thread of the one
   before had read it overwrote it - the earlier thread wrote the later job's line, the later one wrote none. Four places: a job's own thread
   reads its record right after the job, so at most one other can come in between. */
#define SV_FIN_SLOTS 4
static struct { unsigned gen; int st; char kind[24], detail[340], error[640]; uint64_t bytes, dur; } g_fin[SV_FIN_SLOTS];
static unsigned g_job_gen;                                    /* the number of the job in g_job (under g_lock) */

static void
job_state(int st) {
  pthread_mutex_lock(&g_lock);
  /* A title of a series never ends the job: how it ended is kept, and the job stays active until the series has written its last
     words and moved the folder of the old name (series_main ends the job as its last step). Before, a title that failed, was stopped
     or was the last one made the job "not active" while the series still wrote into g_job: a job that started in that moment (the
     automatic backup asks every few seconds) was written over and ended as "cancelled" while it ran (review 22.12.2026). */
  if(st >= J_DONE && g_series) {
    g_series_st = st;
    g_job.state = J_SCAN;
    pthread_mutex_unlock(&g_lock);
    return;
  }
  g_job.state = st;
  if(st >= J_DONE) {
    g_job.finished_ms = ps5tm_mono_ms();
    __typeof__(g_fin[0]) *f = &g_fin[g_job_gen % SV_FIN_SLOTS];
    f->gen = g_job_gen;
    f->st = st;
    snprintf(f->kind, sizeof(f->kind), "saves_%s", g_job.kind);
    snprintf(f->detail, sizeof(f->detail), "%s", g_job.path);
    snprintf(f->error, sizeof(f->error), "%s", g_job.error);
    f->bytes = g_job.bytes_total;
    f->dur = g_job.finished_ms > g_job.started_ms ? g_job.finished_ms - g_job.started_ms : 0;
  }
  pthread_mutex_unlock(&g_lock);
}

static void job_fail(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void
job_fail(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  pthread_mutex_lock(&g_lock);
  vsnprintf(g_job.error, sizeof(g_job.error), fmt, ap);
  pthread_mutex_unlock(&g_lock);
  va_end(ap);
  job_state(J_FAILED);
}

static void
job_phase(int st, const char *phase, uint64_t work_total) {
  pthread_mutex_lock(&g_lock);
  g_job.state      = st;
  snprintf(g_job.phase, sizeof(g_job.phase), "%s", phase);
  g_job.work_total = work_total;
  g_job.work_done  = 0;
  pthread_mutex_unlock(&g_lock);
}

static void
job_work(uint64_t n) {
  pthread_mutex_lock(&g_lock);
  g_job.work_done += n;
  pthread_mutex_unlock(&g_lock);
}

static void
job_current(const char *rel) {
  pthread_mutex_lock(&g_lock);
  snprintf(g_job.current, sizeof(g_job.current), "%s", rel);
  pthread_mutex_unlock(&g_lock);
}

static void
job_file_done(void) {
  pthread_mutex_lock(&g_lock);
  g_job.files_done++;
  pthread_mutex_unlock(&g_lock);
}

typedef struct { uint64_t last; } acc_t;

static void
progress_cb(void *ctx, uint64_t done) {
  acc_t *a = ctx;
  job_work(done - a->last);
  a->last = done;
}

static void
hex_of(const uint8_t sha[32], char out[65]) {
  static const char d[] = "0123456789abcdef";
  for(int i = 0; i < 32; i++) {
    out[2 * i]     = d[sha[i] >> 4];
    out[2 * i + 1] = d[sha[i] & 15];
  }
  out[64] = 0;
}

/* Folders that exist are left as they are; the ones made get `mode`. */
static int
mkdir_p(const char *path, mode_t mode) {
  char tmp[PATH_MAX];
  if(snprintf(tmp, sizeof(tmp), "%s", path) >= (int)sizeof(tmp)) return ENAMETOOLONG;
  for(char *p = tmp + 1; *p; p++) {
    if(*p != '/') continue;
    *p = 0;
    if(mkdir(tmp, mode) != 0 && errno != EEXIST) return errno ? errno : EIO;
    *p = '/';
  }
  if(mkdir(tmp, mode) != 0 && errno != EEXIST) return errno ? errno : EIO;
  return 0;
}

/* Removes a folder this job made — only ever called on a backup folder created
   here (mkdir failed if it existed). Depth first, links unlinked and never entered. */
static void
rm_tree(char *path, size_t len, int depth) {
  if(depth > SV_MAX_DEPTH + 4) return;
  for(int pass = 0; pass < 4; pass++) {
    DIR *d = opendir(path);
    if(!d) break;
    struct dirent *e;
    while((e = readdir(d)) != NULL) {
      if(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
      size_t n = strlen(e->d_name);
      if(len + 1 + n >= PATH_MAX) continue;
      path[len] = '/';
      memcpy(path + len + 1, e->d_name, n + 1);
      struct stat st;
      if(lstat(path, &st) == 0) {
        if(S_ISDIR(st.st_mode)) rm_tree(path, len + 1 + n, depth + 1);
        else unlink(path);
      }
      path[len] = 0;
    }
    closedir(d);
    if(rmdir(path) == 0) return;
  }
}

static void
remove_own(const char *dir) {
  char path[PATH_MAX];
  if(snprintf(path, sizeof(path), "%s", dir) >= (int)sizeof(path)) return;
  rm_tree(path, strlen(path), 0);
}

static int
is_pe(const char *uid) { return uid && !strcmp(uid, SV_PE_UID); }

/* The emulator's folders below /data/prosperoeden: every folder made here gets the owner of that folder and 0777, as the emulator makes
   them itself (uid 1, seen on the Pro 08.12.2026). mkdir alone would leave root as the owner and the umask would cut the mode: the
   emulator could not write in a game's folder that a restore brought back. Folders that were there keep what they have. */
static int
pe_mkdir_p(const char *path) {
  const size_t bl = strlen(PS5TM_PE_BASE);
  char tmp[PATH_MAX];
  if(snprintf(tmp, sizeof(tmp), "%s", path) >= (int)sizeof(tmp)) return ENAMETOOLONG;
  if(strncmp(tmp, PS5TM_PE_BASE "/", bl + 1) != 0) return EINVAL;
  struct stat base;
  const int have_base = stat(PS5TM_PE_BASE, &base) == 0 && S_ISDIR(base.st_mode);
  for(char *p = tmp + bl + 1;; p++) {
    const int end = *p == 0;
    if(!end && *p != '/') continue;
    *p = 0;
    if(mkdir(tmp, 0777) == 0) {
      (void)chmod(tmp, 0777);
      if(have_base) (void)chown(tmp, base.st_uid, base.st_gid);
    } else if(errno != EEXIST) {
      return errno ? errno : EIO;
    }
    if(end) break;
    *p = '/';
  }
  return 0;
}

/* The emulator is there: its folder below /data (its saves may not be yet). */
static int
pe_present(void) {
  struct stat st;
  return stat(PS5TM_PE_BASE, &st) == 0 && S_ISDIR(st.st_mode);
}

/* The title's save folders on the console: data, then meta. The emulator's area has no meta folder (a name that is never there),
   and it belongs to its made-up user and title alone. */
static void
title_dirs(const char *uid, int area, const char *id, char *data, size_t dl,
           char *meta, size_t ml) {
  if(area == SV_PE_AREA) {
    const int ok = is_pe(uid) && !strcmp(id, SV_PE_ID);
    snprintf(data, dl, "%s", ok ? SV_PE_ROOT : PS5TM_SAVE_HOME "/.ps5cc-keiner");
    snprintf(meta, ml, "%s", PS5TM_SAVE_HOME "/.ps5cc-keiner");
    return;
  }
  snprintf(data, dl, "%s/%s/%s/%s", PS5TM_SAVE_HOME, uid, k_area[area].data, id);
  snprintf(meta, ml, "%s/%s/%s/%s", PS5TM_SAVE_HOME, uid, k_area[area].meta, id);
}

static void
user_name(const char *uid, char *out, size_t n) {
  if(is_pe(uid)) { snprintf(out, n, "%s", SV_PE_NAME); return; }
  char p[PATH_MAX];
  snprintf(p, sizeof(p), "%s/%s/username.dat", PS5TM_SAVE_HOME, uid);
  out[0] = 0;
  FILE *f = fopen(p, "rb");
  if(f) {
    char raw[40] = {0};
    size_t got = fread(raw, 1, sizeof(raw) - 1, f);
    fclose(f);
    raw[got] = 0;
    ps5tm_copy_utf8(out, n, raw);
    for(char *c = out; *c; c++)
      if((unsigned char)*c < 0x20 || *c == 0x7f) *c = ' ';
  }
  if(!out[0]) snprintf(out, n, "%s", uid);
}

/* What this console is, as far as a backup needs to tell: a backup from another one
   cannot be read here, and the page says so before anyone tries. */
static void
console_id(char *out, size_t n) {
  ps5tm_sysinfo_t info;
  ps5tm_sysinfo_get(&info);
  snprintf(out, n, "%s %s", info.model, info.serial_masked);
}

/* A game that is running — not even a paused one may be there while saves are
   moved: it may hold its save open. The kernel decides where it can answer, the
   cached reading otherwise; either is enough to say yes. */
static int
game_running(char *id, size_t n) {
  id[0] = 0;
  if(ps5tm_procmgr_appinfo_ready()) {
    char t[16] = {0};
    if(ps5tm_procmgr_game_title(0, t, sizeof(t)) == 0 && t[0]) {
      snprintf(id, n, "%s", t);
      return 1;
    }
  }
  ps5tm_gamestate_t gs;
  ps5tm_gamestate_get(&gs);
  if(gs.title_id[0]) {
    snprintf(id, n, "%s", gs.title_id);
    return 1;
  }
  return 0;
}

static int
other_job_active(char *err, size_t err_len) {
  char w[160];
  if(ps5tm_jobs_busy_except(PS5TM_JOB_SAVES, 0, w, sizeof(w))) {
    snprintf(err, err_len, "%s. Das läuft nicht gleichzeitig mit den Spielständen.", w);
    return 1;
  }
  return 0;
}


/* --------------------------------------------------------- file lists */

static int
flist_add(flist_t *l, const char *rel, uint64_t size) {
  if(l->n >= SV_MAX_FILES) return E2BIG;
  if(strlen(rel) >= SV_REL_MAX) return ENAMETOOLONG;
  if(l->n == l->cap) {
    size_t cap = l->cap ? l->cap * 2 : 128;
    frec_t *v  = realloc(l->v, cap * sizeof(*v));
    if(!v) return ENOMEM;
    l->v = v;
    l->cap = cap;
  }
  frec_t *r = &l->v[l->n++];
  memset(r, 0, sizeof(*r));
  snprintf(r->rel, sizeof(r->rel), "%s", rel);
  r->size = size;
  l->bytes += size;
  return 0;
}

/* Walks abs (extended in place), adding the regular files under the names rel
   gets. Links and special files are no part of a save. */
static void
walk_dir(flist_t *l, char *abs, size_t alen, char *rel, size_t rlen, int depth) {
  if(l->err) return;
  if(depth > SV_MAX_DEPTH) { l->err = ELOOP; return; }
  DIR *d = opendir(abs);
  if(!d) { l->err = errno ? errno : EIO; return; }
  struct dirent *e;
  int rd_errno = 0;
  while(!l->err) {
    /* readdir() returns NULL at the end and on an error alike; only errno tells them apart. A listing that broke off
       half way must not pass for a folder that ends there: the backup would lack the rest and still check out. */
    errno = 0;
    e = readdir(d);
    if(!e) { rd_errno = errno; break; }
    if(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    size_t n = strlen(e->d_name);
    size_t sl = strlen(SV_NEW_SUFFIX);
    if(n > sl && !strcmp(e->d_name + n - sl, SV_NEW_SUFFIX)) continue;     /* a file of ours from a restore that was cut off */
    if(alen + 1 + n >= PATH_MAX || rlen + 1 + n >= SV_REL_MAX) { l->err = ENAMETOOLONG; break; }
    abs[alen] = '/';
    memcpy(abs + alen + 1, e->d_name, n + 1);
    rel[rlen] = '/';
    memcpy(rel + rlen + 1, e->d_name, n + 1);
    struct stat st;
    if(lstat(abs, &st) != 0) {
      l->err = errno ? errno : EIO;
    } else if(S_ISDIR(st.st_mode)) {
      walk_dir(l, abs, alen + 1 + n, rel, rlen + 1 + n, depth + 1);
    } else if(S_ISREG(st.st_mode)) {
      int rc = flist_add(l, rel, (uint64_t)st.st_size);
      if(rc) l->err = rc;
    } else {
      l->skipped++;
    }
    abs[alen] = 0;
    rel[rlen] = 0;
  }
  closedir(d);
  if(!l->err && rd_errno) l->err = rd_errno;
}

/* A folder that is not there adds nothing: a title may have no meta folder. */
static void
add_tree(flist_t *l, const char *abs_dir, const char *rel_dir) {
  char abs[PATH_MAX], rel[SV_REL_MAX];
  struct stat st;
  if(lstat(abs_dir, &st) != 0 || !S_ISDIR(st.st_mode)) return;
  if(snprintf(abs, sizeof(abs), "%s", abs_dir) >= (int)sizeof(abs) ||
     snprintf(rel, sizeof(rel), "%s", rel_dir) >= (int)sizeof(rel)) { l->err = ENAMETOOLONG; return; }
  walk_dir(l, abs, strlen(abs), rel, strlen(rel), 0);
}

static void
add_file(flist_t *l, const char *abs_file, const char *rel) {
  struct stat st;
  if(lstat(abs_file, &st) != 0 || !S_ISREG(st.st_mode)) return;
  int rc = flist_add(l, rel, (uint64_t)st.st_size);
  if(rc) l->err = rc;
}

/* Where a name inside a backup lies on the console, or -1 when it is not a name a
   backup of saves can hold. Nothing from a manifest is used before it has passed
   this: no "..", no empty parts, only the folders listed at the top of this file.
   uid and id say which user and title it belongs to (id empty for the database). */
static int
rel_check(const char *rel, char uid[9], char id[10], int *area, int *is_meta) {
  char tmp[SV_REL_MAX];
  if(!rel || !rel[0] || strlen(rel) >= sizeof(tmp) || strchr(rel, '\\')) return -1;
  snprintf(tmp, sizeof(tmp), "%s", rel);
  char *part[16];                   /* the walk goes six folders deep: at most twelve parts */
  int   n = 0;
  char *p = tmp;
  for(;;) {
    char *slash = strchr(p, '/');
    if(slash) *slash = 0;
    if(!*p || !strcmp(p, ".") || !strcmp(p, "..") || n >= 16) return -1;
    part[n++] = p;
    if(!slash) break;
    p = slash + 1;
  }
  uid[0] = id[0] = 0;
  if(area) *area = 0;
  if(is_meta) *is_meta = 0;

  if(n >= 5 && !strcmp(part[0], "home") && uid_ok(part[1])) {
    int a = -1, meta = 0, idx = 0;
    if(is_pe(part[1])) {                                  /* the emulator's made-up user has its one area and title, nothing else */
      if(strcmp(part[2], k_area[SV_PE_AREA].data) || strcmp(part[3], SV_PE_ID) || n <= 4) return -1;
      snprintf(uid, 9, "%s", part[1]);
      snprintf(id, 10, "%s", part[3]);
      if(area) *area = SV_PE_AREA;
      return 0;
    }
    if(!strcmp(part[2], "savedata"))                     { a = 0; idx = 3; }
    else if(!strcmp(part[2], "savedata_prospero"))       { a = 1; idx = 3; }
    else if(n >= 6 && !strcmp(part[3], "user") && !strcmp(part[2], "savedata_meta"))          { a = 0; meta = 1; idx = 4; }
    else if(n >= 6 && !strcmp(part[3], "user") && !strcmp(part[2], "savedata_prospero_meta")) { a = 1; meta = 1; idx = 4; }
    /* a file below the title's folder, so at least one more part */
    if(a < 0 || n <= idx + 1 || !tid_ok(part[idx])) return -1;
    snprintf(uid, 9, "%s", part[1]);
    snprintf(id, 10, "%s", part[idx]);
    if(area) *area = a;
    if(is_meta) *is_meta = meta;
    return 0;
  }
  if(n == 5 && !strcmp(part[0], "system") && uid_ok(part[1]) && !strcmp(part[2], "db") &&
     !strcmp(part[3], "user") && !strcmp(part[4], "savedata.db")) {
    snprintf(uid, 9, "%s", part[1]);
    return 0;
  }
  if(n == 6 && !strcmp(part[0], "system") && uid_ok(part[1]) && !strcmp(part[2], "prospero") && !strcmp(part[3], "db") &&
     !strcmp(part[4], "user") && !strcmp(part[5], "savedata.db")) {
    snprintf(uid, 9, "%s", part[1]);
    return 0;
  }
  if(n == 3 && !strcmp(part[0], "system") && uid_ok(part[1]) && !strcmp(part[2], "game_setting.dat")) {
    snprintf(uid, 9, "%s", part[1]);
    return 0;
  }
  return -1;
}

/* A size out of a manifest: a number that is a size a file can have. Not a negative or a huge one, which
   would make the cast to uint64_t undefined. 0, or -1. */
static int
json_size(const cJSON *n, uint64_t *out) {
  if(!cJSON_IsNumber(n)) return -1;
  double d = n->valuedouble;
  if(!(d >= 0.0 && d <= 9007199254740992.0)) return -1;        /* 2^53 */
  *out = (uint64_t)d;
  return 0;
}

/* The console's path of a name inside a backup (already passed rel_check). */
static void
console_path(const char *rel, char *out, size_t n) {
  static const char pe_pre[] = "home/" SV_PE_UID "/prosperoeden/" SV_PE_ID "/";
  if(!strncmp(rel, pe_pre, sizeof(pe_pre) - 1)) snprintf(out, n, "%s/%s", SV_PE_ROOT, rel + sizeof(pe_pre) - 1);
  else if(!strncmp(rel, "home/", 5)) snprintf(out, n, "%s/%s", PS5TM_SAVE_HOME, rel + 5);
  else                          snprintf(out, n, "%s/%s", PS5TM_SAVE_SYS, rel + 7);   /* system/ */
}


/* -------------------------------------------------------------- one file */

#ifdef PS5TM_HOST_TEST
/* Called with the name of a file just written, before it is read back: the tests damage
   it there, since a drive that writes wrongly cannot be had on request. */
void (*ps5tm_saves_test_hook)(const char *dst);
/* Called once per file, with the name of the source, after its first read: a test changes the source
   there, since a game that writes while it is copied cannot be had on request. */
void (*ps5tm_saves_mid_hook)(const char *src);
#endif

/* Copies src to dst (a new file), reads dst back from the drive and compares:
   CRC-32 of what was read from src with that of what is on dst. The SHA-256 of the
   read-back lands in rec->sha. 0, or an errno (SRC_SIDE when the original is to
   blame is told apart by err). mode_from, when not NULL, names a file whose mode and
   owner the copy takes; else it is 0600 like the console's own save files. */
static int
copy_verified(const char *src, const char *dst, frec_t *rec, const char *mode_from,
              char *err, size_t err_len) {
  err[0] = 0;
  int in = open(src, O_RDONLY);
  if(in < 0) { snprintf(err, err_len, "Lesen von %s: %s", rec->rel, err_text(errno)); return errno ? errno : EIO; }
  struct stat st;
  const int fst = fstat(in, &st);
  if(fst != 0 || !S_ISREG(st.st_mode)) {
    int e = fst != 0 ? (errno ? errno : EIO) : EINVAL;
    close(in);
    snprintf(err, err_len, "Lesen von %s: %s", rec->rel, err_text(e));
    return e;
  }
  int out = open(dst, O_WRONLY | O_CREAT | O_EXCL, 0600);
  if(out < 0) {
    int e = errno ? errno : EIO;
    close(in);
    snprintf(err, err_len, "Schreiben von %s: %s", rec->rel, err_text(e));
    return e;
  }

  uint8_t *buf = malloc(SV_BUF);
  if(!buf) { close(in); close(out); unlink(dst); snprintf(err, err_len, "Kein Speicher."); return ENOMEM; }

  uint32_t crc = 0;
  uint64_t got = 0;
  int      rc  = 0;
#ifdef PS5TM_HOST_TEST
  int      first_read = 1;
#endif
  for(;;) {
    if(cancelled()) { rc = ECANCELED; snprintf(err, err_len, "Abgebrochen."); break; }
    ssize_t r = read(in, buf, SV_BUF);
#ifdef PS5TM_HOST_TEST
    if(r > 0 && first_read && ps5tm_saves_mid_hook) { first_read = 0; ps5tm_saves_mid_hook(src); }
#endif
    if(r < 0 && errno == EINTR) continue;
    if(r < 0) { rc = errno ? errno : EIO; snprintf(err, err_len, "Lesen von %s: %s", rec->rel, err_text(rc)); break; }
    if(r == 0) break;
    crc = libdeflate_crc32(crc, buf, (size_t)r);
    for(ssize_t off = 0; off < r; ) {
      ssize_t w = write(out, buf + off, (size_t)(r - off));
      if(w < 0 && errno == EINTR) continue;
      if(w <= 0) { rc = w < 0 && errno ? errno : EIO; break; }
      off += w;
    }
    if(rc) { snprintf(err, err_len, "Schreiben von %s: %s", rec->rel, err_text(rc)); break; }
    got += (uint64_t)r;
    job_work((uint64_t)r);
    sched_yield();                          /* the fan and the web server come first */
  }
  free(buf);
  struct stat st2;
  int changed = fstat(in, &st2) != 0 || st2.st_size != st.st_size || st2.st_mtime != st.st_mtime;
  close(in);

  if(!rc && (got != (uint64_t)st.st_size || changed)) {
    rc = EIO;
    snprintf(err, err_len, "%s hat sich während des Kopierens geändert.", rec->rel);
  }
  if(!rc && fsync(out) != 0) { rc = errno ? errno : EIO; snprintf(err, err_len, "Schreiben von %s: %s", rec->rel, err_text(rc)); }
  if(close(out) != 0 && !rc) { rc = errno ? errno : EIO; snprintf(err, err_len, "Schreiben von %s: %s", rec->rel, err_text(rc)); }
  if(rc) { unlink(dst); return rc; }

#ifdef PS5TM_HOST_TEST
  if(ps5tm_saves_test_hook) ps5tm_saves_test_hook(dst);
#endif

  if(mode_from) {
    struct stat old;
    if(stat(mode_from, &old) == 0) {
      (void)chmod(dst, old.st_mode & 07777);
      (void)chown(dst, old.st_uid, old.st_gid);
    }
  }

  /* read it back from the drive */
  int fd = open(dst, O_RDONLY);
  if(fd < 0) { rc = errno ? errno : EIO; unlink(dst); snprintf(err, err_len, "Prüfen von %s: %s", rec->rel, err_text(rc)); return rc; }
  ps5tm_drop_cache(fd);
  uint32_t crc2 = 0;
  acc_t    acc = { 0 };
  char     derr[400];
  if(ps5tm_digest_fd(fd, got, &crc2, rec->sha, cancel_flag(), progress_cb, &acc, derr, sizeof(derr)) != 0) {
    rc = errno ? errno : EIO;
    snprintf(err, err_len, "%s", derr);
  } else if(crc2 != crc) {
    rc = EIO;
    snprintf(err, err_len, "Beim Zurücklesen weicht %s von dem ab, was gelesen wurde. "
             "Ist das Ziel defekt oder der Stecker locker?", rec->rel);
  }
  close(fd);
  if(rc) { unlink(dst); return rc; }
  rec->size = got;
  rec->crc  = crc;
  return 0;
}


/* ----------------------------------------------------- writing a backup */

typedef struct {
  char     base[64];          /* the drive's own place: /data or a mount point */
  char     kind[8];           /* "backup" or "undo"                            */
  char     dir[320];          /* the backup folder, once made                  */
  flist_t  files;
  tsel_t  *sel;
  unsigned nsel;
  char   (*users)[9];
  unsigned nusers;
  int      with_db;           /* the users' save databases go in */
  int      db_optional;       /* a database that cannot be read now is left out, and the backup is made all the same (the automatic backup: the console
                                 may be at it right after a game) */
} bk_t;

/* The name of a title as the page knows it: from the library, which only lists what is installed. A title that is
   not installed any more keeps its saved games and loses its name: so what the library has told is remembered
   (covers_and_more/title-names.json), and for the rest the console's own appmeta is asked (param.json of a PS5 title,
   param.sfo of a PS4 one), which often stays behind after an uninstall. "Installed" is still only what the library lists. */
#define SV_NAMES_FILE   PS5TM_DATA_DIR "/covers_and_more/title-names.json"
#define SV_MEMNAMES_MAX    600

static pthread_mutex_t g_names_lock = PTHREAD_MUTEX_INITIALIZER;
static cJSON          *g_names_mem;        /* id -> name, remembered; under g_names_lock */
static int             g_names_dirty;

static void
names_mem_load_locked(void) {
  if(g_names_mem) return;
  g_names_mem = cJSON_CreateObject();
  FILE *f = fopen(SV_NAMES_FILE, "r");
  if(!f) return;
  char *buf = malloc(128 * 1024);
  if(!buf) { fclose(f); return; }
  size_t n = fread(buf, 1, 128 * 1024 - 1, f);
  fclose(f);
  buf[n] = 0;
  cJSON *o = cJSON_Parse(buf);
  free(buf);
  cJSON *it;
  cJSON_ArrayForEach(it, o)
    if(it->string && cJSON_IsString(it) && it->valuestring[0] && cJSON_GetArraySize(g_names_mem) < SV_MEMNAMES_MAX)
      cJSON_AddStringToObject(g_names_mem, it->string, it->valuestring);
  cJSON_Delete(o);
}

static void
names_mem_save_locked(void) {
  if(!g_names_dirty || !g_names_mem) return;
  char *txt = cJSON_PrintUnformatted(g_names_mem);
  if(!txt) return;
  mkdir(PS5TM_DATA_DIR, 0755);
  mkdir(PS5TM_DATA_DIR "/covers_and_more", 0755);
  char tmp[sizeof(SV_NAMES_FILE) + 8];
  snprintf(tmp, sizeof(tmp), "%s.tmp", SV_NAMES_FILE);
  FILE *f = fopen(tmp, "w");
  if(f) {
    int ok = fputs(txt, f) >= 0;
    ok = (fclose(f) == 0) && ok;
    if(ok && rename(tmp, SV_NAMES_FILE) == 0) g_names_dirty = 0; else remove(tmp);
  }
  free(txt);
}

static void
names_mem_put_locked(const char *id, const char *name) {
  cJSON *old = cJSON_GetObjectItem(g_names_mem, id);
  if(cJSON_IsString(old) && !strcmp(old->valuestring, name)) return;
  if(!old && cJSON_GetArraySize(g_names_mem) >= SV_MEMNAMES_MAX) return;
  cJSON_DeleteItemFromObject(g_names_mem, id);
  cJSON_AddStringToObject(g_names_mem, id, name);
  g_names_dirty = 1;
}

/* One text value out of a param.sfo (PS4), e.g. CATEGORY. 0 when found. */
static int
sfo_value(const unsigned char *b, size_t n, const char *key, char *out, size_t out_len) {
  if(n < 20 || memcmp(b, "\0PSF", 4) != 0) return -1;
  uint32_t kt = (uint32_t)b[8] | (uint32_t)b[9] << 8 | (uint32_t)b[10] << 16 | (uint32_t)b[11] << 24;
  uint32_t dt = (uint32_t)b[12] | (uint32_t)b[13] << 8 | (uint32_t)b[14] << 16 | (uint32_t)b[15] << 24;
  uint32_t cnt = (uint32_t)b[16] | (uint32_t)b[17] << 8 | (uint32_t)b[18] << 16 | (uint32_t)b[19] << 24;
  size_t kl = strlen(key) + 1;
  if(cnt > 256) return -1;
  for(uint32_t i = 0; i < cnt; i++) {
    size_t e = 20 + (size_t)i * 16;
    if(e + 16 > n) return -1;
    uint32_t ko = (uint32_t)b[e] | (uint32_t)b[e + 1] << 8;
    uint32_t len = (uint32_t)b[e + 4] | (uint32_t)b[e + 5] << 8 | (uint32_t)b[e + 6] << 16 | (uint32_t)b[e + 7] << 24;
    uint32_t doff = (uint32_t)b[e + 12] | (uint32_t)b[e + 13] << 8 | (uint32_t)b[e + 14] << 16 | (uint32_t)b[e + 15] << 24;
    if((size_t)kt + ko + kl > n || memcmp(b + kt + ko, key, kl) != 0) continue;
    if((size_t)dt + doff + len > n || len == 0) return -1;
    size_t l = len < out_len ? len : out_len - 1;
    memcpy(out, b + dt + doff, l);
    out[l] = 0;
    out[strnlen(out, l)] = 0;
    return out[0] ? 0 : -1;
  }
  return -1;
}

/* Is the title a game or an app (YouTube, a browser, a system app)? PS5: applicationCategoryType in param.json is 0
   for a game (measured: Arkanoid 0, YouTube 65536). PS4: CATEGORY in param.sfo starts with "g" for a game. A title
   the console no longer has any description of is called a game, as it is by default. Remembered until the app ends. */
#define TK_MEMO 512                                   /* titles remembered: a console with more games than that asks the files again for the rest, nothing worse */
static const char *
title_kind(const char *id) {
  static char memo_id[TK_MEMO][10];
  static char memo_kind[TK_MEMO];                     /* 'g' or 'a' */
  static int  nmemo;
  static pthread_mutex_t lk = PTHREAD_MUTEX_INITIALIZER;
  pthread_mutex_lock(&lk);
  for(int i = 0; i < nmemo; i++)
    if(!strcmp(memo_id[i], id)) { const char *r = memo_kind[i] == 'a' ? "app" : "game"; pthread_mutex_unlock(&lk); return r; }
  pthread_mutex_unlock(&lk);

  char kind = 0;
  if(!strncmp(id, "NPXS", 4)) kind = 'a';                          /* PS4 system applications */
  static const char *const roots[] = { PS5TM_APPMETA_ROOTS };
  for(size_t r = 0; r < sizeof(roots) / sizeof(roots[0]) && !kind; r++) {
    for(int k = 0; k < 2 && !kind; k++) {
      char path[160];
      snprintf(path, sizeof(path), "%s/%s/%s", roots[r], id, k == 0 ? "param.json" : "param.sfo");
      FILE *f = fopen(path, "rb");
      if(!f) continue;
      unsigned char *buf = malloc(96 * 1024);
      size_t n = buf ? fread(buf, 1, 96 * 1024 - 1, f) : 0;
      fclose(f);
      if(buf && n) {
        buf[n] = 0;
        if(k == 0) {
          cJSON *j = cJSON_Parse((const char *)buf);
          cJSON *ct = j ? cJSON_GetObjectItem(j, "applicationCategoryType") : NULL;
          if(cJSON_IsNumber(ct)) kind = ct->valuedouble == 0 ? 'g' : 'a';
          cJSON_Delete(j);
        } else {
          char cat[16];
          if(sfo_value(buf, n, "CATEGORY", cat, sizeof(cat)) == 0) kind = cat[0] == 'g' ? 'g' : 'a';
        }
      }
      free(buf);
    }
  }
  if(!kind) kind = 'g';
  pthread_mutex_lock(&lk);
  if(nmemo < TK_MEMO) { snprintf(memo_id[nmemo], sizeof(memo_id[0]), "%s", id); memo_kind[nmemo++] = kind; }
  pthread_mutex_unlock(&lk);
  return kind == 'a' ? "app" : "game";
}

/* Apps (YouTube, browsers, system apps) are left alone entirely: not listed, not backed up, never restored or deleted
   (wish of the user, 28.10.2026). Their data is not touched, not even read. */
static int
title_is_app(const char *id) { return strcmp(id, SV_PE_ID) && strcmp(id, SV_PE_MIRROR) && !strcmp(title_kind(id), "app"); }

#define SV_APP_REFUSED "Das ist eine App, kein Spiel. Bei Apps (zum Beispiel YouTube) ändert die App nichts."
#define SV_PE_ONLY_BACKUP "Die Spielstände von ProsperoEden sind gewöhnliche Dateien. Hier lassen sie sich sichern und zurückspielen; löschen oder auf eine andere Konsole bringen geht im Dateimanager."

/* TITLE out of a param.sfo (the PS4 key/value file). */
static int
sfo_title(const unsigned char *b, size_t n, char *out, size_t out_len) {
  if(n < 20 || memcmp(b, "\0PSF", 4) != 0) return -1;
  uint32_t kt = (uint32_t)b[8] | (uint32_t)b[9] << 8 | (uint32_t)b[10] << 16 | (uint32_t)b[11] << 24;
  uint32_t dt = (uint32_t)b[12] | (uint32_t)b[13] << 8 | (uint32_t)b[14] << 16 | (uint32_t)b[15] << 24;
  uint32_t cnt = (uint32_t)b[16] | (uint32_t)b[17] << 8 | (uint32_t)b[18] << 16 | (uint32_t)b[19] << 24;
  if(cnt > 256) return -1;
  for(uint32_t i = 0; i < cnt; i++) {
    size_t e = 20 + (size_t)i * 16;
    if(e + 16 > n) return -1;
    uint32_t ko = (uint32_t)b[e] | (uint32_t)b[e + 1] << 8;
    uint32_t len = (uint32_t)b[e + 4] | (uint32_t)b[e + 5] << 8 | (uint32_t)b[e + 6] << 16 | (uint32_t)b[e + 7] << 24;
    uint32_t doff = (uint32_t)b[e + 12] | (uint32_t)b[e + 13] << 8 | (uint32_t)b[e + 14] << 16 | (uint32_t)b[e + 15] << 24;
    if((size_t)kt + ko + 6 > n || memcmp(b + kt + ko, "TITLE", 6) != 0) continue;
    if((size_t)dt + doff + len > n || len == 0) return -1;
    size_t l = len;
    if(l >= out_len) l = out_len - 1;
    memcpy(out, b + dt + doff, l);
    out[l] = 0;
    out[strnlen(out, l)] = 0;
    return out[0] ? 0 : -1;
  }
  return -1;
}

static int
meta_title(const char *id, char *out, size_t out_len) {
  static const char *const roots[] = { PS5TM_APPMETA_ROOTS };
  for(size_t r = 0; r < sizeof(roots) / sizeof(roots[0]); r++) {
    for(int k = 0; k < 2; k++) {
      char path[160];
      snprintf(path, sizeof(path), "%s/%s/%s", roots[r], id, k == 0 ? "param.json" : "param.sfo");
      FILE *f = fopen(path, "rb");
      if(!f) continue;
      unsigned char *buf = malloc(96 * 1024);
      size_t n = buf ? fread(buf, 1, 96 * 1024 - 1, f) : 0;
      fclose(f);
      int ok = -1;
      if(buf && n) {
        buf[n] = 0;
        if(k == 0) {
          cJSON *j = cJSON_Parse((const char *)buf);
          cJSON *lp = j ? cJSON_GetObjectItem(j, "localizedParameters") : NULL;
          cJSON *dl = lp ? cJSON_GetObjectItem(lp, "defaultLanguage") : NULL;
          cJSON *lang = cJSON_IsString(dl) ? cJSON_GetObjectItem(lp, dl->valuestring) : NULL;
          cJSON *tn = lang ? cJSON_GetObjectItem(lang, "titleName") : NULL;
          if(!cJSON_IsString(tn) && lp) {
            cJSON *any;
            cJSON_ArrayForEach(any, lp) {
              cJSON *t2 = cJSON_IsObject(any) ? cJSON_GetObjectItem(any, "titleName") : NULL;
              if(cJSON_IsString(t2)) { tn = t2; break; }
            }
          }
          if(cJSON_IsString(tn) && tn->valuestring[0]) { snprintf(out, out_len, "%s", tn->valuestring); ok = 0; }
          cJSON_Delete(j);
        } else {
          ok = sfo_title(buf, n, out, out_len);
        }
      }
      free(buf);
      if(ok == 0) return 0;
    }
  }
  return -1;
}

static void
names_load(cJSON **map) {
  *map = cJSON_CreateObject();
  cJSON *lib = ps5tm_library_json();
  cJSON *games = lib ? cJSON_GetObjectItem(lib, "games") : NULL;
  cJSON *g;
  pthread_mutex_lock(&g_names_lock);
  names_mem_load_locked();
  cJSON_ArrayForEach(g, games) {
    cJSON *id = cJSON_GetObjectItem(g, "title_id");
    cJSON *nm = cJSON_GetObjectItem(g, "name");
    if(cJSON_IsString(id) && cJSON_IsString(nm) && *map && !cJSON_HasObjectItem(*map, id->valuestring)) {
      cJSON_AddStringToObject(*map, id->valuestring, nm->valuestring);
      if(nm->valuestring[0]) names_mem_put_locked(id->valuestring, nm->valuestring);
    }
  }
  names_mem_save_locked();
  pthread_mutex_unlock(&g_names_lock);
  cJSON_Delete(lib);
}

static const char *
name_of(cJSON *map, const char *id) {
  cJSON *it = map ? cJSON_GetObjectItem(map, id) : NULL;
  return cJSON_IsString(it) ? it->valuestring : "";
}

/* The name to show: the installed title's, else a remembered one, else what appmeta has. Empty when nothing knows it.
   The answer is copied into out. */
static void
name_shown(cJSON *map, const char *id, char *out, size_t out_len) {
  snprintf(out, out_len, "%s", name_of(map, id));
  if(out[0]) return;
  pthread_mutex_lock(&g_names_lock);
  names_mem_load_locked();
  cJSON *m = cJSON_GetObjectItem(g_names_mem, id);
  if(cJSON_IsString(m)) snprintf(out, out_len, "%s", m->valuestring);
  if(!out[0] && meta_title(id, out, out_len) == 0 && out[0]) {
    names_mem_put_locked(id, out);
    names_mem_save_locked();
  }
  pthread_mutex_unlock(&g_names_lock);
}

/* The name of a game as the saves know it (installed, remembered or from appmeta), for the file manager: a folder named after a title ID of
   a game that is not installed (a save backup) showed only the ID (user, 22.12.2026). 0 with the name in out, -1 when none is known. */
int
ps5tm_saves_title_name(const char *tid, char *out, size_t n) {
  if(!out || !n) return -1;
  out[0] = 0;
  if(!tid || !tid[0]) return -1;
  name_shown(NULL, tid, out, n);
  return out[0] ? 0 : -1;
}

/* Builds the list of what goes in. */
static int
bk_collect(bk_t *b) {
  for(unsigned i = 0; i < b->nsel; i++) {
    char data[PATH_MAX], meta[PATH_MAX], rd[SV_REL_MAX], rm[SV_REL_MAX];
    const tsel_t *s = &b->sel[i];
    title_dirs(s->uid, s->area, s->id, data, sizeof(data), meta, sizeof(meta));
    snprintf(rd, sizeof(rd), "home/%s/%s/%s", s->uid, k_area[s->area].data, s->id);
    snprintf(rm, sizeof(rm), "home/%s/%s/%s", s->uid, k_area[s->area].meta, s->id);
    add_tree(&b->files, data, rd);
    add_tree(&b->files, meta, rm);
    if(b->files.err) return b->files.err;
  }
  for(unsigned u = 0; u < b->nusers && b->with_db; u++) {
    char abs[PATH_MAX], rel[SV_REL_MAX];
    /* the users' save databases are not copied as files: bk_write takes them through SQLite's own backup (review 18.12.2026) */
    snprintf(abs, sizeof(abs), "%s/%s/game_setting.dat", PS5TM_SAVE_SYS, b->users[u]);
    snprintf(rel, sizeof(rel), "system/%s/game_setting.dat", b->users[u]);
    add_file(&b->files, abs, rel);
    if(b->files.err) return b->files.err;
  }
  return 0;
}

static void
stamp_name(char *out, size_t n) {
  time_t t = time(NULL);
  struct tm tmv;
  gmtime_r(&t, &tmv);
  snprintf(out, n, "%04d-%02d-%02d_%02d-%02d-%02d", tmv.tm_year + 1900, tmv.tm_mon + 1,
           tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
}

/* Writes a backup of b->sel (and the users' databases) below b->base. Returns 0
   with b->dir set, or the errno of what failed, the reason in err. The folder is
   removed on any failure. `tag` is part of the folder's name. */
static int
bk_write(bk_t *b, const char *tag, const char *phase, char *err, size_t err_len) {
  err[0] = 0;
  int rc = bk_collect(b);
  if(rc) { snprintf(err, err_len, "Die Spielstände ließen sich nicht auflisten: %s", err_text(rc)); return rc; }
  if(b->files.n == 0) { snprintf(err, err_len, "Es gibt nichts zu sichern."); return ENOENT; }

  /* room */
  struct statvfs sv;
  char root[PATH_MAX];
  snprintf(root, sizeof(root), "%s/%s", b->base, SV_DIR);
  /* a drive that was pulled leaves its mount point behind as a folder of the system partition: nothing is made below it (core audit
     01.12.2026, as dump_job.c since 30.11.) */
  if(!ps5tm_path_drive_present(root)) { snprintf(err, err_len, "%s", "Das Laufwerk ist nicht mehr da (abgezogen oder ausgeworfen)."); return ENXIO; }
  rc = mkdir_p(root, 0755);
  if(rc) { snprintf(err, err_len, "Der Zielordner ließ sich nicht anlegen: %s", err_text(rc)); return rc; }
  if(statvfs(root, &sv) != 0) { snprintf(err, err_len, "Der Platz auf dem Ziel ließ sich nicht lesen: %s", err_text(errno)); return errno ? errno : EIO; }
  uint64_t fr = sv.f_frsize ? sv.f_frsize : sv.f_bsize;
  uint64_t avail = (uint64_t)sv.f_bavail * fr;
  if(avail < b->files.bytes + SV_RESERVE) {
    snprintf(err, err_len, "Auf dem Ziel ist nicht genug Platz: nötig %llu MB, frei %llu MB.",
             (unsigned long long)((b->files.bytes + SV_RESERVE) >> 20), (unsigned long long)(avail >> 20));
    return ENOSPC;
  }

  /* the folder, under the mark */
  char stamp[40];
  stamp_name(stamp, sizeof(stamp));
  for(int tries = 0; tries < 20; tries++) {
    if(tries) snprintf(b->dir, sizeof(b->dir), "%s/%s%s%s-%d", root, stamp, tag[0] ? "_" : "", tag, tries + 1);
    else      snprintf(b->dir, sizeof(b->dir), "%s/%s%s%s", root, stamp, tag[0] ? "_" : "", tag);
    if(mkdir(b->dir, 0700) == 0) break;
    if(errno != EEXIST || tries == 19) {
      rc = errno ? errno : EIO;
      snprintf(err, err_len, "Der Ordner der Sicherung ließ sich nicht anlegen: %s", err_text(rc));
      b->dir[0] = 0;
      return rc;
    }
  }
  char mark[PATH_MAX];
  snprintf(mark, sizeof(mark), "%s/" SV_MARK, b->dir);
  int mfd = open(mark, O_WRONLY | O_CREAT | O_EXCL, 0600);
  if(mfd >= 0) close(mfd);

  job_phase(J_COPY, phase, b->files.bytes * 2);
  pthread_mutex_lock(&g_lock);
  g_job.bytes_total = b->files.bytes;
  g_job.files_total = (unsigned)b->files.n;
  g_job.files_done  = 0;
  snprintf(g_job.path, sizeof(g_job.path), "%s", b->dir);
  pthread_mutex_unlock(&g_lock);

  for(size_t i = 0; i < b->files.n && !rc; i++) {
    frec_t *r = &b->files.v[i];
    char src[PATH_MAX], dst[PATH_MAX], dir[PATH_MAX];
    console_path(r->rel, src, sizeof(src));
    if(snprintf(dst, sizeof(dst), "%s/%s", b->dir, r->rel) >= (int)sizeof(dst)) { rc = ENAMETOOLONG; snprintf(err, err_len, "Ein Dateipfad ist zu lang."); break; }
    snprintf(dir, sizeof(dir), "%s", dst);
    char *slash = strrchr(dir, '/');
    if(slash) { *slash = 0; rc = mkdir_p(dir, 0700); }
    if(rc) { snprintf(err, err_len, "Ein Ordner der Sicherung ließ sich nicht anlegen: %s", err_text(rc)); break; }
    job_current(r->rel);
    rc = copy_verified(src, dst, r, NULL, err, err_len);
    if(!rc) job_file_done();
  }

  /* The save databases of a user, the PS4 titles' (/system_data/savedata/<user>/db/user/savedata.db) and the PS5 titles'
     (/system_data/savedata_prospero/<user>/db/user/savedata.db): a snapshot by SQLite's own backup (the console may write to the file), read back and listed like the
     rest. A restore never writes a database back, but takes missing rows of its title from the snapshot (restore step 9), so a copy of the file as it lies could
     miss what SQLite still holds in a journal next to it: until 18.12.2026 the PS4 titles' database was copied that way. */
  for(unsigned k = 0; !rc && b->with_db && k < b->nusers * 2; k++) {
    const unsigned u = k / 2, ps5 = k % 2;
    char src[PATH_MAX], rel[SV_REL_MAX], dst[PATH_MAX], dir[PATH_MAX], e2[400];
    struct stat st;
    const int sn = ps5 ? snprintf(src, sizeof(src), "%s/savedata_prospero/%s/db/user/savedata.db", PS5TM_SYS_DATA, b->users[u])
                       : snprintf(src, sizeof(src), "%s/%s/db/user/savedata.db", PS5TM_SAVE_SYS, b->users[u]);
    if(sn >= (int)sizeof(src) || stat(src, &st) != 0 || !S_ISREG(st.st_mode)) continue;
    snprintf(rel, sizeof(rel), ps5 ? "system/%s/prospero/db/user/savedata.db" : "system/%s/db/user/savedata.db", b->users[u]);
    if(snprintf(dst, sizeof(dst), "%s/%s", b->dir, rel) >= (int)sizeof(dst)) { rc = ENAMETOOLONG; snprintf(err, err_len, "Ein Dateipfad ist zu lang."); break; }
    snprintf(dir, sizeof(dir), "%s", dst);
    char *sl = strrchr(dir, '/');
    if(sl) { *sl = 0; rc = mkdir_p(dir, 0700); }
    if(rc) { snprintf(err, err_len, "Ein Ordner der Sicherung ließ sich nicht anlegen: %s", err_text(rc)); break; }
    job_current(rel);
    if(savedb_backup(src, dst, e2, sizeof(e2)) != 0) {
      if(b->db_optional) {
        PS5TM_WARN("saves_db_left_out", "Spielstände: Die Spielstand-Datenbank ließ sich nicht mitsichern (%.200s); die Sicherung entsteht ohne sie.", e2);
        unlink(dst);
        continue;
      }
      rc = EIO;
      snprintf(err, err_len, "Die Spielstand-Datenbank ließ sich nicht sichern: %s", e2);
      break;
    }
    (void)chmod(dst, 0600);
    const int dfd = open(dst, O_RDONLY);
    struct stat ds;
    uint32_t dcrc = 0;
    uint8_t dsha[32];
    char derr[400];
    if(dfd < 0 || fstat(dfd, &ds) != 0) { rc = errno ? errno : EIO; snprintf(err, err_len, "Die Kopie der Spielstand-Datenbank ließ sich nicht lesen."); if(dfd >= 0) close(dfd); unlink(dst); break; }
    ps5tm_drop_cache(dfd);
    const int dr = ps5tm_digest_fd(dfd, (uint64_t)ds.st_size, &dcrc, dsha, cancel_flag(), NULL, NULL, derr, sizeof(derr));
    const int derrno = errno;   /* close() below must not change what the check left */
    close(dfd);
    if(dr != 0) { rc = derrno == ECANCELED ? ECANCELED : EIO; snprintf(err, err_len, "%s", derr); unlink(dst); break; }
    const int fr = flist_add(&b->files, rel, (uint64_t)ds.st_size);
    if(fr) { rc = fr; snprintf(err, err_len, "Zu viele Dateien."); break; }
    memcpy(b->files.v[b->files.n - 1].sha, dsha, sizeof(dsha));
    b->files.v[b->files.n - 1].crc = dcrc;
  }

  if(rc != ECANCELED) {
    /* A game that started while the files were copied may have written to them. It may also be why the copy failed (the console holds the files of the
       game it starts): then too this is the reason, and an automatic backup comes back after the game instead of being given up (review 30.12.2026). */
    char gid[16];
    if(game_running(gid, sizeof(gid))) {
      rc = EBUSY;
      snprintf(err, err_len, "Währenddessen wurde ein Spiel gestartet (%s). %s", gid,
               !strcmp(b->kind, "undo") ? "Es wurde nichts geändert." : "Es wurde keine Sicherung angelegt.");
    }
  }
  if(!rc) {
    /* the checksum file for a PC, then the manifest */
    char sums[PATH_MAX], serr[400];
    snprintf(sums, sizeof(sums), "%s/" SV_SUMS, b->dir);
    ps5tm_sums_t *s = ps5tm_sums_open(sums, serr, sizeof(serr));
    if(!s) { rc = EIO; snprintf(err, err_len, "%s", serr); }
    else {
      for(size_t i = 0; i < b->files.n; i++) ps5tm_sums_add(s, b->files.v[i].sha, b->files.v[i].rel);
      if(ps5tm_sums_close(s, serr, sizeof(serr)) != 0) { rc = EIO; snprintf(err, err_len, "%s", serr); }
      else (void)chmod(sums, 0600);              /* like everything else in the folder */
    }
  }
  if(!rc) {
    cJSON *names = NULL;
    names_load(&names);
    cJSON *root_j = cJSON_CreateObject();
    cJSON_AddNumberToObject(root_j, "format", 1);
    cJSON_AddStringToObject(root_j, "kind", b->kind);
    cJSON_AddNumberToObject(root_j, "created", (double)time(NULL));
    cJSON_AddStringToObject(root_j, "app", PS5TM_VERSION);
    char cid[128];
    console_id(cid, sizeof(cid));
    cJSON_AddStringToObject(root_j, "console", cid);
    cJSON *users = cJSON_AddArrayToObject(root_j, "users");
    for(unsigned u = 0; u < b->nusers; u++) {
      cJSON *uj = cJSON_CreateObject();
      char nm[64];
      user_name(b->users[u], nm, sizeof(nm));
      cJSON_AddStringToObject(uj, "uid", b->users[u]);
      cJSON_AddStringToObject(uj, "name", nm);
      cJSON_AddItemToArray(users, uj);
    }
    cJSON *titles = cJSON_AddArrayToObject(root_j, "titles");
    for(unsigned i = 0; i < b->nsel; i++) {
      const tsel_t *s = &b->sel[i];
      cJSON *tj = cJSON_CreateObject();
      cJSON_AddStringToObject(tj, "uid", s->uid);
      cJSON_AddStringToObject(tj, "id", s->id);
      cJSON_AddStringToObject(tj, "platform", k_area[s->area].plat);
      char shown[160] = "ProsperoEden";
      if(s->area != SV_PE_AREA) name_shown(names, s->id, shown, sizeof(shown));   /* also a game that is not installed now (22.12.2026) */
      cJSON_AddStringToObject(tj, "name", shown);
      char pre_d[SV_REL_MAX], pre_m[SV_REL_MAX];
      snprintf(pre_d, sizeof(pre_d), "home/%s/%s/%s/", s->uid, k_area[s->area].data, s->id);
      snprintf(pre_m, sizeof(pre_m), "home/%s/%s/%s/", s->uid, k_area[s->area].meta, s->id);
      cJSON *fl = cJSON_AddArrayToObject(tj, "files");
      uint64_t bytes = 0;
      for(size_t k = 0; k < b->files.n; k++) {
        const frec_t *r = &b->files.v[k];
        if(strncmp(r->rel, pre_d, strlen(pre_d)) && strncmp(r->rel, pre_m, strlen(pre_m))) continue;
        char hx[65];
        hex_of(r->sha, hx);
        cJSON *fj = cJSON_CreateObject();
        cJSON_AddStringToObject(fj, "p", r->rel);
        cJSON_AddNumberToObject(fj, "s", (double)r->size);
        cJSON_AddStringToObject(fj, "h", hx);
        cJSON_AddItemToArray(fl, fj);
        bytes += r->size;
      }
      cJSON_AddNumberToObject(tj, "bytes", (double)bytes);
      cJSON_AddItemToArray(titles, tj);
    }
    cJSON *sys = cJSON_AddArrayToObject(root_j, "system");
    for(size_t k = 0; k < b->files.n; k++) {
      const frec_t *r = &b->files.v[k];
      if(strncmp(r->rel, "system/", 7)) continue;
      char hx[65];
      hex_of(r->sha, hx);
      cJSON *fj = cJSON_CreateObject();
      cJSON_AddStringToObject(fj, "p", r->rel);
      cJSON_AddNumberToObject(fj, "s", (double)r->size);
      cJSON_AddStringToObject(fj, "h", hx);
      cJSON_AddItemToArray(sys, fj);
    }
    cJSON_AddNumberToObject(root_j, "files", (double)b->files.n);
    cJSON_AddNumberToObject(root_j, "bytes", (double)b->files.bytes);
    char *txt = cJSON_PrintUnformatted(root_j);
    cJSON_Delete(root_j);
    cJSON_Delete(names);
    if(!txt) { rc = ENOMEM; snprintf(err, err_len, "Kein Speicher."); }
    else {
      char mpath[PATH_MAX], tmp[PATH_MAX];
      snprintf(mpath, sizeof(mpath), "%s/" SV_MANIFEST, b->dir);
      snprintf(tmp, sizeof(tmp), "%s.ps5cc-teil", mpath);
      int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
      size_t len = strlen(txt);
      int ok = fd >= 0;
      for(size_t off = 0; ok && off < len; ) {
        ssize_t w = write(fd, txt + off, len - off);
        if(w < 0 && errno == EINTR) continue;
        if(w <= 0) ok = 0; else off += (size_t)w;
      }
      if(ok && fsync(fd) != 0) ok = 0;
      int eno = errno;
      if(fd >= 0 && close(fd) != 0 && ok) { ok = 0; eno = errno; }
      if(ok && rename(tmp, mpath) != 0) { ok = 0; eno = errno; }
      if(!ok) { unlink(tmp); rc = eno ? eno : EIO; snprintf(err, err_len, "Die Liste der Sicherung ließ sich nicht schreiben: %s", err_text(rc)); }
      free(txt);
    }
  }
  if(!rc && unlink(mark) != 0) { rc = errno ? errno : EIO; snprintf(err, err_len, "Die Sicherung ließ sich nicht abschließen: %s", err_text(rc)); }

  if(rc) { remove_own(b->dir); b->dir[0] = 0; }
  return rc;
}


/* ------------------------------------------------------------- manifests */

static cJSON *
manifest_load(const char *dir) {
  char path[PATH_MAX];
  snprintf(path, sizeof(path), "%s/" SV_MANIFEST, dir);
  FILE *f = fopen(path, "rb");
  if(!f) return NULL;
  char *buf = malloc(SV_MANIFEST_MAX + 1);
  if(!buf) { fclose(f); return NULL; }
  size_t n = fread(buf, 1, SV_MANIFEST_MAX, f);
  int big = !feof(f);
  fclose(f);
  buf[n] = 0;
  cJSON *j = big ? NULL : cJSON_Parse(buf);
  free(buf);
  cJSON *fmt = j ? cJSON_GetObjectItem(j, "format") : NULL;
  if(!cJSON_IsNumber(fmt) || fmt->valueint != 1) { cJSON_Delete(j); return NULL; }
  return j;
}

/* What the list of backups shows of a manifest (no file lists), kept per folder: the page reads up to SV_MAX_BACKUPS of them on every
   load, and a manifest can be megabytes (08.12.2026, the list went from 40 to 100 with the automatic backups). An entry counts while the
   manifest file is the same (inode, size, time); a backup is never changed after it is complete, so a hit is the common case. */
#define SV_SUM_CACHE 128
typedef struct { char path[256]; ino_t ino; off_t size; time_t mtime; uint64_t used; cJSON *sum; } sv_sum_t;
static sv_sum_t        g_sum[SV_SUM_CACHE];
static uint64_t        g_sum_tick;
static pthread_mutex_t g_sum_lock = PTHREAD_MUTEX_INITIALIZER;

static void
sum_copy(cJSON *to, const cJSON *from, const char *key) {
  const cJSON *x = cJSON_GetObjectItem(from, key);
  if(x) cJSON_AddItemToObject(to, key, cJSON_Duplicate(x, 0));
}

/* A new object the caller deletes, or NULL (no manifest, a broken one). */
static cJSON *
backup_summary(const char *dir) {
  char path[PATH_MAX];
  struct stat st;
  snprintf(path, sizeof(path), "%s/" SV_MANIFEST, dir);
  if(stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return NULL;
  const int cacheable = strlen(dir) < sizeof(g_sum[0].path);
  if(cacheable) {
    pthread_mutex_lock(&g_sum_lock);
    for(unsigned i = 0; i < SV_SUM_CACHE; i++) {
      sv_sum_t *c = &g_sum[i];
      if(c->sum && !strcmp(c->path, dir) && c->ino == st.st_ino && c->size == st.st_size && c->mtime == st.st_mtime) {
        c->used = ++g_sum_tick;
        cJSON *r = cJSON_Duplicate(c->sum, 1);
        pthread_mutex_unlock(&g_sum_lock);
        return r;
      }
    }
    pthread_mutex_unlock(&g_sum_lock);
  }
  cJSON *m = manifest_load(dir);
  if(!m) return NULL;
  cJSON *s = cJSON_CreateObject();
  if(!s) { cJSON_Delete(m); return NULL; }
  sum_copy(s, m, "format");
  sum_copy(s, m, "created");
  sum_copy(s, m, "kind");
  sum_copy(s, m, "bytes");
  sum_copy(s, m, "files");
  sum_copy(s, m, "console");
  cJSON *us = cJSON_AddArrayToObject(s, "users"), *ts = cJSON_AddArrayToObject(s, "titles"), *x;
  cJSON_ArrayForEach(x, cJSON_GetObjectItem(m, "users")) {
    cJSON *u = cJSON_CreateObject();
    sum_copy(u, x, "uid");
    sum_copy(u, x, "name");
    cJSON_AddItemToArray(us, u);
  }
  cJSON_ArrayForEach(x, cJSON_GetObjectItem(m, "titles")) {          /* without its "files": that is the big part */
    cJSON *t = cJSON_CreateObject();
    sum_copy(t, x, "uid");
    sum_copy(t, x, "id");
    sum_copy(t, x, "name");
    sum_copy(t, x, "platform");
    sum_copy(t, x, "bytes");
    cJSON_AddItemToArray(ts, t);
  }
  cJSON_Delete(m);
  if(cacheable) {
    cJSON *keep = cJSON_Duplicate(s, 1);
    if(keep) {
      pthread_mutex_lock(&g_sum_lock);
      unsigned slot = 0;
      for(unsigned i = 0; i < SV_SUM_CACHE; i++) {                  /* the same folder, else a free one, else the one unused longest */
        if(g_sum[i].sum && !strcmp(g_sum[i].path, dir)) { slot = i; break; }
        if(!g_sum[i].sum) { if(g_sum[slot].sum) slot = i; continue; }
        if(g_sum[slot].sum && g_sum[i].used < g_sum[slot].used) slot = i;
      }
      sv_sum_t *c = &g_sum[slot];
      cJSON_Delete(c->sum);
      snprintf(c->path, sizeof(c->path), "%s", dir);
      c->ino = st.st_ino;
      c->size = st.st_size;
      c->mtime = st.st_mtime;
      c->used = ++g_sum_tick;
      c->sum = keep;
      pthread_mutex_unlock(&g_sum_lock);
    }
  }
  return s;
}

static int
backup_complete(const char *dir) {
  char mark[PATH_MAX];
  struct stat st;
  snprintf(mark, sizeof(mark), "%s/" SV_MARK, dir);
  return lstat(mark, &st) != 0;
}

/* The drives a backup can go to. */
typedef struct { char mount[40]; char base[48]; char label[40]; uint64_t free_bytes; int gate; } drive_t;   /* gate: drives_enter, else -1 */

static unsigned
drives_get(drive_t *out, unsigned max) {
  ps5tm_sysinfo_t info;
  ps5tm_sysinfo_get(&info);
  unsigned n = 0;
  for(unsigned i = 0; i < info.volume_count && n < max; i++) {
    const char *p = info.volumes[i].path;
#ifndef PS5TM_HOST_TEST
    if(strcmp(p, "/user") && strncmp(p, "/mnt/", 5)) continue;
#endif
    snprintf(out[n].mount, sizeof(out[n].mount), "%s", p);
    snprintf(out[n].base, sizeof(out[n].base), "%s", !strcmp(p, "/user") ? PS5TM_INTERNAL_BASE : p);
    snprintf(out[n].label, sizeof(out[n].label), "%s", info.volumes[i].label);
    out[n].free_bytes = info.volumes[i].free_bytes;
    out[n].gate = -1;
    n++;
  }
  return n;
}

/* The drives as drives_get gives them, each entered through its gate (drivegate.c) for as long as the caller reads them: a drive that is being
   ejected, or has just been, is left out, and an eject that starts meanwhile waits for drives_leave (audit 30.11.2026, D5: the page's lists read
   the sticks beside an eject). */
static unsigned
drives_enter(drive_t *out, unsigned max) {
  drive_t all[16];
  const unsigned n = drives_get(all, max < 16 ? max : 16);
  unsigned k = 0;
  for(unsigned i = 0; i < n; i++) {
    const int g = ps5tm_drive_enter(all[i].base);
    if(g == 0) continue;
    out[k] = all[i];
    out[k].gate = g;
    k++;
  }
  return k;
}

static void
drives_leave(drive_t *dr, unsigned n) {
  for(unsigned i = 0; i < n; i++) ps5tm_drive_leave(dr[i].gate);
}

/* A path the page names, accepted only when it is a backup folder of one of the
   drives the console has right now — compared name by name, never taken apart. */
static int
backup_path_resolve(const char *path, drive_t *drive_out, char *dir_out, size_t dir_len) {
  if(!path || !*path) return -1;
  drive_t dr[16];
  unsigned nd = drives_get(dr, 16);
  for(unsigned d = 0; d < nd; d++)
    for(int r = 0; r < 2; r++) {
      char root[PATH_MAX];
      snprintf(root, sizeof(root), "%s/%s", dr[d].base, k_sv_dirs[r]);
      DIR *dp = opendir(root);
      if(!dp) continue;
      struct dirent *e;
      while((e = readdir(dp)) != NULL) {
        if(e->d_name[0] == '.') continue;
        char full[PATH_MAX];
        if(snprintf(full, sizeof(full), "%s/%s", root, e->d_name) >= (int)sizeof(full)) continue;
        if(strcmp(full, path)) continue;
        struct stat st;
        if(lstat(full, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        snprintf(dir_out, dir_len, "%s", full);
        if(drive_out) *drive_out = dr[d];
        closedir(dp);
        return 0;
      }
      closedir(dp);
    }
  return -1;
}

/* After a restore from the folder of the old name (until 2.15: PS5-Sicherung/Spielstaende) it gets the new one, as the user wished
   (21.12.2026). Is there no folder of the new name on the drive yet, the old one is renamed as a whole; else each backup in it moves
   over, unless a folder of its name is there already (then it stays, and so does the old folder). A rename on the same drive copies
   nothing. Done under the drive's gate: an eject waits. */
static void
sv_old_move(const char *base) {
  char old[PATH_MAX], neu[PATH_MAX];
  if(snprintf(old, sizeof(old), "%s/%s", base, SV_DIR_OLD) >= (int)sizeof(old) ||
     snprintf(neu, sizeof(neu), "%s/%s", base, SV_DIR) >= (int)sizeof(neu)) return;
  const int gate = ps5tm_drive_enter(base);
  if(gate == 0) {                                          /* the drive is being ejected: the folder keeps its old name, the next restore from it tries again */
    PS5TM_INFO("saves_folder_later", "Spielstände: Ordner %s behält vorerst seinen Namen, das Laufwerk wird gerade ausgeworfen.", old);
    return;
  }
  struct stat st;
  int whole = 0;
  if(lstat(neu, &st) != 0 && errno == ENOENT) {
    if(rename(old, neu) == 0) {
      PS5TM_INFO("saves_folder_renamed", "Spielstände: Ordner %s in %s umbenannt.", old, neu);
      whole = 1;
    }
  }
  if(!whole) {
    /* the names first: renaming while readdir walks the folder can skip entries */
    enum { MAXN = 4096 };
    char (*names)[256] = malloc(MAXN * sizeof(*names));
    unsigned n = 0, moved = 0, left = 0;
    int why = 0;                                           /* why the first one stayed */
    DIR *d = names ? opendir(old) : NULL;
    if(d) {
      struct dirent *e;
      while((e = readdir(d)) != NULL && n < MAXN) {
        if(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || strlen(e->d_name) >= sizeof(names[0])) continue;
        snprintf(names[n++], sizeof(names[0]), "%s", e->d_name);
      }
      closedir(d);
    }
    for(unsigned i = 0; i < n; i++) {
      char a[PATH_MAX], b[PATH_MAX];
      int e = 0;
      if(snprintf(a, sizeof(a), "%s/%s", old, names[i]) >= (int)sizeof(a) || snprintf(b, sizeof(b), "%s/%s", neu, names[i]) >= (int)sizeof(b)) e = ENAMETOOLONG;
      else if(lstat(b, &st) == 0) e = EEXIST;
      else if(rename(a, b) != 0) e = errno ? errno : EIO;
      if(e) { if(!left++) why = e; continue; }
      moved++;
    }
    free(names);
    const int gone = n && !left && rmdir(old) == 0;
    if(left)
      PS5TM_WARN("saves_folder_left", "Spielstände: %u Sicherung(en) aus %s nach %s verschoben, %u geblieben (%s).", moved, old, neu, left, strerror(why));
    else if(n && gone)
      PS5TM_INFO("saves_folder_moved", "Spielstände: %u Sicherung(en) aus %s nach %s verschoben, der alte Ordner ist entfernt.", moved, old, neu);
    else if(n)
      PS5TM_INFO("saves_folder_moved", "Spielstände: %u Sicherung(en) aus %s nach %s verschoben, der alte Ordner bleibt.", moved, old, neu);
  }
  /* The job names the backup it took (the history line too): by the name the folder has now, when that backup moved. */
  pthread_mutex_lock(&g_lock);
  const size_t ol = strlen(old);
  if(!strncmp(g_job.path, old, ol) && g_job.path[ol] == '/') {
    char now[sizeof(g_job.path)];
    if(snprintf(now, sizeof(now), "%s%s", neu, g_job.path + ol) < (int)sizeof(now) && lstat(now, &st) == 0) snprintf(g_job.path, sizeof(g_job.path), "%s", now);
  }
  pthread_mutex_unlock(&g_lock);
  ps5tm_drive_leave(gate);
}

static int
hex_eq(const char *a, const char *b) {
  if(!a || !b || strlen(a) != 64 || strlen(b) != 64) return 0;
  for(int i = 0; i < 64; i++)
    if(tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return 0;
  return 1;
}

/* Reads one file of a backup and compares its SHA-256 with the manifest's.
   0 when it matches; else a reason in err. */
static int
check_backup_file(const char *dir, const char *rel, uint64_t size, const char *want_hex,
                  char *err, size_t err_len) {
  char path[PATH_MAX];
  if(snprintf(path, sizeof(path), "%s/%s", dir, rel) >= (int)sizeof(path)) { snprintf(err, err_len, "Pfad zu lang: %s", rel); return -1; }
  int fd = open(path, O_RDONLY);
  if(fd < 0) { snprintf(err, err_len, "%s fehlt in der Sicherung.", rel); return -1; }
  struct stat st;
  if(fstat(fd, &st) != 0 || (uint64_t)st.st_size != size) {
    close(fd);
    snprintf(err, err_len, "%s hat nicht mehr die Größe, die die Sicherung nennt.", rel);
    return -1;
  }
  ps5tm_drop_cache(fd);
  uint8_t sha[32];
  acc_t   acc = { 0 };
  char    derr[400];
  int rc = ps5tm_digest_fd(fd, size, NULL, sha, cancel_flag(), progress_cb, &acc, derr, sizeof(derr));
  close(fd);
  if(rc != 0) { snprintf(err, err_len, "%s", derr); return -1; }
  char hx[65];
  hex_of(sha, hx);
  if(!hex_eq(hx, want_hex)) { snprintf(err, err_len, "%s weicht von der Prüfsumme der Sicherung ab.", rel); return -2; }
  return 0;
}


/* ----------------------------------------------------------- the jobs */

typedef struct job_args_s {
  char     kind[12];
  char     base[64];                 /* backup: where to */
  char     backup[320];              /* verify, restore: which */
  char     uid[9];
  char     id[10];
  char     slot[72];                 /* export: the slot (sdimg_<slot>) */
  int      area;                     /* export: 0 a PS4 save (savedata), 1 a PS5 save (savedata_prospero) */
  char     zipname[140];             /* export: the file name of the ZIP; import: the file to put in */
  char     outdir[128];              /* export: the folder on a drive the ZIP is written to ("" = the export folder of the console) */
  char     srcdir[128];              /* import: the folder on a drive the ZIP is read from ("" = the inbox; a ZIP from a drive is never deleted) */
  char     slots[16][72];            /* export: the slots to read out, one ZIP each (all of a title, or the one named) */
  unsigned nslots;
  char     stamp[24];                /* export: the time in the names of the ZIPs of this run (the same for all) */
  char     zipv[16][140];            /* import: the files to put in, one after the other (the slots of one title) */
  unsigned nzips;
  tsel_t  *sel;
  unsigned nsel;
  char   (*users)[9];
  unsigned nusers;
  int      keep;                     /* auto: how many automatic backups of the title stay on the drive (0: all) */
  char     auto_id[10];              /* auto: the title the backup is for (the game that ended) */
  void    *auto_prev;                /* auto: its saves as they were before the game (an sa_title_t): queued again when a game starts meanwhile */
  struct job_args_s **series;        /* a series: one job per title, run one after the other by series_main (restore, export; 22.12.2026) */
  unsigned nseries;
  void  *(*series_fn)(void *);
} job_args_t;

static void
args_free(job_args_t *a) {
  for(unsigned i = 0; i < a->nseries; i++)
    if(a->series[i]) args_free(a->series[i]);
  free(a->series);
  free(a->sel);
  free(a->users);
  free(a->auto_prev);
  free(a);
}

static void *backup_main(void *arg);
static void *export_main(void *arg);
static void *verify_main(void *arg);
static void *restore_main(void *arg);
static void *delete_main(void *arg);

/* The thread: the job itself, then one line in the history (jobhist.c). */
typedef struct { void *(*fn)(void *); job_args_t *a; unsigned gen; } sv_run_t;

static void *
sv_thread(void *arg) {
  sv_run_t r = *(sv_run_t *)arg;
  free(arg);
  void *res = r.fn(r.a);
  pthread_mutex_lock(&g_lock);
  __typeof__(g_fin[0]) *f = &g_fin[r.gen % SV_FIN_SLOTS];
  const int st = f->gen == r.gen ? f->st : 0;              /* this job's own record, never another's */
  char kind[24], detail[340], error[640];
  snprintf(kind, sizeof(kind), "%s", f->kind);
  snprintf(detail, sizeof(detail), "%s", f->detail);
  snprintf(error, sizeof(error), "%s", f->error);
  const uint64_t bytes = f->bytes, dur = f->dur;
  if(f->gen == r.gen) f->st = 0;                           /* heard of: a job that ends without a state (none does) writes nothing */
  pthread_mutex_unlock(&g_lock);
  if(st == J_DONE || st == J_FAILED || st == J_CANCELLED)
    ps5tm_hist_add(kind, "Spielstände", detail, st == J_DONE ? "done" : st == J_FAILED ? "failed" : "cancelled", error, bytes, dur);
  return res;
}

static int
job_launch(void *(*fn)(void *), job_args_t *a, const char *kind, char *err, size_t err_len) {
  pthread_mutex_lock(&g_lock);
  if(job_active_locked()) {
    pthread_mutex_unlock(&g_lock);
    snprintf(err, err_len, "Es läuft schon ein Vorgang mit den Spielständen.");
    args_free(a);
    return 409;
  }
  memset(&g_job, 0, sizeof(g_job));
  const unsigned gen = ++g_job_gen;
  g_job.state = J_SCAN;
  snprintf(g_job.kind, sizeof(g_job.kind), "%s", kind);
  snprintf(g_job.phase, sizeof(g_job.phase), "Vorbereiten");
  g_job.started_ms = ps5tm_mono_ms();
  __atomic_store_n(&g_cancel, 0, __ATOMIC_RELEASE);          /* under the lock, like the cancel below */
  __atomic_store_n(&g_nocancel, 0, __ATOMIC_RELEASE);
  pthread_mutex_unlock(&g_lock);

  /* The question before the call and this claim are not one step: a job of another kind (a split, an installation, a
     copy) may have started on the way. The others ask for this one before they claim their own, so of two that meet at
     least one gives way. No lock of this file is held while asking. */
  if(other_job_active(err, err_len)) {
    pthread_mutex_lock(&g_lock);
    memset(&g_job, 0, sizeof(g_job));                      /* idle again */
    pthread_mutex_unlock(&g_lock);
    args_free(a);
    return 409;
  }

  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_attr_setstacksize(&attr, 512 * 1024);   /* bk_write/restore_main hold ~30 KB of path buffers: not the small default stack */
  pthread_t t;
  sv_run_t *run = malloc(sizeof(*run));
  int rc = -1;
  if(run) {
    run->fn = fn;
    run->a = a;
    run->gen = gen;
    rc = pthread_create(&t, &attr, sv_thread, run);
    if(rc != 0) free(run);
  }
  pthread_attr_destroy(&attr);
  if(rc != 0) {
    pthread_mutex_lock(&g_lock);
    g_job.state = J_IDLE;
    pthread_mutex_unlock(&g_lock);
    snprintf(err, err_len, "Der Vorgang ließ sich nicht starten.");
    args_free(a);
    return 503;
  }
  return 200;
}

/* ---- backup */

static void *
backup_main(void *arg) {
  job_args_t *a = arg;
  ps5tm_powerguard_hold();

  bk_t b;
  memset(&b, 0, sizeof(b));
  snprintf(b.base, sizeof(b.base), "%s", a->base);
  snprintf(b.kind, sizeof(b.kind), "backup");
  b.sel = a->sel; b.nsel = a->nsel;
  b.users = a->users; b.nusers = a->nusers;
  b.with_db = 1;

  PS5TM_INFO("saves_backup_start", "Spielstände: Sicherung von %u Titeln beginnt.", b.nsel);
  char err[640];
  int rc = bk_write(&b, "", "Spielstände kopieren und prüfen", err, sizeof(err));
  if(rc == 0) {
    pthread_mutex_lock(&g_lock);
    g_job.ok_files = (unsigned)b.files.n;
    snprintf(g_job.path, sizeof(g_job.path), "%s", b.dir);
    pthread_mutex_unlock(&g_lock);
    PS5TM_INFO("saves_backup_done", "Spielstände: Sicherung fertig, %zu Dateien (%llu MB) geschrieben, zurückgelesen und geprüft.",
               b.files.n, (unsigned long long)(b.files.bytes >> 20));
    job_state(J_DONE);
  } else if(rc == ECANCELED) {
    PS5TM_INFO("saves_backup_cancelled", "Spielstände: Sicherung abgebrochen, das Angefangene ist entfernt.");
    job_state(J_CANCELLED);
  } else {
    /* the page gets the reason, which names a file; the log gets none: it is copied into the kernel's
       message buffer, and a save file may be called anything, "SetControllerFocus(0x7)" among it */
    PS5TM_WARN("saves_backup_failed", "Spielstände: Sicherung fehlgeschlagen (Fehler %d).", rc);
    job_fail("%s", err);
  }
  free(b.files.v);
  ps5tm_powerguard_release();
  args_free(a);
  return NULL;
}

/* ---- verify */

static void *
verify_main(void *arg) {
  job_args_t *a = arg;
  ps5tm_powerguard_hold();
  char dir[PATH_MAX];
  drive_t dr;
  cJSON *m = NULL;
  if(backup_path_resolve(a->backup, &dr, dir, sizeof(dir)) != 0 || !backup_complete(dir) || !(m = manifest_load(dir))) {
    job_fail("Diese Sicherung ist nicht (mehr) da oder nicht fertig.");
    goto out;
  }
  /* what is to be read */
  flist_t fl = { 0 };
  cJSON *t, *f;
  cJSON_ArrayForEach(t, cJSON_GetObjectItem(m, "titles"))
    cJSON_ArrayForEach(f, cJSON_GetObjectItem(t, "files")) {
      cJSON *p = cJSON_GetObjectItem(f, "p"), *s = cJSON_GetObjectItem(f, "s");
      uint64_t fsz;
      if(cJSON_IsString(p) && json_size(s, &fsz) == 0 && flist_add(&fl, p->valuestring, fsz)) break;
    }
  cJSON_ArrayForEach(f, cJSON_GetObjectItem(m, "system")) {
    cJSON *p = cJSON_GetObjectItem(f, "p"), *s = cJSON_GetObjectItem(f, "s");
    uint64_t fsz;
    if(cJSON_IsString(p) && json_size(s, &fsz) == 0 && flist_add(&fl, p->valuestring, fsz)) break;
  }
  size_t listed = fl.n;
  cJSON *head_count = cJSON_GetObjectItem(m, "files");
  if(listed == 0) {
    free(fl.v);
    job_fail("Die Sicherung enthält keine Dateien.");
    goto out;
  }
  if(cJSON_IsNumber(head_count) && head_count->valuedouble != (double)listed) {
    free(fl.v);
    job_fail("Die Liste der Sicherung stimmt nicht: Sie nennt %zu Dateien, in ihrem Kopf stehen %.0f.", listed, head_count->valuedouble);
    goto out;
  }
  pthread_mutex_lock(&g_lock);
  g_job.files_total = (unsigned)listed;
  g_job.bytes_total = fl.bytes;
  snprintf(g_job.path, sizeof(g_job.path), "%s", dir);
  pthread_mutex_unlock(&g_lock);
  job_phase(J_VERIFY, "Sicherung prüfen", fl.bytes);
  free(fl.v);

  unsigned ok = 0, bad = 0;
  char first[640] = {0};
  cJSON_ArrayForEach(t, cJSON_GetObjectItem(m, "titles"))
    cJSON_ArrayForEach(f, cJSON_GetObjectItem(t, "files")) {
      if(cancelled()) break;
      cJSON *p = cJSON_GetObjectItem(f, "p"), *s = cJSON_GetObjectItem(f, "s"), *h = cJSON_GetObjectItem(f, "h");
      char u[9], id[10];
      uint64_t fsz = 0;
      if(!cJSON_IsString(p) || json_size(s, &fsz) != 0 || !cJSON_IsString(h) || rel_check(p->valuestring, u, id, NULL, NULL) != 0) {
        bad++;
        if(!first[0]) snprintf(first, sizeof(first), "Die Liste der Sicherung enthält einen unzulässigen Eintrag.");
        continue;
      }
      job_current(p->valuestring);
      char err[640];
      if(check_backup_file(dir, p->valuestring, fsz, h->valuestring, err, sizeof(err)) == 0) ok++;
      else { bad++; if(!first[0]) snprintf(first, sizeof(first), "%s", err); }
      job_file_done();
    }
  cJSON_ArrayForEach(f, cJSON_GetObjectItem(m, "system")) {
    if(cancelled()) break;
    cJSON *p = cJSON_GetObjectItem(f, "p"), *s = cJSON_GetObjectItem(f, "s"), *h = cJSON_GetObjectItem(f, "h");
    char u[9], id[10];
    uint64_t fsz = 0;
    if(!cJSON_IsString(p) || json_size(s, &fsz) != 0 || !cJSON_IsString(h) || rel_check(p->valuestring, u, id, NULL, NULL) != 0) {
      bad++;
      if(!first[0]) snprintf(first, sizeof(first), "Die Liste der Sicherung enthält einen unzulässigen Eintrag.");
      continue;
    }
    job_current(p->valuestring);
    char err[640];
    if(check_backup_file(dir, p->valuestring, fsz, h->valuestring, err, sizeof(err)) == 0) ok++;
    else { bad++; if(!first[0]) snprintf(first, sizeof(first), "%s", err); }
    job_file_done();
  }
  pthread_mutex_lock(&g_lock);
  g_job.ok_files  = ok;
  g_job.bad_files = bad;
  pthread_mutex_unlock(&g_lock);
  if(cancelled()) {
    job_state(J_CANCELLED);
  } else if(bad) {
    PS5TM_WARN("saves_verify_bad", "Spielstände: Prüfung einer Sicherung: %u von %u Dateien weichen ab.", bad, ok + bad);
    job_fail("%u von %u Dateien weichen ab oder fehlen. Erste: %s", bad, ok + bad, first);
  } else {
    PS5TM_INFO("saves_verify_ok", "Spielstände: Prüfung einer Sicherung: alle %u Dateien stimmen.", ok);
    job_state(J_DONE);
  }
out:
  cJSON_Delete(m);
  ps5tm_powerguard_release();
  args_free(a);
  return NULL;
}

/* ---- restore */

typedef struct { char rel[SV_REL_MAX]; uint64_t size; char hex[65]; } mfile_t;

#ifdef PS5TM_HOST_TEST
/* The tests look at the job where it changes character: "renaming" and "verifying". */
void (*ps5tm_saves_phase_hook)(const char *phase);
#define PHASE(p) do { if(ps5tm_saves_phase_hook) ps5tm_saves_phase_hook(p); } while(0)
#else
#define PHASE(p) ((void)0)
#endif

static int
cmp_mfile_rel(const void *x, const void *y) {
  return strcmp((*(const mfile_t *const *)x)->rel, (*(const mfile_t *const *)y)->rel);
}

/* The same name twice in one title's list: two staged files would share a temporary name. */
static int
has_duplicate(const mfile_t *f, size_t n) {
  if(n < 2) return 0;
  const mfile_t **idx = malloc(n * sizeof(*idx));
  if(!idx) return 1;                                  /* cannot tell: refuse */
  for(size_t i = 0; i < n; i++) idx[i] = &f[i];
  qsort(idx, n, sizeof(*idx), cmp_mfile_rel);
  int dup = 0;
  for(size_t i = 1; i < n && !dup; i++) dup = !strcmp(idx[i - 1]->rel, idx[i]->rel);
  free(idx);
  return dup;
}

/* At least one regular file below a title's folders in one area? An empty folder — what a restore that
   failed at its first file leaves behind — is no state to save. */
static int
title_has_files(const char *uid, int area, const char *id) {
  char data[PATH_MAX], meta[PATH_MAX], rd[SV_REL_MAX], rm[SV_REL_MAX];
  title_dirs(uid, area, id, data, sizeof(data), meta, sizeof(meta));
  snprintf(rd, sizeof(rd), "x");
  snprintf(rm, sizeof(rm), "x");
  flist_t l = { 0 };
  add_tree(&l, data, rd);
  if(l.n == 0) add_tree(&l, meta, rm);
  int has = l.n > 0 || l.err;                         /* a folder that cannot be listed is not "empty" */
  free(l.v);
  return has;
}

/* Free room on the volume the console's saves are on; UINT64_MAX when that cannot be asked. */
static uint64_t
console_free(void) {
#ifdef PS5TM_HOST_TEST
  const char *e = getenv("PS5TM_SV_FREE");
  if(e && *e) return strtoull(e, NULL, 10);
#endif
  struct statvfs sv;
  if(statvfs(PS5TM_SAVE_HOME, &sv) != 0) return UINT64_MAX;
  uint64_t fr = sv.f_frsize ? sv.f_frsize : sv.f_bsize;
  return (uint64_t)sv.f_bavail * fr;
}

/* Leftovers of ours below a folder, from a run that was stopped by a power cut. */
static void
sweep_tmp(char *path, size_t len, int depth) {
  if(depth > SV_MAX_DEPTH + 2) return;
  DIR *d = opendir(path);
  if(!d) return;
  size_t sl = strlen(SV_NEW_SUFFIX);
  struct dirent *e;
  while((e = readdir(d)) != NULL) {
    if(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    size_t n = strlen(e->d_name);
    if(len + 1 + n >= PATH_MAX) continue;
    path[len] = '/';
    memcpy(path + len + 1, e->d_name, n + 1);
    struct stat st;
    if(lstat(path, &st) == 0) {
      if(S_ISDIR(st.st_mode)) sweep_tmp(path, len + 1 + n, depth + 1);
      else if(S_ISREG(st.st_mode) && n > sl && !strcmp(e->d_name + n - sl, SV_NEW_SUFFIX)) unlink(path);
    }
    path[len] = 0;
  }
  closedir(d);
}

/* The files written next to the old ones, taken away again: the first `n` of the list. */
static void
unstage(const mfile_t *f, size_t n) {
  for(size_t i = 0; i < n; i++) {
    char dest[PATH_MAX], tmp[PATH_MAX];
    console_path(f[i].rel, dest, sizeof(dest));
    if(snprintf(tmp, sizeof(tmp), "%s" SV_NEW_SUFFIX, dest) < (int)sizeof(tmp)) unlink(tmp);
  }
}

/* Folders this job made (they were not there before) and nothing came to be in: taken away again, so
   that the title is not left with empty folders that look like a state. rmdir refuses a folder with content. */
static void
drop_new_dirs(const char *uid, const char *id, unsigned areas, const int had[SV_AREAS][2]) {
  for(int ar = 0; ar < SV_AREAS; ar++) {
    if(!(areas & (1u << ar))) continue;
    char data[PATH_MAX], meta[PATH_MAX];
    title_dirs(uid, ar, id, data, sizeof(data), meta, sizeof(meta));
    if(!had[ar][0]) rmdir(data);
    if(!had[ar][1]) rmdir(meta);
  }
}

/* ---- the console's save database of a title (18.12.2026). "Löschen" removed the folders and left the rows: at the title's next start the console
   then took the save for damaged and said so ("Deine gespeicherten Daten wurden aufgrund einer Beschädigung entfernt", seen 18.12.2026 after the
   files of a save had gone). The rows go with the folders now, and a restore gives a title that has no rows its rows back from the backup's
   snapshot of the database (the undo copy of a delete has one since then). */
#define SV_DB_BACKUP    PS5TM_DATA_DIR "/savexport/db-backup"   /* the copies of the database before a change (housekeeping: the newest 10 of a user) */

/* the database of an area (0 PS4 titles, 1 PS5 titles) on the console, and its snapshot in a backup (bk_collect, bk_write) */
static int
db_path_of(const char *uid, int area, char *out, size_t n) {
  if(area == 0) return snprintf(out, n, "%s/%s/db/user/savedata.db", PS5TM_SAVE_SYS, uid) < (int)n ? 0 : -1;
  if(area == 1) return snprintf(out, n, "%s/savedata_prospero/%s/db/user/savedata.db", PS5TM_SYS_DATA, uid) < (int)n ? 0 : -1;
  return -1;
}

/* its name inside a backup */
static int
db_snapshot_rel(const char *uid, int area, char *out, size_t n) {
  if(area == 0) return snprintf(out, n, "system/%s/db/user/savedata.db", uid) < (int)n ? 0 : -1;
  if(area == 1) return snprintf(out, n, "system/%s/prospero/db/user/savedata.db", uid) < (int)n ? 0 : -1;
  return -1;
}

typedef struct { char data[PATH_MAX]; } slot_dir_t;

/* a slot is on the console when its image is: <title folder>/sdimg_<slot> */
static int slot_is_system_copy(const char *slot);

static int
slot_present(const char *dir_name, void *ctx) {
  const slot_dir_t *s = ctx;
  char p[PATH_MAX];
  struct stat st;
  if(!dir_name[0] || strchr(dir_name, '/') || snprintf(p, sizeof(p), "%s/sdimg_%s", s->data, dir_name) >= (int)sizeof(p)) return 0;
  return lstat(p, &st) == 0 && S_ISREG(st.st_mode);
}

/* A slot whose image is surely not there: its name is free (ENOENT). Not the same as !slot_present: a folder that cannot be read now (an I/O error,
   no right) says nothing, and its rows stay. */
static int
slot_missing(const char *dir_name, void *ctx) {
  const slot_dir_t *s = ctx;
  char p[PATH_MAX];
  struct stat st;
  if(!dir_name[0] || strchr(dir_name, '/') || snprintf(p, sizeof(p), "%s/sdimg_%s", s->data, dir_name) >= (int)sizeof(p)) return 0;
  if(lstat(p, &st) == 0) return 0;
  return errno == ENOENT || errno == ENOTDIR;
}

/* the slots whose images a restore removed (step 7b), or put back */
typedef struct {
  char   (*v)[64];
  size_t   n, cap;
  unsigned dropped;         /* names that did not fit, or no memory: what is done by this list is not done for them, and that is said */
} slot_list_t;

static void
slot_list_add(slot_list_t *l, const char *name) {
  if(strlen(name) >= sizeof(l->v[0])) { l->dropped++; return; }
  if(l->n == l->cap) {
    const size_t nc = l->cap ? l->cap * 2 : 16;
    char (*g)[64] = realloc(l->v, nc * sizeof(*g));
    if(!g) { l->dropped++; return; }
    l->v = g;
    l->cap = nc;
  }
  snprintf(l->v[l->n++], sizeof(l->v[0]), "%s", name);
}

static int
slot_listed(const char *dir_name, void *ctx) {
  const slot_list_t *l = ctx;
  for(size_t i = 0; i < l->n; i++)
    if(!strcmp(l->v[i], dir_name)) return 1;
  return 0;
}

typedef struct {
  /* every row of the title / rows of removed slots that are still gone / rows of slots whose image is not there / missing rows from snap (and the
     rows of the slots in put made the snapshot's) */
  enum { DB_DEL_ALL, DB_DEL_GONE, DB_DEL_MISSING, DB_ADD } mode;
  const char        *id;
  const char        *snap;
  slot_dir_t         slots;
  const slot_list_t *gone;
  const slot_list_t *put;
  int                renewed;      /* out, DB_ADD: rows that were there and are the snapshot's now */
} db_change_t;

/* a slot this restore removed and whose image is still not there */
static int
slot_gone(const char *dir_name, void *ctx) {
  const db_change_t *c = ctx;
  for(size_t i = 0; i < c->gone->n; i++)
    if(!strcmp(c->gone->v[i], dir_name)) return !slot_present(dir_name, (void *)&c->slots);
  return 0;
}

static int
db_change_run(const char *dbp, db_change_t *c, int *n, char *err, size_t el) {
  if(c->mode == DB_DEL_ALL)  return savedb_delete_title(dbp, c->id, n, err, el);
  if(c->mode == DB_DEL_GONE) return savedb_delete_rows(dbp, c->id, slot_gone, (void *)c, n, err, el);
  if(c->mode == DB_DEL_MISSING) return savedb_delete_rows(dbp, c->id, slot_missing, (void *)&c->slots, n, err, el);
  int added = 0, renewed = 0;
  const int rc = savedb_take_rows(dbp, c->snap, c->id, slot_present, (void *)&c->slots, c->put ? slot_listed : NULL, (void *)c->put, &added, &renewed, err, el);
  *n = added;
  c->renewed = renewed;
  return rc;
}

/* One change of the rows of a title: the check and a copy of the database first, the change, the check again, and the copy put back when that
   one names a fault. The copy goes when all went well. 0 done (*n rows), -1 nothing changed or put back (note says why, in words for the page),
   -2 the database was at fault after the change and could not be put back (note is then the whole message, with the place of the copy: the callers
   show it as it is, not as the reason of a harmless leftover).

   Since 19.12.2026: a database that is at fault already is not changed (the change was blamed for it, and taken back, at every try); and a
   check that could not run - the console held the database - is no fault: the change SQLite has committed stays, and no copy is laid over what the
   console may have written since the copy was made. */
static int
db_rows_change(const char *dbp, const char *uid, db_change_t *c, int *n, char *note, size_t nl) {
  char copy[PATH_MAX] = "", e2[400] = "";
  struct stat st;
  *n = 0;
  c->renewed = 0;
  note[0] = 0;
  const int existed = stat(dbp, &st) == 0;
  if(c->mode != DB_ADD && !existed) return 0;                     /* no database: no row to remove */
  if(existed && savedb_check(dbp, e2, sizeof(e2)) == SAVEDB_BAD) {
    snprintf(note, nl, "Die Spielstand-Datenbank ist schon vorher nicht in Ordnung (%.200s), deshalb wurde sie nicht geändert.", e2);
    return -1;
  }
  if(existed) {
    int ok = mkdir_p(SV_DB_BACKUP, 0700) == 0;
    char stamp[24] = "00000000-000000";                             /* named like the import's copies: savedata-<user>-<UTC time>-… */
    const time_t now = time(NULL);
    struct tm tmv;
    memset(&tmv, 0, sizeof(tmv));
    if(gmtime_r(&now, &tmv)) strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tmv);
    for(unsigned k = 0; ok && k < 20; k++) {
      if(snprintf(copy, sizeof(copy), SV_DB_BACKUP "/savedata-%s-%s-%s-%s-%u.db", uid, stamp,
                  c->mode == DB_DEL_ALL || c->mode == DB_DEL_MISSING ? "loeschen" : "zurueck", c->id, k)
         >= (int)sizeof(copy)) { ok = 0; break; }
      if(stat(copy, &st) != 0) break;
      if(k == 19) ok = 0;
    }
    if(!ok || savedb_backup(dbp, copy, e2, sizeof(e2)) != 0) {
      snprintf(note, nl, "Die Spielstand-Datenbank ließ sich vorher nicht sichern, deshalb wurde sie nicht geändert.%s%.300s", e2[0] ? " " : "", e2);
      return -1;
    }
  }
  if(db_change_run(dbp, c, n, e2, sizeof(e2)) != 0) {            /* SQLite rolled back: the file is as it was */
    snprintf(note, nl, "%.400s", e2);
    if(copy[0]) unlink(copy);
    *n = 0;
    c->renewed = 0;
    return -1;
  }
#ifdef SV_TEST_AFTER_CHANGE
  { void SV_TEST_AFTER_CHANGE(const char *); SV_TEST_AFTER_CHANGE(dbp); }   /* the host test takes the database away here, as the console may */
#endif
  int after = *n || c->renewed ? savedb_check(dbp, e2, sizeof(e2)) : 0;
  if(after == SAVEDB_UNKNOWN) { usleep(500 * 1000); after = savedb_check(dbp, e2, sizeof(e2)); }     /* once more: the console is seldom at it for long */
  if(after == SAVEDB_UNKNOWN) {
    PS5TM_WARN("saves_db_unchecked", "Spielstände: Die Spielstand-Datenbank ließ sich nach der Änderung für %s nicht prüfen (%.200s). Die Änderung bleibt; "
               "die Kopie von vorher liegt unter %.200s.", c->id, e2, copy[0] ? copy : "(keine)");
    return 0;
  }
  if(after != 0) {
    char e3[400];
    int rc = -1;
    if(copy[0] && savedb_put_back(dbp, copy, e3, sizeof(e3)) == 0) {
      snprintf(note, nl, "Die Spielstand-Datenbank war danach nicht in Ordnung (%.200s) und ist wieder wie vorher.", e2);
      unlink(copy);
    } else if(copy[0]) {
      snprintf(note, nl, "Die Spielstand-Datenbank war danach nicht in Ordnung (%.150s) und ließ sich nicht zurücksetzen (%.150s). Die Kopie liegt unter %.200s.", e2, e3, copy);
      PS5TM_ERROR("saves_db_not_restored", "Spielstände: %s", note);
      rc = -2;
    } else {
      snprintf(note, nl, "Die neu angelegte Spielstand-Datenbank war nicht in Ordnung (%.200s) und wurde wieder entfernt.", e2);
      unlink(dbp);
    }
    *n = 0;
    c->renewed = 0;
    return rc;
  }
  if(copy[0]) unlink(copy);
  return 0;
}

/* Cuts s to at most max bytes without leaving half a UTF-8 character at its end (a "%.250s" in the middle of an umlaut made the page show a
   broken sign, and the full-screen app drop the line). */
static void
utf8_cut(char *s, size_t max) {
  size_t n = strlen(s);
  if(n <= max) return;
  n = max;
  while(n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) n--;       /* s[n] is the first byte that goes: not a continuation byte */
  s[n] = 0;
}

/* " · " between two notes: both are looked up on their own (the page and the full-screen app split there). own: the note is about the
   title that runs; in a series it then begins with "[<title>] " (22.12.2026: of three games nobody knew which one a note meant), and
   both pages put the game's name there. */
static void
note_add(const char *text, int own) {
  static const char more[] = "Weitere Hinweise stehen im Protokoll.";
  int dropped = 0;
  char tag[16] = "";
  pthread_mutex_lock(&g_lock);
  if(own && g_job.parts > 1 && g_job.part_id[0]) snprintf(tag, sizeof(tag), "[%s] ", g_job.part_id);
  const size_t on = strlen(g_job.note), sep = on ? strlen(" · ") : 0;
  /* Whole or not at all: a series keeps the notes of all its titles, and after a handful of them the field was full - the next ones
     were cut in the middle of a sentence or left out without a word, a warning among them (review 22.12.2026). What does not fit is
     said once, and the note itself goes to the log. Room for that last sentence is kept free. */
  if(g_job.note_full) dropped = 1;
  else if(on + sep + strlen(tag) + strlen(text) + strlen(" · ") + sizeof(more) <= sizeof(g_job.note))
    snprintf(g_job.note + on, sizeof(g_job.note) - on, "%s%s%s", on ? " · " : "", tag, text);
  else {
    snprintf(g_job.note + on, sizeof(g_job.note) - on, "%s%s", on ? " · " : "", more);
    g_job.note_full = 1;
    dropped = 1;
  }
  pthread_mutex_unlock(&g_lock);
  if(dropped) PS5TM_INFO("saves_note_more", "Spielstände: Hinweis, der nicht mehr in die Meldung passte: %s%s", tag, text);
}

static void
job_note_add(const char *text) {
  note_add(text, 1);
}

/* The rows of a title's saves whose image is no longer on the console go: after a delete that left a rest, and after the file manager deleted
   something in the title's folder (19.12.2026). Left standing, the console says at the game's next start that data was removed
   because it was damaged. Nothing while that very game runs (it may be making a save: the row first, then the image). 0 and *rows, or -1 with
   the reason in note. */
static int
rows_follow_title(const char *uid, int area, const char *id, int *rows, char *note, size_t nl) {
  char dbp[PATH_MAX], meta[PATH_MAX], home[PATH_MAX], gid[16];
  struct stat st;
  db_change_t c;
  *rows = 0;
  note[0] = 0;
  memset(&c, 0, sizeof(c));
  c.mode = DB_DEL_MISSING;
  c.id = id;
  if(area < 0 || area > 1 || !uid_ok(uid) || !tid_ok(id)) return 0;
  title_dirs(uid, area, id, c.slots.data, sizeof(c.slots.data), meta, sizeof(meta));
  /* the user's folder must be there: with the whole of it out of reach every image would count as gone */
  if(snprintf(home, sizeof(home), "%s/%s", PS5TM_SAVE_HOME, uid) >= (int)sizeof(home) || stat(home, &st) != 0 || !S_ISDIR(st.st_mode)) return 0;
  if(db_path_of(uid, area, dbp, sizeof(dbp)) != 0 || stat(dbp, &st) != 0) return 0;
  if(game_running(gid, sizeof(gid)) && !strcmp(gid, id)) {
    snprintf(note, nl, "Das Spiel läuft gerade.");
    return -1;
  }
  return db_rows_change(dbp, uid, &c, rows, note, nl);
}

/* path = /user/home/<user>/savedata[_prospero]/<title>[/...]: 1 with the user, the area (0 PS4, 1 PS5) and the title; else 0 */
static int
save_path_parts(const char *path, char uid[9], int *area, char id[10]) {
  const size_t hl = strlen(PS5TM_SAVE_HOME);
  if(!path || strncmp(path, PS5TM_SAVE_HOME, hl) || path[hl] != '/') return 0;
  const char *p = path + hl + 1;
  if(strlen(p) < 9 || p[8] != '/') return 0;
  memcpy(uid, p, 8);
  uid[8] = 0;
  p += 9;
  for(int ar = 0; ar < 2; ar++) {
    const size_t al = strlen(k_area[ar].data);
    if(strncmp(p, k_area[ar].data, al) || p[al] != '/') continue;
    const char *t = p + al + 1;
    if(strlen(t) < 9 || (t[9] && t[9] != '/')) return 0;
    memcpy(id, t, 9);
    id[9] = 0;
    if(!uid_ok(uid) || !tid_ok(id)) return 0;
    *area = ar;
    return 1;
  }
  return 0;
}

int
ps5tm_saves_title_of(const char *path, char *key, size_t n) {
  char uid[9], id[10];
  int ar = 0;
  if(!save_path_parts(path, uid, &ar, id)) return 0;
  if(key && n) snprintf(key, n, "%s/%d/%s", uid, ar, id);
  return 1;
}

int
ps5tm_saves_rows_follow(const char *path, char *note, size_t nl) {
  char uid[9], id[10], why[800];
  int ar = 0;
  if(note && nl) note[0] = 0;
  if(!save_path_parts(path, uid, &ar, id)) return 0;
  {
    int rows = 0;
    int cr;
    /* Not beside a job of the tab "Spielstände": a restore stages an image under another name before it gets its own, and its row would go here
       as "file gone"; the job brings the list in line itself (second review of 19.12.2026). */
    if(ps5tm_saves_busy()) {
      snprintf(why, sizeof(why), "Im Reiter Spielstände läuft gerade ein Auftrag.");
      cr = -1;
    } else cr = rows_follow_title(uid, ar, id, &rows, why, sizeof(why));
    if(cr == -2) {
      if(note && nl) snprintf(note, nl, "%s", why);
      return -1;
    }
    if(cr != 0) {
      PS5TM_WARN("saves_rows_kept", "Spielstände: Einträge von %s in der Spielstand-Datenbank blieben stehen: %s", id, why);
      utf8_cut(why, 250);
      if(note && nl)
        snprintf(note, nl, "Im Ordner der Spielstände von %s fehlen jetzt Dateien, aber ihr Eintrag in der Liste der Konsole blieb stehen: %.250s Beim nächsten "
                 "Start des Spiels meldet die Konsole deshalb vermutlich, Daten seien wegen einer Beschädigung entfernt worden; das ist harmlos.", id, why);
      return -1;
    }
    if(rows) PS5TM_INFO("saves_rows_followed", "Spielstände: %d Eintrag/Einträge von %s aus der Spielstand-Datenbank genommen, weil ihre Dateien nicht mehr da sind.", rows, id);
    return rows;
  }
  return 0;
}

static void *
restore_main(void *arg) {
  job_args_t *a = arg;
  ps5tm_powerguard_hold();
  char dir[PATH_MAX], err[640] = {0};
  drive_t dr;
  cJSON *m = NULL;
  mfile_t *files = NULL;
  size_t nfiles = 0, cap = 0, staged = 0;
  bk_t undo;
  memset(&undo, 0, sizeof(undo));
  unsigned areas = 0;                    /* bit 0: savedata (PS4), bit 1: savedata_prospero (PS5), bit 2: the emulator's */
  slot_list_t gone[2];                   /* PS4, PS5: the slots whose images step 7b removed */
  memset(gone, 0, sizeof(gone));
  int had[SV_AREAS][2] = { { 0, 0 }, { 0, 0 }, { 0, 0 } };/* [area][data, meta]: that folder was there before the job */

  if(backup_path_resolve(a->backup, &dr, dir, sizeof(dir)) != 0 || !backup_complete(dir) || !(m = manifest_load(dir))) {
    job_fail("Diese Sicherung ist nicht (mehr) da oder nicht fertig.");
    goto out;
  }

  /* 1: the title's files in the manifest — every entry for it, every name checked */
  {
    cJSON *t;
    int found = 0;
    cJSON_ArrayForEach(t, cJSON_GetObjectItem(m, "titles")) {
      cJSON *u = cJSON_GetObjectItem(t, "uid"), *id = cJSON_GetObjectItem(t, "id");
      if(!cJSON_IsString(u) || !cJSON_IsString(id) || strcmp(u->valuestring, a->uid) || strcmp(id->valuestring, a->id)) continue;
      found = 1;
      cJSON *f;
      cJSON_ArrayForEach(f, cJSON_GetObjectItem(t, "files")) {
        cJSON *p = cJSON_GetObjectItem(f, "p"), *sz = cJSON_GetObjectItem(f, "s"), *h = cJSON_GetObjectItem(f, "h");
        char fu[9], fid[10];
        int  fa = 0;
        uint64_t fsize = 0;
        if(!cJSON_IsString(p) || json_size(sz, &fsize) != 0 || !cJSON_IsString(h) || strlen(h->valuestring) != 64 ||
           rel_check(p->valuestring, fu, fid, &fa, NULL) != 0 || strcmp(fu, a->uid) || strcmp(fid, a->id) || fid[0] == 0) {
          job_fail("Die Liste der Sicherung enthält einen unzulässigen Eintrag. Es wurde nichts geändert.");
          goto out;
        }
        if(nfiles >= SV_MAX_FILES) {
          job_fail("Die Liste der Sicherung nennt für diesen Titel zu viele Dateien. Es wurde nichts geändert.");
          goto out;
        }
        if(nfiles == cap) {
          size_t nc = cap ? cap * 2 : 64;
          mfile_t *g = realloc(files, nc * sizeof(*g));
          if(!g) { job_fail("Kein Speicher."); goto out; }
          files = g;
          cap = nc;
        }
        areas |= 1u << fa;
        snprintf(files[nfiles].rel, sizeof(files[nfiles].rel), "%s", p->valuestring);
        files[nfiles].size = fsize;
        snprintf(files[nfiles].hex, sizeof(files[nfiles].hex), "%s", h->valuestring);
        nfiles++;
      }
    }
    if(!found || nfiles == 0) { job_fail("Dieser Titel ist in der Sicherung nicht enthalten."); goto out; }
    if(has_duplicate(files, nfiles)) {
      job_fail("Die Liste der Sicherung nennt eine Datei mehrfach. Es wurde nichts geändert.");
      goto out;
    }
  }

  uint64_t total = 0;
  for(size_t i = 0; i < nfiles; i++) total += files[i].size;
  pthread_mutex_lock(&g_lock);
  g_job.files_total = (unsigned)nfiles;
  g_job.bytes_total = total;
  snprintf(g_job.path, sizeof(g_job.path), "%s", dir);
  pthread_mutex_unlock(&g_lock);

  /* 2: the backup must still be what it was */
  job_phase(J_VERIFY, "Sicherung prüfen", total);
  for(size_t i = 0; i < nfiles; i++) {
    job_current(files[i].rel);
    if(cancelled()) { job_state(J_CANCELLED); goto out; }
    if(check_backup_file(dir, files[i].rel, files[i].size, files[i].hex, err, sizeof(err)) != 0) {
      if(cancelled()) { job_state(J_CANCELLED); goto out; }
      PS5TM_WARN("saves_restore_refused", "Spielstände: Zurückspielen von %s abgelehnt, die Sicherung ist beschädigt.", a->id);
      job_fail("Die Sicherung ist beschädigt, es wurde nichts geändert. %s", err);
      goto out;
    }
  }

  /* 3: the title's current state first, as a backup of its own — what there is of it (one area
        can be missing, or the folders can be empty) */
  {
    unsigned have_areas = 0;
    for(int ar = 0; ar < SV_AREAS; ar++)
      if((areas & (1u << ar)) && title_has_files(a->uid, ar, a->id)) have_areas |= 1u << ar;
    if(have_areas) {
      undo.sel   = calloc(SV_AREAS, sizeof(*undo.sel));
      undo.users = calloc(1, sizeof(*undo.users));
      if(!undo.sel || !undo.users) { job_fail("Kein Speicher."); goto out; }
      for(int ar = 0; ar < SV_AREAS; ar++) {
        if(!(have_areas & (1u << ar))) continue;
        snprintf(undo.sel[undo.nsel].uid, sizeof(undo.sel[undo.nsel].uid), "%s", a->uid);
        snprintf(undo.sel[undo.nsel].id, sizeof(undo.sel[undo.nsel].id), "%s", a->id);
        undo.sel[undo.nsel].area = ar;
        undo.nsel++;
      }
      snprintf(undo.users[0], 9, "%s", a->uid);
      undo.nusers  = 1;
      undo.with_db = 1;                          /* the database goes along: a restore of this copy takes the rows of saves this restore removes from it (19.12.2026) */
      undo.db_optional = 1;                      /* ... and when it cannot be read now, the copy is made without it, as until then */
      snprintf(undo.base, sizeof(undo.base), "%s", dr.base);
      snprintf(undo.kind, sizeof(undo.kind), "undo");
      char tag[40];
      snprintf(tag, sizeof(tag), "vor-Zurueckspielen_%s", a->id);
      int rc = bk_write(&undo, tag, "Jetzigen Stand sichern", err, sizeof(err));
      if(rc == ECANCELED) { job_state(J_CANCELLED); goto out; }
      if(rc != 0) {
        PS5TM_WARN("saves_restore_failed", "Spielstände: Zurückspielen von %s nicht begonnen, die Sicherung des jetzigen Stands schlug fehl.", a->id);
        job_fail("Der jetzige Stand ließ sich nicht sichern, es wurde nichts geändert. %s", err);
        goto out;
      }
      pthread_mutex_lock(&g_lock);
      snprintf(g_job.undo, sizeof(g_job.undo), "%s", undo.dir);
      snprintf(g_job.path, sizeof(g_job.path), "%s", dir);
      pthread_mutex_unlock(&g_lock);
    } else {
      /* a series says it once for all its titles when it ends (series_main): after a reset of the console a backup with a hundred games
         would fill the notes with this one sentence */
      pthread_mutex_lock(&g_lock);
      const int in_series = g_job.parts > 1;
      if(in_series) g_series_bare++;
      pthread_mutex_unlock(&g_lock);
      if(!in_series) job_note_add("Auf der Konsole gab es für diesen Titel keinen Stand, deshalb auch keine Sicherung davor.");
    }
  }

  PHASE("saved");

  /* 4: a game must not have started meanwhile */
  {
    char gid[16];
    if(game_running(gid, sizeof(gid))) {
      job_fail("Währenddessen wurde ein Spiel gestartet (%s). Es wurde nichts zurückgespielt; "
               "der jetzige Stand ist gesichert.", gid);
      goto out;
    }
  }

  /* 5: room on the console. All the new files are written next to the old ones before any is replaced,
        so for a while both exist. */
  {
    uint64_t avail = console_free();
    if(avail != UINT64_MAX && avail < total + SV_RESERVE) {
      job_fail("Auf der Konsole ist nicht genug Platz, um die Dateien neben die jetzigen zu schreiben: nötig %llu MB, frei %llu MB. "
               "Es wurde nichts geändert%s.", (unsigned long long)((total + SV_RESERVE) >> 20), (unsigned long long)(avail >> 20),
               undo.dir[0] ? "; der jetzige Stand ist gesichert" : "");
      goto out;
    }
  }

  /* 6: stage. Every new file is written next to its old one and checked against the manifest; nothing is
        replaced yet, so a stop or a failure here changes nothing on the console. */
  for(int ar = 0; ar < SV_AREAS; ar++) {
    if(!(areas & (1u << ar))) continue;
    char data[PATH_MAX], meta[PATH_MAX];
    struct stat st;
    title_dirs(a->uid, ar, a->id, data, sizeof(data), meta, sizeof(meta));
    had[ar][0] = stat(data, &st) == 0 && S_ISDIR(st.st_mode);
    had[ar][1] = stat(meta, &st) == 0 && S_ISDIR(st.st_mode);
    sweep_tmp(data, strlen(data), 0);
    sweep_tmp(meta, strlen(meta), 0);
  }
  pthread_mutex_lock(&g_lock);
  g_job.files_done  = 0;
  g_job.files_total = (unsigned)nfiles;     /* the undo copy had its own numbers */
  g_job.bytes_total = total;
  snprintf(g_job.path, sizeof(g_job.path), "%s", dir);
  pthread_mutex_unlock(&g_lock);
  job_phase(J_APPLY, "Zurückspielen", total * 2);
  for(size_t i = 0; i < nfiles; i++) {
    char src[PATH_MAX], dest[PATH_MAX], tmp[PATH_MAX], parent[PATH_MAX];
    snprintf(src, sizeof(src), "%s/%s", dir, files[i].rel);
    console_path(files[i].rel, dest, sizeof(dest));
    if(snprintf(tmp, sizeof(tmp), "%s" SV_NEW_SUFFIX, dest) >= (int)sizeof(tmp)) {
      unstage(files, staged);
      drop_new_dirs(a->uid, a->id, areas, had);
      job_fail("Ein Dateipfad ist zu lang. Es wurde nichts geändert.");
      goto out;
    }
    if(cancelled()) {
      unstage(files, staged);
      drop_new_dirs(a->uid, a->id, areas, had);
      job_state(J_CANCELLED);
      goto out;
    }
    snprintf(parent, sizeof(parent), "%s", dest);
    char *slash = strrchr(parent, '/');
    if(slash) *slash = 0;
    const int pe = is_pe(a->uid);
    int rc = pe ? pe_mkdir_p(parent) : mkdir_p(parent, 0700);   /* the console's save folders are 0700; the emulator's see pe_mkdir_p */
    if(rc) {
      unstage(files, staged);
      drop_new_dirs(a->uid, a->id, areas, had);
      job_fail("Ein Ordner der Konsole ließ sich nicht anlegen: %s Es wurde nichts geändert.", err_text(rc));
      goto out;
    }
    unlink(tmp);                                   /* a leftover of ours from a stopped run */
    job_current(files[i].rel);
    frec_t rec;
    memset(&rec, 0, sizeof(rec));
    snprintf(rec.rel, sizeof(rec.rel), "%s", files[i].rel);
    rc = copy_verified(src, tmp, &rec, dest, err, sizeof(err));
    if(rc == 0 && pe) {
      /* a file the emulator does not have now gets the owner of its folder below /data, and read and write for all, so that the
         emulator can open it (a console save file takes 0600 instead; copy_verified took the old file's mode where there is one) */
      struct stat old, base;
      if(stat(dest, &old) != 0) {
        (void)chmod(tmp, 0666);
        if(stat(PS5TM_PE_BASE, &base) == 0) (void)chown(tmp, base.st_uid, base.st_gid);
      }
    }
    if(rc == 0) {
      char hx[65];
      hex_of(rec.sha, hx);
      if(!hex_eq(hx, files[i].hex)) {
        rc = EIO;
        snprintf(err, sizeof(err), "%s weicht nach dem Kopieren von der Sicherung ab.", files[i].rel);
        unlink(tmp);
      }
    }
    if(rc != 0) {
      unstage(files, staged);                      /* the failed one removed itself */
      drop_new_dirs(a->uid, a->id, areas, had);
      if(rc == ECANCELED) {
        job_state(J_CANCELLED);
      } else {
        PS5TM_WARN("saves_restore_failed", "Spielstände: Zurückspielen von %s abgebrochen nach %zu von %zu Dateien, nichts ersetzt.", a->id, i, nfiles);
        job_fail("Das Zurückspielen wurde abgebrochen, bevor etwas ersetzt wurde: %s Auf der Konsole ist alles beim Alten.", err);
      }
      goto out;
    }
    staged = i + 1;
    job_file_done();
  }

  PHASE("staged");

  /* 6b: writing the files can take minutes from a stick, and a game may have been started meanwhile:
         the last look, before the point of no return */
  {
    char gid[16];
    if(game_running(gid, sizeof(gid))) {
      unstage(files, staged);
      drop_new_dirs(a->uid, a->id, areas, had);
      job_fail("Währenddessen wurde ein Spiel gestartet (%s). Es wurde nichts ersetzt; auf der Konsole ist alles beim Alten.", gid);
      goto out;
    }
  }

  /* 7: replace. From here no stop is taken: stopping in the middle would leave a mix, and the renames
        are a matter of milliseconds, the files being in place already. */
  __atomic_store_n(&g_nocancel, 1, __ATOMIC_RELEASE);
  PHASE("renaming");
  for(size_t i = 0; i < nfiles; i++) {
    char dest[PATH_MAX], tmp[PATH_MAX];
    console_path(files[i].rel, dest, sizeof(dest));
    snprintf(tmp, sizeof(tmp), "%s" SV_NEW_SUFFIX, dest);
    if(rename(tmp, dest) != 0) {
      int rc = errno ? errno : EIO;
      unstage(files + i, nfiles - i);
      if(i == 0) drop_new_dirs(a->uid, a->id, areas, had);       /* nothing was replaced: no empty folders either */
      PS5TM_WARN("saves_restore_failed", "Spielstände: Zurückspielen von %s unterbrochen nach %zu von %zu Dateien.", a->id, i, nfiles);
      job_fail("Das Zurückspielen wurde nach %zu von %zu Dateien unterbrochen: %s ließ sich nicht an seinen Platz setzen (%s). "
               "Der Stand davor liegt in der Sicherung vor dem Zurückspielen.", i, nfiles, files[i].rel, err_text(rc));
      goto out;
    }
  }

  /* 7b: files of the title that the backup does not have go (review 31.10.2026): left there, the game saw a mix of the
         backup and the state before it. Only when that state was saved first (undo), only regular files below the
         title's own folders of the restored areas, and nothing when a folder cannot be listed completely. */
  if(undo.dir[0]) {
    unsigned removed = 0, kept_extra = 0;                 /* kept_extra: files that were to go and could not (or whose folder could not be listed) */
    for(int ar = 0; ar < SV_AREAS; ar++) {
      if(!(areas & (1u << ar))) continue;
      char data[PATH_MAX], meta[PATH_MAX], rd[SV_REL_MAX], rm[SV_REL_MAX];
      title_dirs(a->uid, ar, a->id, data, sizeof(data), meta, sizeof(meta));
      snprintf(rd, sizeof(rd), "home/%s/%s/%s", a->uid, k_area[ar].data, a->id);
      snprintf(rm, sizeof(rm), "home/%s/%s/%s", a->uid, k_area[ar].meta, a->id);
      flist_t now = { 0 };
      add_tree(&now, data, rd);
      add_tree(&now, meta, rm);
      if(now.err) {
        PS5TM_WARN("saves_restore_extra_skipped", "Spielstände: Ordner von %s nicht vollständig lesbar, überzählige Dateien bleiben.", a->id);
        free(now.v);
        kept_extra++;
        continue;
      }
      for(size_t k = 0; k < now.n; k++) {
        int known = 0;
        for(size_t i = 0; i < nfiles && !known; i++) known = !strcmp(files[i].rel, now.v[k].rel);
        if(known) continue;
        char path[PATH_MAX];
        console_path(now.v[k].rel, path, sizeof(path));
        const size_t rdl = strlen(rd);
        if(unlink(path) == 0) {
          removed++;
          const char *nm = now.v[k].rel + rdl;            /* <data folder>/sdimg_<slot>: that slot is gone */
          if(ar < 2 && !strncmp(now.v[k].rel, rd, rdl) && !strncmp(nm, "/sdimg_", 7) && nm[7] && !strchr(nm + 7, '/')) slot_list_add(&gone[ar], nm + 7);
        }
        else { kept_extra++; PS5TM_WARN("saves_restore_extra_failed", "Spielstände: %s ließ sich nicht entfernen (%s).", now.v[k].rel, strerror(errno)); }
      }
      free(now.v);
    }
    if(removed) {
      PS5TM_INFO("saves_restore_extra", "Spielstände: %u Datei(en) von %s entfernt, die es in der Sicherung nicht gab.", removed, a->id);
      char text[200];
      snprintf(text, sizeof(text), "%u Datei(en), die es in der Sicherung nicht gab, wurden entfernt; sie liegen in der Sicherung vor dem Zurückspielen.", removed);
      job_note_add(text);                                  /* added, not written over: a series keeps the notes of the titles before (22.12.2026) */
    }
    if(kept_extra) {                                       /* the console is then not exactly the backup: said, not hidden */
      char text[320];
      snprintf(text, sizeof(text), "Achtung: Bei %u Datei(en) oder Ordnern, die es in der Sicherung nicht gab, ließ sich das Entfernen nicht abschließen; sie liegen noch neben dem zurückgespielten Stand.", kept_extra);
      job_note_add(text);
    }
  }

  /* 8: what is on the console now equals the backup */
  PHASE("verifying");
  job_phase(J_VERIFY, "Ergebnis prüfen", total);
  for(size_t i = 0; i < nfiles; i++) {
    char dest[PATH_MAX], fe[256];
    console_path(files[i].rel, dest, sizeof(dest));
    int fd = open(dest, O_RDONLY);
    uint8_t sha[32];
    acc_t acc = { 0 };
    char derr[400];
    int bad = fd < 0;
    if(!bad) {
      ps5tm_drop_cache(fd);
      bad = ps5tm_digest_fd(fd, files[i].size, NULL, sha, NULL, progress_cb, &acc, derr, sizeof(derr)) != 0;
      close(fd);
    }
    char hx[65] = {0};
    if(!bad) { hex_of(sha, hx); bad = !hex_eq(hx, files[i].hex); }
    if(bad) {
      snprintf(fe, sizeof(fe), "%s", files[i].rel);
      PS5TM_WARN("saves_restore_failed", "Spielstände: Zurückspielen von %s: eine Datei weicht nach dem Zurückspielen ab.", a->id);
      job_fail("Nach dem Zurückspielen weicht %s von der Sicherung ab. Der Stand davor liegt in der Sicherung vor dem Zurückspielen.", fe);
      goto out;
    }
  }
  /* 9: the rows of the console's save database follow the files (18.12.2026): a slot whose image 7b removed loses its row (left, the console took
        the save for damaged at the game's next start), and a slot without a row (deleted with it, or deleted at the console) gets it from the
        backup's snapshot of the database; rows that are there stay as they are. A backup without a snapshot adds nothing. */
  for(int ar = 0; ar < 2; ar++) {
    if(!(areas & (1u << ar))) continue;
    char dbp[PATH_MAX], snap[PATH_MAX], meta[PATH_MAX], note[800];   /* 800: the longest note of db_rows_change ends with the path of the copy */
    db_change_t c;
    memset(&c, 0, sizeof(c));
    c.id = a->id;
    c.snap = snap;
    c.gone = &gone[ar];
    title_dirs(a->uid, ar, a->id, c.slots.data, sizeof(c.slots.data), meta, sizeof(meta));
    char rel[SV_REL_MAX];
    if(db_path_of(a->uid, ar, dbp, sizeof(dbp)) != 0 || db_snapshot_rel(a->uid, ar, rel, sizeof(rel)) != 0 ||
       snprintf(snap, sizeof(snap), "%s/%s", dir, rel) >= (int)sizeof(snap)) continue;
    /* the slots this restore put back: <data folder>/sdimg_<slot> among the backup's files. Not the console's own copies (sdimg_sce_bu_...): its list
       never has a row for one, and each was reported as a save the console may not show (seen on the Slim, 22.12.2026). */
    slot_list_t put = { 0 };
    {
      char rd[SV_REL_MAX];
      const int rdl = snprintf(rd, sizeof(rd), "home/%s/%s/%s/sdimg_", a->uid, k_area[ar].data, a->id);
      for(size_t i = 0; i < nfiles && rdl > 0 && rdl < (int)sizeof(rd); i++)
        if(!strncmp(files[i].rel, rd, (size_t)rdl) && files[i].rel[rdl] && !strchr(files[i].rel + rdl, '/') &&
           !slot_is_system_copy(files[i].rel + rdl)) slot_list_add(&put, files[i].rel + rdl);
    }
    if(gone[ar].dropped) {                                         /* said, not passed over (review 19.12.2026) */
      PS5TM_WARN("saves_restore_rows_kept", "Spielstände: %u entfernte Spielstände von %s behalten ihren Eintrag in der Spielstand-Datenbank (Name zu lang oder kein Speicher).",
                 gone[ar].dropped, a->id);
      job_note_add("Spielstände, die es in der Sicherung nicht gab, sind entfernt, aber nicht für alle ließ sich der Eintrag in der Liste der Konsole entfernen. "
                   "Beim nächsten Start des Spiels meldet die Konsole deshalb vermutlich, Daten seien wegen einer Beschädigung entfernt worden; das ist harmlos.");
    }
    if(gone[ar].n) {
      int dropped = 0;
      c.mode = DB_DEL_GONE;
      const int cr = db_rows_change(dbp, a->uid, &c, &dropped, note, sizeof(note));
      if(cr == -2) job_note_add(note);
      else if(cr != 0) {
        PS5TM_WARN("saves_restore_rows_kept", "Spielstände: Einträge entfernter Spielstände von %s blieben in der Spielstand-Datenbank: %s", a->id, note);
        char text[900];
        utf8_cut(note, 250);
        snprintf(text, sizeof(text), "Spielstände, die es in der Sicherung nicht gab, sind entfernt, aber ihr Eintrag in der Liste der Konsole blieb stehen: %.250s "
                 "Beim nächsten Start des Spiels meldet die Konsole deshalb vermutlich, Daten seien wegen einer Beschädigung entfernt worden; das ist harmlos.", note);
        job_note_add(text);
      } else if(dropped) {
        PS5TM_INFO("saves_restore_rows_dropped", "Spielstände: %d Eintrag/Einträge entfernter Spielstände von %s aus der Spielstand-Datenbank genommen.", dropped, a->id);
      }
    }
    c.mode = DB_ADD;
    c.put = &put;                 /* a slot that was put back and has its row gets the snapshot's: the row told of the image that was there before */
    /* only a snapshot the manifest lists, unchanged since (a backup without one changes nothing) */
    const cJSON *sf, *want = NULL;
    cJSON_ArrayForEach(sf, cJSON_GetObjectItem(m, "system")) {
      const cJSON *p = cJSON_GetObjectItem(sf, "p");
      if(cJSON_IsString(p) && !strcmp(p->valuestring, rel)) { want = sf; break; }
    }
    int tried = 0;                /* 1: the snapshot was used or said to be unusable; the note below is then not needed twice */
    if(want) {
      const cJSON *wh = cJSON_GetObjectItem(want, "h");
      uint64_t wsize = 0;
      char e2[400] = "Eintrag ohne Prüfsumme";
      int added = 0;
      tried = 1;
      if(!cJSON_IsString(wh) || json_size(cJSON_GetObjectItem(want, "s"), &wsize) != 0 || check_backup_file(dir, rel, wsize, wh->valuestring, e2, sizeof(e2)) != 0) {
        PS5TM_WARN("saves_restore_rows_skipped", "Spielstände: Kopie der Spielstand-Datenbank in der Sicherung nicht verwendet: %s", e2);
        job_note_add("Die Kopie der Spielstand-Datenbank in der Sicherung ist nicht mehr in Ordnung; fehlende Einträge in der Liste der Konsole wurden deshalb nicht angelegt.");
      } else {
        const int cr = db_rows_change(dbp, a->uid, &c, &added, note, sizeof(note));
        if(cr == -2) job_note_add(note);
        else if(cr != 0) {
          PS5TM_WARN("saves_restore_rows_failed", "Spielstände: Einträge von %s ließen sich nicht in die Spielstand-Datenbank übernehmen: %s", a->id, note);
          char text[800];
          utf8_cut(note, 250);
          snprintf(text, sizeof(text), "Die Spielstände sind zurückgespielt, aber ihr Eintrag in der Liste der Konsole ließ sich nicht anlegen: %.250s", note);
          job_note_add(text);
        } else {
          tried = 0;              /* done: whether every slot has its row now is looked at below */
          if(added || c.renewed)
            PS5TM_INFO("saves_restore_rows", "Spielstände: %d Eintrag/Einträge von %s aus der Sicherung in die Spielstand-Datenbank übernommen, %d angeglichen.", added,
                       a->id, c.renewed);
        }
      }
    }
    /* A slot that lies on the console now and has no row: a backup without a snapshot (every automatic one until 19.12.2026), or one whose snapshot
       does not know the slot. Said, not passed over - the job ended "done" with the save unknown to the console's list (review 19.12.2026). */
    if(!tried) {
      struct stat dst;
      unsigned bare = 0, unsure = (unsigned)put.dropped;      /* a name that did not fit the list was never asked for */
      char e2[200] = "";
      if(stat(dbp, &dst) != 0) bare = (unsigned)put.n;
      else
        for(size_t i = 0; i < put.n; i++) {
          if(!slot_present(put.v[i], &c.slots)) continue;
          const int has = savedb_has_slot(dbp, a->id, put.v[i], e2, sizeof(e2));
          if(has == 0) bare++;
          else if(has < 0) unsure++;                          /* the list could not be read just now: not "it knows them" (review 22.12.2026) */
        }
      if(unsure)
        PS5TM_WARN("saves_restore_rows_unsure", "Spielstände: Bei %u zurückgespielten Spielständen von %s ließ sich nicht prüfen, ob die Liste der Konsole sie kennt.", unsure, a->id);
      if(bare) {
        PS5TM_WARN("saves_restore_rows_missing", "Spielstände: %u zurückgespielte Spielstände von %s haben keinen Eintrag in der Spielstand-Datenbank%s.", bare, a->id,
                   want ? "" : "; die Sicherung enthält keine Kopie der Datenbank");
        char text[500];
        snprintf(text, sizeof(text), "%u zurückgespielte Spielstände haben keinen Eintrag in der Liste der Konsole, und die Sicherung enthält keinen dafür. "
                 "Die Konsole und das Spiel zeigen sie deshalb möglicherweise nicht an; die Dateien sind vollständig zurückgespielt.", bare);
        job_note_add(text);
      }
    }
    free(put.v);
  }

  pthread_mutex_lock(&g_lock);
  g_job.ok_files = (unsigned)nfiles;
  pthread_mutex_unlock(&g_lock);
  PS5TM_INFO("saves_restore_done", "Spielstände: Titel %s zurückgespielt, %zu Dateien geschrieben, zurückgelesen und geprüft.", a->id, nfiles);
  {
    char oldroot[PATH_MAX];
    const int ol = snprintf(oldroot, sizeof(oldroot), "%s/%s/", dr.base, SV_DIR_OLD);
    if(ol > 0 && ol < (int)sizeof(oldroot) && !strncmp(dir, oldroot, (size_t)ol)) {
      /* The titles of a series after this one name the backup by the path it has now: moved here, the second title found no backup and
         the series ended after one game (review 22.12.2026). In a series the folder moves when the series ends (series_main), in
         both cases before the job counts as ended: a next job never has the folder renamed under it. */
      pthread_mutex_lock(&g_lock);
      const int series = g_series;
      snprintf(g_series_move, sizeof(g_series_move), "%s", series ? dr.base : "");
      pthread_mutex_unlock(&g_lock);
      if(!series) sv_old_move(dr.base);
    }
  }
  job_state(J_DONE);

out:
  free(gone[0].v);
  free(gone[1].v);
  free(files);
  free(undo.files.v);
  free(undo.sel);
  free(undo.users);
  cJSON_Delete(m);
  ps5tm_powerguard_release();
  args_free(a);
  return NULL;
}




/* ---- delete: a title's saved games for one user, with a copy of them first (the same "undo" copy a restore makes,
   so it can be put back), then the folders are removed, and since 18.12.2026 the title's rows in the console's save database too. */

static void *
delete_main(void *arg) {
  job_args_t *a = arg;
  ps5tm_powerguard_hold();
  char err[640] = {0};
  bk_t undo;
  memset(&undo, 0, sizeof(undo));
  int area = a->nsel ? a->sel[0].area : 0;
  char data[PATH_MAX], meta[PATH_MAX];
  title_dirs(a->uid, area, a->id, data, sizeof(data), meta, sizeof(meta));

  /* Folders without a single file (what a restore that failed at its first file leaves behind) are no state to save: the copy before
     the delete answered "Es gibt nichts zu sichern", and with a backup target such a title could never be deleted (core audit
     01.12.2026). The restore knows the same case. */
  if(a->base[0] && !title_has_files(a->uid, area, a->id)) {
    a->base[0] = 0;
    pthread_mutex_lock(&g_lock);
    snprintf(g_job.note, sizeof(g_job.note), "Der Titel enthielt keine Dateien, deshalb gibt es keine Sicherung davor.");
    pthread_mutex_unlock(&g_lock);
  }
  if(a->base[0]) {
    undo.sel   = calloc(1, sizeof(*undo.sel));
    undo.users = calloc(1, sizeof(*undo.users));
    if(!undo.sel || !undo.users) { job_fail("Kein Speicher."); goto out; }
    snprintf(undo.sel[0].uid, sizeof(undo.sel[0].uid), "%s", a->uid);
    snprintf(undo.sel[0].id, sizeof(undo.sel[0].id), "%s", a->id);
    undo.sel[0].area = area;
    undo.nsel = 1;
    snprintf(undo.users[0], 9, "%s", a->uid);
    undo.nusers  = 1;
    undo.with_db = 1;                    /* the database's rows go with the folders: a restore of this copy takes the title's rows from it */
    snprintf(undo.base, sizeof(undo.base), "%s", a->base);
    snprintf(undo.kind, sizeof(undo.kind), "undo");
    char tag[40];
    snprintf(tag, sizeof(tag), "vor-Loeschen_%s", a->id);
    int rc = bk_write(&undo, tag, "Stand vor dem Löschen sichern", err, sizeof(err));
    if(rc == ECANCELED) { job_state(J_CANCELLED); goto out; }
    if(rc != 0) {
      PS5TM_WARN("saves_delete_failed", "Spielstände: Löschen von %s nicht begonnen, die Sicherung davor schlug fehl.", a->id);
      job_fail("Der Stand ließ sich nicht sichern, deshalb wurde nichts gelöscht. %s", err);
      goto out;
    }
    pthread_mutex_lock(&g_lock);
    snprintf(g_job.undo, sizeof(g_job.undo), "%s", undo.dir);
    pthread_mutex_unlock(&g_lock);
  }

  {
    char gid[16];
    if(game_running(gid, sizeof(gid))) {
      job_fail("Währenddessen wurde ein Spiel gestartet (%s). Es wurde nichts gelöscht.", gid);
      goto out;
    }
  }

  __atomic_store_n(&g_nocancel, 1, __ATOMIC_RELEASE);
  job_phase(J_APPLY, "Löschen", 0);
  job_current(a->id);
  remove_own(data);
  remove_own(meta);
  struct stat st;
  if(stat(data, &st) == 0 || stat(meta, &st) == 0) {
    PS5TM_WARN("saves_delete_failed", "Spielstände: Löschen von %s unvollständig.", a->id);
    /* what did go has no image any more: its rows go too, the rest keeps its own (review 19.12.2026) */
    int part = 0;
    char pn[800];
    if(rows_follow_title(a->uid, area, a->id, &part, pn, sizeof(pn)) != 0)
      PS5TM_WARN("saves_delete_rows_kept", "Spielstände: Einträge der schon gelöschten Spielstände von %s blieben in der Spielstand-Datenbank: %s", a->id, pn);
    else if(part)
      PS5TM_INFO("saves_delete_rows", "Spielstände: %d Eintrag/Einträge der schon gelöschten Spielstände von %s aus der Spielstand-Datenbank genommen.", part, a->id);
    job_fail("Die Spielstände ließen sich nicht ganz löschen (Reste liegen noch auf der Konsole).%s",
             undo.dir[0] ? " Der Stand davor ist gesichert." : "");
    goto out;
  }
  /* the title's rows in the console's save database go too */
  int rows = 0;
  {
    char dbp[PATH_MAX], note[800];
    db_change_t c;
    memset(&c, 0, sizeof(c));
    c.mode = DB_DEL_ALL;
    c.id = a->id;
    const int cr = db_path_of(a->uid, area, dbp, sizeof(dbp)) == 0 ? db_rows_change(dbp, a->uid, &c, &rows, note, sizeof(note)) : 0;
    if(cr == -2) job_note_add(note);
    else if(cr != 0) {
      PS5TM_WARN("saves_delete_rows_kept", "Spielstände: Einträge von %s in der Spielstand-Datenbank blieben stehen: %s", a->id, note);
      char text[900];
      utf8_cut(note, 250);
      snprintf(text, sizeof(text), "Die Spielstände sind gelöscht, aber ihr Eintrag in der Liste der Konsole blieb stehen: %.250s Beim nächsten Start des Spiels "
               "meldet die Konsole deshalb vermutlich, die Daten seien wegen einer Beschädigung entfernt worden; das ist harmlos.", note);
      job_note_add(text);
    }
  }
  PS5TM_INFO("saves_delete_done", "Spielstände: %s von Benutzer %s gelöscht%s, %d Eintrag/Einträge der Spielstand-Datenbank entfernt.", a->id, a->uid,
             undo.dir[0] ? ", der Stand davor ist gesichert" : " (ohne Sicherung davor)", rows);
  job_state(J_DONE);

out:
  free(undo.files.v);
  free(undo.sel);
  free(undo.users);
  ps5tm_powerguard_release();
  args_free(a);
  return NULL;
}


/* ------------------------------------------------------------ the starts */

/* Title ids and user ids a page names are looked up in what the console has: a
   name that is not there is refused, never joined into a path. */
static int
user_exists(const char *uid) {
  if(is_pe(uid)) return pe_present();
  if(!uid_ok(uid)) return 0;
  char p[PATH_MAX];
  struct stat st;
  snprintf(p, sizeof(p), "%s/%s", PS5TM_SAVE_HOME, uid);
  return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static int
drive_resolve(const char *mount, drive_t *out) {
  drive_t dr[16];
  unsigned n = drives_get(dr, 16);
  for(unsigned i = 0; i < n; i++)
    if(!strcmp(dr[i].mount, mount)) { *out = dr[i]; return 0; }
  return -1;
}

/* The folder on a drive where ZIPs of saves are written and looked for. */
static int
zip_dir_of(const drive_t *d, char *out, size_t n) {
  return snprintf(out, n, "%s/%s", d->base, SV_ZIPDIR) >= (int)n ? -1 : 0;
}

/* The area a title's save folder is in for this user, or -1. */
static int
title_find(const char *uid, const char *id) {
  if(is_pe(uid)) return !strcmp(id, SV_PE_ID) && pe_present() ? SV_PE_AREA : -1;
  for(int a = 0; a < 2; a++) {
    char data[PATH_MAX], meta[PATH_MAX];
    struct stat st;
    title_dirs(uid, a, id, data, sizeof(data), meta, sizeof(meta));
    if(stat(data, &st) == 0 && S_ISDIR(st.st_mode)) return a;
  }
  return -1;
}

/* All titles of one user, every area. Returns how many there are; the first `max` of them are in out (more than fit is for the
   caller to say - they were cut without a word, and a backup of "all" reported "done"; core audit 01.12.2026). */
static unsigned
titles_of(const char *uid, tsel_t *out, unsigned max) {
  unsigned n = 0;
  if(is_pe(uid)) {
    struct stat st;
    if(stat(SV_PE_ROOT, &st) != 0 || !S_ISDIR(st.st_mode)) return 0;
    if(max) { snprintf(out[0].uid, sizeof(out[0].uid), "%s", SV_PE_UID); snprintf(out[0].id, sizeof(out[0].id), "%s", SV_PE_ID); out[0].area = SV_PE_AREA; }
    return 1;
  }
  for(int a = 0; a < 2; a++) {
    char dir[PATH_MAX];
    snprintf(dir, sizeof(dir), "%s/%s/%s", PS5TM_SAVE_HOME, uid, k_area[a].data);
    DIR *d = opendir(dir);
    if(!d) continue;
    struct dirent *e;
    while((e = readdir(d)) != NULL) {
      if(!tid_ok(e->d_name)) continue;
      char full[PATH_MAX];
      struct stat st;
      snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
      if(stat(full, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
      if(title_is_app(e->d_name)) continue;
      if(n < max) {
        snprintf(out[n].uid, sizeof(out[n].uid), "%s", uid);
        snprintf(out[n].id, sizeof(out[n].id), "%s", e->d_name);
        out[n].area = a;
      }
      n++;
    }
    closedir(d);
  }
  return n;
}

static unsigned
users_all(char (*out)[9], unsigned max) {
  unsigned n = 0;
  DIR *d = opendir(PS5TM_SAVE_HOME);
  if(!d) return 0;
  struct dirent *e;
  while((e = readdir(d)) != NULL && n < max) {
    if(!uid_ok(e->d_name)) continue;
    snprintf(out[n], 9, "%s", e->d_name);
    n++;
  }
  closedir(d);
  return n;
}

int
ps5tm_saves_backup_start(const char *target_mount, const char **users, unsigned nusers,
                         const char **titles, unsigned ntitles, char *err, size_t err_len) {
  char gid[16];
  if(game_running(gid, sizeof(gid))) {
    snprintf(err, err_len, "Es läuft ein Spiel (%s). Spielstände werden nur gesichert, wenn kein Spiel "
             "läuft, auch kein pausiertes: Sonst wäre die Sicherung vielleicht halb geschrieben.", gid);
    return 409;
  }
  if(other_job_active(err, err_len)) return 409;

  drive_t dr;
  if(!target_mount || drive_resolve(target_mount, &dr) != 0) {
    snprintf(err, err_len, "Dieses Ziel gibt es an der Konsole gerade nicht.");
    return 404;
  }

  job_args_t *a = calloc(1, sizeof(*a));
  if(!a) { snprintf(err, err_len, "Kein Speicher."); return 503; }
  snprintf(a->kind, sizeof(a->kind), "backup");
  snprintf(a->base, sizeof(a->base), "%s", dr.base);
  a->sel   = calloc(SV_MAX_TITLES, sizeof(*a->sel));
  a->users = calloc(SV_JOB_USERS, sizeof(*a->users));
  if(!a->sel || !a->users) { args_free(a); snprintf(err, err_len, "Kein Speicher."); return 503; }

  /* which users: the ones named, else all */
  if(nusers) {
    for(unsigned i = 0; i < nusers && a->nusers < SV_JOB_USERS; i++) {
      if(!user_exists(users[i])) { args_free(a); snprintf(err, err_len, "Diesen Benutzer gibt es an der Konsole nicht."); return 404; }
      int dup = 0;
      for(unsigned k = 0; k < a->nusers; k++) if(!strcmp(a->users[k], users[i])) dup = 1;
      if(!dup) snprintf(a->users[a->nusers++], 9, "%s", users[i]);
    }
  } else {
    a->nusers = users_all(a->users, SV_MAX_USERS);
    if(titles_of(SV_PE_UID, NULL, 0) > 0) snprintf(a->users[a->nusers++], 9, "%s", SV_PE_UID);   /* "all" takes the emulator's saves along (a slot of its own) */
  }

  /* which titles: the ones named ("<user>/<id>"), else all of the chosen users */
  if(ntitles > SV_MAX_TITLES) { args_free(a); snprintf(err, err_len, SV_TOO_MANY, SV_MAX_TITLES); return 400; }
  if(ntitles) {
    for(unsigned i = 0; i < ntitles && a->nsel < SV_MAX_TITLES; i++) {
      char uid[9], id[10];
      const char *s = titles[i];
      if(!s || strlen(s) != 18 || s[8] != '/') { args_free(a); snprintf(err, err_len, "Ein Titel ist falsch angegeben."); return 400; }
      memcpy(uid, s, 8); uid[8] = 0;
      memcpy(id, s + 9, 9); id[9] = 0;
      if(!uid_ok(uid) || !tid_ok(id)) { args_free(a); snprintf(err, err_len, "Ein Titel ist falsch angegeben."); return 400; }
      if(title_is_app(id)) { args_free(a); snprintf(err, err_len, SV_APP_REFUSED); return 403; }
      int in_users = 0;
      for(unsigned k = 0; k < a->nusers; k++) if(!strcmp(a->users[k], uid)) in_users = 1;
      if(!in_users) continue;
      int area = title_find(uid, id);
      if(area < 0) { args_free(a); snprintf(err, err_len, "Diesen Titel gibt es auf der Konsole nicht."); return 404; }
      snprintf(a->sel[a->nsel].uid, sizeof(a->sel[a->nsel].uid), "%s", uid);
      snprintf(a->sel[a->nsel].id, sizeof(a->sel[a->nsel].id), "%s", id);
      a->sel[a->nsel].area = area;
      a->nsel++;
    }
  } else {
    for(unsigned u = 0; u < a->nusers; u++) {
      const unsigned room = SV_MAX_TITLES - a->nsel;
      const unsigned there = titles_of(a->users[u], a->sel + a->nsel, room);
      if(there > room) { args_free(a); snprintf(err, err_len, SV_TOO_MANY, SV_MAX_TITLES); return 400; }
      a->nsel += there;
    }
  }
  if(a->nsel == 0) { args_free(a); snprintf(err, err_len, "Es gibt nichts zu sichern."); return 400; }

  return job_launch(backup_main, a, "backup", err, err_len);
}

/* The start requests below look at a removable drive before their job counts as busy (the backup's info, up to 16 ZIP files, an unlink):
   inside the drive gate, so that an eject claimed in that moment sees the reader and waits, or the request is refused (core audit
   01.12.2026). */
#define GATED(path_, call_)                                                                 \
  do {                                                                                      \
    const int gate_ = (path_) && (path_)[0] ? ps5tm_drive_enter(path_) : -1;                \
    if(gate_ == 0) { snprintf(err, err_len, "Das Laufwerk wird gerade ausgeworfen."); return 409; }      \
    const int rc_ = (call_);                                                                \
    ps5tm_drive_leave(gate_);                                                               \
    return rc_;                                                                             \
  } while(0)

static int
verify_start_gated(const char *path, char *err, size_t err_len) {
  char dir[PATH_MAX];
  if(backup_path_resolve(path, NULL, dir, sizeof(dir)) != 0) {
    snprintf(err, err_len, "Diese Sicherung gibt es nicht (mehr).");
    return 404;
  }
  if(other_job_active(err, err_len)) return 409;
  job_args_t *a = calloc(1, sizeof(*a));
  if(!a) { snprintf(err, err_len, "Kein Speicher."); return 503; }
  snprintf(a->backup, sizeof(a->backup), "%s", dir);
  return job_launch(verify_main, a, "verify", err, err_len);
}

int
ps5tm_saves_verify_start(const char *path, char *err, size_t err_len) {
  GATED(path, verify_start_gated(path, err, err_len));
}

/* ---- a series (Wunsch des Users 22.12.2026: Kästchen beim Zurückspielen und Auslesen wie beim Sichern): several titles in one job, one
   after the other, each with its own checks, its own copy of the state before (a restore) and its own ZIP files (an export). The job stays
   active from the first title to the last word of the series (g_series), so nothing else starts in between. The first title that fails or is cancelled ends the
   series; the ones before it stay done, and the error says how many. The notes of all titles are kept. */

#define SV_SERIES_MAX PS5TM_SAVES_SERIES_MAX

static void *
series_main(void *arg) {
  job_args_t *a = arg;
  const int restore = !strcmp(a->kind, "restore");
  unsigned done = 0;
  uint64_t bytes = 0;                                    /* of the titles that are done: the history line is for the whole series */
  int ended = J_DONE;
  int between = 0;                                       /* stopped between two titles: no title was stopped itself */
  ps5tm_powerguard_hold();                               /* each title holds it too: no gap between two of them */
  pthread_mutex_lock(&g_lock);
  g_series = 1;
  g_series_st = J_DONE;
  g_series_bare = 0;
  g_series_move[0] = 0;
  pthread_mutex_unlock(&g_lock);
  for(unsigned i = 0; i < a->nseries; i++) {
    job_args_t *one = a->series[i];
    a->series[i] = NULL;
    pthread_mutex_lock(&g_lock);
    g_job.part  = i + 1;
    g_job.parts = a->nseries;
    snprintf(g_job.part_id, sizeof(g_job.part_id), "%s", one->id);
    snprintf(g_job.phase, sizeof(g_job.phase), "Vorbereiten");
    g_job.work_total = g_job.work_done = 0;              /* not the 100 % of the title before */
    g_job.files_done = g_job.files_total = 0;
    g_job.ok_files = g_job.bad_files = 0;
    g_job.current[0] = 0;
    g_job.undo[0] = 0;                                   /* the copy of the state before is each title's own: a failure never names the one of the title before */
    g_series_st = J_DONE;
    pthread_mutex_unlock(&g_lock);
    a->series_fn(one);                                   /* frees one */
    /* A restore takes no stop from its replacing on. Between two titles one counts again: without this the check below never saw the
       stop, and the next title started before it ended (review 22.12.2026). */
    __atomic_store_n(&g_nocancel, 0, __ATOMIC_RELEASE);
    pthread_mutex_lock(&g_lock);
    const int st = g_series_st;
    if(st == J_DONE) bytes += g_job.bytes_total;
    pthread_mutex_unlock(&g_lock);
    if(st != J_DONE) { ended = st; break; }
    done++;
    if(i + 1 < a->nseries && cancelled()) { ended = J_CANCELLED; between = 1; break; }
  }
  __atomic_store_n(&g_nocancel, 1, __ATOMIC_RELEASE);    /* the last words: no stop is taken any more, and the pages offer none */

  /* The end in words. A failure names its game ("[<title>] ...", the pages put the name there) and how far the series came; a stop says
     the same when something was done already - "nothing was changed" would not be true then (review 22.12.2026). " · " between the
     two: each is looked up on its own, in the history too. */
  char moved[sizeof(g_series_move)];
  pthread_mutex_lock(&g_lock);
  if(ended != J_DONE) {
    /* The game that failed may be replaced in part (its own sentence says so): "the others are unchanged" would count it in, so a
       failure speaks of the games after it. The ZIP files of a game that failed are taken back, those of the games before stay. */
    char tail[160];
    snprintf(tail, sizeof(tail), !restore            ? "Fertig sind %u von %u Spielen; die ZIP-Dateien fertiger Spiele bleiben liegen."
                                 : ended == J_FAILED ? "Fertig sind %u von %u Spielen; die Spiele danach sind unverändert."
                                                     : "Fertig sind %u von %u Spielen; die übrigen sind unverändert.", done, a->nseries);
    const int with_tail = ended == J_FAILED || done > 0;
    if(g_job.error[0] && !between) {                     /* what the game said that ended the series: a failure always, a stop only when something stayed behind */
      char *was = strdup(g_job.error);                   /* not on the stack: 640 bytes more of it, below the path buffers of the title */
      if(was) {
        const size_t fixed = strlen(g_job.part_id) + strlen("[] ") + (with_tail ? strlen(" · ") + strlen(tail) : 0) + 1;
        utf8_cut(was, sizeof(g_job.error) > fixed ? sizeof(g_job.error) - fixed : 0);
        snprintf(g_job.error, sizeof(g_job.error), "[%s] %s%s%s", g_job.part_id, was, with_tail ? " · " : "", with_tail ? tail : "");
        free(was);
      }
    } else if(with_tail) {
      snprintf(g_job.error, sizeof(g_job.error), "%s", tail);
    }
  }
  /* all done, or stopped between two games: one copy per game, the pages say where they are - no single path stands for all, and the
     copy of a game that is done is not "the one that was ready when the stop came" */
  if(ended == J_DONE || between) g_job.undo[0] = 0;
  g_job.bytes_total = bytes;
  const unsigned bare = g_series_bare;
  snprintf(moved, sizeof(moved), "%s", g_series_move);
  g_series_move[0] = 0;
  pthread_mutex_unlock(&g_lock);
  if(bare) {
    char text[200];
    snprintf(text, sizeof(text), "Bei %u der Spiele gab es auf der Konsole keinen Stand, deshalb auch keine Sicherung davor.", bare);
    note_add(text, 0);
  }
  if(moved[0]) sv_old_move(moved);                       /* a restore from the folder of the old name: it moves now that no title names it any more */
  PS5TM_INFO("saves_series_end", "Spielstände: %s mehrerer Spiele zu Ende, %u von %u fertig.", restore ? "Zurückspielen" : "Auslesen", done, a->nseries);
  /* The end of the job, as the very last step: everything above is written, and only from here another job may start. The history line
     is written from what stands in g_job now (job_state takes it). */
  pthread_mutex_lock(&g_lock);
  g_series = 0;
  pthread_mutex_unlock(&g_lock);
  job_state(ended);
  ps5tm_powerguard_release();
  args_free(a);
  return NULL;
}

/* A series of the jobs in v (n of them, each one title) under kind; v is taken over (freed on a refusal too). */
static int
series_launch(void *(*fn)(void *), job_args_t **v, unsigned n, const char *kind, char *err, size_t err_len) {
  job_args_t *a = calloc(1, sizeof(*a));
  if(!a) {
    for(unsigned i = 0; i < n; i++) args_free(v[i]);
    free(v);
    snprintf(err, err_len, "Kein Speicher.");
    return 503;
  }
  snprintf(a->kind, sizeof(a->kind), "%s", kind);
  a->series = v;
  a->nseries = n;
  a->series_fn = fn;
  return job_launch(series_main, a, kind, err, err_len);
}

/* "uid/TITLEID" of a series request into its two parts; 0 when it is one. */
static int
series_key(const char *s, char uid[9], char id[10]) {
  if(!s || strlen(s) != 18 || s[8] != '/') return -1;
  memcpy(uid, s, 8); uid[8] = 0;
  memcpy(id, s + 9, 9); id[9] = 0;
  return uid_ok(uid) && tid_ok(id) ? 0 : -1;
}

static int restore_start_gated(const char *path, const char *uid, const char *title, char *err, size_t err_len);
static int restore_many_gated(const char *path, const char *const *keys, unsigned n, char *err, size_t err_len);

int
ps5tm_saves_restore_start(const char *path, const char *uid, const char *title,
                          char *err, size_t err_len) {
  GATED(path, restore_start_gated(path, uid, title, err, err_len));
}

/* Several titles of one backup ("uid/TITLEID" each), one after the other (22.12.2026). */
int
ps5tm_saves_restore_many_start(const char *path, const char *const *keys, unsigned n, char *err, size_t err_len) {
  GATED(path, restore_many_gated(path, keys, n, err, err_len));
}

/* The checks of a restore that do not depend on the title (game, other job, the backup itself); 0 when it may go on. */
static int
restore_common_check(const char *path, char *dir, size_t dn, char *err, size_t err_len) {
  if(backup_path_resolve(path, NULL, dir, dn) != 0) {
    snprintf(err, err_len, "Diese Sicherung gibt es nicht (mehr).");
    return 404;
  }
  char gid[16];
  if(game_running(gid, sizeof(gid))) {
    snprintf(err, err_len, "Es läuft ein Spiel (%s). Spielstände werden nur zurückgespielt, wenn kein Spiel "
             "läuft, auch kein pausiertes: Es könnte seinen Spielstand offen halten. Beende das Spiel zuerst.", gid);
    return 409;
  }
  if(other_job_active(err, err_len)) return 409;
  return 0;
}

/* The list of a backup for restore_title_check: NULL when the backup is not complete or not readable. Read once for all the titles of a
   series (the list of a whole console is some megabytes; a series of 64 read it 64 times before the answer, review 22.12.2026). */
static cJSON *
restore_manifest(const char *dir) {
  return backup_complete(dir) ? manifest_load(dir) : NULL;
}

/* The checks of one title of a backup (dir, its list m) and its job; 200 and *out when it may be restored. */
static int
restore_title_check(const char *dir, const cJSON *m, const char *uid, const char *title, job_args_t **out, char *err, size_t err_len) {
  if(!uid_ok(uid) || !tid_ok(title)) { snprintf(err, err_len, "Benutzer oder Titel sind falsch angegeben."); return 400; }
  if(title_is_app(title)) { snprintf(err, err_len, SV_APP_REFUSED); return 403; }
  if(!user_exists(uid)) {
    snprintf(err, err_len, "Diesen Benutzer gibt es an dieser Konsole nicht. Eine Sicherung lässt sich nur auf der "
             "Konsole zurückspielen, von der sie stammt.");
    return 404;
  }
  /* the backup must be complete and from this console */
  if(!m) {
    snprintf(err, err_len, "Diese Sicherung ist nicht fertig oder nicht lesbar.");
    return 409;
  }
  const cJSON *cj = cJSON_GetObjectItem(m, "console");
  char mine[128];
  console_id(mine, sizeof(mine));
  int same = cJSON_IsString(cj) && !strcmp(cj->valuestring, mine);      /* no name: not provably ours */
  int holds = 0;
  const cJSON *tt;
  cJSON_ArrayForEach(tt, cJSON_GetObjectItem(m, "titles")) {
    const cJSON *tu = cJSON_GetObjectItem(tt, "uid"), *ti = cJSON_GetObjectItem(tt, "id");
    if(cJSON_IsString(tu) && cJSON_IsString(ti) && !strcmp(tu->valuestring, uid) && !strcmp(ti->valuestring, title)) { holds = 1; break; }
  }
  if(!holds) {
    snprintf(err, err_len, "Dieser Titel ist in der Sicherung nicht enthalten.");
    return 404;
  }
  if(!same) {
    snprintf(err, err_len, "Diese Sicherung stammt von einer anderen Konsole. Die Spielstände sind an ihre "
             "Konsole gebunden und ließen sich hier nicht öffnen; es wird nichts zurückgespielt.");
    return 409;
  }
  job_args_t *a = calloc(1, sizeof(*a));
  if(!a) { snprintf(err, err_len, "Kein Speicher."); return 503; }
  snprintf(a->kind, sizeof(a->kind), "restore");
  snprintf(a->backup, sizeof(a->backup), "%s", dir);
  snprintf(a->uid, sizeof(a->uid), "%s", uid);
  snprintf(a->id, sizeof(a->id), "%s", title);
  *out = a;
  return 200;
}

static int
restore_many_gated(const char *path, const char *const *keys, unsigned n, char *err, size_t err_len) {
  char dir[PATH_MAX];
  if(n == 0) { snprintf(err, err_len, "Es ist kein Titel gewählt."); return 400; }
  if(n > SV_SERIES_MAX) { snprintf(err, err_len, "Höchstens %d Titel auf einmal.", SV_SERIES_MAX); return 400; }
  for(unsigned i = 0; i < n; i++) {
    char u[9], t[10];
    if(series_key(keys[i], u, t) != 0) { snprintf(err, err_len, "Ein Titel ist falsch angegeben."); return 400; }
    for(unsigned k = 0; k < i; k++) if(!strcmp(keys[k], keys[i])) { snprintf(err, err_len, "Ein Titel ist doppelt angegeben."); return 400; }
  }
  int rc = restore_common_check(path, dir, sizeof(dir), err, err_len);
  if(rc) return rc;
  job_args_t **v = calloc(n, sizeof(*v));
  if(!v) { snprintf(err, err_len, "Kein Speicher."); return 503; }
  cJSON *m = restore_manifest(dir);
  for(unsigned i = 0; i < n; i++) {
    char u[9], t[10];
    (void)series_key(keys[i], u, t);
    rc = restore_title_check(dir, m, u, t, &v[i], err, err_len);
    if(rc != 200) {
      for(unsigned k = 0; k < i; k++) args_free(v[k]);
      free(v);
      cJSON_Delete(m);
      return rc;
    }
  }
  cJSON_Delete(m);
  if(n == 1) {                                   /* one title: the job it always was */
    job_args_t *one = v[0];
    free(v);
    return job_launch(restore_main, one, "restore", err, err_len);
  }
  return series_launch(restore_main, v, n, "restore", err, err_len);
}

static int
restore_start_gated(const char *path, const char *uid, const char *title,
                    char *err, size_t err_len) {
  char dir[PATH_MAX];
  if(!uid_ok(uid) || !tid_ok(title)) { snprintf(err, err_len, "Benutzer oder Titel sind falsch angegeben."); return 400; }
  if(title_is_app(title)) { snprintf(err, err_len, SV_APP_REFUSED); return 403; }
  int rc = restore_common_check(path, dir, sizeof(dir), err, err_len);
  if(rc) return rc;
  job_args_t *a = NULL;
  cJSON *m = restore_manifest(dir);
  rc = restore_title_check(dir, m, uid, title, &a, err, err_len);
  cJSON_Delete(m);
  if(rc != 200) return rc;
  return job_launch(restore_main, a, "restore", err, err_len);
}

int
ps5tm_saves_delete_start(const char *uid, const char *id, const char *target_mount, int no_backup, char *err, size_t err_len) {
  if(!uid_ok(uid) || !tid_ok(id)) { snprintf(err, err_len, "Benutzer oder Titel sind falsch angegeben."); return 400; }
  if(title_is_app(id)) { snprintf(err, err_len, SV_APP_REFUSED); return 403; }
  if(is_pe(uid)) { snprintf(err, err_len, "%s", SV_PE_ONLY_BACKUP); return 403; }
  char gid[16];
  if(game_running(gid, sizeof(gid))) {
    snprintf(err, err_len, "Es läuft ein Spiel (%s). Spielstände werden nur gelöscht, wenn kein Spiel läuft, auch kein "
             "pausiertes: Es könnte seinen Spielstand offen halten. Beende das Spiel zuerst.", gid);
    return 409;
  }
  if(other_job_active(err, err_len)) return 409;
  if(!user_exists(uid)) { snprintf(err, err_len, "Diesen Benutzer gibt es an der Konsole nicht."); return 404; }
  int area = title_find(uid, id);
  if(area < 0) { snprintf(err, err_len, "Diesen Titel gibt es für diesen Benutzer nicht."); return 404; }
  /* The page promises a backup of the state before deleting: without a target that promise would silently fail, so a missing
     one is refused unless the request says no_backup:true on purpose (review 15.10.2026). */
  if(!(target_mount && target_mount[0]) && !no_backup) {
    snprintf(err, err_len, "Es ist kein Laufwerk für die Sicherung davor gewählt. Bitte oben ein Ziel wählen "
             "(USB-Laufwerk oder interne SSD). Ohne Sicherung wird nichts gelöscht.");
    return 409;
  }
  char base[64] = "";
  if(target_mount && target_mount[0]) {
    drive_t dr;
    if(drive_resolve(target_mount, &dr) != 0) { snprintf(err, err_len, "Dieses Ziel gibt es an der Konsole gerade nicht."); return 404; }
    snprintf(base, sizeof(base), "%s", dr.base);
  }
  job_args_t *a = calloc(1, sizeof(*a));
  if(!a) { snprintf(err, err_len, "Kein Speicher."); return 503; }
  snprintf(a->kind, sizeof(a->kind), "delete");
  snprintf(a->base, sizeof(a->base), "%s", base);
  snprintf(a->uid, sizeof(a->uid), "%s", uid);
  snprintf(a->id, sizeof(a->id), "%s", id);
  a->sel = calloc(1, sizeof(*a->sel));
  if(!a->sel) { args_free(a); snprintf(err, err_len, "Kein Speicher."); return 503; }
  a->sel[0].area = area;
  a->nsel = 1;
  return job_launch(delete_main, a, "delete", err, err_len);
}

/* ---- export: a PS5 save as a ZIP of plain files (savexport.c), to be put in on another console */

#define SV_EXPORT_DIR  PS5TM_DATA_DIR "/savexport"
#define SV_EXPORT_WORK PS5TM_DATA_DIR "/savexport/work"
#define SV_EXPORT_MAX  60                 /* ZIPs the page lists */

/* A slot is the name after "sdimg_": letters, digits, "_", "-", "."; never starting with a dot. */
static int
slot_ok(const char *s) {
  const size_t n = s ? strlen(s) : 0;
  if(n < 1 || n > 64 || s[0] == '.') return 0;
  for(size_t i = 0; i < n; i++) {
    const char c = s[i];
    if(!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == '-' || c == '.')) return 0;
  }
  return 1;
}

/* The console's own copies (sdimg_sce_bu_...) are no slot of a person's, and neither are the files a put-in that was cut off left behind (sdimg_<slot>.ps5cc-alt / -neu:
   the old image kept for the way back, the new one not yet in place). */
static int
slot_is_system_copy(const char *slot) {
  if(!strncmp(slot, "sce_bu_", 7)) return 1;
  const size_t n = strlen(slot), sl = strlen(SV_NEW_SUFFIX);
  return n > sl && (!strcmp(slot + n - sl, SV_NEW_SUFFIX) || !strcmp(slot + n - sl, ".ps5cc-alt"));
}

static int
export_name_ok(const char *name) {
  const size_t n = name ? strlen(name) : 0;
  if(n < 5 || n > 130 || name[0] == '.' || strcmp(name + n - 4, ".zip")) return 0;
  for(size_t i = 0; i < n; i++) {
    const char c = name[i];
    if(!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == '-' || c == '.')) return 0;
  }
  return !strstr(name, "..");
}

static int
slot_image_path(const char *uid, int area, const char *id, const char *slot, char *out, size_t n) {
  return snprintf(out, n, "%s/%s/%s/%s/sdimg_%s", PS5TM_SAVE_HOME, uid, k_area[area].data, id, slot) >= (int)n ? -1 : 0;
}

static int
cmp_slot_name(const void *x, const void *y) {
  return strcmp((const char *)x, (const char *)y);
}

/* The slots of a title that can be read out (the rule of slots_json): files sdimg_<slot>, no system copies, a PS4 image only with its key file.
   A person does not choose: the app reads out every slot a game keeps (SaveData, sce_sdmemory ...), sorted by name. */
static unsigned
title_slots(const char *uid, int area, const char *id, char out[][72], unsigned max) {
  char dir[PATH_MAX];
  unsigned n = 0;
  if(snprintf(dir, sizeof(dir), "%s/%s/%s/%s", PS5TM_SAVE_HOME, uid, k_area[area].data, id) >= (int)sizeof(dir)) return 0;
  DIR *d = opendir(dir);
  if(!d) return 0;
  struct dirent *e;
  while((e = readdir(d)) != NULL && n < max) {
    if(strncmp(e->d_name, "sdimg_", 6)) continue;
    const char *slot = e->d_name + 6;
    if(!slot_ok(slot) || slot_is_system_copy(slot) || strlen(slot) >= 72) continue;
    char full[PATH_MAX];
    struct stat st;
    if(snprintf(full, sizeof(full), "%s/%s", dir, e->d_name) >= (int)sizeof(full) || stat(full, &st) != 0 || !S_ISREG(st.st_mode)) continue;
    if(area == 0) {
      char bin[PATH_MAX];
      struct stat bs;
      if(snprintf(bin, sizeof(bin), "%s/%s.bin", dir, slot) >= (int)sizeof(bin) || stat(bin, &bs) != 0) continue;
    }
    snprintf(out[n], 72, "%s", slot);
    n++;
  }
  closedir(d);
  qsort(out, n, 72, cmp_slot_name);
  return n;
}

static void
ex_phase(void *c, const char *t, uint64_t total) { (void)c; job_phase(J_COPY, t, total); }
static void
ex_work(void *c, uint64_t n) { (void)c; job_work(n); }
static void
ex_current(void *c, const char *rel) { (void)c; job_current(rel); }
static int
ex_stop(void *c) { (void)c; return cancelled(); }

/* ZIPs that were never finished (a power cut) in a folder: only ours, only the unfinished ones (the files of a run that is going on are never there, one job runs at a time). */
static void
export_sweep_partial(const char *dir) {
  DIR *d = opendir(dir);
  if(!d) return;
  struct dirent *e;
  while((e = readdir(d)) != NULL) {
    const size_t n = strlen(e->d_name);
    if(n > 12 && !strcmp(e->d_name + n - 12, ".zip.partial")) {
      char p[PATH_MAX];
      struct stat st;
      if(snprintf(p, sizeof(p), "%s/%s", dir, e->d_name) < (int)sizeof(p) && lstat(p, &st) == 0 && S_ISREG(st.st_mode)) unlink(p);
    }
  }
  closedir(d);
}

static void saves_housekeeping(void);

static void *
export_main(void *arg) {
  job_args_t *a = arg;
  ps5tm_powerguard_hold();
  mkdir(PS5TM_DATA_DIR, 0755);
  mkdir(SV_EXPORT_DIR, 0755);
  export_sweep_partial(SV_EXPORT_DIR);
  saves_housekeeping();

  const char *outdir = a->outdir[0] ? a->outdir : SV_EXPORT_DIR;
  if(a->outdir[0]) export_sweep_partial(outdir);                  /* a stick pulled out in an earlier run left its unfinished file there */
  char (*made)[PATH_MAX] = calloc(16, PATH_MAX);               /* the ZIPs of this run: a run that fails or is stopped takes them all back */
  unsigned nmade = 0, files = 0;
  uint64_t bytes = 0;
  char err[640] = "", note[560] = "";
  int rc = made ? 0 : -1;
  if(!made) snprintf(err, sizeof(err), "Kein Speicher.");
  PS5TM_INFO("saves_export_start", "Spielstände: Auslesen von %s beginnt (%u Spielstände).", a->id, a->nslots);
  for(unsigned i = 0; rc == 0 && i < a->nslots; i++) {
    char image[PATH_MAX], zipname[140], e2[640] = "";
    if(slot_image_path(a->uid, a->area, a->id, a->slots[i], image, sizeof(image)) != 0 ||
       snprintf(zipname, sizeof(zipname), "%s_%s_%s.zip", a->id, a->slots[i], a->stamp) >= (int)sizeof(zipname)) {
      snprintf(err, sizeof(err), "Der Pfad des Spielstands ist zu lang.");
      rc = -1;
      break;
    }
    savexport_args_t xa = { image, a->id, a->slots[i], SV_EXPORT_WORK, outdir, zipname };
    savexport_hooks_t h = { NULL, ex_phase, ex_work, ex_current, ex_stop };
    savexport_result_t res;
    rc = savexport_run(&xa, &h, &res, e2, sizeof(e2));
    if(rc == 0) {
      snprintf(made[nmade++], PATH_MAX, "%s", res.zip);
      files += res.files;
      bytes += res.bytes;
      const size_t n = strlen(note);
      /* for the log only: the ZIP is whole either way, and firmware 12.00 gives this answer for every PS5 save - in a job of several titles the
         same long sentence stood there for each (22.12.2026) */
      if(res.note[0]) PS5TM_INFO("saves_export_meta", "Spielstände: Metadaten von %s (%s) aus dem Spielstand selbst gelesen: %s", a->id, a->slots[i], res.note);
      if(res.skipped && n + 2 < sizeof(note))
        snprintf(note + n, sizeof(note) - n, "%s%u Einträge, die keine Dateien sind (Verknüpfungen), wurden nicht übernommen.", n ? " " : "", res.skipped);
    } else if(rc != ECANCELED) {
      if(a->nslots > 1) snprintf(err, sizeof(err), "Spielstand %.64s: %s Die eben ausgelesenen ZIP-Dateien dieses Spiels werden wieder entfernt.", a->slots[i], e2);
      else snprintf(err, sizeof(err), "%s", e2);
    }
  }
  if(rc == 0) {
    pthread_mutex_lock(&g_lock);
    snprintf(g_job.path, sizeof(g_job.path), "%s", nmade ? made[nmade - 1] : "");
    g_job.ok_files = files;
    g_job.bytes_total = bytes;
    pthread_mutex_unlock(&g_lock);
    /* added, not written over: a series keeps the notes of the titles before (22.12.2026) */
    if(nmade > 1) {
      char text[sizeof(note) + 96];
      snprintf(text, sizeof(text), "%u Spielstände ausgelesen, eine ZIP-Datei je Spielstand.%s%s", nmade, note[0] ? " " : "", note);
      job_note_add(text);
    } else if(note[0]) {
      job_note_add(note);
    }
    PS5TM_INFO("saves_export_done", "Spielstände: %u ZIP-Dateien mit %u Dateien (%llu KB) fertig.", nmade, files, (unsigned long long)(bytes >> 10));
    job_state(J_DONE);
  } else {
    unsigned left = 0;                                           /* the ZIPs of this run that could not be taken back (a drive pulled out): said, not hidden */
    for(unsigned i = 0; made && i < nmade; i++)
      if(unlink(made[i]) != 0 && errno != ENOENT) left++;
    if(left && err[0]) {
      const size_t en = strlen(err);
      snprintf(err + en, sizeof(err) - en, " %u davon ließen sich nicht entfernen und liegen noch im Ordner.", left);
    }
    if(rc == ECANCELED) {
      if(left) {                                                 /* "what was begun is removed" would not be true: said on the card and in the history */
        pthread_mutex_lock(&g_lock);
        snprintf(g_job.error, sizeof(g_job.error), "%u ZIP-Dateien ließen sich nicht entfernen und liegen noch im Ordner.", left);
        pthread_mutex_unlock(&g_lock);
        PS5TM_WARN("saves_export_cancel_left", "Spielstände: Auslesen abgebrochen, %u ZIP-Dateien ließen sich nicht entfernen.", left);
      } else {
        PS5TM_INFO("saves_export_cancelled", "Spielstände: Auslesen abgebrochen, das Angefangene ist entfernt.");
      }
      job_state(J_CANCELLED);
    } else {
      PS5TM_WARN("saves_export_failed", "Spielstände: Auslesen fehlgeschlagen.");      /* the reason names files: for the page, not the log */
      job_fail("%s", err[0] ? err : "Das Auslesen ist fehlgeschlagen.");
    }
  }
  free(made);
  ps5tm_powerguard_release();
  args_free(a);
  return NULL;
}

static int export_common_check(char *err, size_t err_len);
static int export_prepare(const char *uid, const char *id, const char *slot, const char *mount, job_args_t **out, uint64_t *need,
                          char *err, size_t err_len);

int
ps5tm_saves_export_start(const char *uid, const char *id, const char *slot, const char *mount, char *err, size_t err_len) {
  int rc = export_common_check(err, err_len);
  if(rc) return rc;
  job_args_t *a = NULL;
  uint64_t need = 0;
  rc = export_prepare(uid, id, slot, mount, &a, &need, err, err_len);
  if(rc != 200) return rc;
  return job_launch(export_main, a, "export", err, err_len);
}

/* Several titles ("uid/TITLEID" each, every slot of each) to the same place, one after the other (22.12.2026). */
int
ps5tm_saves_export_many_start(const char *const *keys, unsigned n, const char *mount, char *err, size_t err_len) {
  if(n == 0) { snprintf(err, err_len, "Es ist kein Titel gewählt."); return 400; }
  if(n > SV_SERIES_MAX) { snprintf(err, err_len, "Höchstens %d Titel auf einmal.", SV_SERIES_MAX); return 400; }
  for(unsigned i = 0; i < n; i++) {
    char u[9], t[10];
    if(series_key(keys[i], u, t) != 0) { snprintf(err, err_len, "Ein Titel ist falsch angegeben."); return 400; }
    for(unsigned k = 0; k < i; k++) if(!strcmp(keys[k], keys[i])) { snprintf(err, err_len, "Ein Titel ist doppelt angegeben."); return 400; }
  }
  int rc = export_common_check(err, err_len);
  if(rc) return rc;
  job_args_t **v = calloc(n, sizeof(*v));
  if(!v) { snprintf(err, err_len, "Kein Speicher."); return 503; }
  uint64_t need = 0;
  for(unsigned i = 0; i < n; i++) {
    char u[9], t[10];
    uint64_t one = 0;
    (void)series_key(keys[i], u, t);
    rc = export_prepare(u, t, NULL, mount, &v[i], &one, err, err_len);
    if(rc != 200) {
      for(unsigned k = 0; k < i; k++) args_free(v[k]);
      free(v);
      return rc;
    }
    need += one;
  }
  /* each title was measured on its own: all of them together must fit too */
  if(mount && mount[0]) {
    drive_t dr;
    if(drive_resolve(mount, &dr) == 0 && dr.free_bytes < need + (32ull << 20)) {
      for(unsigned i = 0; i < n; i++) args_free(v[i]);
      free(v);
      snprintf(err, err_len, "Auf %s ist nicht genug Platz für die ZIP-Dateien.", dr.label);
      return 409;
    }
  }
  if(n == 1) {
    job_args_t *one = v[0];
    free(v);
    return job_launch(export_main, one, "export", err, err_len);
  }
  return series_launch(export_main, v, n, "export", err, err_len);
}

/* The checks of a read-out that do not depend on the title; 0 when it may go on. */
static int
export_common_check(char *err, size_t err_len) {
  char gid[16];
  if(game_running(gid, sizeof(gid))) {
    snprintf(err, err_len, "Es läuft ein Spiel (%s). Ein Spielstand wird nur ausgelesen, wenn kein Spiel läuft, auch kein pausiertes: "
             "Sonst wäre er vielleicht halb geschrieben.", gid);
    return 409;
  }
  if(other_job_active(err, err_len)) return 409;
  return 0;
}

/* One title's read-out: its checks and its job (*out), with the bytes its images take (*need); 200 when it may go. */
static int
export_prepare(const char *uid, const char *id, const char *slot, const char *mount, job_args_t **out, uint64_t *need,
               char *err, size_t err_len) {
  if(is_pe(uid)) { snprintf(err, err_len, "%s", SV_PE_ONLY_BACKUP); return 403; }
  if(!uid_ok(uid) || !user_exists(uid)) { snprintf(err, err_len, "Diesen Benutzer gibt es an der Konsole nicht."); return 404; }
  if(!tid_ok(id)) { snprintf(err, err_len, "Der Titel ist falsch angegeben."); return 400; }
  if(title_is_app(id)) { snprintf(err, err_len, SV_APP_REFUSED); return 403; }
  const int area = title_find(uid, id);                    /* 0: PS4, 1: PS5 */
  if(area < 0) { snprintf(err, err_len, "Dieser Titel hat keinen Spielstand an der Konsole."); return 404; }
  /* with no slot named, every slot of the title is read out: a person does not have to know which ones a game keeps */
  char slots[17][72];                                      /* one more than a run takes: a title with more slots is told, not cut off */
  unsigned ns = 0;
  uint64_t image_total = 0;
  if(slot && slot[0]) {
    char image[PATH_MAX];
    struct stat st;
    if(!slot_ok(slot) || slot_is_system_copy(slot)) { snprintf(err, err_len, "Dieser Spielstand ist falsch angegeben."); return 400; }
    if(slot_image_path(uid, area, id, slot, image, sizeof(image)) != 0 || stat(image, &st) != 0 || !S_ISREG(st.st_mode)) {
      snprintf(err, err_len, "Diesen Spielstand gibt es nicht (mehr).");
      return 404;
    }
    snprintf(slots[0], sizeof(slots[0]), "%s", slot);
    ns = 1;
    image_total = (uint64_t)st.st_size;
  } else {
    ns = title_slots(uid, area, id, slots, 17);
    if(ns == 0) { snprintf(err, err_len, "Dieser Titel hat keinen Spielstand, der sich auslesen lässt."); return 404; }
    if(ns > 16) { snprintf(err, err_len, "Dieser Titel hat mehr als 16 Spielstände; die App liest höchstens 16 auf einmal aus, damit nichts davon unbemerkt fehlt."); return 409; }
    for(unsigned i = 0; i < ns; i++) {
      char image[PATH_MAX];
      struct stat st;
      if(slot_image_path(uid, area, id, slots[i], image, sizeof(image)) == 0 && stat(image, &st) == 0) image_total += (uint64_t)st.st_size;
    }
  }
  /* on a drive (the fullscreen app: a ZIP goes to the other console by stick): the folder is made now, so that a stick that will not take it is told here */
  char outdir[128] = "";
  if(mount && mount[0]) {
    drive_t dr;
    if(drive_resolve(mount, &dr) != 0) { snprintf(err, err_len, "Dieses Ziel gibt es an der Konsole gerade nicht."); return 404; }
    if(zip_dir_of(&dr, outdir, sizeof(outdir)) != 0) { snprintf(err, err_len, "Der Pfad auf dem Laufwerk ist zu lang."); return 400; }
    if(dr.free_bytes < image_total + (32ull << 20)) { snprintf(err, err_len, "Auf %s ist nicht genug Platz für die ZIP-Datei.", dr.label); return 409; }
    if(!ps5tm_path_drive_present(outdir)) { snprintf(err, err_len, "%s", "Das Laufwerk ist nicht mehr da (abgezogen oder ausgeworfen)."); return 409; }
    if(mkdir_p(outdir, 0755) != 0) { snprintf(err, err_len, "Auf %s lässt sich kein Ordner für die ZIP-Datei anlegen. Ist das Laufwerk beschreibbar?", dr.label); return 503; }
  }

  job_args_t *a = calloc(1, sizeof(*a));
  if(!a) { snprintf(err, err_len, "Kein Speicher."); return 503; }
  snprintf(a->outdir, sizeof(a->outdir), "%s", outdir);
  snprintf(a->kind, sizeof(a->kind), "export");
  snprintf(a->uid, sizeof(a->uid), "%s", uid);
  snprintf(a->id, sizeof(a->id), "%s", id);
  snprintf(a->slot, sizeof(a->slot), "%s", slots[0]);
  a->area = area;
  for(unsigned i = 0; i < ns; i++) snprintf(a->slots[i], sizeof(a->slots[i]), "%s", slots[i]);
  a->nslots = ns;
  time_t now = time(NULL);
  struct tm tmv;
  char stamp[24] = "00000000-000000";
  if(gmtime_r(&now, &tmv)) strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tmv);
  snprintf(a->stamp, sizeof(a->stamp), "%s", stamp);
  snprintf(a->zipname, sizeof(a->zipname), "%s_%s_%s.zip", id, slots[0], stamp);
  *out = a;
  *need = image_total;
  return 200;
}

/* The path of a finished ZIP the page names, accepted only as a plain file name inside the export folder. 0 when it is there. */
int
ps5tm_saves_export_path(const char *name, char *out, size_t out_len) {
  struct stat st;
  if(!export_name_ok(name)) return -1;
  if(snprintf(out, out_len, "%s/%s", SV_EXPORT_DIR, name) >= (int)out_len) return -1;
  return lstat(out, &st) == 0 && S_ISREG(st.st_mode) ? 0 : -1;
}

static int zip_path_in(const char *dir, const char *name, char *out, size_t n);
static int drive_zip_dir(const char *from, char *out, size_t n);

/* 1 while a job reads, writes or puts in a ZIP of saved games */
static int
zip_job_active(void) {
  pthread_mutex_lock(&g_lock);
  const int r = job_active_locked() && (!strcmp(g_job.kind, "import") || !strcmp(g_job.kind, "export"));
  pthread_mutex_unlock(&g_lock);
  return r;
}

/* mount: a ZIP in the ZIP folder of that drive (the fullscreen app lists those), else one of the export folder (the browser's). Never
   while a job with the saved games runs: it may read or write that very file (audit 23.11.2026; before, mount was not looked at and the
   export folder's file of that name went instead). */
static int export_delete_gated(const char *name, const char *mount, char *err, size_t err_len);

int
ps5tm_saves_export_delete(const char *name, const char *mount, char *err, size_t err_len) {
  GATED(mount, export_delete_gated(name, mount, err, err_len));
}

static int
export_delete_gated(const char *name, const char *mount, char *err, size_t err_len) {
  char p[PATH_MAX];
  if(mount && mount[0]) {
    char dir[128];
    if(drive_zip_dir(mount, dir, sizeof(dir)) != 0) { snprintf(err, err_len, "Dieses Laufwerk gibt es an der Konsole gerade nicht."); return 404; }
    if(zip_path_in(dir, name, p, sizeof(p)) != 0) { snprintf(err, err_len, "Diese Datei gibt es nicht (mehr)."); return 404; }
    if(ps5tm_saves_busy()) { snprintf(err, err_len, "Gerade läuft eine Übertragung der Spielstände; bitte danach noch einmal."); return 409; }
  } else if(ps5tm_saves_export_path(name, p, sizeof(p)) != 0) { snprintf(err, err_len, "Diese Datei gibt es nicht (mehr)."); return 404; }
  else if(zip_job_active()) { snprintf(err, err_len, "Gerade läuft eine Übertragung der Spielstände; bitte danach noch einmal."); return 409; }
  if(unlink(p) != 0) { snprintf(err, err_len, "Die Datei ließ sich nicht löschen: %s", err_text(errno ? errno : EIO)); return 503; }
  return 200;
}

/* ---- import: a save from a ZIP of plain files put in on this console (saveimport.c) */

#define SV_IMPORT_DIR   PS5TM_DATA_DIR "/savexport/import"

/* ---- housekeeping and recovery: what the transfer leaves behind
   - the copies of the save database (one per put-in, 16 KB each): the newest SV_DBBK_KEEP of each user stay, the older ones go;
   - uploaded ZIP files that no put-in used within a day (the page that uploaded them is long gone);
   - an exchange of images that a run did not finish (power, the app replaced, a crash): finished or taken back (saveimport_recover).
   Run at every start of the app and at the start of every transfer job (one job runs at a time, so nothing of a running job is here). */
#define SV_JOURNAL     SV_EXPORT_DIR "/import.journal"
#define SV_DBBK_KEEP   10
#define SV_INBOX_AGE_S (24 * 3600)

typedef struct { char name[96]; char uid[9]; time_t mtime; } dbk_t;

static int
cmp_dbk(const void *x, const void *y) {
  const dbk_t *a = x, *b = y;
  const int c = strcmp(a->uid, b->uid);
  if(c) return c;
  if(a->mtime != b->mtime) return a->mtime < b->mtime ? 1 : -1;                         /* the newest of a user first */
  return strcmp(b->name, a->name);
}

static void
saves_housekeeping(void) {
  unsigned db_dropped = 0, up_dropped = 0;
  char oldest_db[96] = "";
  DIR *d = opendir(SV_DB_BACKUP);
  if(d) {
    dbk_t *v = calloc(1024, sizeof(*v));
    unsigned n = 0;
    struct dirent *e;
    while(v && n < 1024 && (e = readdir(d)) != NULL) {
      const char *nm = e->d_name;
      const size_t l = strlen(nm);
      char full[PATH_MAX];
      struct stat st;
      if(l < 20 || l >= sizeof(v[0].name) || strncmp(nm, "savedata-", 9) || strcmp(nm + l - 3, ".db") || nm[17] != '-') continue;
      memcpy(v[n].uid, nm + 9, 8);
      v[n].uid[8] = 0;
      if(!uid_ok(v[n].uid) || snprintf(full, sizeof(full), "%s/%s", SV_DB_BACKUP, nm) >= (int)sizeof(full) || lstat(full, &st) != 0 || !S_ISREG(st.st_mode)) continue;
      snprintf(v[n].name, sizeof(v[n].name), "%s", nm);
      v[n].mtime = st.st_mtime;
      n++;
    }
    closedir(d);
    if(n > SV_DBBK_KEEP) qsort(v, n, sizeof(*v), cmp_dbk);
    unsigned kept = 0;
    for(unsigned i = 0; i < n; i++) {
      kept = i && !strcmp(v[i].uid, v[i - 1].uid) ? kept + 1 : 1;
      if(kept <= SV_DBBK_KEEP) continue;
      char full[PATH_MAX];
      if(snprintf(full, sizeof(full), "%s/%s", SV_DB_BACKUP, v[i].name) < (int)sizeof(full) && unlink(full) == 0) {
        db_dropped++;
        snprintf(oldest_db, sizeof(oldest_db), "%s", v[i].name);
      }
    }
    free(v);
  }
  d = opendir(SV_IMPORT_DIR);
  if(d) {
    const time_t now = time(NULL);
    struct dirent *e;
    while((e = readdir(d)) != NULL) {
      char full[PATH_MAX];
      struct stat st;
      if(!export_name_ok(e->d_name) || snprintf(full, sizeof(full), "%s/%s", SV_IMPORT_DIR, e->d_name) >= (int)sizeof(full) || lstat(full, &st) != 0 || !S_ISREG(st.st_mode)) continue;
      if(now - st.st_mtime > SV_INBOX_AGE_S && unlink(full) == 0) up_dropped++;
    }
    closedir(d);
  }
  if(db_dropped || up_dropped)
    PS5TM_INFO("saves_housekeeping", "Spielstände: %u alte Kopien der Spielstand-Datenbank (zuletzt %s; die %d neuesten je Benutzer bleiben) und %u nicht benutzte hochgeladene ZIP-Dateien entfernt.",
               db_dropped, oldest_db[0] ? oldest_db : "-", SV_DBBK_KEEP, up_dropped);
}

/* "<name>.ps5cc-neu" files in the console's save folders: the new files of a restore, or the new image of a put-in, that was cut off (power, a crash) before anything of
   it was in place. For a put-in the record (SV_JOURNAL) has been dealt with by now; a restore keeps none. They are only ever made by this app, are no save, and nothing
   runs at the start of the app that could use them; left alone they take the room of a whole image until the next restore or put-in of that very title. */
static void
sweep_new_leftovers(void) {
  char uids[SV_MAX_USERS][9];
  const unsigned nu = users_all(uids, SV_MAX_USERS);
  for(unsigned u = 0; u < nu; u++)
    for(int ar = 0; ar < 2; ar++)
      for(int k = 0; k < 2; k++) {
        char root[PATH_MAX];
        if(snprintf(root, sizeof(root), "%s/%s/%s", PS5TM_SAVE_HOME, uids[u], k ? k_area[ar].meta : k_area[ar].data) >= (int)sizeof(root)) continue;
        DIR *d = opendir(root);
        if(!d) continue;
        struct dirent *e;
        while((e = readdir(d)) != NULL) {
          char p[PATH_MAX];
          if(!tid_ok(e->d_name) || snprintf(p, sizeof(p), "%s/%s", root, e->d_name) >= (int)sizeof(p)) continue;
          sweep_tmp(p, strlen(p), 0);
        }
        closedir(d);
      }
  /* the emulator's saves (ProsperoEden) are put back the same way */
  if(pe_present()) {
    char pe[PATH_MAX];
    if(snprintf(pe, sizeof(pe), "%s", SV_PE_ROOT) < (int)sizeof(pe)) sweep_tmp(pe, strlen(pe), 0);
  }
}

/* What a read-out or a put-in that was cut off left in the work folder (the copy of the image, the files read out of it, the picture, the key file) and the ZIPs that were
   never finished: whole images that nobody asks for until the next job. Only where no mount can lie below: the folder of the mount must be empty and go (rmdir), else the next
   job asks the console to let go of it first (savexport.c / saveimport.c) and nothing is touched here. */
static void
sweep_work_leftovers(void) {
  char mnt[PATH_MAX];
  if(snprintf(mnt, sizeof(mnt), "%s/mnt", SV_EXPORT_WORK) >= (int)sizeof(mnt)) return;
  if(rmdir(mnt) != 0 && errno != ENOENT) return;
  DIR *d = opendir(SV_EXPORT_WORK);
  if(d) {
    struct dirent *e;
    while((e = readdir(d)) != NULL) {
      char p[PATH_MAX];
      struct stat st;
      const size_t n = strlen(e->d_name);
      const int ours = !strncmp(e->d_name, "sdimg_", 6) || !strcmp(e->d_name, "icon0.png") || (n > 4 && !strcmp(e->d_name + n - 4, ".bin"));
      if(!ours || snprintf(p, sizeof(p), "%s/%s", SV_EXPORT_WORK, e->d_name) >= (int)sizeof(p)) continue;
      if(lstat(p, &st) == 0 && S_ISREG(st.st_mode)) unlink(p);
    }
    closedir(d);
  }
  char stage[PATH_MAX];
  if(snprintf(stage, sizeof(stage), "%s/stage", SV_EXPORT_WORK) < (int)sizeof(stage)) remove_own(stage);
  export_sweep_partial(SV_EXPORT_DIR);
}

void
ps5tm_saves_recover(void) {
  char rep[480];
  const int rc = saveimport_recover(SV_JOURNAL, rep, sizeof(rep));
  if(rc > 0) PS5TM_WARN("saves_recovered", "Spielstände: %s", rep);
  else if(rc < 0) PS5TM_WARN("saves_recover_pending", "Spielstände: %s", rep);
  /* -1: a put-in is still open and its record kept; the next start finishes it and may need its .ps5cc-neu files until then */
  if(rc >= 0) sweep_new_leftovers();
  sweep_work_leftovers();
  saves_housekeeping();
}

/* The account the console has for a user, found by the name (username.dat is the name of the user, the registry lists the accounts by name). */
static uint64_t
user_account_id(const char *uid, int *found) {
  char nm[64];
  user_name(uid, nm, sizeof(nm));
  ps5tm_account_entry_t acc[PS5TM_ACCOUNT_SLOTS];
  const int n = ps5tm_account_list(acc, PS5TM_ACCOUNT_SLOTS);
  if(found) *found = 0;
  for(int i = 0; i < n; i++)
    if(!strcmp(acc[i].name, nm)) { if(found) *found = 1; return acc[i].id; }
  return 0;
}

static int
zip_path_in(const char *dir, const char *name, char *out, size_t n) {
  if(!export_name_ok(name)) return -1;
  if(snprintf(out, n, "%s/%s", dir, name) >= (int)n) return -1;
  struct stat st;
  return lstat(out, &st) == 0 && S_ISREG(st.st_mode) ? 0 : -1;
}

static int
import_zip_path(const char *name, char *out, size_t n) {
  return zip_path_in(SV_IMPORT_DIR, name, out, n);
}

/* The folder of ZIPs on the drive a page names (a mount of the drives the console has right now), or -1. */
static int
drive_zip_dir(const char *from, char *out, size_t n) {
  drive_t dr;
  if(!from || !from[0] || drive_resolve(from, &dr) != 0) return -1;
  return zip_dir_of(&dr, out, n);
}

/* The ZIP of a running import: srcdir is the folder import_zip_locate found ("" = the inbox of an upload). */
static int
import_zip_at(const char *srcdir, const char *name, char *zip, size_t n) {
  return srcdir && srcdir[0] ? zip_path_in(srcdir, name, zip, n) : import_zip_path(name, zip, n);
}

/* The ZIP of an import: in the inbox, or in the ZIP folder of a drive. */
static int
import_zip_locate(const char *from, const char *name, char *zip, size_t n, char *dir_out, size_t dn) {
  dir_out[0] = 0;
  if(from && from[0]) {
    if(drive_zip_dir(from, dir_out, dn) != 0) return -1;
    return zip_path_in(dir_out, name, zip, n);
  }
  return import_zip_path(name, zip, n);
}

/* Where the page puts an uploaded ZIP (the file manager's upload needs the folder to be there). */
int
ps5tm_saves_import_inbox(char *path, size_t n) {
  mkdir(PS5TM_DATA_DIR, 0755);
  mkdir(PS5TM_DATA_DIR "/savexport", 0755);
  mkdir(SV_IMPORT_DIR, 0755);
  struct stat st;
  if(stat(SV_IMPORT_DIR, &st) != 0 || !S_ISDIR(st.st_mode)) return -1;
  snprintf(path, n, "%s", SV_IMPORT_DIR);
  return 0;
}

int
ps5tm_saves_import_discard(const char *name, char *err, size_t err_len) {
  char p[PATH_MAX];
  if(import_zip_path(name, p, sizeof(p)) != 0) { snprintf(err, err_len, "Diese Datei gibt es nicht (mehr)."); return 404; }
  if(zip_job_active()) { snprintf(err, err_len, "Gerade läuft eine Übertragung der Spielstände; bitte danach noch einmal."); return 409; }
  if(unlink(p) != 0) { snprintf(err, err_len, "Die Datei ließ sich nicht löschen: %s", err_text(errno ? errno : EIO)); return 503; }
  return 200;
}

/* What the ZIP is and where it could go: the page shows it before anything is done. NULL with err/status when the file is no readable ZIP. */
cJSON *
ps5tm_saves_import_plan_json(const char *name, const char *from, char *err, size_t err_len, int *status) {
  char zip[PATH_MAX], sdir[128];
  *status = 200;
  if(import_zip_locate(from, name, zip, sizeof(zip), sdir, sizeof(sdir)) != 0) { snprintf(err, err_len, "Diese Datei gibt es nicht (mehr)."); *status = 404; return NULL; }
  /* a ZIP on a stick is read through the drive's gate (audit 30.11.2026, D5) */
  const int gate = ps5tm_drive_enter(zip);
  if(gate == 0) { snprintf(err, err_len, "Das Laufwerk wird gerade ausgeworfen."); *status = 409; return NULL; }
  saveimport_info_t info;
  const int irc = saveimport_inspect(zip, &info, err, err_len);
  ps5tm_drive_leave(gate);
  if(irc != 0) { *status = 400; return NULL; }
  if(info.importable && title_is_app(info.title_id)) {            /* an app is shown, but not offered: its data is left alone */
    info.importable = 0;
    snprintf(info.why, sizeof(info.why), "%s", SV_APP_REFUSED);
  }
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "name", name);
  cJSON_AddBoolToObject(o, "importable", info.importable);
  cJSON_AddStringToObject(o, "why", info.why);
  cJSON_AddStringToObject(o, "title_id", info.title_id);
  cJSON_AddStringToObject(o, "platform", info.ps4 ? "PS4" : "PS5");
  cJSON_AddStringToObject(o, "slot", info.slot);
  cJSON *names = NULL;
  names_load(&names);
  char shown[160] = "";
  if(info.title_id[0]) name_shown(names, info.title_id, shown, sizeof(shown));
  cJSON_Delete(names);
  cJSON_AddStringToObject(o, "title_name", shown);
  cJSON_AddStringToObject(o, "main_title", info.main_title);
  cJSON_AddNumberToObject(o, "files", info.files);
  cJSON_AddNumberToObject(o, "bytes", (double)info.bytes);
  cJSON_AddNumberToObject(o, "image_bytes", (double)info.image_size);
  cJSON_AddBoolToObject(o, "converted", info.converted);
  uint64_t avail = console_free();
  cJSON_AddNumberToObject(o, "free_bytes", avail == UINT64_MAX ? -1 : (double)avail);
  cJSON *users = cJSON_AddArrayToObject(o, "users");
  char uids[SV_MAX_USERS][9];
  const unsigned nu = users_all(uids, SV_MAX_USERS);
  for(unsigned i = 0; i < nu; i++) {
    cJSON *u = cJSON_CreateObject();
    char nm[64];
    user_name(uids[i], nm, sizeof(nm));
    cJSON_AddStringToObject(u, "uid", uids[i]);
    cJSON_AddStringToObject(u, "name", nm);
    int has_title = 0, has_slot = 0;
    if(info.importable) {
      has_title = title_has_files(uids[i], info.ps4 ? 0 : 1, info.title_id);
      char img[PATH_MAX];
      struct stat st;
      has_slot = snprintf(img, sizeof(img), "%s/%s/%s/%s/sdimg_%s", PS5TM_SAVE_HOME, uids[i], k_area[info.ps4 ? 0 : 1].data, info.title_id, info.slot) < (int)sizeof(img) &&
                 stat(img, &st) == 0;
    }
    cJSON_AddBoolToObject(u, "has_title", has_title);
    cJSON_AddBoolToObject(u, "has_slot", has_slot);
    cJSON_AddItemToArray(users, u);
  }
  return o;
}

static int
im_stop(void *c) { (void)c; return cancelled(); }
static void
im_phase(void *c, const char *t, uint64_t total) {
  (void)c;
  job_phase(__atomic_load_n(&g_nocancel, __ATOMIC_ACQUIRE) ? J_APPLY : J_COPY, t, total);
}
static void
im_no_return(void *c) {
  (void)c;
  __atomic_store_n(&g_nocancel, 1, __ATOMIC_RELEASE);      /* from here the console's files are changed: no stop is taken */
}
/* Asked once per slot, just before its point of no return and after everything that takes time (the donor search, writing and reading back the new image): a game that was
   started meanwhile holds the image about to be exchanged (and it may be the slot's own game or any other: all are refused, as at the start). */
static int
im_may_commit(void *c, char *why, size_t n) {
  (void)c;
  char gid[16];
  if(!game_running(gid, sizeof(gid))) return 0;
  snprintf(why, n, "Währenddessen wurde ein Spiel gestartet (%s).", gid);
  return 1;
}

static void *
import_main(void *arg) {
  job_args_t *a = arg;
  ps5tm_powerguard_hold();
  saves_housekeeping();
  char err[640] = {0};
  bk_t undo;
  memset(&undo, 0, sizeof(undo));
  char zip[PATH_MAX];
  saveimport_info_t info;
  if(a->nzips == 0) { snprintf(a->zipv[0], sizeof(a->zipv[0]), "%s", a->zipname); a->nzips = 1; }
  const unsigned total = a->nzips;

  if(import_zip_at(a->srcdir, a->zipv[0], zip, sizeof(zip)) != 0) { job_fail("Die ZIP-Datei ist nicht mehr da."); goto out; }
  if(saveimport_inspect(zip, &info, err, sizeof(err)) != 0) { job_fail("%s", err); goto out; }
  if(!info.importable) { job_fail("%s", info.why); goto out; }
  if(title_is_app(info.title_id)) { job_fail("%s", SV_APP_REFUSED); goto out; }
  snprintf(a->id, sizeof(a->id), "%.9s", info.title_id);
  const int first_ps4 = info.ps4;
  char first_id[16];
  snprintf(first_id, sizeof(first_id), "%s", info.title_id);
  PS5TM_INFO("saves_import_start", "Spielstände: Einspielen von %s für Benutzer %s beginnt (%u Spielstände).", info.title_id, a->uid, total);

  /* the title's present state first, once for all its slots, as a backup of its own (the same "undo" backup a restore makes); without a target only when the request
     said no_backup on purpose (ps5tm_saves_import_start refuses the rest) */
  const int iarea = info.ps4 ? 0 : 1;
  if(a->base[0] && title_has_files(a->uid, iarea, info.title_id)) {
    undo.sel   = calloc(1, sizeof(*undo.sel));
    undo.users = calloc(1, sizeof(*undo.users));
    if(!undo.sel || !undo.users) { job_fail("Kein Speicher."); goto out; }
    snprintf(undo.sel[0].uid, sizeof(undo.sel[0].uid), "%s", a->uid);
    snprintf(undo.sel[0].id, sizeof(undo.sel[0].id), "%s", info.title_id);
    undo.sel[0].area = iarea;
    undo.nsel = 1;
    snprintf(undo.users[0], 9, "%s", a->uid);
    undo.nusers  = 1;
    undo.with_db = 1;                                       /* the database goes along: the import writes a row into it */
    snprintf(undo.base, sizeof(undo.base), "%s", a->base);
    snprintf(undo.kind, sizeof(undo.kind), "undo");
    char tag[40];
    snprintf(tag, sizeof(tag), "vor-Einspielen_%s", info.title_id);
    const int rc = bk_write(&undo, tag, "Jetzigen Stand sichern", err, sizeof(err));
    if(rc == ECANCELED) { job_state(J_CANCELLED); goto out; }
    if(rc != 0) {
      PS5TM_WARN("saves_import_failed", "Spielstände: Einspielen von %s nicht begonnen, die Sicherung des jetzigen Stands schlug fehl.", info.title_id);
      job_fail("Der jetzige Stand ließ sich nicht sichern, deshalb wurde nichts eingespielt. %s", err);
      goto out;
    }
    pthread_mutex_lock(&g_lock);
    snprintf(g_job.undo, sizeof(g_job.undo), "%s", undo.dir);
    pthread_mutex_unlock(&g_lock);
  }

  {
    char gid[16];
    if(game_running(gid, sizeof(gid))) {
      job_fail("Währenddessen wurde ein Spiel gestartet (%s). Es wurde nichts eingespielt.", gid);
      goto out;
    }
  }

  {
    int acc_found = 0;
    const uint64_t account = user_account_id(a->uid, &acc_found);
    saveimport_owner_t owner_cache;                                  /* the owner search is done once for the slots of this job */
    memset(&owner_cache, 0, sizeof(owner_cache));
    unsigned done = 0, files = 0;
    uint64_t bytes = 0;
    char notes[560] = "", last_image[320] = "";
    for(unsigned i = 0; i < total; i++) {
      if(i > 0) {
        /* the next slot: its own look at the file, and a stop is taken again until it passes its point of no return */
        __atomic_store_n(&g_nocancel, 0, __ATOMIC_RELEASE);
        if(import_zip_at(a->srcdir, a->zipv[i], zip, sizeof(zip)) != 0) {
          job_fail("Die ZIP-Datei %.100s ist nicht mehr da. Eingespielt sind %u von %u Spielständen.", a->zipv[i], done, total);
          goto out;
        }
        if(saveimport_inspect(zip, &info, err, sizeof(err)) != 0 || !info.importable) {
          job_fail("%s Eingespielt sind %u von %u Spielständen.", err[0] ? err : info.why, done, total);
          goto out;
        }
        /* the file may have been swapped since the start: the title and the kind of the first one are what was looked at, backed up and agreed to */
        if(strcmp(info.title_id, first_id) || info.ps4 != first_ps4) {
          job_fail("Die ZIP-Datei %.100s gehört nicht mehr zum selben Titel wie die erste. Eingespielt sind %u von %u Spielständen.", a->zipv[i], done, total);
          goto out;
        }
      }
      saveimport_args_t ia;
      memset(&ia, 0, sizeof(ia));
      ia.zip = zip;
      ia.work_dir = SV_EXPORT_WORK;
      ia.home_dir = PS5TM_SAVE_HOME;
      ia.sys_dir = PS5TM_SYS_DATA;
      ia.uid = a->uid;
      ia.user_id = (uint32_t)strtoul(a->uid, NULL, 16);
      ia.account_id = account;
      ia.db_backup_dir = SV_DB_BACKUP;
      ia.journal_path = SV_JOURNAL;
      ia.owner_cache = &owner_cache;
      saveimport_hooks_t ih;
      memset(&ih, 0, sizeof(ih));
      ih.base.phase = im_phase;
      ih.base.work = ex_work;
      ih.base.current = ex_current;
      ih.base.stop = im_stop;
      ih.no_return = im_no_return;
      ih.may_commit = im_may_commit;
      ia.skip_title = title_is_app;
      saveimport_result_t res;
      const int rc = saveimport_run(&ia, &ih, &res, err, sizeof(err));
      if(rc == ECANCELED) {
        if(done) {
          PS5TM_INFO("saves_import_cancelled", "Spielstände: Einspielen abgebrochen, %u von %u Spielständen waren schon eingespielt.", done, total);
        } else {
          PS5TM_INFO("saves_import_cancelled", "Spielstände: Einspielen abgebrochen, an der Konsole ist nichts verändert.");
        }
        if(done) {
          pthread_mutex_lock(&g_lock);
          snprintf(g_job.note, sizeof(g_job.note), "Abgebrochen: Eingespielt sind %u von %u Spielständen.", done, total);
          pthread_mutex_unlock(&g_lock);
        }
        job_state(J_CANCELLED);
        goto out;
      }
      if(rc != 0) {
        PS5TM_WARN("saves_import_failed", "Spielstände: Einspielen fehlgeschlagen.");           /* the reason names files: for the page, not the log */
        if(total > 1) job_fail("Spielstand %.64s (%u von %u): %s Eingespielt sind %u von %u Spielständen.%s", info.slot, i + 1, total, err, done, total, undo.dir[0] ? " Der Stand davor ist gesichert." : "");
        else job_fail("%s%s", err, undo.dir[0] ? " Der Stand davor ist gesichert." : "");
        goto out;
      }
      done++;
      files += res.files;
      bytes += res.bytes;
      snprintf(last_image, sizeof(last_image), "%s", res.image);
      if(res.note[0]) {
        const size_t n = strlen(notes);
        if(n + 2 < sizeof(notes))
          snprintf(notes + n, sizeof(notes) - n, "%s%s%s%s%s", n ? " " : "", total > 1 ? "Spielstand " : "", total > 1 ? info.slot : "", total > 1 ? ": " : "", res.note);
      }
      if(!a->srcdir[0]) unlink(zip);                        /* the uploaded file has done its job; a file on a drive is the person's and stays */
      PS5TM_INFO("saves_import_done", "Spielstände: %s eingespielt, %u Dateien, Eintrag in der Datenbank %s.", info.title_id, res.files, res.db_inserted ? "neu" : "aktualisiert");
    }
    pthread_mutex_lock(&g_lock);
    snprintf(g_job.path, sizeof(g_job.path), "%s", last_image);
    g_job.ok_files = files;
    g_job.bytes_total = bytes;
    size_t n = 0;
    g_job.note[0] = 0;
    if(total > 1) n = (size_t)snprintf(g_job.note, sizeof(g_job.note), "%u Spielstände eingespielt.", done);
    if(notes[0] && n + 2 < sizeof(g_job.note)) n += (size_t)snprintf(g_job.note + n, sizeof(g_job.note) - n, "%s%s", n ? " " : "", notes);
    if((!acc_found || !account) && n + 2 < sizeof(g_job.note))
      snprintf(g_job.note + n, sizeof(g_job.note) - n, "%sFür diesen Benutzer wurde im Register der Konsole kein Konto gefunden; es wurde die Konto-ID %llu eingetragen.", n ? " " : "", (unsigned long long)account);
    pthread_mutex_unlock(&g_lock);
    job_state(J_DONE);
  }

out:
  free(undo.files.v);
  free(undo.sel);
  free(undo.users);
  ps5tm_powerguard_release();
  args_free(a);
  return NULL;
}

static int import_start_gated(const char *name, const char *from, const char *uid, const char *target_mount, int no_backup, char *err, size_t err_len);

int
ps5tm_saves_import_start(const char *name, const char *from, const char *uid, const char *target_mount, int no_backup, char *err, size_t err_len) {
  GATED(from, import_start_gated(name, from, uid, target_mount, no_backup, err, err_len));
}

static int
import_start_gated(const char *name, const char *from, const char *uid, const char *target_mount, int no_backup, char *err, size_t err_len) {
  char gid[16];
  if(game_running(gid, sizeof(gid))) {
    snprintf(err, err_len, "Es läuft ein Spiel (%s). Spielstände werden nur eingespielt, wenn kein Spiel läuft, auch kein pausiertes.", gid);
    return 409;
  }
  if(other_job_active(err, err_len)) return 409;
  if(is_pe(uid)) { snprintf(err, err_len, "%s", SV_PE_ONLY_BACKUP); return 403; }
  if(!uid_ok(uid) || !user_exists(uid)) { snprintf(err, err_len, "Diesen Benutzer gibt es an der Konsole nicht."); return 404; }

  /* name: one file, or the files of several slots of one title, separated by "," (a file name has no ","): each is looked at, nothing is started unless all can be put in */
  char list[16][140];
  unsigned nl = 0;
  {
    const char *p = name ? name : "";
    while(*p && nl < 16) {
      const char *q = strchr(p, ',');
      const size_t len = q ? (size_t)(q - p) : strlen(p);
      if(len == 0 || len >= sizeof(list[0])) { snprintf(err, err_len, "Der Name der ZIP-Datei ist ungültig."); return 400; }
      memcpy(list[nl], p, len);
      list[nl][len] = 0;
      nl++;
      p += len + (q ? 1 : 0);
    }
    if(nl == 0 || *p) { snprintf(err, err_len, "Der Name der ZIP-Datei ist ungültig oder es sind zu viele."); return 400; }
  }
  char zip[PATH_MAX], sdir[128] = "";
  char slots_seen[16][100];
  saveimport_info_t info, first;
  memset(&first, 0, sizeof(first));
  for(unsigned i = 0; i < nl; i++) {
    if(import_zip_locate(from, list[i], zip, sizeof(zip), sdir, sizeof(sdir)) != 0) { snprintf(err, err_len, "Diese ZIP-Datei gibt es nicht (mehr)."); return 404; }
    if(saveimport_inspect(zip, &info, err, err_len) != 0) return 400;
    if(!info.importable) { snprintf(err, err_len, "%s", info.why); return 400; }
    if(i == 0) {
      first = info;
      if(title_is_app(info.title_id)) { snprintf(err, err_len, "%s", SV_APP_REFUSED); return 403; }
    } else if(strcmp(first.title_id, info.title_id) || first.ps4 != info.ps4) { snprintf(err, err_len, "Die ZIP-Dateien gehören zu verschiedenen Titeln."); return 400; }
    for(unsigned k = 0; k < i; k++)
      if(!strcmp(list[k], list[i])) { snprintf(err, err_len, "Dieselbe ZIP-Datei steht mehrfach in der Liste."); return 400; }
    /* two files of one slot would replace each other: the one named last would win, whatever its age */
    for(unsigned k = 0; k < i; k++)
      if(!strcmp(slots_seen[k], info.slot)) { snprintf(err, err_len, "Zwei der ZIP-Dateien enthalten denselben Spielstand (%.60s): Es kann nur eine davon eingespielt werden.", info.slot); return 400; }
    snprintf(slots_seen[i], sizeof(slots_seen[i]), "%s", info.slot);
  }

  /* The job's housekeeping (saves_housekeeping) deletes ZIPs of the inbox that are more than a day old by their date: a file that was moved or copied there with its old
     date would be deleted by the very job that is started for it. A file that is about to be used is made "new". */
  if(!sdir[0])
    for(unsigned i = 0; i < nl; i++) {
      char zp[PATH_MAX];
      if(import_zip_path(list[i], zp, sizeof(zp)) == 0) (void)utime(zp, NULL);
    }

  job_args_t *a = calloc(1, sizeof(*a));
  if(!a) { snprintf(err, err_len, "Kein Speicher."); return 503; }
  snprintf(a->srcdir, sizeof(a->srcdir), "%s", sdir);
  snprintf(a->kind, sizeof(a->kind), "import");
  snprintf(a->uid, sizeof(a->uid), "%s", uid);
  snprintf(a->zipname, sizeof(a->zipname), "%s", list[0]);
  for(unsigned i = 0; i < nl; i++) snprintf(a->zipv[i], sizeof(a->zipv[i]), "%s", list[i]);
  a->nzips = nl;
  if(title_has_files(uid, first.ps4 ? 0 : 1, first.title_id)) {
    drive_t dr;
    if(target_mount && target_mount[0]) {
      if(drive_resolve(target_mount, &dr) != 0) { args_free(a); snprintf(err, err_len, "Dieses Ziel gibt es an der Konsole gerade nicht."); return 404; }
      snprintf(a->base, sizeof(a->base), "%s", dr.base);
    } else if(!no_backup) {
      args_free(a);
      snprintf(err, err_len, "Dieser Benutzer hat schon Spielstände dieses Titels. Sie werden vor dem Einspielen gesichert: Dafür ein Ziel wählen.");
      return 409;
    }
  }
  return job_launch(import_main, a, "import", err, err_len);
}

int
ps5tm_saves_busy(void) {
  pthread_mutex_lock(&g_lock);
  int active = job_active_locked();
  pthread_mutex_unlock(&g_lock);
  return active;
}

void
ps5tm_saves_cancel(void) {
  /* set under the lock that saw the job: a cancel arriving as one job ends must not hit the next */
  pthread_mutex_lock(&g_lock);
  int active = job_active_locked();
  if(active && !__atomic_load_n(&g_nocancel, __ATOMIC_ACQUIRE))
    __atomic_store_n(&g_cancel, 1, __ATOMIC_RELEASE);
  pthread_mutex_unlock(&g_lock);
}


/* ------------------------------------------------------------------ JSON */

cJSON *
ps5tm_saves_job_json(void) {
  job_t j;
  pthread_mutex_lock(&g_lock);
  j = g_job;
  pthread_mutex_unlock(&g_lock);

  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "state", k_state[j.state]);
  int active = j.state >= J_SCAN && j.state <= J_APPLY;
  cJSON_AddBoolToObject(o, "active", active);
  /* From the replacing of the first file to the end, a cancel is not taken (restore_main):
     the page hides its button then instead of showing one that does nothing. */
  cJSON_AddBoolToObject(o, "can_cancel", active && !__atomic_load_n(&g_nocancel, __ATOMIC_ACQUIRE));
  cJSON_AddStringToObject(o, "kind", j.kind);
  cJSON_AddStringToObject(o, "phase", j.phase);
  double pct = j.work_total ? 100.0 * (double)j.work_done / (double)j.work_total : 0.0;
  if(pct > 100.0) pct = 100.0;
  if(j.state == J_DONE) pct = 100.0;
  cJSON_AddNumberToObject(o, "percent", (double)(int)pct);
  cJSON_AddNumberToObject(o, "files_done", j.files_done);
  cJSON_AddNumberToObject(o, "files_total", j.files_total);
  cJSON_AddNumberToObject(o, "bytes_total", (double)j.bytes_total);
  cJSON_AddStringToObject(o, "current", j.current);
  cJSON_AddStringToObject(o, "error", j.error);
  cJSON_AddStringToObject(o, "note", j.note);
  cJSON_AddStringToObject(o, "path", j.path);
  cJSON_AddStringToObject(o, "undo", j.undo);
  cJSON_AddNumberToObject(o, "ok_files", j.ok_files);
  cJSON_AddNumberToObject(o, "bad_files", j.bad_files);
  cJSON_AddNumberToObject(o, "part", j.part);
  cJSON_AddNumberToObject(o, "parts", j.parts);
  cJSON_AddStringToObject(o, "part_title", j.parts > 1 ? j.part_id : "");
  uint64_t now = ps5tm_mono_ms();
  uint64_t end = j.finished_ms ? j.finished_ms : now;
  cJSON_AddNumberToObject(o, "elapsed_s", j.started_ms ? (double)((end - j.started_ms) / 1000) : 0);
  /* -1: nothing has ended yet. The page shows a result for a quarter of an hour, not for ever. */
  cJSON_AddNumberToObject(o, "finished_ago_s", j.finished_ms ? (double)((now - j.finished_ms) / 1000) : -1);
  return o;
}

/* The slots of a title: one image each (sdimg_<slot>), the console's own copies left out; a PS4 slot needs its key file (<slot>.bin) beside the image. */
static cJSON *
slots_json(const char *uid, int area, const char *id) {
  cJSON *arr = cJSON_CreateArray();
  char dir[PATH_MAX];
  if(!arr || snprintf(dir, sizeof(dir), "%s/%s/%s/%s", PS5TM_SAVE_HOME, uid, k_area[area].data, id) >= (int)sizeof(dir)) return arr;
  DIR *d = opendir(dir);
  if(!d) return arr;
  struct dirent *e;
  unsigned n = 0;
  while((e = readdir(d)) != NULL && n < 16) {
    if(strncmp(e->d_name, "sdimg_", 6)) continue;
    const char *slot = e->d_name + 6;
    if(!slot_ok(slot) || slot_is_system_copy(slot)) continue;
    char full[PATH_MAX];
    struct stat st;
    if(snprintf(full, sizeof(full), "%s/%s", dir, e->d_name) >= (int)sizeof(full) || stat(full, &st) != 0 || !S_ISREG(st.st_mode)) continue;
    if(area == 0) {
      char bin[PATH_MAX];
      struct stat bs;
      if(snprintf(bin, sizeof(bin), "%s/%s.bin", dir, slot) >= (int)sizeof(bin) || stat(bin, &bs) != 0) continue;
    }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "slot", slot);
    cJSON_AddNumberToObject(o, "bytes", (double)st.st_size);
    cJSON_AddNumberToObject(o, "mtime", (double)st.st_mtime);
    cJSON_AddItemToArray(arr, o);
    n++;
  }
  closedir(d);
  return arr;
}

static int
cmp_export_newest(const void *x, const void *y) {
  cJSON *ca = cJSON_GetObjectItem(*(cJSON *const *)x, "created"), *cb = cJSON_GetObjectItem(*(cJSON *const *)y, "created");
  const double a = cJSON_IsNumber(ca) ? ca->valuedouble : 0, b = cJSON_IsNumber(cb) ? cb->valuedouble : 0;
  return a < b ? 1 : a > b ? -1 : 0;
}

/* The ZIPs found in a listing, all of them (up to a bound that keeps the memory small) so that the cap on what a page is shown is applied to the NEWEST: a folder lists its
   files in the order they were made, and cutting that list at 60 would have dropped exactly the ones a person just made. */
#define SV_LIST_BOUND 4096u
typedef struct { cJSON **v; unsigned n, cap; } jlist_t;

static void
jlist_add(jlist_t *l, cJSON *o) {
  if(!o) return;
  if(l->n >= SV_LIST_BOUND) { cJSON_Delete(o); return; }
  if(l->n == l->cap) {
    const unsigned nc = l->cap ? l->cap * 2 : 64;
    cJSON **nv = realloc(l->v, nc * sizeof(*nv));
    if(!nv) { cJSON_Delete(o); return; }
    l->v = nv;
    l->cap = nc;
  }
  l->v[l->n++] = o;
}

/* Sorts newest first, hands the first SV_EXPORT_MAX to the array and frees the rest. */
static cJSON *
jlist_array(jlist_t *l) {
  cJSON *arr = cJSON_CreateArray();
  if(l->n > 1) qsort(l->v, l->n, sizeof(l->v[0]), cmp_export_newest);
  for(unsigned i = 0; i < l->n; i++) {
    if(arr && i < SV_EXPORT_MAX) cJSON_AddItemToArray(arr, l->v[i]);
    else cJSON_Delete(l->v[i]);
  }
  free(l->v);
  l->v = NULL;
  l->n = l->cap = 0;
  return arr;
}

/* The ZIPs a page can download: the finished ones in the export folder, newest first. */
static cJSON *
exports_json(void) {
  DIR *d = opendir(SV_EXPORT_DIR);
  if(!d) return cJSON_CreateArray();
  jlist_t found = { 0 };
  struct dirent *e;
  while((e = readdir(d)) != NULL) {
    if(!export_name_ok(e->d_name)) continue;
    char full[PATH_MAX];
    struct stat st;
    if(snprintf(full, sizeof(full), "%s/%s", SV_EXPORT_DIR, e->d_name) >= (int)sizeof(full) || lstat(full, &st) != 0 || !S_ISREG(st.st_mode)) continue;
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "name", e->d_name);
    cJSON_AddNumberToObject(o, "bytes", (double)st.st_size);
    cJSON_AddNumberToObject(o, "created", (double)st.st_mtime);
    jlist_add(&found, o);
  }
  closedir(d);
  return jlist_array(&found);
}

/* The ZIPs on the drives the console has now (the ZIP folder of each), newest first: what a stick brings from another console. Each: mount, label, name, bytes, created. */
static cJSON *
zips_json(void) {
  drive_t dr[16];
  const unsigned nd = drives_enter(dr, 16);
  jlist_t found = { 0 };
  for(unsigned i = 0; i < nd; i++) {
    char dir[128];
    if(zip_dir_of(&dr[i], dir, sizeof(dir)) != 0) continue;
    DIR *d = opendir(dir);
    if(!d) continue;
    struct dirent *e;
    while((e = readdir(d)) != NULL) {
      if(!export_name_ok(e->d_name)) continue;
      char full[PATH_MAX];
      struct stat st;
      if(snprintf(full, sizeof(full), "%s/%s", dir, e->d_name) >= (int)sizeof(full) || lstat(full, &st) != 0 || !S_ISREG(st.st_mode)) continue;
      cJSON *o = cJSON_CreateObject();
      cJSON_AddStringToObject(o, "mount", dr[i].mount);
      cJSON_AddStringToObject(o, "label", dr[i].label);
      cJSON_AddStringToObject(o, "name", e->d_name);
      cJSON_AddNumberToObject(o, "bytes", (double)st.st_size);
      cJSON_AddNumberToObject(o, "created", (double)st.st_mtime);
      jlist_add(&found, o);
    }
    closedir(d);
  }
  drives_leave(dr, nd);
  return jlist_array(&found);
}

static void sa_sig_walk(const char *dir, const char *rel, int depth, uint64_t *sig, unsigned *count, int64_t *newest);

static void
measure_title(const char *uid, int area, const char *id, uint64_t *bytes, unsigned *files, int64_t *mtime) {
  char data[PATH_MAX], meta[PATH_MAX];
  title_dirs(uid, area, id, data, sizeof(data), meta, sizeof(meta));
  flist_t l = { 0 };
  char rel[SV_REL_MAX];
  snprintf(rel, sizeof(rel), "x");
  add_tree(&l, data, rel);
  add_tree(&l, meta, rel);
  *bytes = l.bytes;
  *files = (unsigned)l.n;
  *mtime = 0;
  if(area == SV_PE_AREA) {                   /* the emulator's files lie folders deep (profile, game): the newest of all of them */
    uint64_t sig = 0;
    unsigned count = 0;
    sa_sig_walk(data, "d", 0, &sig, &count, mtime);
    free(l.v);
    return;
  }
  /* newest change: stat the data files again — a list of the names alone has no times */
  char abs[PATH_MAX];
  DIR *d = opendir(data);
  if(d) {
    struct dirent *e;
    while((e = readdir(d)) != NULL) {
      if(e->d_name[0] == '.') continue;
      struct stat st;
      snprintf(abs, sizeof(abs), "%s/%s", data, e->d_name);
      if(stat(abs, &st) == 0 && S_ISREG(st.st_mode) && (int64_t)st.st_mtime > *mtime) *mtime = (int64_t)st.st_mtime;
    }
    closedir(d);
  }
  free(l.v);
}

/* Backup folders are named by their UTC stamp: the larger name is the newer one. */
typedef struct { char name[64]; unsigned d; unsigned char r; } bname_t;   /* r: index in k_sv_dirs */

static int
cmp_bname_newest_first(const void *x, const void *y) {
  const bname_t *a = x, *b = y;
  int c = strcmp(b->name, a->name);
  return c ? c : (a->d < b->d ? -1 : a->d > b->d ? 1 : 0);
}

/* Newest first. */
static int
cmp_backups_by_created(const void *x, const void *y) {
  cJSON *ca = cJSON_GetObjectItem(*(cJSON *const *)x, "created");
  cJSON *cb = cJSON_GetObjectItem(*(cJSON *const *)y, "created");
  double a = cJSON_IsNumber(ca) ? ca->valuedouble : 0, b = cJSON_IsNumber(cb) ? cb->valuedouble : 0;
  return a < b ? 1 : a > b ? -1 : 0;
}

/* ---- automatic backup after a game (07.12.2026, wish of the user after Garlic SaveMgr 2.0: only the idea, no code)
 *
 * A watcher looks every few seconds at which title runs. When a title shows up, the state of its saves is noted (names, sizes and times
 * of the files, per user, as a sum: nothing is read). When it has gone, and no game has run for SA_SETTLE_MS since, the state is taken
 * again: for every user whose saves of that title changed, a backup of them is made, as by hand (kind "auto", folder "<time>_auto_<id>",
 * without the save database: the database is a record only and the backups stay small). A title that was already running when the app
 * started has no state from its start: its saves are backed up at its end in any case. Another job of the app (a copy, a conversion, an
 * eject) is waited for, SA_TRIES times SA_RETRY_MS at most; a target that is not there is said once, in the history.
 *
 * Then "keep": of the automatic backups of that title on that drive only the newest N stay, the older ones go. Backups made by hand and
 * the copies before a restore or a delete are never removed. 0 keeps everything.
 *
 * The setting lives in its own file. Off by default. */

#define SA_FILE        PS5TM_DATA_DIR "/saves-auto.json"
#define SA_SETTLE_MS   20000ull
#define SA_RETRY_MS    30000ull
#define SA_TRIES       20u
#define SA_PENDING     8u
#define SA_KEEP_MAX    100
#define SA_KEEP_DEF    10
#define SA_ENTRIES     (SV_MAX_USERS * 2 + 1)        /* a user can have a title's saves in both areas; plus the emulator */
#define SA_SIG_FILES   20000u

typedef struct { int enabled; char target[40]; int keep; } sa_cfg_t;
typedef struct { char uid[9]; char id[10]; int area; uint64_t sig; } sa_ent_t;
typedef struct { char id[10]; int known; unsigned n; sa_ent_t e[SA_ENTRIES]; uint64_t due_ms; unsigned tries; } sa_title_t;

static pthread_mutex_t g_sa_lock = PTHREAD_MUTEX_INITIALIZER;
static sa_cfg_t   g_sa = { 0, "/user", SA_KEEP_DEF };
static int        g_sa_loaded;
static sa_title_t g_sa_cur;                    /* the title running, as its saves were when it was first seen */
static int        g_sa_have_cur;
static int        g_sa_first = 1;              /* the first look after the start of the app */
static sa_title_t g_sa_pend[SA_PENDING];       /* titles that ended, waiting for their backup */
static unsigned   g_sa_npend;
static struct { int64_t when; char id[10]; char result[12]; char text[400]; } g_sa_last;

static int
sa_target_ok(const char *t) {
  if(!t || !t[0] || strlen(t) >= sizeof(g_sa.target) || strstr(t, "..") || strchr(t, '\\')) return 0;
  for(const unsigned char *c = (const unsigned char *)t; *c; c++)   /* sa_save_locked writes it into JSON as it is */
    if(*c < 0x20 || *c == 0x7f || *c == '"') return 0;
  return !strcmp(t, "/user") || !strncmp(t, "/mnt/", 5);
}

static void
sa_load_locked(void) {
  if(g_sa_loaded) return;
  g_sa_loaded = 1;
  FILE *f = fopen(SA_FILE, "rb");
  if(!f) return;
  char buf[1024];
  size_t n = fread(buf, 1, sizeof(buf) - 1, f);
  fclose(f);
  buf[n] = 0;
  cJSON *j = cJSON_Parse(buf);
  if(!j) return;
  cJSON *e = cJSON_GetObjectItem(j, "enabled"), *t = cJSON_GetObjectItem(j, "target"), *k = cJSON_GetObjectItem(j, "keep");
  if(cJSON_IsBool(e)) g_sa.enabled = cJSON_IsTrue(e);
  if(cJSON_IsString(t) && sa_target_ok(t->valuestring)) snprintf(g_sa.target, sizeof(g_sa.target), "%s", t->valuestring);
  if(cJSON_IsNumber(k) && k->valuedouble >= 0 && k->valuedouble <= SA_KEEP_MAX) g_sa.keep = (int)k->valuedouble;
  cJSON_Delete(j);
}

static int
sa_save_locked(char *err, size_t err_len) {
  char txt[256], tmp[PATH_MAX];
  snprintf(txt, sizeof(txt), "{\"enabled\":%s,\"target\":\"%s\",\"keep\":%d}\n", g_sa.enabled ? "true" : "false", g_sa.target, g_sa.keep);
  snprintf(tmp, sizeof(tmp), "%s.ps5cc-teil", SA_FILE);
  errno = 0;
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  int ok = fd >= 0 && write(fd, txt, strlen(txt)) == (ssize_t)strlen(txt) && fsync(fd) == 0;
  if(fd >= 0 && close(fd) != 0) ok = 0;
  if(ok && rename(tmp, SA_FILE) != 0) ok = 0;
  if(!ok) {
    int why = errno ? errno : EIO;   /* taken before unlink(), which sets its own errno when the part file is not there */
    unlink(tmp);
    snprintf(err, err_len, "Die Einstellung ließ sich nicht speichern: %s", err_text(why));
    return -1;
  }
  return 0;
}

static void
sa_note(const char *id, const char *result, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void
sa_note(const char *id, const char *result, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  pthread_mutex_lock(&g_sa_lock);
  g_sa_last.when = (int64_t)time(NULL);
  snprintf(g_sa_last.id, sizeof(g_sa_last.id), "%s", id);
  snprintf(g_sa_last.result, sizeof(g_sa_last.result), "%s", result);
  vsnprintf(g_sa_last.text, sizeof(g_sa_last.text), fmt, ap);
  pthread_mutex_unlock(&g_sa_lock);
  va_end(ap);
}

/* Names, sizes and times of the files below dir, as one sum (the order of readdir does not change it); *count files. */
static void
sa_sig_walk(const char *dir, const char *rel, int depth, uint64_t *sig, unsigned *count, int64_t *newest) {
  if(depth > SV_MAX_DEPTH + 2 || *count > SA_SIG_FILES) return;
  DIR *d = opendir(dir);
  if(!d) return;
  struct dirent *e;
  while((e = readdir(d)) != NULL) {
    if(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    const size_t n = strlen(e->d_name), sl = strlen(SV_NEW_SUFFIX);
    if(n > sl && !strcmp(e->d_name + n - sl, SV_NEW_SUFFIX)) continue;
    char path[PATH_MAX], sub[PATH_MAX];
    if(snprintf(path, sizeof(path), "%s/%s", dir, e->d_name) >= (int)sizeof(path)) continue;
    if(snprintf(sub, sizeof(sub), "%s/%s", rel, e->d_name) >= (int)sizeof(sub)) continue;
    struct stat st;
    if(lstat(path, &st) != 0) continue;
    if(S_ISDIR(st.st_mode)) { sa_sig_walk(path, sub, depth + 1, sig, count, newest); continue; }
    if(!S_ISREG(st.st_mode)) continue;
    uint64_t h = 1469598103934665603ull;
    for(const unsigned char *p = (const unsigned char *)sub; *p; p++) { h ^= *p; h *= 1099511628211ull; }
    h ^= (uint64_t)st.st_size;  h *= 1099511628211ull;
    h ^= (uint64_t)st.st_mtime; h *= 1099511628211ull;
    *sig += h;
    (*count)++;
    if(newest && (int64_t)st.st_mtime > *newest) *newest = (int64_t)st.st_mtime;
  }
  closedir(d);
}

static uint64_t
sa_sig(const char *uid, int area, const char *id) {
  char data[PATH_MAX], meta[PATH_MAX];
  title_dirs(uid, area, id, data, sizeof(data), meta, sizeof(meta));
  uint64_t sig = 0;
  unsigned count = 0;
  sa_sig_walk(data, "d", 0, &sig, &count, NULL);
  sa_sig_walk(meta, "m", 0, &sig, &count, NULL);
  return sig + (uint64_t)count * 0x9e3779b97f4a7c15ull;
}

/* The saves of title `id` as they are now: every user that has some (each area its own entry), and the emulator's when it is the emulator. */
static void
sa_snapshot(const char *id, sa_title_t *t) {
  memset(t, 0, sizeof(*t));
  snprintf(t->id, sizeof(t->id), "%s", id);
  char uids[SV_MAX_USERS][9];
  const unsigned nu = users_all(uids, SV_MAX_USERS);
  for(unsigned u = 0; u < nu; u++)
    for(int ar = 0; ar < 2 && t->n < SA_ENTRIES; ar++) {
      char data[PATH_MAX], meta[PATH_MAX];
      struct stat st;
      title_dirs(uids[u], ar, id, data, sizeof(data), meta, sizeof(meta));
      if(stat(data, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
      sa_ent_t *e = &t->e[t->n++];
      snprintf(e->uid, sizeof(e->uid), "%s", uids[u]);
      snprintf(e->id, sizeof(e->id), "%s", id);
      e->area = ar;
      e->sig = sa_sig(uids[u], ar, id);
    }
  if((!strcmp(id, SV_PE_ID) || !strcmp(id, SV_PE_MIRROR)) && t->n < SA_ENTRIES && titles_of(SV_PE_UID, NULL, 0) > 0) {
    sa_ent_t *e = &t->e[t->n++];
    snprintf(e->uid, sizeof(e->uid), "%s", SV_PE_UID);
    snprintf(e->id, sizeof(e->id), "%s", SV_PE_ID);
    e->area = SV_PE_AREA;
    e->sig = sa_sig(SV_PE_UID, SV_PE_AREA, SV_PE_ID);
  }
}

static const sa_ent_t *
sa_find(const sa_title_t *t, const sa_ent_t *e) {
  for(unsigned i = 0; i < t->n; i++)
    if(!strcmp(t->e[i].uid, e->uid) && t->e[i].area == e->area && !strcmp(t->e[i].id, e->id)) return &t->e[i];
  return NULL;
}

/* The titles waiting for their backup, in a file of their own (08.12.2026): an app restarted in the seconds after a game ended (a new
   ELF sent, a crash) would forget them otherwise. Written when the queue changes (a game's end, a backup's start), gone when it is empty;
   read back at the first look after the start, then each one waits SA_SETTLE_MS again. */
#define SA_PEND_FILE   PS5TM_DATA_DIR "/saves-auto-pending.json"
#define SA_PEND_MAX    (64u * 1024u)
static int g_sa_pend_loaded;                   /* the file of before the start was read (or dropped: the backup is off) */

static void
sa_pend_save_locked(void) {
  if(!g_sa_npend) { unlink(SA_PEND_FILE); return; }
  cJSON *arr = cJSON_CreateArray();
  if(!arr) return;
  for(unsigned i = 0; i < g_sa_npend; i++) {
    const sa_title_t *t = &g_sa_pend[i];
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", t->id);
    cJSON_AddBoolToObject(o, "known", t->known);
    cJSON *es = cJSON_AddArrayToObject(o, "e");
    for(unsigned k = 0; k < t->n; k++) {
      char sig[17];
      snprintf(sig, sizeof(sig), "%016llx", (unsigned long long)t->e[k].sig);   /* as text: a JSON number would lose bits */
      cJSON *e = cJSON_CreateObject();
      cJSON_AddStringToObject(e, "uid", t->e[k].uid);
      cJSON_AddStringToObject(e, "id", t->e[k].id);
      cJSON_AddNumberToObject(e, "area", t->e[k].area);
      cJSON_AddStringToObject(e, "sig", sig);
      cJSON_AddItemToArray(es, e);
    }
    cJSON_AddItemToArray(arr, o);
  }
  char *txt = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  if(!txt) return;
  char tmp[PATH_MAX];
  snprintf(tmp, sizeof(tmp), "%s.ps5cc-teil", SA_PEND_FILE);
  const size_t len = strlen(txt);
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  int ok = fd >= 0 && write(fd, txt, len) == (ssize_t)len && fsync(fd) == 0;
  if(fd >= 0 && close(fd) != 0) ok = 0;
  if(!ok || rename(tmp, SA_PEND_FILE) != 0) unlink(tmp);
  cJSON_free(txt);
}

/* Returns how many titles came back. */
static unsigned
sa_pend_load_locked(uint64_t now) {
  FILE *f = fopen(SA_PEND_FILE, "rb");
  if(!f) return 0;
  char *buf = malloc(SA_PEND_MAX);
  if(!buf) { fclose(f); return 0; }
  const size_t n = fread(buf, 1, SA_PEND_MAX - 1, f);
  fclose(f);
  buf[n] = 0;
  cJSON *arr = cJSON_Parse(buf);
  free(buf);
  unsigned got = 0;
  const cJSON *o;
  cJSON_ArrayForEach(o, arr) {
    if(g_sa_npend >= SA_PENDING) break;
    const cJSON *id = cJSON_GetObjectItem(o, "id"), *kn = cJSON_GetObjectItem(o, "known"), *e;
    if(!cJSON_IsString(id) || !tid_ok(id->valuestring)) continue;
    sa_title_t *t = &g_sa_pend[g_sa_npend];
    memset(t, 0, sizeof(*t));
    snprintf(t->id, sizeof(t->id), "%s", id->valuestring);
    t->known = cJSON_IsTrue(kn);
    cJSON_ArrayForEach(e, cJSON_GetObjectItem(o, "e")) {
      const cJSON *u = cJSON_GetObjectItem(e, "uid"), *ti = cJSON_GetObjectItem(e, "id"), *ar = cJSON_GetObjectItem(e, "area"),
                  *sg = cJSON_GetObjectItem(e, "sig");
      if(t->n >= SA_ENTRIES || !cJSON_IsString(u) || !uid_ok(u->valuestring) || !cJSON_IsString(ti) || !tid_ok(ti->valuestring) ||
         !cJSON_IsNumber(ar) || ar->valueint < 0 || ar->valueint >= SV_AREAS || !cJSON_IsString(sg)) {
        t->known = 0;                                    /* a state not read whole: back up in any case */
        continue;
      }
      sa_ent_t *x = &t->e[t->n++];
      snprintf(x->uid, sizeof(x->uid), "%s", u->valuestring);
      snprintf(x->id, sizeof(x->id), "%s", ti->valuestring);
      x->area = ar->valueint;
      x->sig = strtoull(sg->valuestring, NULL, 16);
    }
    t->due_ms = now + SA_SETTLE_MS;
    t->tries = 0;
    g_sa_npend++;
    got++;
  }
  cJSON_Delete(arr);
  return got;
}

/* A title that ended: it waits SA_SETTLE_MS. Ended twice before its backup (started again in between), its state of the first start counts. */
static void
sa_push_locked(const sa_title_t *t, uint64_t now) {
  for(unsigned i = 0; i < g_sa_npend; i++) {
    sa_title_t *p = &g_sa_pend[i];
    if(strcmp(p->id, t->id)) continue;
    for(unsigned k = 0; k < t->n && p->n < SA_ENTRIES; k++)
      if(!sa_find(p, &t->e[k])) p->e[p->n++] = t->e[k];
    p->known = p->known && t->known;
    p->due_ms = now + SA_SETTLE_MS;
    p->tries = 0;
    sa_pend_save_locked();
    return;
  }
  if(g_sa_npend == SA_PENDING) {                          /* full: the oldest goes (eight games ended without a pause in between) */
    memmove(&g_sa_pend[0], &g_sa_pend[1], (SA_PENDING - 1) * sizeof(g_sa_pend[0]));
    g_sa_npend--;
  }
  g_sa_pend[g_sa_npend] = *t;
  g_sa_pend[g_sa_npend].due_ms = now + SA_SETTLE_MS;
  g_sa_pend[g_sa_npend].tries = 0;
  g_sa_npend++;
  sa_pend_save_locked();
}

static void *auto_main(void *arg);

/* One title's backup: 0 started or nothing to do (the title leaves the queue), 1 to be tried again later. */
static int
sa_start(const sa_title_t *p, const sa_cfg_t *cfg) {
  sa_title_t now;
  sa_snapshot(p->id, &now);
  job_args_t *a = calloc(1, sizeof(*a));
  if(!a) return 1;
  a->sel   = calloc(SA_ENTRIES, sizeof(*a->sel));
  a->users = calloc(SV_JOB_USERS, sizeof(*a->users));
  if(!a->sel || !a->users) { args_free(a); return 1; }
  for(unsigned i = 0; i < now.n; i++) {
    const sa_ent_t *was = sa_find(p, &now.e[i]);
    if(p->known && was && was->sig == now.e[i].sig) continue;           /* unchanged */
    if(!title_has_files(now.e[i].uid, now.e[i].area, now.e[i].id)) continue;
    snprintf(a->sel[a->nsel].uid, sizeof(a->sel[0].uid), "%s", now.e[i].uid);
    snprintf(a->sel[a->nsel].id, sizeof(a->sel[0].id), "%s", now.e[i].id);
    a->sel[a->nsel].area = now.e[i].area;
    a->nsel++;
    int dup = 0;
    for(unsigned k = 0; k < a->nusers; k++) if(!strcmp(a->users[k], now.e[i].uid)) dup = 1;
    if(!dup && a->nusers < SV_JOB_USERS) snprintf(a->users[a->nusers++], 9, "%s", now.e[i].uid);
  }
  if(a->nsel == 0) {
    args_free(a);
    if(now.n) {
      PS5TM_INFO("saves_auto_unchanged", "Spielstände: %s beendet, Spielstände unverändert, keine automatische Sicherung.", p->id);
      sa_note(p->id, "unchanged", "Die Spielstände haben sich nicht geändert, es wurde nichts gesichert.");
    }
    return 0;
  }
  drive_t dr;
  if(drive_resolve(cfg->target, &dr) != 0) {
    args_free(a);
    PS5TM_WARN("saves_auto_no_target", "Spielstände: automatische Sicherung von %s ausgelassen, das Ziel ist nicht da.", p->id);
    sa_note(p->id, "failed", "Das Ziel der automatischen Sicherung ist nicht da (Laufwerk abgezogen oder ausgeworfen). Es wurde nichts gesichert.");
    ps5tm_hist_add("saves_auto", "Spielstände", p->id, "failed",
                   "Das Ziel der automatischen Sicherung ist nicht da (Laufwerk abgezogen oder ausgeworfen). Es wurde nichts gesichert.", 0, 0);
    return 0;
  }
  /* a drive that is being ejected, or has just been and announces itself again: later (the eject rules, 04.12.2026) */
  if(strcmp(cfg->target, "/user") && (ps5tm_usbeject_quiet() || ps5tm_usbeject_settling(dr.base))) {
    args_free(a);
    return 1;
  }
  snprintf(a->kind, sizeof(a->kind), "auto");
  snprintf(a->base, sizeof(a->base), "%s", dr.base);
  snprintf(a->auto_id, sizeof(a->auto_id), "%s", p->id);
  a->keep = cfg->keep;
  a->auto_prev = malloc(sizeof(sa_title_t));
  if(a->auto_prev) memcpy(a->auto_prev, p, sizeof(sa_title_t));
  char err[300];
  const int rc = job_launch(auto_main, a, "auto", err, sizeof(err));   /* frees a when it does not start */
  if(rc == 200) return 0;
  if(rc == 409) return 1;
  sa_note(p->id, "failed", "%s", err);
  return 0;
}

/* One look: called every few seconds by the watcher (a host test calls it with times of its own). */
void
ps5tm_saves_auto_tick(uint64_t now) {
  unsigned resumed = 0;
  pthread_mutex_lock(&g_sa_lock);
  sa_load_locked();
  const sa_cfg_t cfg = g_sa;
  if(!cfg.enabled) {                                      /* off: nothing is watched and nothing waits; not even the game is asked for */
    if(g_sa_npend || !g_sa_pend_loaded) {
      g_sa_npend = 0;
      unlink(SA_PEND_FILE);
    }
    g_sa_pend_loaded = 1;
    g_sa_have_cur = 0;
    g_sa_first = 0;
    pthread_mutex_unlock(&g_sa_lock);
    return;
  }
  if(!g_sa_pend_loaded) {
    g_sa_pend_loaded = 1;
    resumed = sa_pend_load_locked(now);
  }
  pthread_mutex_unlock(&g_sa_lock);
  if(resumed)
    PS5TM_INFO("saves_auto_resumed", "Spielstände: %u automatische Sicherung(en) von vor dem Neustart der App wieder vorgemerkt.", resumed);

  char gid[16];
  const int run = game_running(gid, sizeof(gid));

  pthread_mutex_lock(&g_sa_lock);
  const int have = g_sa_have_cur, first = g_sa_first;
  char cur[10];
  snprintf(cur, sizeof(cur), "%s", g_sa_cur.id);
  g_sa_first = 0;
  pthread_mutex_unlock(&g_sa_lock);

  const int is_title = run && tid_ok(gid) && !title_is_app(gid);
  if(is_title && (!have || strcmp(cur, gid))) {
    sa_title_t *t = malloc(sizeof(*t));                 /* some 1.5 KB: not on the watcher's stack */
    if(t) {
      sa_snapshot(gid, t);
      t->known = !first;
      pthread_mutex_lock(&g_sa_lock);
      if(g_sa_have_cur) sa_push_locked(&g_sa_cur, now);   /* another title took over */
      g_sa_cur = *t;
      g_sa_have_cur = 1;
      pthread_mutex_unlock(&g_sa_lock);
      free(t);
    }
  } else if(!run && have) {
    pthread_mutex_lock(&g_sa_lock);
    sa_push_locked(&g_sa_cur, now);
    g_sa_have_cur = 0;
    pthread_mutex_unlock(&g_sa_lock);
  }

  /* the queue: only while no game runs (a game may hold its saves open) and no job of the saves is under way */
  if(run || ps5tm_saves_busy()) return;
  sa_title_t *p = malloc(sizeof(*p));
  if(!p) return;
  int got = 0;
  pthread_mutex_lock(&g_sa_lock);
  if(g_sa_npend && g_sa_pend[0].due_ms <= now) {
    *p = g_sa_pend[0];
    memmove(&g_sa_pend[0], &g_sa_pend[1], (g_sa_npend - 1) * sizeof(g_sa_pend[0]));
    g_sa_npend--;
    got = 1;
  }
  pthread_mutex_unlock(&g_sa_lock);
  if(got) {                                               /* the file still names it until here: a restart in between loses nothing */
    if(sa_start(p, &cfg) == 1) {
      p->tries++;
      if(p->tries < SA_TRIES) {
        p->due_ms = now + SA_RETRY_MS;
        pthread_mutex_lock(&g_sa_lock);
        if(g_sa_npend < SA_PENDING) g_sa_pend[g_sa_npend++] = *p;
        pthread_mutex_unlock(&g_sa_lock);
      } else {
        PS5TM_WARN("saves_auto_gave_up", "Spielstände: automatische Sicherung von %s aufgegeben, die App war zu lange mit anderem beschäftigt.", p->id);
        sa_note(p->id, "failed", "Die App war über zehn Minuten mit einem anderen Vorgang beschäftigt; die automatische Sicherung wurde ausgelassen.");
      }
    }
    pthread_mutex_lock(&g_sa_lock);
    sa_pend_save_locked();
    pthread_mutex_unlock(&g_sa_lock);
  }
  free(p);
}

#ifdef PS5TM_HOST_TEST
/* The tests restart the app: what lives in memory alone is gone, the files stay. */
void
ps5tm_saves_auto_test_restart(void) {
  pthread_mutex_lock(&g_sa_lock);
  g_sa_npend = 0;
  g_sa_have_cur = 0;
  g_sa_first = 1;
  g_sa_pend_loaded = 0;
  g_sa_loaded = 0;
  pthread_mutex_unlock(&g_sa_lock);
}
#endif

static void *
sa_thread(void *arg) {
  (void)arg;
  for(;;) {
    ps5tm_saves_auto_tick(ps5tm_mono_ms());
    sleep(4);
  }
  return NULL;
}

void
ps5tm_saves_auto_init(void) {
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_attr_setstacksize(&attr, 256 * 1024);     /* the walk holds two paths per folder level */
  pthread_t t;
  if(pthread_create(&t, &attr, sa_thread, NULL) != 0)
    PS5TM_WARN("saves_auto_thread", "Spielstände: Der Wächter für die automatische Sicherung ließ sich nicht starten.");
  pthread_attr_destroy(&attr);
}

/* The automatic backups of one title on one drive: the newest `keep` stay, `just` (the one just made) always. Only backups of this console
   whose saves all belong to the accounts of the new one count (users): a drive that travels between consoles, or a game two people play, never
   loses another console's or another person's backups through this. Returns how many went. */
typedef struct { double created; char path[PATH_MAX]; } sa_old_t;

static int
sa_cmp_old(const void *x, const void *y) {
  const sa_old_t *a = x, *b = y;
  if(a->created != b->created) return a->created < b->created ? 1 : -1;
  return strcmp(b->path, a->path);
}

static unsigned
sa_prune(const char *base, const char *id, int keep, const char *just, char (*users)[9], unsigned nusers) {
  if(keep <= 0) return 0;
  char here[128];
  console_id(here, sizeof(here));
  /* the emulator runs as PPSA99008 or as its mirror PPSA99016; its backups hold SV_PE_ID either way and count as one series */
  const int pe = !strcmp(id, SV_PE_ID) || !strcmp(id, SV_PE_MIRROR);
  char root[PATH_MAX], tag[24], tag2[24];
  snprintf(tag, sizeof(tag), "_auto_%s", pe ? SV_PE_ID : id);
  snprintf(tag2, sizeof(tag2), "_auto_%s", pe ? SV_PE_MIRROR : id);
  sa_old_t *v = malloc(256 * sizeof(*v));
  unsigned n = 0;
  for(int r = 0; r < 2 && v; r++) {                    /* the folder of today's name and the old one: both hold automatic backups */
  snprintf(root, sizeof(root), "%s/%s", base, k_sv_dirs[r]);
  DIR *d = opendir(root);
  if(!d) continue;
  struct dirent *e;
  while((e = readdir(d)) != NULL && n < 256) {
    if(e->d_name[0] == '.' || (!strstr(e->d_name, tag) && !strstr(e->d_name, tag2))) continue;
    char full[PATH_MAX];
    if(snprintf(full, sizeof(full), "%s/%s", root, e->d_name) >= (int)sizeof(full)) continue;
    struct stat st;
    if(lstat(full, &st) != 0 || !S_ISDIR(st.st_mode) || !backup_complete(full)) continue;
    cJSON *m = manifest_load(full);
    if(!m) continue;
    cJSON *k = cJSON_GetObjectItem(m, "kind"), *cr = cJSON_GetObjectItem(m, "created"), *cj = cJSON_GetObjectItem(m, "console"), *t;
    int mine = cJSON_IsString(k) && !strcmp(k->valuestring, "auto") && cJSON_IsString(cj) && !strcmp(cj->valuestring, here), titles = 0;
    cJSON_ArrayForEach(t, cJSON_GetObjectItem(m, "titles")) {        /* only backups of this title alone, of these accounts */
      cJSON *tid = cJSON_GetObjectItem(t, "id"), *tu = cJSON_GetObjectItem(t, "uid");
      titles++;
      if(!cJSON_IsString(tid) || (pe ? strcmp(tid->valuestring, SV_PE_ID) && strcmp(tid->valuestring, SV_PE_MIRROR) : strcmp(tid->valuestring, id))) mine = 0;
      int known = 0;
      for(unsigned u = 0; cJSON_IsString(tu) && u < nusers; u++) if(!strcmp(tu->valuestring, users[u])) known = 1;
      if(!known) mine = 0;
    }
    if(mine && titles) {
      v[n].created = cJSON_IsNumber(cr) ? cr->valuedouble : 0;
      snprintf(v[n].path, sizeof(v[n].path), "%s", full);
      n++;
    }
    cJSON_Delete(m);
  }
  closedir(d);
  }
  unsigned gone = 0;
  if(v) {
    qsort(v, n, sizeof(*v), sa_cmp_old);
    int kept = just && just[0] ? 1 : 0;                  /* the new one counts as one of them */
    for(unsigned i = 0; i < n; i++) {
      if(just && !strcmp(v[i].path, just)) continue;
      if(kept < keep) { kept++; continue; }
      remove_own(v[i].path);
      struct stat st;
      if(lstat(v[i].path, &st) != 0) gone++;
    }
  }
  free(v);
  return gone;
}

static void *
auto_main(void *arg) {
  job_args_t *a = arg;
  ps5tm_powerguard_hold();
  bk_t b;
  memset(&b, 0, sizeof(b));
  snprintf(b.base, sizeof(b.base), "%s", a->base);
  snprintf(b.kind, sizeof(b.kind), "auto");
  b.sel = a->sel; b.nsel = a->nsel;
  b.users = a->users; b.nusers = a->nusers;
  b.with_db = 1;                 /* since 19.12.2026: "Löschen" takes the rows of the save database along, and a restore gets them back only from a backup that has them */
  b.db_optional = 1;
  char tag[24], err[640];
  snprintf(tag, sizeof(tag), "auto_%s", a->auto_id);
  PS5TM_INFO("saves_auto_start", "Spielstände: automatische Sicherung von %s nach dem Spielende beginnt.", a->auto_id);
  const int rc = bk_write(&b, tag, "Automatisch sichern", err, sizeof(err));
  if(rc == 0) {
    const unsigned gone = sa_prune(a->base, a->auto_id, a->keep, b.dir, a->users, a->nusers);
    pthread_mutex_lock(&g_lock);
    g_job.ok_files = (unsigned)b.files.n;
    snprintf(g_job.path, sizeof(g_job.path), "%s", b.dir);
    if(gone) snprintf(g_job.note, sizeof(g_job.note), "%u ältere automatische Sicherung(en) dieses Spiels entfernt (es bleiben die neuesten %d).", gone, a->keep);
    pthread_mutex_unlock(&g_lock);
    PS5TM_INFO("saves_auto_done", "Spielstände: automatische Sicherung von %s fertig, %zu Dateien; %u ältere entfernt.", a->auto_id, b.files.n, gone);
    sa_note(a->auto_id, "done", "Gesichert: %zu Datei(en), %llu MB.%s", b.files.n, (unsigned long long)(b.files.bytes >> 20),
            gone ? " Ältere automatische Sicherungen dieses Spiels wurden entfernt." : "");
    job_state(J_DONE);
  } else if(rc == ECANCELED) {
    sa_note(a->auto_id, "cancelled", "Die automatische Sicherung wurde abgebrochen.");
    job_state(J_CANCELLED);
  } else if(rc == EBUSY && a->auto_prev) {
    /* a game started while the files were copied: nothing was kept; the title waits again, from its state before the game that ended */
    pthread_mutex_lock(&g_sa_lock);
    sa_push_locked((const sa_title_t *)a->auto_prev, ps5tm_mono_ms());
    pthread_mutex_unlock(&g_sa_lock);
    PS5TM_INFO("saves_auto_requeued", "Spielstände: automatische Sicherung von %s unterbrochen (ein Spiel wurde gestartet); sie folgt nach dessen Ende.", a->auto_id);
    sa_note(a->auto_id, "waiting", "Währenddessen wurde ein Spiel gestartet; die Sicherung folgt nach dessen Ende.");
    job_fail("%s", err);
  } else {
    PS5TM_WARN("saves_auto_failed", "Spielstände: automatische Sicherung von %s fehlgeschlagen (Fehler %d).", a->auto_id, rc);
    sa_note(a->auto_id, "failed", "%s", err);
    job_fail("%s", err);
  }
  free(b.files.v);
  ps5tm_powerguard_release();
  args_free(a);
  return NULL;
}

cJSON *
ps5tm_saves_auto_json(void) {
  cJSON *o = cJSON_CreateObject();
  if(!o) return NULL;
  pthread_mutex_lock(&g_sa_lock);
  sa_load_locked();
  cJSON_AddBoolToObject(o, "enabled", g_sa.enabled);
  cJSON_AddStringToObject(o, "target", g_sa.target);
  cJSON_AddNumberToObject(o, "keep", g_sa.keep);
  cJSON_AddNumberToObject(o, "keep_max", SA_KEEP_MAX);
  cJSON_AddStringToObject(o, "watching", g_sa_have_cur ? g_sa_cur.id : "");
  /* false: the game ran already when the app started or the backup was switched on; with no state to
     compare with, its end backs it up in any case (the pages say so instead of "if anything changed") */
  cJSON_AddBoolToObject(o, "watching_known", !g_sa_have_cur || g_sa_cur.known);
  cJSON *pq = cJSON_AddArrayToObject(o, "pending");
  for(unsigned i = 0; i < g_sa_npend; i++) cJSON_AddItemToArray(pq, cJSON_CreateString(g_sa_pend[i].id));
  if(g_sa_last.when) {
    cJSON *l = cJSON_AddObjectToObject(o, "last");
    cJSON_AddNumberToObject(l, "when", (double)g_sa_last.when);
    cJSON_AddStringToObject(l, "id", g_sa_last.id);
    cJSON_AddStringToObject(l, "result", g_sa_last.result);
    cJSON_AddStringToObject(l, "text", g_sa_last.text);
  }
  pthread_mutex_unlock(&g_sa_lock);
  return o;
}

/* enabled / target / keep: < 0 or NULL leaves a value as it is. 200, or 400 with the reason. */
int
ps5tm_saves_auto_set(int enabled, const char *target, int keep, char *err, size_t err_len) {
  if(target && !sa_target_ok(target)) { snprintf(err, err_len, "Dieses Ziel gibt es nicht."); return 400; }
  if(keep > SA_KEEP_MAX) { snprintf(err, err_len, "Höchstens %d Sicherungen je Spiel (0 = alle behalten).", SA_KEEP_MAX); return 400; }
  pthread_mutex_lock(&g_sa_lock);
  sa_load_locked();
  const sa_cfg_t was = g_sa;
  if(enabled >= 0) g_sa.enabled = enabled ? 1 : 0;
  if(target) snprintf(g_sa.target, sizeof(g_sa.target), "%s", target);
  if(keep >= 0) g_sa.keep = keep;
  if(sa_save_locked(err, err_len) != 0) { g_sa = was; pthread_mutex_unlock(&g_sa_lock); return 500; }
  if(!was.enabled && g_sa.enabled) g_sa_first = 1;      /* a game running now was not watched from its start */
  const sa_cfg_t now = g_sa;
  pthread_mutex_unlock(&g_sa_lock);
  PS5TM_INFO("saves_auto_set", "Spielstände: automatische Sicherung %s, Ziel %s, behalten %d.", now.enabled ? "an" : "aus", now.target, now.keep);
  return 200;
}


cJSON *
ps5tm_saves_json(void) {
  cJSON *root = cJSON_CreateObject();
  if(!root) return NULL;
  cJSON_AddBoolToObject(root, "ok", 1);
  cJSON_AddNumberToObject(root, "now", (double)time(NULL));

  char gid[16];
  int running = game_running(gid, sizeof(gid));
  cJSON_AddBoolToObject(root, "game_running", running);
  cJSON_AddStringToObject(root, "game_id", running ? gid : "");
  char mine[128];
  console_id(mine, sizeof(mine));
  cJSON_AddStringToObject(root, "console", mine);

  cJSON *names = NULL;
  names_load(&names);

  /* what the console has */
  cJSON *users = cJSON_AddArrayToObject(root, "users");
  char uids[SV_MAX_USERS][9];
  unsigned nu = users_all(uids, SV_MAX_USERS);
  for(unsigned u = 0; u < nu; u++) {
    cJSON *uj = cJSON_CreateObject();
    char nm[64];
    user_name(uids[u], nm, sizeof(nm));
    cJSON_AddStringToObject(uj, "uid", uids[u]);
    cJSON_AddStringToObject(uj, "name", nm);
    cJSON *tl = cJSON_AddArrayToObject(uj, "titles");
    tsel_t *sel = calloc(SV_MAX_TITLES, sizeof(*sel));
    unsigned nt = sel ? titles_of(uids[u], sel, SV_MAX_TITLES) : 0;
    if(nt > SV_MAX_TITLES) nt = SV_MAX_TITLES;                 /* the list shows what fits */
    uint64_t user_bytes = 0;
    for(unsigned i = 0; i < nt; i++) {
      cJSON *tj = cJSON_CreateObject();
      uint64_t bytes; unsigned files; int64_t mt;
      measure_title(sel[i].uid, sel[i].area, sel[i].id, &bytes, &files, &mt);
      const char *nmz = name_of(names, sel[i].id);
      char shown[160];
      name_shown(names, sel[i].id, shown, sizeof(shown));
      cJSON_AddStringToObject(tj, "id", sel[i].id);
      cJSON_AddStringToObject(tj, "name", shown);
      cJSON_AddBoolToObject(tj, "installed", nmz[0] != 0);
      cJSON_AddStringToObject(tj, "platform", k_area[sel[i].area].plat);
      cJSON_AddStringToObject(tj, "kind", title_kind(sel[i].id));
      cJSON_AddNumberToObject(tj, "bytes", (double)bytes);
      cJSON_AddNumberToObject(tj, "files", files);
      cJSON_AddNumberToObject(tj, "mtime", (double)mt);
      cJSON_AddItemToObject(tj, "slots", slots_json(sel[i].uid, sel[i].area, sel[i].id));
      cJSON_AddItemToArray(tl, tj);
      user_bytes += bytes;
    }
    free(sel);
    cJSON_AddNumberToObject(uj, "bytes", (double)user_bytes);
    cJSON_AddItemToArray(users, uj);
  }
  /* ProsperoEden's saves, as a user of their own (its folder for saves is there: it was started once) */
  {
    tsel_t pe;
    if(titles_of(SV_PE_UID, &pe, 1) == 1) {
      cJSON *uj = cJSON_CreateObject();
      cJSON_AddStringToObject(uj, "uid", SV_PE_UID);
      cJSON_AddStringToObject(uj, "name", SV_PE_NAME);
      cJSON_AddBoolToObject(uj, "emulator", 1);
      cJSON *tl = cJSON_AddArrayToObject(uj, "titles");
      cJSON *tj = cJSON_CreateObject();
      uint64_t bytes; unsigned files; int64_t mt;
      measure_title(SV_PE_UID, SV_PE_AREA, SV_PE_ID, &bytes, &files, &mt);
      cJSON_AddStringToObject(tj, "id", SV_PE_ID);
      cJSON_AddStringToObject(tj, "name", "ProsperoEden");
      cJSON_AddBoolToObject(tj, "installed", 1);
      cJSON_AddStringToObject(tj, "platform", k_area[SV_PE_AREA].plat);
      cJSON_AddStringToObject(tj, "kind", "game");
      cJSON_AddBoolToObject(tj, "emulator", 1);
      cJSON_AddNumberToObject(tj, "bytes", (double)bytes);
      cJSON_AddNumberToObject(tj, "files", files);
      cJSON_AddNumberToObject(tj, "mtime", (double)mt);
      cJSON_AddItemToObject(tj, "slots", cJSON_CreateArray());
      cJSON_AddItemToArray(tl, tj);
      cJSON_AddNumberToObject(uj, "bytes", (double)bytes);
      cJSON_AddItemToArray(users, uj);
    }
  }

  /* where a backup can go, and what already is there: the newest SV_MAX_BACKUPS complete ones.
     The folders are named by their UTC stamp, so sorting the names sorts by time; the manifests, which
     can be megabytes, are read for those alone, and only once each (backup_summary). Folders that are not complete (the mark is still in them:
     a power cut in the middle of a backup) are only counted. */
  cJSON *drives = cJSON_AddArrayToObject(root, "drives");
  drive_t dr[16];
  unsigned nd = drives_enter(dr, 16);
  bname_t *bn = malloc(SV_NAMES_MAX * sizeof(*bn));
  unsigned nbn = 0, unfinished = 0;
  for(unsigned d = 0; d < nd; d++) {
    cJSON *dj = cJSON_CreateObject();
    cJSON_AddStringToObject(dj, "mount", dr[d].mount);
    cJSON_AddStringToObject(dj, "label", dr[d].label);
    cJSON_AddNumberToObject(dj, "free_bytes", (double)dr[d].free_bytes);
    cJSON_AddItemToArray(drives, dj);

    for(int r = 0; r < 2; r++) {                      /* today's folder and the one of the old name (until 2.15) */
    char rootdir[PATH_MAX];
    snprintf(rootdir, sizeof(rootdir), "%s/%s", dr[d].base, k_sv_dirs[r]);
    DIR *dp = opendir(rootdir);
    if(!dp) continue;
    struct dirent *e;
    while(bn && (e = readdir(dp)) != NULL) {
      if(e->d_name[0] == '.' || strlen(e->d_name) >= sizeof(bn[0].name)) continue;
      unsigned at = nbn;
      if(nbn == SV_NAMES_MAX) {                         /* full: the oldest name makes room for a newer one (readdir has no order) */
        at = 0;
        for(unsigned k = 1; k < nbn; k++) if(strcmp(bn[k].name, bn[at].name) < 0) at = k;
        if(strcmp(e->d_name, bn[at].name) <= 0) continue;
      } else nbn++;
      snprintf(bn[at].name, sizeof(bn[at].name), "%s", e->d_name);
      bn[at].d = d;
      bn[at].r = (unsigned char)r;
    }
    closedir(dp);
    }
  }
  if(bn) qsort(bn, nbn, sizeof(*bn), cmp_bname_newest_first);
  cJSON *found[3 * SV_MAX_BACKUPS];
  unsigned nfound = 0, nkind[3] = { 0, 0, 0 };        /* made by hand, automatic, from before a change */
  for(unsigned i = 0; bn && i < nbn; i++) {
    char full[PATH_MAX];
    if(snprintf(full, sizeof(full), "%s/%s/%s", dr[bn[i].d].base, k_sv_dirs[bn[i].r], bn[i].name) >= (int)sizeof(full)) continue;
    struct stat st;
    if(stat(full, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
    if(!backup_complete(full)) { unfinished++; continue; }
    /* the name says it (bk_write): the manifest is read for those listed alone */
    const int which = strstr(bn[i].name, "_auto_") ? 1 : strstr(bn[i].name, "_vor-") ? 2 : 0;
    if(nkind[which] >= SV_MAX_BACKUPS || nfound >= 3 * SV_MAX_BACKUPS) continue;
    cJSON *m = backup_summary(full);
    if(!m) continue;
    {
      /* a game that was not installed when it was backed up has no name in the manifest: the one this console knows now (user, 22.12.2026:
         "PPSA25872" said nothing) */
      cJSON *tt;
      cJSON_ArrayForEach(tt, cJSON_GetObjectItem(m, "titles")) {
        const cJSON *id = cJSON_GetObjectItem(tt, "id"), *nm = cJSON_GetObjectItem(tt, "name");
        if(!cJSON_IsString(id) || (cJSON_IsString(nm) && nm->valuestring[0])) continue;
        char shown[160];
        name_shown(names, id->valuestring, shown, sizeof(shown));
        if(!shown[0]) continue;
        if(nm) cJSON_ReplaceItemInObject(tt, "name", cJSON_CreateString(shown));
        else cJSON_AddStringToObject(tt, "name", shown);
      }
    }
    nkind[which]++;
    const drive_t *dd = &dr[bn[i].d];
    cJSON *b = cJSON_CreateObject();
    cJSON *cr = cJSON_GetObjectItem(m, "created");
    cJSON_AddNumberToObject(b, "created", cJSON_IsNumber(cr) ? cr->valuedouble : 0);
    cJSON_AddStringToObject(b, "path", full);
    cJSON_AddStringToObject(b, "name", bn[i].name);
    cJSON_AddStringToObject(b, "mount", dd->mount);
    cJSON_AddStringToObject(b, "label", dd->label);
    cJSON *k = cJSON_GetObjectItem(m, "kind");
    cJSON_AddStringToObject(b, "kind", cJSON_IsString(k) ? k->valuestring : "backup");
    cJSON *by = cJSON_GetObjectItem(m, "bytes"), *fi = cJSON_GetObjectItem(m, "files");
    cJSON_AddNumberToObject(b, "bytes", cJSON_IsNumber(by) ? by->valuedouble : 0);
    cJSON_AddNumberToObject(b, "files", cJSON_IsNumber(fi) ? fi->valuedouble : 0);
    cJSON *cj = cJSON_GetObjectItem(m, "console");
    cJSON_AddBoolToObject(b, "this_console", cJSON_IsString(cj) && !strcmp(cj->valuestring, mine));
    cJSON *bu = cJSON_AddArrayToObject(b, "users");
    cJSON *x;
    cJSON_ArrayForEach(x, cJSON_GetObjectItem(m, "users")) {
      cJSON *uid = cJSON_GetObjectItem(x, "uid"), *nm = cJSON_GetObjectItem(x, "name");
      if(!cJSON_IsString(uid)) continue;
      cJSON *uj = cJSON_CreateObject();
      cJSON_AddStringToObject(uj, "uid", uid->valuestring);
      cJSON_AddStringToObject(uj, "name", cJSON_IsString(nm) ? nm->valuestring : uid->valuestring);
      cJSON_AddItemToArray(bu, uj);
    }
    cJSON *bt = cJSON_AddArrayToObject(b, "titles");
    cJSON_ArrayForEach(x, cJSON_GetObjectItem(m, "titles")) {
      cJSON *uid = cJSON_GetObjectItem(x, "uid"), *id = cJSON_GetObjectItem(x, "id");
      cJSON *nm = cJSON_GetObjectItem(x, "name"), *pl = cJSON_GetObjectItem(x, "platform");
      cJSON *tb = cJSON_GetObjectItem(x, "bytes");
      if(!cJSON_IsString(uid) || !cJSON_IsString(id) || !uid_ok(uid->valuestring) || !tid_ok(id->valuestring)) continue;
      if(title_is_app(id->valuestring)) continue;           /* an older backup may hold an app: not offered */
      cJSON *tj = cJSON_CreateObject();
      cJSON_AddStringToObject(tj, "uid", uid->valuestring);
      cJSON_AddStringToObject(tj, "id", id->valuestring);
      /* the name of the title as it is known now, else as it was when the backup was made */
      const char *now_name = name_of(names, id->valuestring);
      cJSON_AddStringToObject(tj, "name", now_name[0] ? now_name : cJSON_IsString(nm) ? nm->valuestring : "");
      cJSON_AddStringToObject(tj, "platform", cJSON_IsString(pl) ? pl->valuestring : "");
      cJSON_AddNumberToObject(tj, "bytes", cJSON_IsNumber(tb) ? tb->valuedouble : 0);
      cJSON_AddItemToArray(bt, tj);
    }
    cJSON_Delete(m);
    found[nfound++] = b;
  }
  free(bn);
  drives_leave(dr, nd);
  qsort(found, nfound, sizeof(found[0]), cmp_backups_by_created);
  cJSON *bl = cJSON_AddArrayToObject(root, "backups");
  for(unsigned i = 0; i < nfound; i++) cJSON_AddItemToArray(bl, found[i]);
  cJSON_AddNumberToObject(root, "unfinished", unfinished);
  cJSON_AddItemToObject(root, "exports", exports_json());
  cJSON_AddItemToObject(root, "zips", zips_json());
  cJSON_AddItemToObject(root, "auto", ps5tm_saves_auto_json());

  cJSON_Delete(names);
  cJSON_AddItemToObject(root, "job", ps5tm_saves_job_json());
  return root;
}
