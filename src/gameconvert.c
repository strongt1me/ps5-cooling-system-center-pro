/* Converting a game on the console (1.46.0).
 *
 *   exfat    a game folder into an uncompressed exFAT image (.exfat)
 *   ffpfsc   a game folder, or an .exfat/.ffpkg/.ffpfs image, into a
 *            compressed PFS container (.ffpfsc); a folder goes in as an exFAT
 *            image, built and compressed in one pass with no temporary file
 *
 * Both are what MkPFS (PSBrew/MkPFS, GPL-3.0) does on a PC, ported to C in
 * conv_exfat.c and conv_pfs.c; "folder into exFAT into .ffpfsc" is the
 * layout MkPFS and ShadowMountPlus recommend for compressed games. Unpacking
 * the other way is ShadowMountPlus's own job (gamemove.c).
 *
 * The destinations are those of copying (gamecopy.c): the homebrew folder of
 * a drive, where ShadowMountPlus finds the result — next to the original,
 * which the page warns about — or PS5-Sicherung/Spiele, where it never looks.
 * The result is written under a name no scanner knows, read back and checked,
 * and only then renamed; nothing is overwritten, and the original is only
 * read. That unfinished file has a suffix of its own, apart from a copy's, and
 * this app's own leftover of an earlier try is deleted before the room is
 * counted, so what it held is free again.
 *
 * Checking (03.10.2026, checkfile.c): after writing, the whole result is read
 * back from the drive. For .exfat and .ffpfsc a CRC-32 taken of the data
 * while it was written must come out the same (an .ffpfsc is also unpacked
 * block by block on the way). The UFS2 writer lays its blocks down in no
 * order, so an .ffpkg has one CRC-32 per file instead: its structure and every
 * file's blocks are checked against those, and the file is read through once
 * more. Every byte of the last read of each also goes into a SHA-256, left next
 * to the result as "<name>.sha256" in the format of sha256sum.
 *
 * While the job runs the console is kept from going into rest mode on its own
 * (powerguard.c), and between two different drives reading the source and
 * writing the result overlap (iopolicy.c). Both are ideas from PS5 Game
 * Compressor; none of its code is used.
 *
 * One conversion at a time, and none beside a copy (gamecopy.c) or a
 * ShadowMountPlus move or unpack: they would share the drives' room, and a
 * move deletes what a conversion reads. */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>
#ifndef PS5TM_HOST_TEST
#include <sys/mount.h>
#endif

#include "checkfile.h"
#include "conv_exfat.h"
#include "cvname.h"
#include "conv_pfs.h"
#include "conv_ufs2.h"
#include "cvops.h"
#include "cvsample.h"
#include "dfhints.h"
#include "dlclist.h"
#include "dump_image.h"
#include "fpkgprogress.h"
#include "fsign.h"
#include "ioerr.h"
#include "imgread.h"
#include "iopolicy.h"
#include "lz4pack.h"
#include "ngkeep.h"
#include "pngcheck.h"
#include "sfosafe.h"
#include "sha256.h"
#include "vercmp.h"
#include "ps5tm.h"
#include "syncdir.h"
#include "third_party/cJSON.h"
#include "third_party/libdeflate/libdeflate.h"
#include "zstdpack.h"

#define SPACE_RESERVE    (256ull * 1024 * 1024)
#define FAT32_MAX_FILE   0xFFFFFFFFull
#define BACKUP_DIR       "PS5-Sicherung/Spiele"
#define FPKG_NAME_MAX    63             /* Dump Forge refuses an output name longer than this (bytes, without ".pkg") */
#define FPKG_DIR         PS5TM_KRAKEN_GAMES   /* where Kraken Mount searches (kraken.c): mode "kraken", and a playable debug FPKG of an older page */
/* Not the copy's ".ps5cc-teil": a copy of an image and a conversion can end up
   with the same target name, and must never be able to share — or delete — a
   temporary file. */
#define PART_SUFFIX      ".ps5cc-konv-teil"
/* libdeflate's default level; at 6 it matches the ratio MkPFS gets from zlib
   at 7 (Instant Sports Plus, 4.36 GB: 2.08 GB with zlib 7). */
#define DEFLATE_LEVEL    6
/* Four of the five CPUs all payloads share, in the idle class (conv_pfs.c):
   they only get what nobody else wants. Three zlib threads managed 80 MB/s
   on 29.09.2026, with the SSD as the source. */
#define WORKERS          4
/* The source is read in 4 MiB pieces (1 MiB until 10.11.2026: a drive, USB above all, gives more with bigger reads). */
#define IO_CHUNK         (4u << 20)
/* Read-ahead between two drives: three pieces, twelve megabytes in flight. */
#define PREFETCH_BUFS    3
/* The quick check of an exFAT image (10.11.2026): the pieces it keeps a CRC-32 of while writing and reads back afterwards, the first
   and the last few and a few hundred in between: cvsample.h. */

enum { CV_IDLE, CV_SCANNING, CV_WRITING, CV_VERIFYING, CV_DONE, CV_FAILED,
       CV_CANCELLED };
static const char *const k_state[] = { "idle", "scanning", "writing",
                                       "verifying", "done", "failed",
                                       "cancelled" };

typedef struct {
  int      state;
  char     title_id[12];
  char     name[128];
  char     op[12];
  char     mode[12];
  char     source[256];
  char     target[320];
  char     drive[40];
  uint64_t total_bytes;       /* raw payload: the exFAT image or the file */
  uint64_t done_bytes;
  uint64_t output_bytes;
  uint64_t check_total;       /* the result, read back: its size ...      */
  uint64_t check_done;        /* ... and how much of it has been read     */
  unsigned files;
  char     error[640];        /* room for PS5TM_IO_TEXT_MAX (ioerr.h) after a label and a path */
  char     sums[320];         /* the checksum file, once written          */
  int      quick;             /* the check afterwards is the quick one (structure and a sample; no checksum file) */
  char     note[520];         /* something that did not stop the job      */
  unsigned skip_special;      /* links or special files the image left out: the original stays ("Original danach" does not run) */
  uint64_t started_ms, finished_ms;
  uint64_t window_ms, window_bytes;
  double   rate;
  uint64_t cwindow_ms, cwindow_bytes;
  double   crate;             /* the same, for reading back               */
  int      qid;               /* the entry of the queue (convqueue.c) this job runs for, else 0 */
  int      pack_kind, pack_level, pack_runtime;   /* the game is packed into LZ4 (1) / zstd (2) packs while it is written (Dump Forge, 19.11.2026), else 0 */
  uint64_t meas_done, meas_total;                 /* ... and how far its measure pass has come, in Dump Forge's own count (fpkgprogress.h; 0 = no figure yet) */
  /* when each step began (monotonic ms; 0 = not yet): the step line of the page shows how long each took (13.11.2026) */
  uint64_t t_write_ms, t_verify_ms, t_rename_ms;
  /* DLC as packages of their own after the game's package (30.11.2026): how many, how far, how it ended. state 0 none yet, 1 running, 2 done,
     3 failed, 4 cancelled; the game's package is finished either way */
  int      dlc_total, dlc_done, dlc_built, dlc_state;
  uint64_t t_dlc_ms;                                  /* when the DLC packages began (0 = not yet): the rename step ends there */
  char     dlc_cur[PS5TM_DLC_ID_LEN + 1];
  char     dlc_msg[400];
  /* the newest AMPR EMU NG could not be set into the image after Dump Forge had taken the edit, and the image is not proven whole (it ended
     without an answer, or it now holds neither the old nor the new file): the original stays, whatever "Original danach" says (review 13.12.2026) */
  int      ng_keep;
} cv_job_t;

typedef struct {
  char title_id[12];
  char op[12];
  char source[256];
  char base[64];
  char target[320];
  char inner[40];
  int  folder;
  int  ampr;                  /* build ampr_emu.index in the folder first (amprindex.c) */
  int  quick;                 /* check the result the quick way (structure and a sample), no checksum file */
  int  unpack;                /* a debug FPKG of a game with AMPR packs: 1 = Dump Forge decodes its LZ4 packs first, 2 = its zstd packs, else 0 */
  int  whole;                 /* a PS4 package of a source marked as an update: the person says it is the whole game (Dump Forge's whole_game) */
  ps5tm_cvpack_t pack;        /* exfat / ffpkg with the game packed into LZ4 or zstd packs on the way (Dump Forge writes the image), kind 0 = not */
  uint64_t pack_raw;          /* ... the game's own size by the plan (0 = not known): what the result is compared with at the end */
  uint64_t pack_src;          /* ... and the bytes of its files (0 = not known): the length of the measure pass is worked out from them (fpkgprogress.h) */
  int  nroots;                /* the folders laid over each other, else 0: a PS4 dump (base, overlay), a folder with only its param.sfo laid over, and the folder of signed files as one more */
  char roots[3][336];                 /* a target path (320) and the ending of the folder of signed files */
  char overlay[256];          /* the folder of our own files among them, removed when the job is over */
  int  ndlc;                  /* format FPKG: the DLC that get a package of their own after the game's (Dump Forge 0.6.1), 0 = none */
  char dlc[PS5TM_CVDLC_MAX][PS5TM_DLC_ID_LEN + 1];
  unsigned char dlc_lic[PS5TM_CVDLC_MAX];   /* 1: a DLC without data that this Dump Forge does not build well from the game: from a helper folder (dlc_helper_make) */
  unsigned plan_skip_special; /* links or special files the plan found in the folder (0 = none, or no plan at hand): the original stays */
} cv_args_t;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static cv_job_t        g_job;
static int             g_cancel;          /* read by the build loops */


/* ------------------------------------------------------------------ helpers */

/* 1 from the claim of a job until its worker thread has ended: the state turns final earlier (the page shows "done"), but the thread still removes its
   leftovers, the overlay folder of a PS4 job (named after the title) and writes its line of the history. A job that started in between would have its
   overlay folder taken away and its state read for that line (audit 18.11.2026). Under g_lock. */
static int g_thread_live;

static int
state_active_locked(void) {
  return g_job.state == CV_SCANNING || g_job.state == CV_WRITING ||
         g_job.state == CV_VERIFYING;
}

static int
active_locked(void) {
  return state_active_locked() || g_thread_live;
}

static void cv_fail(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* The job's timing (the speed window, the time it has run) is all differences,
   so it runs on the monotonic clock: the wall clock steps when the console
   syncs its time, and a difference across a step is garbage. */
/* how the last job of a queue entry ended; the next start overwrites g_job. The text has the room of g_job.error: with 300 bytes a sentence that ends with
   a path lost the path in the queue's list ("the package could not be removed, delete it by hand: ..."; third review 22.12.2026) */
static struct { int qid, state; char error[640]; uint64_t bytes; ps5tm_dfhints_t hints; } g_qres;

/* What Dump Forge's job log says that the person should hear (dfhints.h, 28.12.2026): of the job that runs or ran last. The pages show it under the job, the
   queue's entry gets it with the job's result (g_qres), and each sentence stands once in the app's log. A worker collects in a list of its own on the heap (it
   asks Dump Forge without the lock) and makes it known after each look. */
static ps5tm_dfhints_t g_hints;

static ps5tm_dfhints_t *
cv_hints_begin(void) {
  ps5tm_dfhints_t *h = malloc(sizeof(*h));
  if(!h) return NULL;                                      /* no room: the job runs without hints */
  pthread_mutex_lock(&g_lock);
  *h = g_hints;                                            /* the DLC job goes on with what the game's job said */
  pthread_mutex_unlock(&g_lock);
  return h;
}

static void
cv_hints_take(const char *title_id, const ps5tm_dfhints_t *h) {
  if(!h) return;
  pthread_mutex_lock(&g_lock);
  const int had = g_hints.n;
  if(h->n != had || h->more != g_hints.more) g_hints = *h;
  pthread_mutex_unlock(&g_lock);
  for(int i = had; i < h->n; i++) PS5TM_WARN("game_convert_hint", "Hinweis von Dump Forge zu %s: %s", title_id, h->text[i]);
}

/* The hints as the pages get them: an array of sentences, the last one saying that there were more; NULL when there are none. */
cJSON *
ps5tm_dfhints_json(const struct ps5tm_dfhints *h) {
  if(!h || h->n <= 0) return NULL;
  cJSON *arr = cJSON_CreateArray();
  if(!arr) return NULL;
  for(int i = 0; i < h->n && i < PS5TM_DFHINT_MAX; i++) cJSON_AddItemToArray(arr, cJSON_CreateString(h->text[i]));
  if(h->more) cJSON_AddItemToArray(arr, cJSON_CreateString(PS5TM_DFHINT_MORE));
  return arr;
}

static void
cv_state(int s) {
  pthread_mutex_lock(&g_lock);
  g_job.state = s;
  if(s >= CV_DONE) {
    g_job.finished_ms = ps5tm_mono_ms();
    if(g_job.qid) {
      g_qres.qid = g_job.qid;
      g_qres.state = s;
      snprintf(g_qres.error, sizeof(g_qres.error), "%s", g_job.error);
      /* the game's package is done, its DLC packages are not all there: the entry says so (audit 30.11.2026) */
      if(s == CV_DONE && g_job.dlc_state == 3)
        snprintf(g_qres.error, sizeof(g_qres.error), "DLC-Pakete: %d von %d gebaut. %s", g_job.dlc_built, g_job.dlc_total, g_job.dlc_msg);
      else if(s == CV_DONE && g_job.dlc_state == 4)
        snprintf(g_qres.error, sizeof(g_qres.error), "DLC-Pakete abgebrochen: %d von %d gebaut. Das Paket des Spiels ist fertig.", g_job.dlc_built,
                 g_job.dlc_total);
      g_qres.bytes = g_job.output_bytes;
      g_qres.hints = g_hints;
    }
  }
  pthread_mutex_unlock(&g_lock);
}

/* 1 and the way it ended ("done", "failed" or "cancelled"), when the last job that ran for queue entry qid has ended; else 0. */
int
ps5tm_gameconvert_queue_result(int qid, char *state, size_t state_len, char *error, size_t error_len, uint64_t *bytes) {
  int have = 0;
  pthread_mutex_lock(&g_lock);
  if(qid && g_qres.qid == qid) {
    have = 1;
    snprintf(state, state_len, "%s", k_state[g_qres.state]);
    snprintf(error, error_len, "%s", g_qres.error);
    if(bytes) *bytes = g_qres.bytes;
  }
  pthread_mutex_unlock(&g_lock);
  return have;
}

/* What Dump Forge said about the last job that ran for queue entry qid (dfhints.h): how many sentences, 0 when it said nothing or the job is not that entry's. */
int
ps5tm_gameconvert_queue_hints(int qid, struct ps5tm_dfhints *out) {
  int n = 0;
  memset(out, 0, sizeof(*out));
  pthread_mutex_lock(&g_lock);
  if(qid && g_qres.qid == qid) { *out = g_qres.hints; n = out->n; }
  pthread_mutex_unlock(&g_lock);
  return n;
}

/* 1 while the job that ran for queue entry qid has not given up its place. Its result may be there already (above), but its end is still being settled: a
   Dump Forge it started is being ended (that can take half a minute), then come the question whether the queue repeats it, the history and "Original danach". */
int
ps5tm_gameconvert_queue_ending(int qid) {
  pthread_mutex_lock(&g_lock);
  const int ending = qid && g_thread_live && g_job.qid == qid;
  pthread_mutex_unlock(&g_lock);
  return ending;
}

static void
cv_fail(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  pthread_mutex_lock(&g_lock);
  vsnprintf(g_job.error, sizeof(g_job.error), fmt, ap);
  char tid[12], why[200];
  snprintf(tid, sizeof(tid), "%s", g_job.title_id);
  snprintf(why, sizeof(why), "%s", g_job.error);
  pthread_mutex_unlock(&g_lock);
  va_end(ap);
  PS5TM_WARN("convert_failed", "Konvertieren von %s gescheitert: %s", tid, why);   /* also the checks before (review 15.10.2026) */
  cv_state(CV_FAILED);
}

static void
cv_progress(void *ctx, uint64_t done) {
  (void)ctx;
  uint64_t now = ps5tm_mono_ms();
  pthread_mutex_lock(&g_lock);
  g_job.done_bytes = done;
  if(!g_job.window_ms) {
    g_job.window_ms    = now;
    g_job.window_bytes = done;
  } else if(now - g_job.window_ms >= 1000) {
    double inst = (double)(done - g_job.window_bytes) * 1000.0 /
                  (double)(now - g_job.window_ms);
    g_job.rate = g_job.rate > 0 ? g_job.rate * 0.7 + inst * 0.3 : inst;
    g_job.window_ms    = now;
    g_job.window_bytes = done;
  }
  pthread_mutex_unlock(&g_lock);
}

/* The same for reading the result back: the speed of that read is its own. */
static void
cv_check_progress(void *ctx, uint64_t done) {
  (void)ctx;
  uint64_t now = ps5tm_mono_ms();
  pthread_mutex_lock(&g_lock);
  g_job.check_done = done;
  if(!g_job.cwindow_ms) {
    g_job.cwindow_ms    = now;
    g_job.cwindow_bytes = done;
  } else if(now - g_job.cwindow_ms >= 1000) {
    double inst = (double)(done - g_job.cwindow_bytes) * 1000.0 /
                  (double)(now - g_job.cwindow_ms);
    g_job.crate = g_job.crate > 0 ? g_job.crate * 0.7 + inst * 0.3 : inst;
    g_job.cwindow_ms    = now;
    g_job.cwindow_bytes = done;
  }
  pthread_mutex_unlock(&g_lock);
}

/* The same for a second read that follows a first one: ctx points to the bytes
   the first read counted. */
static void
cv_check_progress_after(void *ctx, uint64_t done) {
  cv_check_progress(NULL, *(const uint64_t *)ctx + done);
}

/* Starts the reading-back phase of size bytes. */
static void
cv_check_begin(uint64_t size) {
  pthread_mutex_lock(&g_lock);
  g_job.state         = CV_VERIFYING;
  g_job.t_verify_ms   = ps5tm_mono_ms();
  g_job.check_total   = size;
  g_job.check_done    = 0;
  g_job.cwindow_ms    = 0;
  g_job.crate         = 0;
  pthread_mutex_unlock(&g_lock);
}

static int
is_dir(const char *p) {
  struct stat st;
  return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static const char *
ext_of(const char *path) {
  const char *sl = strrchr(path, '/');
  const char *dot = strrchr(path, '.');
  return dot && (!sl || dot > sl) ? dot : "";
}

/* The image of a PS4 folder for ShadowMountPlus or as a backup: only the drives a person plugs in. A PS4 title from the
   console's own storage panics the console, the converter this follows says so; that was never tried with ShadowMountPlus,
   and a mount of the system is no place for one either. */
static int
image_drive_ok(const char *mount) {
  return mount && (!strncmp(mount, "/mnt/usb", 8) || !strncmp(mount, "/mnt/ext", 8)) && !strstr(mount, "..");
}

/* Kraken Mount plays a PS4 folder or image from every drive (Slim, 13.12.2026: an image from the console's own storage, an image and a folder
   from the M.2 expansion all started), so its target B has no drive rule for PS4 titles. */

/* A PS4 game folder: sce_sys/param.sfo and eboot.bin, no param.json. ShadowMountPlus mounts images of these since
   1.7beta8 (param.sfo at the image root, any of its image formats). They are converted the way a PS4 dump is
   (dump_image.c): a param.json built from the param.sfo is laid over the folder, so older versions mount them too. */
static int
ps4_folder(const char *source) {
  char p[PATH_MAX];
  struct stat st;
  if(!is_dir(source)) return 0;
  if(snprintf(p, sizeof(p), "%s/sce_sys/param.json", source) >= (int)sizeof(p) || stat(p, &st) == 0) return 0;
  snprintf(p, sizeof(p), "%s/sce_sys/param.sfo", source);
  if(stat(p, &st) != 0 || !S_ISREG(st.st_mode)) return 0;
  snprintf(p, sizeof(p), "%s/eboot.bin", source);
  return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

/* A folder with sce_sys/param.sfo (a PS4 game's, whatever else lies beside it). */
static int
ps4_sfo(const char *source) {
  char p[PATH_MAX];
  struct stat st;
  return snprintf(p, sizeof(p), "%s/sce_sys/param.sfo", source) < (int)sizeof(p) && stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

/* Whether a PS4 source is no game and so never becomes a PS4 package (15.12.2026: the plan says so before the start, instead of Dump Forge after it;
   19.12.2026 every category but "gd", a PS2 classic's "gdo" too). Reads the CATEGORY of its param.sfo, out of the folder or the image, the reason and
   its words in fpkgprogress.h. out gets "" for a game and when the param.sfo cannot be read (Dump Forge then decides, and its refusal still gets these
   words). *update (may be NULL): 1 when it says "gp", an update - or a game that was dumped with its update installed, which says the same; the person's
   switch "Das ist das ganze Spiel" tells the two apart (Dump Forge 0.7.3, 28.12.2026). */
static void
ps4pkg_category_why(const char *source, int folder, char *out, size_t n, int *update) {
  enum { SFO_MAX = 64 * 1024 };
  out[0] = 0;
  if(update) *update = 0;
  uint8_t *b = malloc(SFO_MAX);
  if(!b) return;
  long got = -1;
  if(folder) {
    char p[PATH_MAX];
    if(snprintf(p, sizeof(p), "%s/sce_sys/param.sfo", source) < (int)sizeof(p)) {
      const int fd = open(p, O_RDONLY);
      if(fd >= 0) {
        got = pread(fd, b, SFO_MAX, 0);
        close(fd);
      }
    }
  } else {
    imgr_t *r = imgr_open(source, NULL, 0);
    if(r) {
      got = imgr_pread(r, "/sce_sys/param.sfo", 0, b, SFO_MAX);
      if(got <= 0) got = imgr_pread(r, "/param.sfo", 0, b, SFO_MAX);
      imgr_close(r);
    }
  }
  char cat[8];
  if(got > 0 && dimg_sfo_text(b, (size_t)got, "CATEGORY", cat, sizeof(cat)) == 0) {
    const char *why = ps5tm_ps4pkg_category_why(cat);
    if(why) snprintf(out, n, "%s", why);
    if(update) *update = !strcmp(cat, "gp");
  }
  free(b);
}

/* The npbind.dat of a PS4 folder ends in the SHA-1 of what is before it; a dump whose sum is wrong is repaired in the images (dump_image.c), but the PS4
   package takes the folder as it is: 1 when the sum is wrong, so the check can say the trophies may not register. 0 when it is right or not there. */
static int
ps4_npbind_bad(const char *source) {
  char p[PATH_MAX];
  if(snprintf(p, sizeof(p), "%s/sce_sys/npbind.dat", source) >= (int)sizeof(p)) return 0;
  const int fd = open(p, O_RDONLY);
  if(fd < 0) return 0;
  struct stat st;
  int bad = 0;
  if(fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size <= (1 << 20)) {
    uint8_t *b = malloc((size_t)st.st_size);
    if(b && pread(fd, b, (size_t)st.st_size, 0) == st.st_size) bad = dimg_npbind_fix(b, (size_t)st.st_size) == 1;
    free(b);
  }
  close(fd);
  return bad;
}

/* 1 when a PS4 package from this game folder would carry an id or version field of the param.sfo that is not in its usual form (field gets its name).
   Dump Forge takes such a field into the package as it is (tried with 0.7.1 at the PC, 22.12.2026: TITLE_ID, APP_VER, VERSION, and a CONTENT_ID of the
   full length with small letters; a missing one or one of another length it refuses itself, "no usable CONTENT_ID"), the finished package is then read,
   found bad and removed again (df_result_ok). Asked before the package is written, so that nobody waits an hour for that; the rule is the same
   (sfosafe.h), without the comparison with the package's header, which is not there yet. 0 for an image (not looked into), a file that cannot be read, a
   drive that is being ejected, and a file that is fine. */
static int
ps4pkg_sfo_odd(const char *source, char *field, size_t fn) {
  if(fn) field[0] = 0;
  if(!is_dir(source)) return 0;
  const int gate = ps5tm_drive_enter(source);
  const int odd = gate != 0 && dimg_sfo_odd_field(source, NULL, field, fn) == 1;
  ps5tm_drive_leave(gate);
  return odd;
}

/* The format "FPKG (Debug-.pkg)" (14.11.2026, dumpforge.c): op "fpkg" (Kraken level fast), "fpkg-bal" (balanced), "fpkg-min" (smallest), "fpkg-raw"
   (stored). Dump Forge's PS5 program writes the package; this file only gives it the job and shows its progress.
   op "ps4pkg" (14.12.2026): the PS4 package of a PS4 game (folder or image), written by Dump Forge too (its PS4 writer). The console registers a
   PS4 game's trophies only from a package: from a folder or an image it says "Trophy registration failed" (0x80551618) at every start; fake-installed by
   Kraken Mount from such a package, they registered (Slim, 14.12.2026). It is one of the package ops: target, name rules and job are the FPKG's.
   Since Dump Forge 0.7.1 (22.12.2026) that package is compressed too, with zlib instead of Kraken, at the same four levels: "ps4pkg" (fast, zlib 1),
   "ps4pkg-bal" (6), "ps4pkg-min" (9) and "ps4pkg-raw" (stored, what "ps4pkg" was before).
   The table and what hangs on it stand in cvops.h, where the PC tests them (test/cvops). */
static int is_ps4pkg_op(const char *op) { return cvops_is_ps4pkg(op); }
static int is_fpkg_op(const char *op) { return cvops_is_fpkg(op); }
static const char *fpkg_level(const char *op) { return cvops_level(op); }
static int fpkg_stored(const char *op) { return cvops_stored(op); }           /* the package is stored, nothing in it compressed */

/* The words for a pack choice: "LZ4" / "zstd". */
static const char *
pack_name(int kind) {
  return kind == 2 ? "zstd" : "LZ4";
}

/* The format Dump Forge is asked for: the package of the format "fpkg", else the image the op names (with packs). */
static const char *
df_format(const cv_args_t *a) {
  return is_fpkg_op(a->op) ? "pkg" : a->op;
}

/* What a source can become; "" when nothing. ffpkg (UFS2) is direct-from-
   folder only, like MkPFS's own "folder into exFAT" step — repacking an
   existing image into ffpkg isn't a thing ShadowMountPlus expects.
   A folder only counts when it is a game's own folder — sce_sys/param.json is what ShadowMountPlus itself looks
   for (see gamecopy.c), or a PS4 game's sce_sys/param.sfo (ps4_folder); a folder without either has nothing to
   convert into. */
static void
ops_for(const char *source, const char *title_id, int *can_exfat, int *can_ffpfsc, int *can_ffpkg, int *can_fpkg, int *can_ps4pkg) {
  *can_exfat = *can_ffpfsc = *can_ffpkg = *can_fpkg = *can_ps4pkg = 0;
  const int cusa = title_id && !strncmp(title_id, "CUSA", 4);   /* a PS4 title: its package is a PS4 one (op "ps4pkg"), never the PS5 debug FPKG */
  if(is_dir(source)) {
    char param[PATH_MAX];
    struct stat st;
    int ps5 = snprintf(param, sizeof(param), "%s/sce_sys/param.json", source) < (int)sizeof(param) && stat(param, &st) == 0 && S_ISREG(st.st_mode);
    const int ps4 = ps4_folder(source);
    if(ps5 || ps4) *can_exfat = *can_ffpfsc = *can_ffpkg = 1;
    if(ps5 && !cusa) *can_fpkg = 1;                       /* a debug FPKG is a PS5 package */
    /* a PS4 folder, or one of a PS4 title that a param.json was laid into (some dumpers do): Dump Forge knows it by its param.sfo */
    if(ps4 || (ps5 && cusa && ps4_sfo(source))) *can_ps4pkg = 1;
    return;
  }
  const char *e = ext_of(source);
  if(!strcasecmp(e, ".exfat") || !strcasecmp(e, ".ffpkg") || !strcasecmp(e, ".ffpfs"))
    *can_ffpfsc = 1;
  /* A debug FPKG is a PS5 package, out of an image as out of a folder: the image of a PS4 title (known by its id; the folder above by its
     param.sfo) has none (review 28.11.2026: the ending alone offered it, and Kraken Mount, which takes the package, plays PS5 games only). */
  if(!strcasecmp(e, ".exfat") || !strcasecmp(e, ".ffpkg") || !strcasecmp(e, ".ffpfs") || !strcasecmp(e, ".ffpfsc")) {
    if(cusa) *can_ps4pkg = 1;                           /* the image of a PS4 title: its PS4 package (Dump Forge reads the param.sfo in it) */
    else *can_fpkg = 1;
  }
}

/* Whether op is offered for a source that can do these. */
static int
op_offered(const char *op, int can_exfat, int can_ffpfsc, int can_ffpkg, int can_fpkg, int can_ps4pkg) {
  if(!strcmp(op, "exfat"))  return can_exfat;
  if(!strcmp(op, "ffpfsc")) return can_ffpfsc;
  if(!strcmp(op, "ffpkg"))  return can_ffpkg;
  if(is_ps4pkg_op(op))      return can_ps4pkg;
  if(is_fpkg_op(op))        return can_fpkg;
  return 0;
}

/* The name without its folder and, for a file, without its extension. */
static void
stem_of(const char *source, int folder, char *out, size_t out_len) {
  const char *b = strrchr(source, '/');
  b = b ? b + 1 : source;
  snprintf(out, out_len, "%s", b);
  if(!folder) {
    char *dot = strrchr(out, '.');
    if(dot && dot != out) *dot = 0;
  }
}

static int
drive_base(const char *mount, char *base, size_t base_len, char *label, size_t label_len) {
  ps5tm_sysinfo_t info;
  ps5tm_sysinfo_get(&info);
  for(unsigned i = 0; i < info.volume_count; i++) {
    if(strcmp(info.volumes[i].path, mount)) continue;
    snprintf(base, base_len, "%s", !strcmp(mount, "/user") ? "/data" : mount);
    snprintf(label, label_len, "%s", info.volumes[i].label);
    return 0;
  }
  return -1;
}

/* mode: "homebrew" (ShadowMountPlus finds it), "kraken" (Kraken Mount finds it, 27.11.2026) or "backup" (kept only). */
static int
dest_dir(const char *base, const char *mode, char *out, size_t out_len) {
  const char *sub = !strcmp(mode, "homebrew") ? "homebrew"
                  : !strcmp(mode, "kraken")   ? FPKG_DIR
                  : !strcmp(mode, "backup")   ? BACKUP_DIR : NULL;
  if(!sub) return -1;
  int n = snprintf(out, out_len, "%s/%s", base, sub);
  return (n > 0 && (size_t)n < out_len) ? 0 : -1;
}

/* The folder for result op: like dest_dir, but a debug FPKG asked for as "homebrew" (a page from before 27.11.2026, a queued job) goes to
   Kraken-Games as well: ShadowMountPlus does not mount a .pkg, Kraken Mount searches there. */
static int
dest_dir_op(const char *base, const char *mode, const char *op, char *out, size_t out_len) {
  if(is_fpkg_op(op) && !strcmp(mode, "homebrew")) {
    int n = snprintf(out, out_len, "%s/%s", base, FPKG_DIR);
    return (n > 0 && (size_t)n < out_len) ? 0 : -1;
  }
  return dest_dir(base, mode, out, out_len);
}

static int
drive_space(const char *base, uint64_t *avail, char *fs, size_t fs_len) {
  struct statvfs sv;
  if(statvfs(base, &sv) != 0) return -1;
  uint64_t fr = sv.f_frsize ? sv.f_frsize : sv.f_bsize;
  *avail = (uint64_t)sv.f_bavail * fr;
  fs[0] = 0;
#ifndef PS5TM_HOST_TEST
  struct statfs sf;
  if(statfs(base, &sf) == 0) snprintf(fs, fs_len, "%s", ps5tm_fskind_name(&sf));   /* "msdosfs" for FAT32 too, which the console calls "exfatfs" (fskind.c) */
#endif
  return 0;
}

static int
mkdir_p(const char *path) {
  char tmp[PATH_MAX];
  snprintf(tmp, sizeof(tmp), "%s", path);
  for(char *p = tmp + 1; *p; p++) {
    if(*p != '/') continue;
    *p = 0;
    if(mkdir(tmp, 0777) != 0 && errno != EEXIST) return -1;
    *p = '/';
  }
  return (mkdir(tmp, 0777) == 0 || errno == EEXIST) ? 0 : -1;
}

/* 0 free, 1 taken, 2 free but for this app's unfinished file beside it. */
static int
target_state(const char *target) {
  struct stat st;
  if(lstat(target, &st) == 0) return 1;
  char part[PATH_MAX];
  snprintf(part, sizeof(part), "%s" PART_SUFFIX, target);
  return lstat(part, &st) == 0 ? 2 : 0;
}

/* The room this app's own unfinished file beside target gives back once it is
   deleted (target_state() said 2); 0 when there is none. */
static uint64_t
leftover_bytes(const char *target) {
  char part[PATH_MAX];
  struct stat st;
  snprintf(part, sizeof(part), "%s" PART_SUFFIX, target);
  return lstat(part, &st) == 0 && S_ISREG(st.st_mode) ? (uint64_t)st.st_size : 0;
}

static uint32_t
serial_for(const char *title_id) {
  uint32_t h = 2166136261u;                     /* FNV-1a */
  for(const char *p = title_id; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
  return h | 1;
}

/* A plain file read in order, for packing an existing image. */
typedef struct { int fd; } file_src_t;

static ssize_t
file_read(void *ctx, void *buf, size_t len) {
  file_src_t *f = ctx;
  for(;;) {
    ssize_t r = read(f->fd, buf, len);
    if(r >= 0 || errno != EINTR) return r;
  }
}

static ssize_t
exfat_read(void *ctx, void *buf, size_t len) {
  return exfat_image_read((exfat_image_t *)ctx, buf, len);
}



/* ------------------------------------------- did the source change while the job ran? (13.11.2026) */

/* A fingerprint of the files of the source, taken before anything is written and again before the result is put in place: the
   count, the bytes, and one 64-bit hash of (path, size, time) per file. A game that was changed meanwhile (a file replaced, added or
   deleted) would give an image of neither state, and the check afterwards reads back what was written, not what should have been.
   The hashes are kept (sorted) for up to STAMP_KEEP files, so that the second look can name the first file that differs. */
#define STAMP_KEEP        400000u
#define STAMP_MAX_ENTRIES 4000000u

typedef struct {
  uint64_t *h;
  size_t    n, cap;
  uint64_t  total, bytes, sum;
  int       kept_all;                    /* every hash is in h (not more than STAMP_KEEP files) */
  int       usable;                      /* the walk was complete: not more than STAMP_MAX_ENTRIES files, no depth over 32 */
  int       aborted;                     /* the walk was stopped because the job was cancelled */
  unsigned  changed;                     /* the second look: files whose hash is not among the first ones */
  char      first[256];                  /* the first of them */
} cv_stamp_t;

static uint64_t
stamp_hash(const char *rel, uint64_t size, int64_t mtime) {
  uint64_t h = 1469598103934665603ull;     /* FNV-1a */
  for(const char *p = rel; *p; p++) h = (h ^ (uint8_t)*p) * 1099511628211ull;
  for(int i = 0; i < 8; i++) h = (h ^ ((size >> (8 * i)) & 0xff)) * 1099511628211ull;
  for(int i = 0; i < 8; i++) h = (h ^ (((uint64_t)mtime >> (8 * i)) & 0xff)) * 1099511628211ull;
  return h;
}

static int
stamp_cmp(const void *a, const void *b) {
  uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
  return x < y ? -1 : x > y;
}

static void
stamp_add(cv_stamp_t *st, const cv_stamp_t *ref, const char *rel, uint64_t size, int64_t mtime) {
  uint64_t h = stamp_hash(rel, size, mtime);
  st->total++;
  st->bytes += size;
  st->sum += h;
  if(!ref && st->kept_all) {                 /* the second look (ref) only compares: it keeps no hashes */
    if(st->n >= STAMP_KEEP) {
      st->kept_all = 0;                      /* too many files to compare one by one: the sums decide, the list is of no use */
      free(st->h);
      st->h = NULL;
      st->n = st->cap = 0;
    } else {
      if(st->n == st->cap) {
        size_t nc = st->cap ? st->cap * 2 : 4096;
        uint64_t *nh = realloc(st->h, nc * sizeof(*nh));
        if(!nh) st->kept_all = 0;
        else { st->h = nh; st->cap = nc; }
      }
      if(st->kept_all) st->h[st->n++] = h;
    }
  }
  if(ref && ref->kept_all && !bsearch(&h, ref->h, ref->n, sizeof(*ref->h), stamp_cmp)) {
    if(!st->changed++) snprintf(st->first, sizeof(st->first), "%s", rel);
  }
}

static void
stamp_walk(cv_stamp_t *st, const cv_stamp_t *ref, char *path, size_t len, size_t root_len, int depth) {
  if(depth > 32) { st->usable = 0; return; }
  DIR *d = opendir(path);
  if(!d) return;
  struct dirent *e;
  while((e = readdir(d))) {
    if(e->d_name[0] == '.' && (!e->d_name[1] || (e->d_name[1] == '.' && !e->d_name[2]))) continue;
    if(st->total >= STAMP_MAX_ENTRIES) { st->usable = 0; break; }
    if(__atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE)) { st->aborted = 1; st->usable = 0; break; }   /* a long walk over a big game on USB */
    size_t nl = strlen(e->d_name);
    if(len + 1 + nl >= PATH_MAX) { st->usable = 0; continue; }
    path[len] = '/';
    memcpy(path + len + 1, e->d_name, nl + 1);
    struct stat sb;
    if(lstat(path, &sb) == 0) {
      if(S_ISDIR(sb.st_mode)) stamp_walk(st, ref, path, len + 1 + nl, root_len, depth + 1);
      else if(S_ISREG(sb.st_mode)) stamp_add(st, ref, path + root_len + 1, (uint64_t)sb.st_size, (int64_t)sb.st_mtime);
    }
    path[len] = 0;
  }
  closedir(d);
}

/* Takes the fingerprint of source (a folder or one image file). ref: the first one, when this is the second look. */
static void
stamp_take(cv_stamp_t *st, const cv_stamp_t *ref, const char *source, int folder) {
  memset(st, 0, sizeof(*st));
  st->kept_all = 1;
  st->usable = 1;
  if(folder) {
    char path[PATH_MAX];
    size_t len = strlen(source);
    if(len >= sizeof(path)) { st->usable = 0; return; }
    memcpy(path, source, len + 1);
    while(len > 1 && path[len - 1] == '/') path[--len] = 0;
    stamp_walk(st, ref, path, len, len, 0);
  } else {
    struct stat sb;
    const char *b = strrchr(source, '/');
    if(stat(source, &sb) == 0 && S_ISREG(sb.st_mode)) stamp_add(st, ref, b ? b + 1 : source, (uint64_t)sb.st_size, (int64_t)sb.st_mtime);
    else st->usable = 0;
  }
  if(!ref && st->kept_all && st->n > 1) qsort(st->h, st->n, sizeof(*st->h), stamp_cmp);
  if((!st->kept_all || !st->usable) && st->h) {   /* a list that is of no use (too many files, a failed realloc, an incomplete walk) is not kept until stamp_free (audit F-48) */
    free(st->h);
    st->h = NULL;
    st->n = st->cap = 0;
    st->kept_all = 0;
  }
}

static void
stamp_free(cv_stamp_t *st) {
  free(st->h);
  memset(st, 0, sizeof(*st));
}

/* 0 when source is as it was; -1 with the sentence in err when it changed; -2 when the job was cancelled during the look. A source that could
   not be fingerprinted (too many files) is not checked. */
static int
stamp_verify(const cv_stamp_t *first, const char *source, int folder, char *err, size_t err_len) {
  if(!first->usable) return 0;
  cv_stamp_t now;
  stamp_take(&now, first, source, folder);
  if(now.aborted) { stamp_free(&now); return -2; }
  int same = !now.usable || (now.total == first->total && now.bytes == first->bytes && now.sum == first->sum);
  if(!same) {
    if(now.changed > 1 && now.first[0])
      snprintf(err, err_len, "Die Quelle hat sich während des Konvertierens geändert: %s und andere Dateien. Das Ergebnis wurde nicht übernommen.", now.first);
    else if(now.changed && now.first[0])
      snprintf(err, err_len, "Die Quelle hat sich während des Konvertierens geändert: %s. Das Ergebnis wurde nicht übernommen.", now.first);
    else
      snprintf(err, err_len, "Die Quelle hat sich während des Konvertierens geändert (Dateien sind gelöscht worden, oder Größe und Zeit stimmen "
                             "nicht mehr). Das Ergebnis wurde nicht übernommen.");
  }
  stamp_free(&now);
  return same ? 0 : -1;
}

/* The look at the source right after the writing and BEFORE the long read-back (audit F-40): a source that changed meanwhile ends the job
   here, not only after hours of checking. 0 when all is well; -1 with the sentence in err (a cancel says "Abgebrochen."). The look before
   the result gets its name (the last step of cv_run) stays: the read-back takes long too. */
static int
stamp_check_after_write(const cv_stamp_t *first, const char *title_id, const char *source, int folder, char *err, size_t err_len) {
  int sv = stamp_verify(first, source, folder, err, err_len);
  if(sv == 0) return 0;
  if(sv == -2) {
    snprintf(err, err_len, "Abgebrochen.");
    errno = ECANCELED;
  } else {
    PS5TM_WARN("game_convert_source_changed", "Konvertieren von %s: %s", title_id, err);
  }
  return -1;
}

/* --------------------------------------------------------------- the worker */

static void *cv_run(void *arg);

#define DLC_HELPER_DIR PS5TM_DATA_DIR "/dlc-licence"
#define DLC_PARAM_MAX  (256u * 1024)          /* a param.json is a few KB */

/* Reads the file name of the game (a folder, or an image) into a buffer of at most max bytes: its length, -1 when it is not there or bigger. */
static long
dlc_game_file(const char *source, int folder, const char *name, char *buf, size_t max) {
  long len = -1;
  if(folder) {
    char path[PATH_MAX];
    if(snprintf(path, sizeof(path), "%s/%s", source, name) >= (int)sizeof(path)) return -1;
    const int fd = open(path, O_RDONLY | O_NOFOLLOW);
    struct stat st;
    if(fd >= 0 && fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && (uint64_t)st.st_size <= max) {
      size_t got = 0;
      ssize_t k;
      while(got < (size_t)st.st_size && (k = read(fd, buf + got, (size_t)st.st_size - got)) > 0) got += (size_t)k;
      if(got == (size_t)st.st_size) len = (long)got;
    }
    if(fd >= 0) close(fd);
    return len;
  }
  imgr_t *r = imgr_open(source, NULL, 0);
  if(!r) return -1;
  char path[PATH_MAX];
  snprintf(path, sizeof(path), "/%s", name);
  long got = 0, k;
  while((size_t)got <= max && (k = imgr_pread(r, path, (uint64_t)got, buf + got, max + 1 - (size_t)got)) > 0) got += k;
  imgr_close(r);
  return got > 0 && (size_t)got <= max ? got : -1;
}

typedef struct { const char *want; char name[64]; } dlc_root_name_t;

static int
dlc_root_name_cb(const char *name, int is_dir, void *ctx) {
  dlc_root_name_t *x = ctx;
  if(is_dir || strcasecmp(name, x->want) != 0) return 0;
  snprintf(x->name, sizeof(x->name), "%s", name);
  return 1;
}

/* A file in the root of the game (a folder or an image) by its name in any case, as Dump Forge finds it, read as dlc_game_file does. */
static long
dlc_root_file(const char *source, int folder, const char *want, char *buf, size_t max) {
  dlc_root_name_t x = { want, "" };
  if(folder) {
    DIR *d = opendir(source);
    if(d) {
      struct dirent *de;
      while((de = readdir(d)) != NULL)
        if(!strcasecmp(de->d_name, want)) { snprintf(x.name, sizeof(x.name), "%s", de->d_name); break; }
      closedir(d);
    }
  } else {
    imgr_t *r = imgr_open(source, NULL, 0);
    if(r) { imgr_list(r, "/", dlc_root_name_cb, &x); imgr_close(r); }
  }
  return x.name[0] ? dlc_game_file(source, folder, x.name, buf, max) : -1;
}

static int
dlc_helper_write(const char *path, const char *data, size_t n) {
  const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if(fd < 0) return -1;
  size_t off = 0;
  while(off < n) {
    const ssize_t w = write(fd, data + off, n - off);
    if(w <= 0) { if(w < 0 && errno == EINTR) continue; close(fd); return -1; }
    off += (size_t)w;
  }
  return close(fd) == 0 ? 0 : -1;
}

#define DLC_HELPER_DATA "licence"                             /* the folder of the one small file every DLC with a licence key gets as its data */

static void
dlc_helper_remove(const char *dir) {
  static const char *const k_files[] = { "sce_sys/param.json", DLC_HELPER_DATA "/licence.txt", "dlc_emu.ini" };
  static const char *const k_dirs[] = { "sce_sys", DLC_HELPER_DATA };
  char p[PATH_MAX];
  for(size_t i = 0; i < sizeof(k_files) / sizeof(k_files[0]); i++) if(snprintf(p, sizeof(p), "%s/%s", dir, k_files[i]) < (int)sizeof(p)) unlink(p);
  for(size_t i = 0; i < sizeof(k_dirs) / sizeof(k_dirs[0]); i++) if(snprintf(p, sizeof(p), "%s/%s", dir, k_dirs[i]) < (int)sizeof(p)) rmdir(p);
  rmdir(dir);
}

/* The helper folder for DLC without data: a dlc_emu.ini of the app's own with the n chosen ones, the game's sce_sys/param.json (for the DLC's name) and
   one small file, on the console's storage. Two reasons for it:
   - Dump Forge 0.6.1 reads sce_sys/icon0.* by name from whatever its DLC package lies over; from the game, the package then held the game's icon and its
     own verification refused it ("unexpected: sce_sys/icon0.dds", live test on the Slim, 30.11.2026; fixed by quer3q/ps5-dump-forge#86);
   - 0.7.4 builds a licence key without data as a package without an image, and the console does not install it (0x80B2116C, 01.01.2027,
     quer3q/ps5-dump-forge#142): with the small file as its data the package has an image (ps5tm_dlc_helper_section).
   A DLC the game lists with data that the dump does not have gets its hint here, Dump Forge does not see that any more.
   0 with the folder in dir, else -1 with the reason in err. */
static int
dlc_helper_make(const char *source, int folder, const char *title_id, const char *const *ids, int n, char *dir, size_t dn, char *err, size_t en) {
  static const char k_note[] = "This DLC is a licence key only. This file is here so that the package has an image; the console does not install one without.\n";
  const size_t own_max = (size_t)n * 400 + 1;                /* a section: a name of 95, an id of 36, a key of 71 and the words around them */
  char *ini = malloc(PS5TM_DLC_INI_MAX + 1), *param = malloc(DLC_PARAM_MAX + 1), *txt = malloc(PS5TM_DLC_INI_MAX + 1), *own = malloc(own_max);
  ps5tm_dlc_t *e = malloc(sizeof(*e) * PS5TM_DLC_MAX);
  int rc = -1;
  if(!ini || !param || !txt || !own || !e) { snprintf(err, en, "Kein Speicher."); goto out; }
  const long ni = dlc_root_file(source, folder, "dlc_emu.ini", ini, PS5TM_DLC_INI_MAX);
  const long np = dlc_game_file(source, folder, "sce_sys/param.json", param, DLC_PARAM_MAX);
  const long nt = dlc_root_file(source, folder, "entitlements.txt", txt, PS5TM_DLC_INI_MAX);
  if(ni <= 0) { snprintf(err, en, "Die dlc_emu.ini des Spiels ließ sich nicht lesen."); goto out; }
  if(np <= 0) { snprintf(err, en, "Die sce_sys/param.json des Spiels ließ sich nicht lesen."); goto out; }
  if(snprintf(dir, dn, DLC_HELPER_DIR "/%s", title_id) >= (int)dn) { snprintf(err, en, "Ein Pfad ist zu lang."); goto out; }
  const int ne = ps5tm_dlc_parse(ini, (size_t)ni, e, PS5TM_DLC_MAX);
  ps5tm_dfhints_t *hints = cv_hints_begin();
  size_t no = 0;
  int over = 0;
  for(int i = 0; i < n; i++) {
    for(int k = 0; k < ne; k++) {
      if(strcmp(e[k].content_id, ids[i]) != 0) continue;
      char tk[72] = "";
      const char *key = e[k].has_key ? e[k].key : nt > 0 && ps5tm_dlc_txt_key(txt, (size_t)nt, ids[i], tk, sizeof(tk)) ? tk : NULL;
      const int w = ps5tm_dlc_helper_section(own + no, own_max - no, &e[k], key, DLC_HELPER_DATA);
      if(w > 0) no += (size_t)w;
      if(!strcmp(e[k].section, "PSAC") && strcasecmp(e[k].status, "NO_EXTRA_DATA") != 0) {
        char line[160];
        snprintf(line, sizeof(line), "warning: dlc: %s: a licence only: no data", ids[i]);
        ps5tm_dfhints_line(hints, line, &over);
      }
      break;
    }
  }
  if(hints) hints->more += over;
  cv_hints_take(title_id, hints);
  free(hints);
  mkdir(PS5TM_DATA_DIR, 0755);
  mkdir(DLC_HELPER_DIR, 0755);
  dlc_helper_remove(dir);                                    /* what an earlier run left (the app's own folder) */
  char p[PATH_MAX], q[PATH_MAX], r[PATH_MAX];
  snprintf(p, sizeof(p), "%s/sce_sys", dir);
  snprintf(q, sizeof(q), "%s/" DLC_HELPER_DATA, dir);
  /* a folder an earlier run could not empty (something else in it) is used as it is: Dump Forge reads only what the list names (audit 30.11.2026 abends) */
  if((mkdir(dir, 0755) != 0 && errno != EEXIST) || (mkdir(p, 0755) != 0 && errno != EEXIST) || (mkdir(q, 0755) != 0 && errno != EEXIST)) {
    snprintf(err, en, "Der Hilfsordner ließ sich nicht anlegen: %s", ps5tm_io_strerror(errno));
    goto out;
  }
  snprintf(p, sizeof(p), "%s/dlc_emu.ini", dir);
  snprintf(q, sizeof(q), "%s/sce_sys/param.json", dir);
  snprintf(r, sizeof(r), "%s/" DLC_HELPER_DATA "/licence.txt", dir);
  if(dlc_helper_write(p, own, no) != 0 || dlc_helper_write(q, param, (size_t)np) != 0 || dlc_helper_write(r, k_note, sizeof(k_note) - 1) != 0) {
    snprintf(err, en, "Der Hilfsordner ließ sich nicht schreiben: %s", ps5tm_io_strerror(errno));
    dlc_helper_remove(dir);
    goto out;
  }
  rc = 0;
out:
  free(ini);
  free(param);
  free(txt);
  free(own);
  free(e);
  return rc;
}

/* One job of Dump Forge for DLC packages: ids from source into dir. *final_out: 1 done, 2 cancelled, 3 gone silent, -1 not started (the reason
   in err). base: how many of the job's DLC came before these (the progress). Returns 1 when Dump Forge must be ended for good afterwards (no
   answer to the start, gone silent, a cancel it did not take within two minutes), as the game's own job does (audit 30.11.2026). */
static int
dlc_df_job(const cv_args_t *a, const char *source, const char *const *ids, int n, const char *dir, int base, int *final_out, int *cancel_out,
           ps5tm_dumpforge_job_t *jb, char *err, size_t err_len) {
  int job = 0;
  *final_out = -1;
  const int started = ps5tm_dumpforge_job_start_dlc(source, dir, ids, n, fpkg_level(a->op), !a->quick, &job, err, err_len);
  if(started != 0) return started == -2;                     /* no answer: the job may have been taken all the same */
  PS5TM_INFO("game_convert_dlc", "DLC-Pakete von %s: Dump Forge, Auftrag %d, %d DLC nach %s.", a->title_id, job, n, dir);
  int cancel_sent = 0, lost = 0, final = -1, too_big = 0, force = 0;
  uint64_t cancel_first_ms = 0, cancel_last_ms = 0;
  memset(jb, 0, sizeof(*jb));
  ps5tm_dfhints_t *hints = cv_hints_begin();               /* what this job says joins what the game's job said */
  for(;;) {
    if(__atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE)) {
      uint64_t t = ps5tm_mono_ms();
      if(!cancel_sent) { cancel_sent = 1; cancel_first_ms = cancel_last_ms = t; ps5tm_dumpforge_job_cancel(job); }
      else if(t - cancel_last_ms >= 10000) { cancel_last_ms = t; ps5tm_dumpforge_job_cancel(job); }
      if(t - cancel_first_ms >= 120000) { final = 2; force = 1; break; }
    }
    usleep(1000 * 1000);
    int st = ps5tm_dumpforge_job_poll_hints(job, jb, hints);
    if(st == -2) {                                          /* alive, the list only too long to read: not for ever, as for the game's job */
      if(++too_big >= 600) { final = 3; break; }
      continue;
    }
    too_big = 0;
    if(st < 0) {
      if(++lost >= 40) { final = 3; break; }
      continue;
    }
    lost = 0;
    cv_hints_take(a->title_id, hints);
    /* "dlc: package 2 of 3: <content id>" is the line it logs before each one */
    const char *pk = strstr(jb->log, "package ");
    unsigned k = 0, of = 0;
    char cid[PS5TM_DLC_ID_LEN + 1] = "";
    if(pk && sscanf(pk, "package %u of %u: %36s", &k, &of, cid) >= 2) {
      pthread_mutex_lock(&g_lock);
      if(k >= 1 && (int)k <= n) g_job.dlc_done = base + (int)k - 1;
      if(cid[0]) snprintf(g_job.dlc_cur, sizeof(g_job.dlc_cur), "%s", cid);
      pthread_mutex_unlock(&g_lock);
    }
    if(st == 1 || st == 2) { final = st == 1 ? 1 : 2; break; }
  }
  free(hints);
  if(final == 3 && !cancel_sent) ps5tm_dumpforge_job_cancel(job);
  if(final == 3) force = 1;
  *final_out = final;
  *cancel_out = cancel_sent;
  return force;
}

/* The DLC packages after the game's package (30.11.2026): one more job of the same Dump Forge, "dlc" with the chosen content ids, into the folder
   of the game's package; those without data that it does not build well from the game (dlc_df_way) in a second job from a helper folder (dlc_helper_make).
   The game's package is finished whatever happens here; how the DLC went stands in the job (dlc_*). A cancel now ends the DLC jobs only.
   Returns 1 when Dump Forge must be ended for good afterwards. */
static int
cv_run_dlc(const cv_args_t *a) {
  char dir[PATH_MAX], err[400] = "";
  snprintf(dir, sizeof(dir), "%s", a->target);
  char *sl = strrchr(dir, '/');
  if(sl) *sl = 0;
  const char *ids_game[PS5TM_CVDLC_MAX], *ids_lic[PS5TM_CVDLC_MAX];
  int ng = 0, nl = 0;
  for(int i = 0; i < a->ndlc; i++) {
    if(a->dlc_lic[i]) ids_lic[nl++] = a->dlc[i];
    else ids_game[ng++] = a->dlc[i];
  }
  pthread_mutex_lock(&g_lock);
  g_job.dlc_state = 1;
  g_job.t_dlc_ms = ps5tm_mono_ms();
  g_job.note[0] = 0;
  pthread_mutex_unlock(&g_lock);
  int force = 0, final = 1, cancel_sent = 0, not_started = 0;
  ps5tm_dumpforge_job_t jb;
  memset(&jb, 0, sizeof(jb));
  if(ng > 0) {
    force = dlc_df_job(a, a->source, ids_game, ng, dir, 0, &final, &cancel_sent, &jb, err, sizeof(err));
    if(final < 0) not_started = 1;
  }
  /* the licences alone from the helper folder: after the others, and only when nothing went wrong so far (a cancel, Dump Forge gone) */
  char helper[PATH_MAX] = "";
  if(nl > 0 && !force && !cancel_sent && !__atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE) && final != 3) {
    char herr[300] = "";
    if(dlc_helper_make(a->source, a->folder, a->title_id, ids_lic, nl, helper, sizeof(helper), herr, sizeof(herr)) != 0) {
      helper[0] = 0;
      if(!err[0]) snprintf(err, sizeof(err), "%s", herr);
      PS5TM_WARN("game_convert_dlc_helper", "DLC-Pakete von %s: %s", a->title_id, herr);
    } else {
      PS5TM_INFO("game_convert_dlc_helper", "DLC-Pakete von %s: %d DLC ohne Daten aus dem Hilfsordner %s.",
                 a->title_id, nl, helper);
      int final2 = -1, cancel2 = 0;
      ps5tm_dumpforge_job_t jb2;
      char err2[400] = "";
      const int force2 = dlc_df_job(a, helper, ids_lic, nl, dir, ng, &final2, &cancel2, &jb2, err2, sizeof(err2));
      force |= force2;
      cancel_sent |= cancel2;
      if(final2 < 0) { not_started = 1; if(!err[0]) snprintf(err, sizeof(err), "%s", err2); }
      else if(final2 != 1 || final != 1) {
        if(final == 1 || final < 0) final = final2;          /* the worse of the two */
        if(jb2.error[0]) jb = jb2;
      }
      /* only once the job is over: while it runs the folder is its source. One that Dump Forge may still be working on (no answer, a cancel
         it did not take) stays; the next run clears it (dlc_helper_make) */
      if(!force2) dlc_helper_remove(helper);                  /* refused (nobody reads it), or over; kept when no answer came (audit 30.11.2026 abends) */
    }
  }
  /* what is there now: a package of each that it built (or kept), whatever it reported */
  int built = 0;
  for(int i = 0; i < a->ndlc; i++) {
    char p[PATH_MAX];
    struct stat st;
    if(snprintf(p, sizeof(p), "%s/%s.pkg", dir, a->dlc[i]) < (int)sizeof(p) && stat(p, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) built++;
  }
  const int cancelled = cancel_sent || __atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE);
  pthread_mutex_lock(&g_lock);
  g_job.dlc_built = built;
  g_job.dlc_done = built;
  g_job.dlc_cur[0] = 0;
  if(built == a->ndlc && !not_started && final == 1) g_job.dlc_state = 2;
  else if(cancelled) g_job.dlc_state = 4;
  else {
    g_job.dlc_state = 3;
    if(err[0] && (not_started || !helper[0])) snprintf(g_job.dlc_msg, sizeof(g_job.dlc_msg), "%s", err);
    else if(final == 3) snprintf(g_job.dlc_msg, sizeof(g_job.dlc_msg), "Dump Forge antwortet nicht mehr.");
    /* since 0.7.4 a key without data becomes a package without an image, and that one needs the game's icon */
    else if(strstr(jb.error, "needs sce_sys/icon0.png"))
      snprintf(g_job.dlc_msg, sizeof(g_job.dlc_msg), "Für ein DLC nur mit Lizenzschlüssel braucht Dump Forge das Symbolbild des Spiels (sce_sys/icon0.png), und das fehlt.");
    else if(jb.error[0]) snprintf(g_job.dlc_msg, sizeof(g_job.dlc_msg), "Dump Forge: %s", jb.error);
    else if(final == 1) snprintf(g_job.dlc_msg, sizeof(g_job.dlc_msg), "Dump Forge meldete „fertig“, aber es liegen nur %d von %d Paketen im Ordner.", built, a->ndlc);
    else snprintf(g_job.dlc_msg, sizeof(g_job.dlc_msg), "Dump Forge hat den Auftrag ohne Angabe eines Grundes beendet.");
  }
  const int state = g_job.dlc_state;
  char msg[400];
  snprintf(msg, sizeof(msg), "%s", g_job.dlc_msg);
  pthread_mutex_unlock(&g_lock);
  if(state == 2) PS5TM_INFO("game_convert_dlc_done", "DLC-Pakete von %s fertig: %d in %s.", a->title_id, built, dir);
  else if(state == 4) PS5TM_INFO("game_convert_dlc_cancelled", "DLC-Pakete von %s abgebrochen: %d von %d gebaut.", a->title_id, built, a->ndlc);
  else PS5TM_WARN("game_convert_dlc_failed", "DLC-Pakete von %s: %d von %d gebaut. %s", a->title_id, built, a->ndlc, msg);
  return force;
}


/* The UFS2 writer over the one folder of a game, or over a PS4 dump's folders laid over each other (dump_image.c). Its own plan:
   the size of its image, the data in it, the files, what it leaves out. The scan stops when g_cancel is set (errno ECANCELED). */
static int
cv_ufs2_plan(const cv_args_t *a, ufs2_plan_info_t *pi, char *err, size_t err_len) {
  if(a->nroots > 0) {
    const char *rt[3] = { a->roots[0], a->roots[1], a->roots[2] };
    return ufs2_plan_info_roots(rt, (unsigned)a->nroots, &g_cancel, pi, err, err_len);
  }
  return ufs2_plan_info(a->source, &g_cancel, pi, err, err_len);
}

/* What the image leaves out on purpose, as a sentence for the job's note: links and devices (the image has no place for them) and
   the names the OS litters a folder with (desktop.ini, thumbs.db, ._* ...), which the writers skip in every folder. "" when none. */
static void
skip_note(char *out, size_t n, unsigned special, unsigned system, const char *example) {
  out[0] = 0;
  if(!special && !system) return;
  char what[160] = "";
  if(special && system) snprintf(what, sizeof(what), "%u Verknüpfungen oder Sonderdateien und %u Systemdateien (desktop.ini, thumbs.db, ._*)", special, system);
  else if(special)      snprintf(what, sizeof(what), "%u Verknüpfungen oder Sonderdateien", special);
  else                  snprintf(what, sizeof(what), "%u Systemdateien (desktop.ini, thumbs.db, ._*)", system);
  snprintf(out, n, "Nicht ins Abbild übernommen: %s, zum Beispiel „%.60s“.", what, example && example[0] ? example : "?");
}

static int
cv_ufs2_write(const cv_args_t *a, int fd, const int *cancel, void (*progress)(void *, uint64_t), uint64_t *size,
              ufs2_sums_t **sums, char *err, size_t err_len) {
  if(a->nroots > 0) {
    const char *rt[3] = { a->roots[0], a->roots[1], a->roots[2] };
    return ufs2_write_tree_roots(fd, rt, (unsigned)a->nroots, cancel, progress, NULL, size, sums, err, err_len);
  }
  return ufs2_write_tree(fd, a->source, cancel, progress, NULL, size, sums, err, err_len);
}

/* ------------------------------------------------ the quick check of an exFAT image (10.11.2026) */

/* Reads the pieces kept while writing back from the drive and compares each with its CRC-32. 0, or -1 with the reason in
   err (errno ECANCELED on a cancel). The work shown is the pieces read. */
static int
cv_check_samples(int fd, const cv_sample_t *s, unsigned n, const int *cancel, char *err, size_t err_len) {
  uint64_t total = 0, done = 0;
  uint32_t maxlen = 1;
  for(unsigned i = 0; i < n; i++) {
    total += s[i].len;
    if(s[i].len > maxlen) maxlen = s[i].len;
  }
  uint8_t *buf = malloc(maxlen);
  if(!buf) { snprintf(err, err_len, "Kein Speicher."); return -1; }
  cv_check_begin(total);
  int rc = 0;
  for(unsigned i = 0; i < n && !rc; i++) {
    if(__atomic_load_n(cancel, __ATOMIC_ACQUIRE)) {
      snprintf(err, err_len, "Abgebrochen.");
      errno = ECANCELED;
      rc = -1;
      break;
    }
    size_t got = 0;
    while(got < s[i].len) {
      ssize_t r = pread(fd, buf + got, s[i].len - got, (off_t)(s[i].pos + got));
      if(r < 0 && errno == EINTR) continue;
      if(r <= 0) {
        snprintf(err, err_len, "Lesefehler beim Prüfen: %s", ps5tm_io_strerror(r < 0 ? errno : EIO));
        rc = -1;
        break;
      }
      got += (size_t)r;
    }
    if(rc) break;
    uint32_t crc = libdeflate_crc32(0, buf, s[i].len);
    if(crc != s[i].crc) {
      snprintf(err, err_len, "Die Datei auf dem Laufwerk weicht von dem ab, was geschrieben wurde (Stelle %llu MB, "
               "Prüfsumme %08X statt %08X). Ist das Ziel defekt?",
               (unsigned long long)(s[i].pos >> 20), (unsigned)crc, (unsigned)s[i].crc);
      rc = -1;
      break;
    }
    done += s[i].len;
    cv_check_progress(NULL, done);
  }
  free(buf);
  return rc;
}

/* ------------------------------------------------ leftovers of an earlier run (audit F-36) */

#define SWEEP_MIN_AGE_S 3600     /* only what has lain untouched for an hour: a job of this run, or another start in the same moment, is never hit */

static int
sweep_old(const struct stat *st, time_t now) {
  return (int64_t)st->st_mtime < (int64_t)now && (int64_t)now - (int64_t)st->st_mtime >= SWEEP_MIN_AGE_S;
}

/* In one result folder: this app's unfinished files (PART_SUFFIX) and its folders of signed executables (FSIGN_STAGE_SUFFIX) that are old.
   Only a name with exactly one of these endings is touched; a link or anything else with such a name stays. Returns how many were removed. */
static unsigned
sweep_dir(const char *dir, time_t now) {
  DIR *d = opendir(dir);
  if(!d) return 0;
  unsigned n = 0;
  size_t pl = strlen(PART_SUFFIX), xl = strlen(FSIGN_STAGE_SUFFIX);
  struct dirent *e;
  while((e = readdir(d))) {
    size_t nl = strlen(e->d_name);
    int is_part = nl > pl && !strcmp(e->d_name + nl - pl, PART_SUFFIX);
    int is_stage = nl > xl && !strcmp(e->d_name + nl - xl, FSIGN_STAGE_SUFFIX);
    if(!is_part && !is_stage) continue;
    char path[PATH_MAX];
    if(snprintf(path, sizeof(path), "%s/%s", dir, e->d_name) >= (int)sizeof(path)) continue;
    struct stat st;
    if(lstat(path, &st) != 0 || !sweep_old(&st, now)) continue;
    if(is_part && S_ISREG(st.st_mode)) { if(unlink(path) == 0) n++; }
    else if(is_stage && S_ISDIR(st.st_mode)) { ps5tm_fsign_rmtree(path); n++; }
  }
  closedir(d);
  return n;
}

/* Once per run of the app, before the first conversion starts (no other conversion is there, so none of its files can be hit): the
   unfinished files that a crash or a power cut left in the folders where the jobs put them — on every drive the folders of the two
   modes and the one of the debug FPKGs — and the folders of the overlay of a PS4 game (PS5TM_DATA_DIR/dump-image/TITLE) a job did not
   get to remove. Before this, a leftover was only removed when the next try had the very same name. The folders of the result are
   fixed (dest_dir), nothing is searched further down. */
static void
sweep_leftovers(void) {
  static int done;
  if(__atomic_exchange_n(&done, 1, __ATOMIC_ACQ_REL)) return;
  time_t now = time(NULL);
  unsigned n = 0, ov = 0;   /* ov: kept for the log line below, always 0 now */
  ps5tm_sysinfo_t info;
  ps5tm_sysinfo_get(&info);
  for(unsigned i = 0; i < info.volume_count; i++) {
    char base[64], dir[128];
    snprintf(base, sizeof(base), "%s", !strcmp(info.volumes[i].path, "/user") ? "/data" : info.volumes[i].path);
    static const char *const modes[] = { "homebrew", "kraken", "backup" };
    for(int m = 0; m < 3; m++) if(dest_dir(base, modes[m], dir, sizeof(dir)) == 0) n += sweep_dir(dir, now);
    /* the folder's name until 27.11.2026: a leftover of a job of that time */
    if(snprintf(dir, sizeof(dir), "%s/%s", base, PS5TM_KRAKEN_GAMES_OLD) < (int)sizeof(dir)) n += sweep_dir(dir, now);
  }
  /* The overlay folders under dump-image are NOT swept here: the overlay of the job that starts now is written before this runs, and an old
     leftover of the same title would be taken for it (audit 15.11.2026). The next job of that title writes its own over the old one. */
  if(n || ov)
    PS5TM_INFO("game_convert_sweep", "Aufräumen beim ersten Konvertieren: %u unfertige Datei(en)/Ordner und %u Überlagerungsordner einer früheren Sitzung entfernt.", n, ov);
}

/* The console stays awake for as long as the job runs, whichever way it ends
   (powerguard.c). */
static void *
cv_thread(void *arg) {
  char overlay[256];
  snprintf(overlay, sizeof(overlay), "%s", ((cv_args_t *)arg)->overlay);
  ps5tm_powerguard_hold();
  sweep_leftovers();                                 /* first job of this run only; this job's own files do not exist yet */
  void *r = cv_run(arg);
  ps5tm_powerguard_release();
  if(overlay[0]) dimg_remove_overlay(overlay);
  /* one line in the history (jobhist.c) */
  pthread_mutex_lock(&g_lock);
  int st = g_job.state;
  char name[128], detail[96], error[640], title[12], target[320];
  const int quick = g_job.quick, qid = g_job.qid;
  /* A cancel that was taken but came when the result was already complete (Dump Forge had finished, its last answer was "done"; the own writer honours a
     late cancel itself, before the result gets its name): the result is whole and stays, the job counts as done, but "Original danach" does not run. The
     person asked to stop, and deleting or moving the original after that would be the opposite (audit 26.11.2026). */
  const int late_cancel = st == CV_DONE && __atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE);
  /* DLC packages that failed or were cancelled: the original stays, its DLC folders are what another try needs (audit 30.11.2026) */
  const int dlc_short = st == CV_DONE && (g_job.dlc_state == 3 || g_job.dlc_state == 4);
  /* links or special files that the image left out exist only in the original: it stays, whatever "Original danach" says (audit 30.11.2026,
     D6a); system files (desktop.ini, thumbs.db, ._*) are no part of a game and do not count */
  const int skip_keep = st == CV_DONE && g_job.skip_special > 0;
  const int ng_keep = st == CV_DONE && g_job.ng_keep;          /* its sentence is already in the note (cv_ng_upgrade) */
  if(late_cancel && g_job.dlc_state == 4)
    snprintf(g_job.note, sizeof(g_job.note), "DLC-Pakete abgebrochen; das Paket des Spiels ist fertig. Das Original bleibt liegen.");
  else if(late_cancel) snprintf(g_job.note, sizeof(g_job.note), "Abbrechen kam zu spät: Das Ergebnis war schon fertig. Das Original bleibt liegen.");
  else if(dlc_short) snprintf(g_job.note, sizeof(g_job.note), "Nicht alle DLC-Pakete wurden gebaut: Das Original bleibt liegen.");
  if(skip_keep && !late_cancel && !dlc_short) {
    size_t nn = strlen(g_job.note);
    if(nn) { snprintf(g_job.note + nn, sizeof(g_job.note) - nn, " · "); nn = strlen(g_job.note); }   /* the sentence on its own: the dictionaries look it up whole */
    snprintf(g_job.note + nn, sizeof(g_job.note) - nn, "Die ausgelassenen Verknüpfungen gibt es nur im Original: Es bleibt liegen.");
  }
  const uint64_t began = g_job.started_ms;
  snprintf(title, sizeof(title), "%s", g_job.title_id);
  snprintf(target, sizeof(target), "%s", g_job.target);
  snprintf(name, sizeof(name), "%s", g_job.name);
  snprintf(detail, sizeof(detail), "zu %s%s%s%s", g_job.op, g_job.pack_kind ? (g_job.pack_kind == 2 ? " + zstd" : " + LZ4") : "", g_job.drive[0] ? " · " : "", g_job.drive);
  snprintf(error, sizeof(error), "%s", g_job.error);
  if(dlc_short && g_job.dlc_state == 3) snprintf(error, sizeof(error), "DLC-Pakete: %d von %d gebaut. %s", g_job.dlc_built, g_job.dlc_total, g_job.dlc_msg);
  else if(dlc_short)
    snprintf(error, sizeof(error), "DLC-Pakete abgebrochen: %d von %d gebaut. Das Paket des Spiels ist fertig.", g_job.dlc_built, g_job.dlc_total);
  uint64_t bytes = g_job.output_bytes ? g_job.output_bytes : g_job.done_bytes;
  uint64_t dur = g_job.finished_ms > g_job.started_ms ? g_job.finished_ms - g_job.started_ms : 0;
  pthread_mutex_unlock(&g_lock);
  /* The queue starts this entry again by itself: Dump Forge did not answer before anything was sent to it (convqueue.c, up to ten tries). Such a try is no
     result. It gets no line in the history, and "Original danach" forgets the choice without a word instead of noting "blieb liegen": the next start of the
     entry notes it afresh. Only the last try, or one the queue does not repeat, is the entry's end (28.12.2026). */
  const int again = st == CV_FAILED && qid && ps5tm_convqueue_again(qid, error);
  if(!again && (st == CV_DONE || st == CV_FAILED || st == CV_CANCELLED))
    ps5tm_hist_add("convert", name, detail, st == CV_DONE ? "done" : st == CV_FAILED ? "failed" : "cancelled", error, bytes, dur);
  /* "Original danach" (origafter.c): still before the place is given up below, so that the next entry of the queue cannot start in between */
  if(late_cancel) PS5TM_INFO("game_convert_late_cancel", "Konvertieren von %s: Abbrechen kam, als das Ergebnis schon fertig war; „Original danach“ läuft nicht.", title);
  else if(dlc_short) PS5TM_INFO("game_convert_dlc_keep_orig", "Konvertieren von %s: Nicht alle DLC-Pakete wurden gebaut; „Original danach“ läuft nicht.", title);
  else if(skip_keep) PS5TM_INFO("game_convert_skip_keep_orig", "Konvertieren von %s: Verknüpfungen fehlen im Abbild; „Original danach“ läuft nicht.", title);
  if(again) ps5tm_orig_job_again("convert", title, began);
  else if(st == CV_DONE || st == CV_FAILED || st == CV_CANCELLED)
    ps5tm_orig_job_done("convert", title, st != CV_DONE ? 0 : late_cancel || dlc_short || skip_keep || ng_keep ? 3 : quick ? 2 : 1, target, began);   /* 2: ended well, but the result was only spot-checked ("Schnell"); 3: ended well, the original stays (the note says why) */
  pthread_mutex_lock(&g_lock);
  g_thread_live = 0;                                 /* only now may the next job (the queue's, a page's) take the place */
  pthread_mutex_unlock(&g_lock);
  return r;
}

/* The format "fpkg" and an image with packs (exfat / ffpkg with "pack", 19.11.2026): Dump Forge's program writes the debug FPKG or the image straight to the
   target (under a name of its own, renamed when verified); this worker gives it the job, shows its stages as the steps of this page and stops it again
   when the person cancels. An image with packs has the stages scan, preflight, measure (the page: "wird vermessen"), write, verify, finalize. */
static int
cv_cancelled(void) {
  return __atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE);
}

/* What Dump Forge reports as done is checked before the job counts as done, since "Original danach" may delete the source on that word
   (audit 24.11.2026): the result is there, a regular file that is not empty, and it has the head of its format (a package: CNT or FIH; an
   image: one the app's own reader opens without mounting it). Its byte count is not compared: what Dump Forge counts there is not
   documented, and a wrong guess would fail every good job. 1 = fine; else *why says what is wrong. */
static int
df_result_ok(const cv_args_t *a, char *why, size_t why_len) {
  struct stat st;
  if(lstat(a->target, &st) != 0) { snprintf(why, why_len, "Das Ergebnis fehlt: %s", a->target); return 0; }
  if(!S_ISREG(st.st_mode) || st.st_size <= 0) { snprintf(why, why_len, "Das Ergebnis ist leer oder keine Datei: %s", a->target); return 0; }
  if(!a->pack.kind) {
    unsigned char h[4] = { 0 };
    const int fd = open(a->target, O_RDONLY);
    const ssize_t got = fd >= 0 ? pread(fd, h, sizeof(h), 0) : -1;
    if(fd >= 0) close(fd);
    if(got != (ssize_t)sizeof(h) || (memcmp(h, "\x7f" "CNT", 4) && memcmp(h, "\x7f" "FIH", 4))) {
      snprintf(why, why_len, "Das Ergebnis hat keinen gültigen Paketkopf: %s", a->target);
      return 0;
    }
    /* A PS4 package is read once more as the installer reads it (pkgparse.c): Dump Forge blanks a damaged add-on field of the param.sfo only since 0.7.1,
       and one from before that may be running (started by hand, kept over an update of the app). A package with such a field would be "done", the
       original could go after it, and an installer that does not look can power the console off with it (review 22.12.2026). Only a field that was read
       and found bad counts: a package this reader cannot read is as good as it was before.
       Such a package does not stay at the target, where another installer would find it (second round): the file is this job's own, the start refuses a
       target that is there already. An id or version field in that state comes from the game's own param.sfo, which no Dump Forge changes. */
    if(is_ps4pkg_op(a->op)) {
      ps5tm_pkg_t *pk = malloc(sizeof(*pk));                  /* never on this thread's stack */
      const int rd = pk ? ps5tm_pkg_parse(a->target, pk) : -1;
      const int bad = rd == 0 && pk->valid && (pk->sfo_bad == SFOSAFE_ADDCONT || pk->sfo_bad == SFOSAFE_FIELD);
      if(bad) {
        const char *field = pk->sfo_field[0] ? pk->sfo_field : "SERVICE_ID_ADDCONT_ADD";
        const int gone = unlink(a->target) == 0;
        /* said here, in a short line of its own: the job's sentence is cut in the log before its path, and a job that was asked to stop just
           before ends as "cancelled" without it (third review 22.12.2026) */
        if(gone) PS5TM_WARN("game_convert_ps4pkg_removed", "PS4-Paket von %s: Das Feld %s der param.sfo ist fehlerhaft, das fertige Paket wurde wieder entfernt: %s", a->title_id, field, a->target);
        else PS5TM_WARN("game_convert_ps4pkg_left", "PS4-Paket von %s: Das Feld %s der param.sfo ist fehlerhaft, das fertige Paket ließ sich nicht entfernen: %s", a->title_id, field, a->target);
        if(!gone)
          snprintf(why, why_len, "Im fertigen PS4-Paket ist das Feld %s der param.sfo fehlerhaft, seine Installation kann die Konsole ausschalten. Es ließ sich nicht entfernen, bitte von Hand löschen: %s",
                   field, a->target);
        else if(pk->sfo_bad == SFOSAFE_ADDCONT)
          snprintf(why, why_len, "Im fertigen PS4-Paket ist das Feld %s der param.sfo fehlerhaft, seine Installation kann die Konsole ausschalten (Dump Forge leert es erst ab 0.7.1). Das Paket wurde wieder entfernt: %s",
                   field, a->target);
        else
          snprintf(why, why_len, "Im fertigen PS4-Paket hat das Feld %s der param.sfo nicht die übliche Form, seine Installation kann die Konsole ausschalten (es steht so in der param.sfo des Spiels). Das Paket wurde wieder entfernt: %s",
                   field, a->target);
      } else if(rd != 0 || !pk->valid)
        PS5TM_WARN("game_convert_ps4pkg_unread", "PS4-Paket von %s: Das fertige Paket ließ sich nicht noch einmal lesen; seine param.sfo ist ungeprüft.", a->title_id);
      else if(pk->sfo_bad)
        PS5TM_WARN("game_convert_ps4pkg_nosfo", "PS4-Paket von %s: Die param.sfo des fertigen Pakets fehlt oder ist beschädigt.", a->title_id);
      free(pk);
      if(bad) return 0;
    }
    return 1;
  }
  char e2[200] = "";
  imgr_t *r = imgr_open(a->target, e2, sizeof(e2));
  if(!r) { snprintf(why, why_len, "Das Ergebnis lässt sich nicht als Abbild öffnen (%.150s): %s", e2[0] ? e2 : "ohne Angabe", a->target); return 0; }
  imgr_close(r);
  return 1;
}

#define CV_NG_PUT   PS5TM_DATA_DIR "/ng-fuer-abbild.sprx"
#define CV_NG_NOTE  "Die neueste AMPR EMU NG der App wird ins Abbild gesetzt."
#define CV_NG_FAIL  "Die neueste AMPR EMU NG ließ sich nicht ins Abbild setzen; es behält die Fassung von Dump Forge."
#define CV_NG_KEEP  "Die neueste AMPR EMU NG ließ sich nicht ins Abbild setzen, und ob das Abbild heil ist, ist nicht sicher: Das Original bleibt liegen."

/* An image with packs that Dump Forge wrote carries the AMPR EMU NG Dump Forge brings (releases 0.6.3 to 0.7.0: 0.5.1; release 0.7.1 and the app's own builds since 19.12.2026: 0.5.4, then
   there is nothing to do); the app may have a newer one (wish of the user,
   12.12.2026: "NG 0.5.3 wie von mir gewünscht"). It goes into the image afterwards, by Dump Forge's own edit job (ps5tm_dumpforge_job_start_put: undo
   journal, check through the image's reader, rollback on a failure), and is read back through the image's file system. Dump Forge keeps a newer NG
   it finds in a game, so nothing puts the old one back. 1 when it was put in, 0 when there was nothing to do, -1 when it failed (the image keeps
   Dump Forge's NG, which reads the packs too: the job stays done).
   *force is set when the edit may still run in Dump Forge (no answer to the start, no answer any more, 15 min over): the caller then ends Dump
   Forge for good instead of asking it to quit only when idle, so that it does not go on writing the image after the job reports done (review
   13.12.2026). */
static int
cv_ng_upgrade(const cv_args_t *a, int *force) {
  *force = 0;
  char have[32] = "", want[32] = "", sha_have[65] = "";
  if(!ps5tm_amprlib_image_ng(a->target, have, sizeof(have), sha_have)) {
    PS5TM_WARN("game_convert_ng", "%s: Im Abbild liegt keine fakelib/libSceAmpr.sprx; die AMPR EMU NG der App wird nicht eingesetzt.", a->title_id);
    return 0;
  }
  uint8_t *data = NULL;
  size_t dn = 0;
  if(ps5tm_amprlib_ng_data(&data, &dn, want, sizeof(want)) != 0 || !data) {
    PS5TM_WARN("game_convert_ng", "%s: Die AMPR EMU NG der App ist nicht lesbar; im Abbild bleibt %s.", a->title_id, have[0] ? have : "die Datei von Dump Forge");
    free(data);
    return -1;
  }
  uint8_t dg[32];
  char sha_want[65];
  ps5tm_sha256_t s;
  ps5tm_sha256_init(&s);
  ps5tm_sha256_update(&s, data, dn);
  ps5tm_sha256_final(&s, dg);
  ps5tm_sha256_hex(dg, sha_want);
  /* only an older ampr-emu-ng is replaced: the same build, a newer one or a runtime that is no ampr-emu-ng stays as it is */
  if(!strcmp(sha_have, sha_want) || !have[0] || !ps5tm_ver_newer(want, have)) { free(data); return 0; }
  char bw[200] = "";
  if(ps5tm_ampr_image_busy(a->title_id, a->target, bw, sizeof(bw))) {
    PS5TM_WARN("game_convert_ng", "%s: AMPR EMU NG %s nicht eingesetzt, das Abbild ist belegt: %s", a->title_id, want, bw);
    free(data);
    return -1;
  }
  unlink(CV_NG_PUT);
  int fd = open(CV_NG_PUT, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  int wrote = fd >= 0;
  for(size_t off = 0; wrote && off < dn;) {
    ssize_t w = write(fd, data + off, dn - off);
    if(w <= 0) { if(w < 0 && errno == EINTR) continue; wrote = 0; break; }
    off += (size_t)w;
  }
  if(fd >= 0) {                                          /* closed in any case: an fsync error must not leak the descriptor (review 13.12.2026) */
    if(fsync(fd) != 0) wrote = 0;
    if(close(fd) != 0) wrote = 0;
  }
  free(data);
  if(!wrote) {
    unlink(CV_NG_PUT);
    PS5TM_WARN("game_convert_ng", "%s: AMPR EMU NG %s ließ sich nicht bereitlegen (%s); im Abbild bleibt %s.", a->title_id, want, strerror(errno), have);
    return -1;
  }
  pthread_mutex_lock(&g_lock);
  snprintf(g_job.note, sizeof(g_job.note), "%s", CV_NG_NOTE);
  pthread_mutex_unlock(&g_lock);
  int job = 0, rc = -1;
  char err[400] = "";
  const int put = ps5tm_dumpforge_job_start_put(a->target, df_format(a), CV_NG_PUT, "fakelib/libSceAmpr.sprx", &job, err, sizeof(err));
  if(put == -2) *force = 1;                              /* no answer: the job may have been taken all the same */
  if(put == 0) {
    ps5tm_dumpforge_job_t jb;
    int lost = 0, cancel_sent = 0;
    const uint64_t t0 = ps5tm_mono_ms();
    for(;;) {
      usleep(1000 * 1000);
      /* a cancel now asks Dump Forge to stop the edit: it rolls the image back, which then keeps its NG and is whole */
      if(!cancel_sent && __atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE)) { cancel_sent = 1; ps5tm_dumpforge_job_cancel(job); }
      const int st = ps5tm_dumpforge_job_poll(job, &jb);
      if(st == 1) { rc = 0; break; }
      if(st == 2) { snprintf(err, sizeof(err), "%s", jb.error); break; }
      if(st < 0 && st != -2 && ++lost >= 40) { snprintf(err, sizeof(err), "Dump Forge antwortet nicht mehr."); ps5tm_dumpforge_job_cancel(job); *force = 1; break; }
      if(st >= 0) lost = 0;
      if(ps5tm_mono_ms() - t0 > 15ull * 60 * 1000) { snprintf(err, sizeof(err), "Zeitüberschreitung (15 min)."); ps5tm_dumpforge_job_cancel(job); *force = 1; break; }
    }
  }
  unlink(CV_NG_PUT);
  char now[32] = "", sha_now[65] = "";
  if(rc == 0 && (!ps5tm_amprlib_image_ng(a->target, now, sizeof(now), sha_now) || strcmp(sha_now, sha_want))) {
    rc = -1;
    snprintf(err, sizeof(err), "Die Datei im Abbild weicht nach dem Schreiben ab (gelesen: %s).", now[0] ? now : "keine NG");
  }
  /* Failed after Dump Forge had the edit (or may have had it): only an image that now holds the old or the new file whole counts as intact. One
     whose edit ended without an answer may still be written to or was left half rolled back: the original must not go (review 13.12.2026; the
     decision in ngkeep.h, tried by test/ngkeep). The image is read again only when it matters. */
  char chk[32] = "", sha_chk[65] = "";
  const int look = rc != 0 && !*force && (put == PS5TM_NGPUT_TAKEN || put == PS5TM_NGPUT_NOANSWER);
  const int readable = look && ps5tm_amprlib_image_ng(a->target, chk, sizeof(chk), sha_chk);
  const int keep = ps5tm_ng_keep_orig(rc, put, *force, readable, sha_chk, sha_have, sha_want);
  pthread_mutex_lock(&g_lock);
  snprintf(g_job.note, sizeof(g_job.note), "%s", rc == 0 ? "" : keep ? CV_NG_KEEP : CV_NG_FAIL);
  g_job.ng_keep = keep;
  pthread_mutex_unlock(&g_lock);
  if(keep) PS5TM_WARN("game_convert_ng_keep_orig", "%s: Das Abbild ist nach dem gescheiterten Einsetzen der NG nicht als heil belegt; „Original danach“ läuft nicht.", a->title_id);
  if(rc == 0) PS5TM_INFO("game_convert_ng", "%s: AMPR EMU NG %s statt %s ins Abbild gesetzt (Dump Forge, Auftrag %d).", a->title_id, want, have, job);
  else PS5TM_WARN("game_convert_ng", "%s: AMPR EMU NG %s ließ sich nicht ins Abbild setzen, es behält %s: %s", a->title_id, want, have, err[0] ? err : "ohne Angabe");
  return rc == 0 ? 1 : -1;
}

static void *
cv_run_dumpforge(const cv_args_t *a) {
  const int packing = a->pack.kind != 0;
  const int ps4pkg = is_ps4pkg_op(a->op);
  const char *what = packing ? "Abbild mit Packs" : ps4pkg ? "PS4-Paket" : "Debug-FPKG";
  char msg[400] = "", err[400] = "";
  /* "Started here" only when nothing of it was there: a Dump Forge that merely answers late is the person's own and is never ended by us. */
  int started_here = ps5tm_dumpforge_probe() == 0;
  char dir[PATH_MAX];
  snprintf(dir, sizeof(dir), "%s", a->target);
  char *sl = strrchr(dir, '/');
  if(sl) *sl = 0;
  if(mkdir_p(dir) != 0) { cv_fail("Der Zielordner ließ sich nicht anlegen."); return NULL; }
  if(ps5tm_dumpforge_start_c(msg, sizeof(msg), cv_cancelled) != 0) {
    if(__atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE)) {                          /* cancelled while Dump Forge was starting */
      /* What this job sent to the loader must not run on unattended: it ends as soon as it answers (it does not take a quit before). */
      if(started_here)
        for(int i = 0; i < 120; i++) {
          if(ps5tm_dumpforge_running()) { ps5tm_dumpforge_stop(0); break; }
          usleep(500 * 1000);
        }
      cv_state(CV_CANCELLED);
    } else cv_fail("%s", msg);
    return NULL;
  }
  if(__atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE)) {                            /* cancelled in the last moment before the job is sent: it is not sent (audit 18.11.2026) */
    if(started_here) ps5tm_dumpforge_stop(0);
    cv_state(CV_CANCELLED);
    return NULL;
  }
  /* A Dump Forge of the person's own that runs already (an official one before 0.7.4) may not write the
     trophies: without them the game stops at start with NP-103284-8, so no package is made of it (22.12.2026; the check before the start asks it too) */
  char p4v[40] = "";
  int p4ok = ps4pkg ? ps5tm_dumpforge_builds_ps4pkg(1, p4v, sizeof(p4v)) : 1;
  for(int i = 0; p4ok < 0 && i < 10 && !__atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE); i++) {      /* it has just started: a moment more before it is called silent */
    usleep(500 * 1000);
    p4ok = ps5tm_dumpforge_builds_ps4pkg(1, p4v, sizeof(p4v));
  }
  if(p4ok < 0) {
    if(__atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE)) cv_state(CV_CANCELLED);
    else cv_fail("Dump Forge antwortet gerade nicht (es arbeitet vermutlich). Bitte gleich noch einmal versuchen.");
    /* forced: the plain stop leaves one that says it has work, and this one says nothing. It was started for this job and has no job of ours;
       left running, no later job would call it its own and end it (review 22.12.2026). */
    if(started_here) ps5tm_dumpforge_stop(1);
    return NULL;
  }
  if(!p4ok) {
    cv_fail("Dump Forge %s baut keine PS4-Pakete mit Trophäen. Dump Forge beenden: Dann startet die App die eingebaute Fassung, und die kann es.", p4v);
    if(started_here) ps5tm_dumpforge_stop(0);
    return NULL;
  }
  int job = 0;
  /* a compressed PS4 package is written in two passes on one bar (fpkgprogress.h); a Dump Forge of the person's own from before 0.7.1 that runs already does
     not know the level and stores it */
  const int p4_squeezed = ps4pkg && !fpkg_stored(a->op) && ps5tm_dumpforge_older_than("0.7.1", 1, NULL, 0) != 1;   /* no answer this once: nearly always the built-in one */
  const int started = ps5tm_dumpforge_job_start(a->source, a->target, df_format(a), fpkg_level(a->op), !a->quick, a->unpack, ps4pkg && a->whole,
                                                packing ? &a->pack : NULL, &job, err, sizeof(err));
  if(started != 0) {
    /* a refusal Dump Forge gives at once is said in the same words as one it gives while it works (fpkgprogress.h) */
    const char *p4why = ps4pkg ? ps5tm_ps4pkg_refusal_why(err) : NULL;
    cv_fail("%s", p4why ? p4why : err);
    /* No answer (it is waited for 30 s) does not mean the job was not taken: a Dump Forge that this job started has nothing else to do, so it is ended for
       good, with whatever job it holds (stop with 1 cancels first); after a refusal, or when the person's own Dump Forge was there, it is left alone. */
    if(started_here) ps5tm_dumpforge_stop(started == -2);       /* forced only when no answer came: a refusal left no job of ours behind */
    return NULL;
  }
  if(packing)
    PS5TM_INFO("game_convert_fpkg", "%s von %s (%s): Dump Forge, Auftrag %d, %s-Packs, Stufe %d%s.", what, a->title_id, a->op, job, pack_name(a->pack.kind), a->pack.level,
               a->pack.kind == 1 && a->pack.runtime == 1 ? ", Laufzeit ampr_emu" : "");
  else if(ps4pkg) {
    PS5TM_INFO("game_convert_fpkg", "PS4-Paket von %s: Dump Forge, Auftrag %d, Stufe %s (mit den Trophäen des Spiels).", a->title_id, job, p4_squeezed ? fpkg_level(a->op) : "stored");
    if(a->whole)
      PS5TM_INFO("game_convert_whole", "PS4-Paket von %s: als ganzes Spiel mit installiertem Update gepackt („Das ist das ganze Spiel“ ist eingeschaltet).", a->title_id);
  }
  else
    PS5TM_INFO("game_convert_fpkg", "Debug-FPKG von %s: Dump Forge, Auftrag %d, Stufe %s%s.", a->title_id, job, fpkg_level(a->op),
               a->unpack == 2 ? ", zstd-Packs werden ausgepackt" : a->unpack == 1 ? ", LZ4-Packs werden ausgepackt" : "");
  int cancel_sent = 0, lost = 0, final = -1, lost_out = 0, hung = 0, too_big = 0, list_big = 0, p4_split = 0, held_shown = 0;
  uint64_t last_ms = ps5tm_mono_ms(), last_done = 0, cancel_first_ms = 0, cancel_last_ms = 0, vlast_ms = 0, vlast_done = 0, mlast_ms = 0, mlast_done = 0;
  uint64_t p4_pkg = 0;                                     /* a PS4 package: its size as the first reading of the check counted it */
  ps5tm_fpkgprog_t prog;                                   /* Dump Forge counts the whole job in one bar; the page has one for writing and one for reading back */
  memset(&prog, 0, sizeof(prog));
  ps5tm_dumpforge_job_t jb;
  ps5tm_dfhints_t *hints = cv_hints_begin();               /* what its log says that the person should hear (dfhints.h) */
  for(;;) {
    if(__atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE)) {
      /* The request to cancel is sent again every 10 s until the job ends (the first one may not have arrived), and Dump Forge has
         two minutes to end it; after that the app lets go of the job (audit 15.11.2026). */
      uint64_t t = ps5tm_mono_ms();
      if(!cancel_sent) { cancel_sent = 1; cancel_first_ms = cancel_last_ms = t; ps5tm_dumpforge_job_cancel(job); }
      else if(t - cancel_last_ms >= 10000) { cancel_last_ms = t; ps5tm_dumpforge_job_cancel(job); }
      if(t - cancel_first_ms >= 120000) { hung = 1; final = CV_FAILED; break; }
    }
    usleep(1000 * 1000);
    int st = ps5tm_dumpforge_job_poll_hints(job, &jb, hints);
    if(st == -2) {                                          /* alive, but the list of its jobs is too long to read: not a silence, but not for ever */
      if(++too_big >= 600) { list_big = 1; final = CV_FAILED; break; }
      continue;
    }
    too_big = 0;
    if(st < 0) {
      if(++lost >= 40) { lost_out = 1; final = CV_FAILED; break; }
      continue;
    }
    lost = 0;
    cv_hints_take(a->title_id, hints);
    uint64_t now = ps5tm_mono_ms();
    pthread_mutex_lock(&g_lock);
    /* "measure" of an image with packs stays "scanning": the page says the game is measured; the writing starts with "write" */
    int writing = !strcmp(jb.stage, "compress") || !strcmp(jb.stage, "write");
    int verifying = !strcmp(jb.stage, "verify") || !strcmp(jb.stage, "finalize");
    int measuring = packing && !strcmp(jb.stage, "measure");
    uint64_t p4_done = 0, p4_total = 0;                     /* the PS4 writer's write stage: the files (1), then the image read for its digests (2), which is checking */
    /* Dump Forge 0.7.0: the files in "compress", the digests in "write" (fpkgprogress.h). Known from the job's list of stages, so a "compress" shorter than
       one poll still counts (review 19.12.2026) */
    if(ps4pkg && (jb.has_compress || !strcmp(jb.stage, "compress"))) p4_split = 1;
    const int p4 = !ps4pkg ? 0
                 : p4_split ? ps5tm_fpkgprog_ps4stage(jb.stage, p4_squeezed, jb.stage_done, jb.stage_total, &p4_done, &p4_total)
                 : !strcmp(jb.stage, "write") ? ps5tm_fpkgprog_ps4write(jb.stage_done, jb.stage_total, &p4_done, &p4_total) : 0;
    if(p4 == 2) verifying = 1;
    if(g_job.state == CV_SCANNING && measuring && jb.total) {
      /* the measure pass of an image with packs: the page shows a bar and a time to go for it (it took nearly three minutes on a 6 GB game with only a text) */
      if(!ps5tm_fpkgprog_stage(jb.stage_done, jb.stage_total, &g_job.meas_done, &g_job.meas_total))   /* 0.6.0 tells the pass itself; older: a guess */
        ps5tm_fpkgprog_measure(&prog, !a->quick, a->pack.kind == 2, a->pack_src, jb.done, jb.total, &g_job.meas_done, &g_job.meas_total);
      if(!mlast_ms) {
        mlast_ms = now;
        mlast_done = jb.done;
      } else if(now > mlast_ms + 1500 && jb.done >= mlast_done) {
        double r = (double)(jb.done - mlast_done) * 1000.0 / (double)(now - mlast_ms);
        g_job.rate = g_job.rate > 0 ? g_job.rate * 0.6 + r * 0.4 : r;
        mlast_ms = now;
        mlast_done = jb.done;
      }
    }
    if(g_job.state == CV_SCANNING && writing) {
      g_job.state = CV_WRITING;
      g_job.t_write_ms = now;
      if(packing) { g_job.rate = 0; last_ms = now; last_done = jb.done; }   /* the speed of the measure pass is not the writing's */
    }
    if((g_job.state == CV_SCANNING || g_job.state == CV_WRITING) && verifying) {
      g_job.state = CV_VERIFYING;
      g_job.t_verify_ms = now;
      g_job.done_bytes = g_job.total_bytes;               /* the package is written: the writing bar does not stay at the last look of the poll */
    }
    if(g_job.state == CV_VERIFYING && !strcmp(jb.stage, "finalize") && !g_job.t_rename_ms) g_job.t_rename_ms = now;
    if(g_job.state == CV_WRITING && jb.total) {
      /* the game's own bytes, not the job-wide count (fpkgprogress.h): "17.5 of 70.1 GB" and a time to go four times too long otherwise */
      if(packing) {
        if(!ps5tm_fpkgprog_stage(jb.stage_done, jb.stage_total, &g_job.done_bytes, &g_job.total_bytes))  /* 0.6.0 tells the write pass itself; older: a share of the rest */
          ps5tm_fpkgprog_packwrite(&prog, !a->quick, jb.done, jb.total, &g_job.done_bytes, &g_job.total_bytes);
      } else if(ps4pkg) {
        if(p4 == 1) { g_job.done_bytes = p4_done; g_job.total_bytes = p4_total; }      /* the game's files alone (fpkgprogress.h) */
      }
      else ps5tm_fpkgprog_write_stage(&prog, !strcmp(jb.stage, "compress"), jb.stage_done, jb.stage_total, jb.done, jb.total, &g_job.done_bytes, &g_job.total_bytes);
      if(now > last_ms + 1500 && jb.done >= last_done) {
        double r = (double)(jb.done - last_done) * 1000.0 / (double)(now - last_ms);
        if(p4_squeezed) r /= 2;                            /* its two passes count the game twice, the bar once */
        g_job.rate = g_job.rate > 0 ? g_job.rate * 0.6 + r * 0.4 : r;
        last_ms = now;
        last_done = jb.done;
      }
    }
    if(g_job.state == CV_VERIFYING && jb.total) {
      /* the PS4 writer reads the package back in its own stage, counted in the package's bytes; its job-wide count shrinks at finalize (the
         bar ended at "4.1 of 4.1 GB" for a 5.0 GB package, Slim 14.12.2026): the stage's own numbers while it reads back, kept after it. The package is
         read twice, for its digests and to compare it (fpkgprogress.h) */
      if(!ps4pkg) ps5tm_fpkgprog_check(&prog, jb.done, jb.total, &g_job.check_done, &g_job.check_total);
      else if(p4 == 2 && p4_split) {                       /* 0.7.x: the package read for its digests, then the files compared (fpkgprogress.h) */
        p4_pkg = p4_total / 2;
        ps5tm_fpkgprog_ps4hash(p4_done, p4_pkg, g_job.total_bytes, &g_job.check_done, &g_job.check_total);
      }
      else if(p4 == 2) { g_job.check_done = p4_done; g_job.check_total = p4_total; }
      else if(!strcmp(jb.stage, "verify") && p4_pkg) (void)ps5tm_fpkgprog_ps4compare(p4_pkg, jb.stage_done, jb.stage_total, &g_job.check_done, &g_job.check_total);
      else if(!strcmp(jb.stage, "verify")) ps5tm_fpkgprog_ps4check(jb.stage_done, jb.stage_total, &g_job.check_done, &g_job.check_total);
      if(!vlast_ms) {
        vlast_ms = now;
        vlast_done = jb.done;
      } else if(now > vlast_ms + 1500 && jb.done >= vlast_done) {        /* the speed of the check: it had none, so there was no time to go */
        double r = (double)(jb.done - vlast_done) * 1000.0 / (double)(now - vlast_ms);
        g_job.crate = g_job.crate > 0 ? g_job.crate * 0.6 + r * 0.4 : r;
        vlast_ms = now;
        vlast_done = jb.done;
      }
    }
    if(jb.log[0]) snprintf(g_job.note, sizeof(g_job.note), "%s", jb.log);
    else if(held_shown) g_job.note[0] = 0;                 /* the queue was released: the sentence about it goes until Dump Forge writes a line (review 19.12.2026) */
    held_shown = jb.held_note;
    pthread_mutex_unlock(&g_lock);
    if(st == 1) { final = CV_DONE; break; }
    if(st == 2) { final = CV_FAILED; break; }
  }
  free(hints);
  /* Dump Forge went silent and the job was not asked to stop yet: ask once, so that it does not write on without anyone watching. */
  if((lost_out || list_big) && !cancel_sent) ps5tm_dumpforge_job_cancel(job);
  const int cancelled = cancel_sent || __atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE);
  char result_bad[520] = "";                              /* the longest sentence of df_result_ok and a path; it fits g_job.error with what cv_fail puts around it */
  if(final == CV_DONE && !df_result_ok(a, result_bad, sizeof(result_bad))) final = CV_FAILED;     /* the original stays (origafter.c needs CV_DONE) */
  if(final == CV_DONE) {
    pthread_mutex_lock(&g_lock);
    g_job.output_bytes = jb.bytes;
    g_job.files = jb.files;
    if(packing && a->pack_raw) g_job.total_bytes = a->pack_raw;     /* the game's own size: "x statt y" at the end is the saving, not the bar's estimate */
    g_job.done_bytes = g_job.total_bytes;
    g_job.check_done = g_job.check_total;
    g_job.note[0] = 0;
    if(!g_job.t_rename_ms) g_job.t_rename_ms = ps5tm_mono_ms();
    pthread_mutex_unlock(&g_lock);
  }
  /* Dump Forge ends BEFORE the end of the job is made known: the queue starts the next entry as soon as this one is no longer busy, and
     a Dump Forge that is still closing refuses a job ("stopping") or, answering still, is taken for one that runs (audit 15.11.2026).
     A running job of someone else (its own page) keeps it open (stop with 0 asks only when it is idle); a job that did not end after the
     request to cancel, or a program that does not answer, is ended for good. */
  /* an image with packs gets the app's newest AMPR EMU NG while Dump Forge still runs (12.12.2026) */
  /* (a failure leaves a sentence in the note; the image keeps Dump Forge's NG and the job stays done) */
  int ng_force = 0;
  if(final == CV_DONE && packing && !cancelled) (void)cv_ng_upgrade(a, &ng_force);
  const int dlc_force = final == CV_DONE && !packing && a->ndlc > 0 && !cancelled ? cv_run_dlc(a) : 0;
  if(final == CV_DONE && !packing && a->ndlc > 0 && cancelled) {   /* the game's package is done, the DLC were not begun: cancelled */
    pthread_mutex_lock(&g_lock);
    g_job.dlc_state = 4;
    pthread_mutex_unlock(&g_lock);
  }
  if(started_here) ps5tm_dumpforge_stop(hung || lost_out || dlc_force || ng_force);
  if(final == CV_DONE) {
    cv_state(CV_DONE);
    PS5TM_INFO("game_convert_done", "%s von %s fertig: %s (%llu Bytes).", what, a->title_id, a->target, (unsigned long long)jb.bytes);
  } else if(final == CV_FAILED && cancelled) {
    cv_state(CV_CANCELLED);
    PS5TM_INFO("game_convert_cancelled", "%s von %s abgebrochen.", what, a->title_id);
  } else if(final == CV_FAILED) {
    if(result_bad[0]) cv_fail("Dump Forge meldete „fertig“, aber: %s · Das Original bleibt unberührt.", result_bad);
    else if(list_big) cv_fail("Die Auftragsliste von Dump Forge ist zu groß zum Lesen; der Auftrag wurde abgebrochen.");
    else if(lost_out) cv_fail("Dump Forge antwortet nicht mehr.");
    else if(ps4pkg && strstr(jb.error, "param.json is missing"))      /* a Dump Forge without the PS4 writer took the job for a PS5 one */
      cv_fail("Dump Forge baut noch keine PS4-Pakete (es suchte eine param.json). Dump Forge beenden: Dann startet die App die eingebaute Fassung, und die kann es.");
    else if(ps4pkg && ps5tm_ps4pkg_refusal_why(jb.error))            /* an update, an add-on or another non-game (a PS2 classic): only a game becomes a PS4 package */
      cv_fail("%s", ps5tm_ps4pkg_refusal_why(jb.error));
    else if(jb.error[0]) cv_fail("Dump Forge: %s", jb.error);
    else cv_fail("Dump Forge hat den Auftrag ohne Angabe eines Grundes beendet.");          /* an empty text must not leave the job "running" for ever (audit 18.11.2026) */
    PS5TM_WARN("game_convert_failed", "%s von %s gescheitert: %s", what, a->title_id,
               result_bad[0] ? result_bad : lost_out ? "Dump Forge antwortet nicht mehr." : jb.error[0] ? jb.error : "ohne Angabe");
  }
  return NULL;
}

/* Whether the tree under path (a folder) holds a link or a special file, at any depth: 1 yes, 0 no, -1 it could not be read all the way. One
   PATH_MAX buffer on the heap, the names appended in place (never large buffers on a thread's stack). */
static int
tree_has_special(char *path, size_t len, int depth) {
  if(depth > 64) return -1;
  DIR *d = opendir(path);
  if(!d) return -1;
  int found = 0;
  struct dirent *e;
  while(!found && (e = readdir(d)) != NULL) {
    if(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    const size_t nl = strlen(e->d_name);
    if(len + 1 + nl >= PATH_MAX) { found = -1; break; }
    path[len] = '/';
    memcpy(path + len + 1, e->d_name, nl + 1);
    struct stat st;
    if(lstat(path, &st) != 0) found = -1;
    else if(S_ISDIR(st.st_mode)) found = tree_has_special(path, len + 1 + nl, depth + 1);
    else if(!S_ISREG(st.st_mode)) found = 1;
    path[len] = 0;
  }
  closedir(d);
  return found;
}

static void *
cv_run(void *arg) {
  cv_args_t a = *(cv_args_t *)arg;
  free(arg);
  /* A change inside the source image that broke off is taken back first (imgundo.c, 17.12.2026). */
  char settle[500];
  if(ps5tm_image_settle(a.source, settle, sizeof(settle)) != 0) { cv_fail("%s", settle); return NULL; }
  if(a.plan_skip_special == UINT_MAX && !(is_fpkg_op(a.op) || a.pack.kind)) a.plan_skip_special = 0;   /* the own writer counts while it writes */
  if(a.plan_skip_special == UINT_MAX) {
    /* the plan was no longer at hand (only four are kept: a queue of five or more, or other games' windows opened meanwhile): counted here,
       so that "Original danach" never deletes an original whose links the package leaves out (review 30.11.2026 abends) */
    a.plan_skip_special = 0;
    char *pb = malloc(PATH_MAX);
    if(pb && strlen(a.source) < PATH_MAX) {
      snprintf(pb, PATH_MAX, "%s", a.source);
      if(tree_has_special(pb, strlen(pb), 0) != 0) a.plan_skip_special = 1;   /* found one, or not sure: the original stays */
    } else {
      a.plan_skip_special = 1;
    }
    free(pb);
  }
  if(is_fpkg_op(a.op) || a.pack.kind) {
    /* Dump Forge writes it: what the plan found that an image leaves out (links, special files) keeps the original, as the check said
       (review 30.11.2026, second round: only the app's own writer set it, and "Original danach" deleted the original) */
    pthread_mutex_lock(&g_lock);
    g_job.skip_special = a.plan_skip_special;
    pthread_mutex_unlock(&g_lock);
    return cv_run_dumpforge(&a);
  }

  char part[PATH_MAX], err[640] = "";
  snprintf(part, sizeof(part), "%s" PART_SUFFIX, a.target);

  exfat_image_t    *img = NULL;
  file_src_t        fsrc = { -1 };
  uint64_t          raw = 0;
  unsigned          files = 1;
  int               out = -1;
  ps5tm_prefetch_t *pf = NULL;
  char              sign_dir[PATH_MAX] = "";      /* the folder of signed executables laid over the game (fsign.c), removed in the end */
  unsigned          signed_n = 0, refused_n = 0;
  unsigned          skip_special = 0, skip_system = 0;   /* entries the plan left out on purpose (links, OS metadata names) */
  char              skip_eg[96] = "";
  cv_stamp_t        stamp;                        /* the fingerprint of the source before anything is written */
  memset(&stamp, 0, sizeof(stamp));

  /* The AMPR index first, if asked for: it goes into the folder and with it into the image, at the place APR-EMU
     looks for it (/app0/ampr_emu.index). */
  if(a.folder && a.ampr) {
    unsigned ai_files = 0, ai_coll = 0;
    /* a.target: the backport folder that will lie over the image, not the one of the dump */
    int arc = ps5tm_ampr_build_game(a.source, a.target, a.title_id, &ai_files, &ai_coll, &g_cancel, err, sizeof(err));
    if(arc == ECANCELED) { cv_state(CV_CANCELLED); return NULL; }
    if(arc) { cv_fail("Der AMPR-Index ließ sich nicht bauen: %s", err[0] ? err : strerror(arc)); return NULL; }
    PS5TM_INFO("ampr_index_built", "AMPR-Index für %s vor dem Konvertieren gebaut: %u Dateien.", a.title_id, ai_files);
    err[0] = 0;
  }
  /* The source as it is now (after the AMPR index, which is part of it): compared once more before the result is put in place. */
  stamp_take(&stamp, NULL, a.source, a.folder);
  /* Unsigned executables (fsign.c): the console's loader refuses a plain ELF, so the image would not start the game. They are
     written as fake-signed SELFs into a small folder next to the result, which goes over the game as one more source (the way a
     PS4 dump gets its param.json); the game folder itself is only read. PS4 folders too since 25.12.2026: a dump made without fake-signing
     has plain ELF files and stops with CE-100008-9 (quer3q/ps5-dump-forge issue #131). */
  if(a.folder && a.nroots < (int)(sizeof(a.roots) / sizeof(a.roots[0]))) {      /* at most two so far: the folder and our own files over it */
    fsign_list_t sl;
    if(ps5tm_fsign_scan(a.source, &g_cancel, &sl) == 1) {
      cv_state(CV_CANCELLED);
      PS5TM_INFO("game_convert_cancelled", "Konvertieren von %s abgebrochen, bevor etwas geschrieben wurde.", a.title_id);
      goto cleanup;
    }
    refused_n = sl.refused;
    if(sl.refused)
      PS5TM_WARN("game_convert_sign_refused", "Konvertieren von %s: %u Programmdateien lassen sich nicht signieren und bleiben, wie sie sind (z. B. %.120s: %.100s).",
                 a.title_id, sl.refused, sl.refused_rel, sl.refused_why);
    if(sl.n) {
      char sdir[PATH_MAX], sw[400] = "";
      uint64_t avail0 = 0;
      char fs0[16];
      snprintf(sdir, sizeof(sdir), "%s", a.target);
      char *ssl = strrchr(sdir, '/');
      if(ssl) *ssl = 0;
      snprintf(sign_dir, sizeof(sign_dir), "%s" FSIGN_STAGE_SUFFIX, a.target);
      ps5tm_fsign_rmtree(sign_dir);                                /* this app's own leftover of an earlier try */
      if(mkdir_p(sdir) != 0) { cv_fail("Der Zielordner ließ sich nicht anlegen."); ps5tm_fsign_free(&sl); sign_dir[0] = 0; goto cleanup; }
      if(drive_space(a.base, &avail0, fs0, sizeof(fs0)) != 0 || avail0 < sl.self_bytes + SPACE_RESERVE) {
        cv_fail("Auf dem Ziel ist nicht genug Platz, um die Programmdateien zu signieren.");
        ps5tm_fsign_free(&sl);
        sign_dir[0] = 0;
        goto cleanup;
      }
      unsigned idx = 0;
      int sr = ps5tm_fsign_stage(a.source, sign_dir, &sl, &g_cancel, NULL, NULL, &idx, sw, sizeof(sw));
      if(sr == 1) {
        cv_state(CV_CANCELLED);
        PS5TM_INFO("game_convert_cancelled", "Konvertieren von %s abgebrochen, bevor etwas geschrieben wurde.", a.title_id);
        ps5tm_fsign_free(&sl);
        goto cleanup;
      }
      if(sr != 0) {
        cv_fail("Die Programmdateien ließen sich nicht signieren: %s", sw[0] ? sw : "ohne Angabe");
        PS5TM_WARN("game_convert_sign_failed", "Konvertieren von %s: Signieren gescheitert: %s", a.title_id, sw);
        ps5tm_fsign_free(&sl);
        goto cleanup;
      }
      signed_n = sl.n;
      PS5TM_INFO("game_convert_signed", "Konvertieren von %s: %u unsignierte Programmdateien als FSELF in das Abbild geschrieben%s.",
                 a.title_id, sl.n, idx ? " (AMPR-Index angepasst)" : "");
      ps5tm_fsign_free(&sl);
      if(a.nroots == 0) {
        snprintf(a.roots[0], sizeof(a.roots[0]), "%s", a.source);
        a.nroots = 1;
      }
      snprintf(a.roots[a.nroots], sizeof(a.roots[0]), "%s", sign_dir);          /* source, (our param.json or param.sfo laid over it,) the signed files */
      a.nroots++;
    }
  }
  uint64_t need_bytes = 0;            /* what the target has to have room for */
  if(a.folder && !strcmp(a.op, "ffpkg")) {
    /* An .ffpkg is planned by its own writer, not through an exFAT image: exFAT refuses what UFS2 can hold (names that differ in
       case only, characters exFAT forbids), and its size is not the .ffpkg's. The image size is also what the progress runs
       against (the writer reports the bytes of the image it has laid down), so raw is that size here. */
    ufs2_plan_info_t pi;
    if(cv_ufs2_plan(&a, &pi, err, sizeof(err)) != 0) {
      if(__atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE)) {
        cv_state(CV_CANCELLED);
        PS5TM_INFO("game_convert_cancelled", "Konvertieren von %s abgebrochen, bevor etwas geschrieben wurde.", a.title_id);
      } else {
        cv_fail("%s", err);
      }
      goto cleanup;
    }
    raw         = pi.image_size;
    files       = pi.files > 0xFFFFFFFFu ? 0xFFFFFFFFu : (unsigned)pi.files;
    skip_special = pi.skipped_special;
    skip_system  = pi.skipped_system;
    snprintf(skip_eg, sizeof(skip_eg), "%s", pi.skipped_example);
  } else if(a.folder) {
    if(a.nroots > 0) {
      const char *rt[3] = { a.roots[0], a.roots[1], a.roots[2] };
      img = exfat_image_plan_roots(rt, (unsigned)a.nroots, serial_for(a.title_id), err, sizeof(err));
    } else {
      img = exfat_image_plan(a.source, serial_for(a.title_id), err, sizeof(err));
    }
    if(!img) { cv_fail("%s", err); goto cleanup; }
    raw   = exfat_image_size(img);
    files = exfat_image_files(img);
    exfat_image_skipped(img, &skip_special, &skip_system, skip_eg, sizeof(skip_eg));
  } else {
    struct stat st;
    fsrc.fd = open(a.source, O_RDONLY);
    if(fsrc.fd < 0 || fstat(fsrc.fd, &st) != 0 || !S_ISREG(st.st_mode)) {
      cv_fail("Die Abbild-Datei ist nicht lesbar.");
      goto cleanup;
    }
    raw = (uint64_t)st.st_size;
  }

  /* An .ffpkg is as big as its own image (raw above), which is not the exFAT image's size: a big file's pointer blocks are
     counted generously, and every file is rounded up to whole blocks. The room is asked for that size. */
  need_bytes = raw;

  /* Planning cannot be interrupted (it is another file's code). A cancel that
     came meanwhile is honoured here, before anything is touched — not only
     once the output has been created and a leftover deleted for nothing. */
  if(__atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE)) {
    cv_state(CV_CANCELLED);
    PS5TM_INFO("game_convert_cancelled", "Konvertieren von %s abgebrochen, "
               "bevor etwas geschrieben wurde.", a.title_id);
    goto cleanup;
  }

  /* This app's own leftover from an earlier try goes FIRST, so that the room
     it held is free when the room is measured next. Only what carries this
     job's suffix is ever deleted. */
  int ts = target_state(a.target);
  if(ts == 1) { cv_fail("Am Ziel gibt es %s schon.", a.target); goto cleanup; }
  if(ts == 2) unlink(part);                     /* this app's own leftover */

  uint64_t avail = 0;
  char fs[16];
  if(drive_space(a.base, &avail, fs, sizeof(fs)) != 0) {
    cv_fail("Das Ziel %s ist nicht erreichbar.", a.base);
    goto cleanup;
  }
  /* The compressed size is only known at the end: room for the raw size is
     asked for, as MkPFS and the Game Compressor do. */
  if(avail < need_bytes + SPACE_RESERVE) {
    cv_fail("Auf dem Ziel ist nicht genug Platz.");
    goto cleanup;
  }
  if(!strcmp(fs, "msdosfs") && need_bytes > FAT32_MAX_FILE) {
    cv_fail("Das Ziel ist mit FAT32 formatiert und nimmt keine Datei über 4 GB auf.");
    goto cleanup;
  }
  if(ps5tm_fs_unsure(fs) && need_bytes > FAT32_MAX_FILE) {       /* FAT32 or not is known in a minute at most (fskind.c): not begun on a guess, the write would break off at the limit */
    cv_fail("%s", PS5TM_FS_UNSURE_WORDS);
    goto cleanup;
  }

  char dir[PATH_MAX];
  snprintf(dir, sizeof(dir), "%s", a.target);
  char *sl = strrchr(dir, '/');
  if(sl) *sl = 0;
  if(mkdir_p(dir) != 0) { cv_fail("Der Zielordner ließ sich nicht anlegen."); goto cleanup; }
  if(__atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE)) {   /* no output exists yet */
    cv_state(CV_CANCELLED);
    PS5TM_INFO("game_convert_cancelled", "Konvertieren von %s abgebrochen, "
               "bevor etwas geschrieben wurde.", a.title_id);
    goto cleanup;
  }
  out = open(part, O_RDWR | O_CREAT | O_EXCL, 0666);
  if(out < 0) { cv_fail("Die Zieldatei ließ sich nicht anlegen: %s", ps5tm_io_strerror(errno)); goto cleanup; }

  pthread_mutex_lock(&g_lock);
  g_job.total_bytes = raw;
  g_job.files       = files;
  g_job.state       = CV_WRITING;
  g_job.t_write_ms  = ps5tm_mono_ms();
  if(signed_n && refused_n)
    snprintf(g_job.note, sizeof(g_job.note), "%u Programmdateien waren nicht signiert und stehen im Abbild als FSELF; %u ließen sich nicht signieren und blieben, wie sie sind.", signed_n, refused_n);
  else if(signed_n)
    snprintf(g_job.note, sizeof(g_job.note), "%u Programmdateien waren nicht signiert (einfache ELF-Dateien, die die Konsole nicht startet) und stehen im Abbild als FSELF.", signed_n);
  else if(refused_n)
    snprintf(g_job.note, sizeof(g_job.note), "%u Programmdateien sind nicht signiert und ließen sich nicht signieren; sie blieben, wie sie sind.", refused_n);
  g_job.skip_special = skip_special;
  if(skip_special || skip_system) {          /* what is not in the image says so, next to the other notes */
    char sn[300];
    skip_note(sn, sizeof(sn), skip_special, skip_system, skip_eg);
    size_t nl = strlen(g_job.note);
    snprintf(g_job.note + nl, sizeof(g_job.note) - nl, "%s%s", nl ? " · " : "", sn);
  }
  pthread_mutex_unlock(&g_lock);
  if(skip_special || skip_system)
    PS5TM_WARN("game_convert_skipped", "Konvertieren von %s: %u Verknüpfungen/Sonderdateien und %u Systemdateien kommen nicht ins Abbild (z. B. %.60s).",
               a.title_id, skip_special, skip_system, skip_eg);

  uint64_t size = 0;
  int rc;
  uint32_t wcrc = 0;                  /* CRC-32 of the payload as it was written */
  uint8_t  sha[32];                   /* SHA-256 of the finished file            */
  int      have_sha = 0;

  /* Reading the source and writing the result overlap only between two
     different drives (iopolicy.c); on one drive, or when that is not certain,
     they follow each other as before. The UFS2 writer reads inside its own
     loop and keeps that. */
  conv_read_fn rd   = a.folder ? exfat_read : file_read;
  void        *rctx = a.folder ? (void *)img : (void *)&fsrc;
  char         why_io[96] = "";
  if(strcmp(a.op, "ffpkg") &&
     ps5tm_io_parallel(a.source, a.base, why_io, sizeof(why_io))) {
    pf = ps5tm_prefetch_start(rd, rctx, IO_CHUNK, PREFETCH_BUFS);
    if(pf) { rd = ps5tm_prefetch_read; rctx = pf; }
  }
  if(why_io[0])
    PS5TM_INFO("game_convert_io", "Konvertieren von %s: %s%s.", a.title_id, why_io,
               strcmp(a.op, "ffpkg") && !pf ? " (kein Platz für den Lesepuffer, nacheinander)" : "");

  if(!strcmp(a.op, "exfat")) {
    uint8_t *buf = malloc(IO_CHUNK);
    rc = buf ? 0 : -1;
    if(!buf) snprintf(err, sizeof(err), "Kein Speicher.");
    uint64_t pos = 0;
    /* The quick check keeps a CRC-32 of some pieces while they go down: the first and the last few, and one about every
       "stride" bytes between (a few hundred altogether); afterwards only those are read back. */
    cv_sampler_t sm;
    cv_sampler_init(&sm, raw, IO_CHUNK);
    while(!rc) {
      if(__atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE)) {
        rc = -1;
        errno = ECANCELED;
        snprintf(err, sizeof(err), "Abgebrochen.");
        break;
      }
      ssize_t n = rd(rctx, buf, IO_CHUNK);
      if(n < 0) {
        snprintf(err, sizeof(err), "Lesefehler bei %s: %s", exfat_image_where(img),
                 ps5tm_io_strerror(errno));
        rc = -1;
        break;
      }
      if(n == 0) break;
      wcrc = libdeflate_crc32(wcrc, buf, (size_t)n);
      if(a.quick) cv_sampler_add(&sm, pos, (uint32_t)n, libdeflate_crc32(0, buf, (size_t)n));
      const uint8_t *p = buf;
      size_t left = (size_t)n;
      while(left) {
        ssize_t w = pwrite(out, p, left, (off_t)pos);
        if(w < 0 && errno == EINTR) continue;
        if(w <= 0) {
          snprintf(err, sizeof(err), "Schreibfehler: %s", ps5tm_io_strerror(errno ? errno : EIO));
          rc = -1;
          break;
        }
        p += w; left -= (size_t)w; pos += (uint64_t)w;
      }
      cv_progress(NULL, pos);
    }
    free(buf);
    if(!rc && (pos != raw || fsync(out) != 0)) {
      snprintf(err, sizeof(err), "Das Abbild ist unvollständig.");
      rc = -1;
    }
    size = pos;
    if(!rc) rc = stamp_check_after_write(&stamp, a.title_id, a.source, a.folder, err, sizeof(err));   /* before the read-back (audit F-40) */
    if(!rc && a.quick) {
      /* The quick level: the size of the file, then the pieces kept while writing, read back and compared. The image is not
         read through, so there is no SHA-256 and no checksum file. The last few pieces join the ones taken on the way. */
      cv_sampler_finish(&sm);
      struct stat fst;
      if(fstat(out, &fst) != 0 || (uint64_t)fst.st_size != size) {
        snprintf(err, sizeof(err), "Das Abbild ist unvollständig.");
        rc = -1;
      } else {
        ps5tm_drop_cache(out);
        rc = cv_check_samples(out, sm.smp, sm.nsmp, &g_cancel, err, sizeof(err));
      }
    } else if(!rc) {
      /* Read back from the drive: every byte, against the CRC-32 taken while
         it was written. */
      cv_check_begin(size);
      uint32_t rcrc = 0;
      ps5tm_drop_cache(out);
      rc = ps5tm_digest_fd(out, size, &rcrc, sha, &g_cancel, cv_check_progress, NULL,
                           err, sizeof(err));
      if(!rc && rcrc != wcrc) {
        snprintf(err, sizeof(err), "Die Datei auf dem Laufwerk weicht von dem ab, was "
                 "geschrieben wurde (Prüfsumme %08X statt %08X). Ist das Ziel defekt?",
                 (unsigned)rcrc, (unsigned)wcrc);
        rc = -1;
      }
      have_sha = !rc;
    }
  } else if(!strcmp(a.op, "ffpkg")) {
    ufs2_sums_t *usums = NULL;
    rc = cv_ufs2_write(&a, out, &g_cancel, cv_progress, &size, &usums, err, sizeof(err));
    if(!rc) rc = stamp_check_after_write(&stamp, a.title_id, a.source, a.folder, err, sizeof(err));   /* before the read-back (audit F-40) */
    if(!rc) {
      /* The blocks of this writer go down in no order, so the image as a whole
         has no CRC to compare. What it has is one per file, taken while the
         file was read: first the structure and every file's blocks are checked
         against those, then the whole file is read through once more for the
         checksum file's SHA-256. The work shown is the two reads together. */
      uint64_t data = ufs2_sums_bytes(usums);
      cv_check_begin(a.quick ? data : data + size);
      ps5tm_drop_cache(out);
      rc = ufs2_verify_tree(out, usums, &g_cancel, cv_check_progress, NULL, err, sizeof(err));
      if(!rc && !a.quick) {
        ps5tm_drop_cache(out);
        rc = ps5tm_digest_fd(out, size, NULL, sha, &g_cancel, cv_check_progress_after, &data,
                             err, sizeof(err));
      }
      /* The quick level stops after the first read (structure and every file's blocks): no second read for the SHA-256,
         so no checksum file. */
      have_sha = !rc && !a.quick;
    }
    ufs2_sums_free(usums);
  } else {
    pfsc_opts_t o = { DEFLATE_LEVEL, WORKERS, &g_cancel, cv_progress, NULL, &wcrc };
    char inner[48];
    snprintf(inner, sizeof(inner), "%s", a.inner);
    rc = pfs_write_single(out, inner, raw, rd, rctx, &o, &size, err, sizeof(err));
    if(!rc) rc = stamp_check_after_write(&stamp, a.title_id, a.source, a.folder, err, sizeof(err));   /* before the read-back (audit F-40) */
    if(!rc) {
      cv_check_begin(size);
      /* quick: structure and a sample of the blocks, the image is not read through (no payload CRC, no SHA-256) */
      pfsc_check_t c = { wcrc, &g_cancel, cv_check_progress, NULL, 0, a.quick };
      rc = pfs_verify_full(out, &c, a.quick ? NULL : sha, err, sizeof(err));
      have_sha = !rc && !a.quick;
    }
  }
  /* The reading-ahead thread stops before what it reads from is freed. */
  ps5tm_prefetch_stop(pf);
  pf = NULL;
  /* A cancel that came during a step that cannot be interrupted (the last
     sync, the renaming) is honoured here, before the result is put in place:
     the person was told the conversion is being cancelled. */
  int stop = __atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE);
  if(!rc && stop) {
    rc = -1;
    snprintf(err, sizeof(err), "Abgebrochen.");
  }
  int cancelled = rc && stop;
  close(out);
  out = -1;

  if(!rc) {                                     /* the last step: the source is looked at once more, then the result gets its name */
    pthread_mutex_lock(&g_lock);
    g_job.t_rename_ms = ps5tm_mono_ms();
    pthread_mutex_unlock(&g_lock);
    int sv = stamp_verify(&stamp, a.source, a.folder, err, sizeof(err));
    if(sv == -2) {
      rc = -1;
      cancelled = 1;
      snprintf(err, sizeof(err), "Abgebrochen.");
    } else if(sv != 0) {
      PS5TM_WARN("game_convert_source_changed", "Konvertieren von %s: %s", a.title_id, err);
      rc = -1;
    } else if(__atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE)) {   /* a cancel in the last moment: honoured before the result gets its name */
      rc = -1;
      cancelled = 1;
      snprintf(err, sizeof(err), "Abgebrochen.");
    }
  }
  if(!rc) {
    struct stat st;
    if(lstat(a.target, &st) == 0) {             /* appeared meanwhile */
      snprintf(err, sizeof(err), "Am Ziel gibt es %s schon.", a.target);
      rc = -1;
    } else if(link(part, a.target) == 0) {      /* a link fails when the target exists: nothing that appeared in the gap is replaced */
      unlink(part);
    } else if(errno == EEXIST) {
      snprintf(err, sizeof(err), "Am Ziel gibt es %s schon.", a.target);
      rc = -1;
    } else if(rename(part, a.target) != 0) {    /* a file system without links (exFAT): the check above has to do */
      snprintf(err, sizeof(err), "Umbenennen gescheitert: %s", ps5tm_io_strerror(errno));
      rc = -1;
    }
  }
  if(rc) {
    unlink(part);                               /* ours, created with O_EXCL */
    if(cancelled) {
      cv_state(CV_CANCELLED);
      PS5TM_INFO("game_convert_cancelled", "Konvertieren von %s abgebrochen.", a.title_id);
    } else {
      cv_fail("%s", err[0] ? err : "Das Konvertieren ist gescheitert.");
      PS5TM_WARN("game_convert_failed", "Konvertieren von %s gescheitert: %s",
                 a.title_id, err);
    }
    goto cleanup;
  }

  ps5tm_sync_dir_of(a.target);                  /* its name too, before anything is done with the original (origafter.c) */

  /* The checksum file, next to the result. The result is in place and checked
     by now; a failure to write this file does not undo it, and is only said. */
  char sums_path[PATH_MAX + 16], sums_err[400] = "";
  int  sums_ok = 0;
  if(have_sha && snprintf(sums_path, sizeof(sums_path), "%s" PS5TM_SUMS_EXT, a.target)
                 < (int)sizeof(sums_path)) {
    ps5tm_sums_t *sm = ps5tm_sums_open(sums_path, sums_err, sizeof(sums_err));
    if(sm) {
      const char *name = strrchr(a.target, '/');
      name = name ? name + 1 : a.target;
      if(ps5tm_sums_add(sm, sha, name) == 0) {
        sums_ok = ps5tm_sums_close(sm, sums_err, sizeof(sums_err)) == 0;
      } else {
        ps5tm_sums_abort(sm);
        snprintf(sums_err, sizeof(sums_err), "Schreibfehler.");
      }
    }
  }
  if(have_sha && !sums_ok)
    PS5TM_WARN("game_convert_sums_failed", "Prüfsummen-Datei zu %s nicht geschrieben: %s",
               a.target, sums_err[0] ? sums_err : "Pfad zu lang.");

  pthread_mutex_lock(&g_lock);
  g_job.output_bytes = size;
  if(sums_ok) snprintf(g_job.sums, sizeof(g_job.sums), "%s", sums_path);
  else if(a.quick) {                  /* the quick level reads no SHA-256, so there is no checksum file; said once */
    size_t nl = strlen(g_job.note);
    snprintf(g_job.note + nl, sizeof(g_job.note) - nl, "%s%s", nl ? " · " : "",
             strcmp(a.op, "ffpkg") ? "Schnell geprüft: Aufbau und Stichprobe, daher keine Prüfsummen-Datei."
                                   : "Schnell geprüft: Aufbau und alle Dateien in einem Durchgang, daher keine Prüfsummen-Datei.");
  } else if(have_sha) {
    size_t nl = strlen(g_job.note);
    snprintf(g_job.note + nl, sizeof(g_job.note) - nl, "%sDie Prüfsummen-Datei ließ sich nicht "
             "schreiben. Das Ergebnis selbst ist geprüft und in Ordnung.", nl ? " · " : "");
  }
  uint64_t secs = (ps5tm_mono_ms() - g_job.started_ms) / 1000;
  pthread_mutex_unlock(&g_lock);
  cv_state(CV_DONE);
  ps5tm_smp_forget();
  ps5tm_library_forget();
  int idle = pfs_workers_idle();
  PS5TM_INFO("game_convert_done", "%s nach %s konvertiert und geprüft: %llu MB aus %llu MB in "
             "%llu s (%llu MB/s)%s%s.", a.title_id, a.target, (unsigned long long)(size >> 20),
             (unsigned long long)(raw >> 20), (unsigned long long)secs,
             (unsigned long long)(secs ? (raw >> 20) / secs : 0),
             strcmp(a.op, "ffpfsc") ? ""
             : idle == 1 ? ", Rechen-Threads in der Leerlaufklasse"
             : idle == 0 ? ", Leerlaufklasse abgelehnt — normale Priorität" : "",
             sums_ok ? ", Prüfsummen-Datei angelegt" : "");

cleanup:
  stamp_free(&stamp);
  ps5tm_prefetch_stop(pf);
  if(out >= 0) { close(out); unlink(part); }
  if(fsrc.fd >= 0) close(fsrc.fd);
  exfat_image_free(img);
  if(sign_dir[0]) ps5tm_fsign_rmtree(sign_dir);
  return NULL;
}


/* ------------------------------------------------------- compression and streaming games (21.10.2026) */

/* A compressed image (ffpfsc) is unpacked by the console again and again while the game reads. Games with a great deal of data
   or with texture streaming can stutter then. Nothing here can know a game's engine; it looks for what such games have in
   common and the page asks before it packs one: a lot of data altogether, big streaming containers (Unreal's .ucas/.utoc/.pak,
   Anvil's .forge, id Tech's .streamdb/.resources, Frostbite's .cas, Rockstar's .rpf) or a folder named for streaming. */
#define STREAM_DATA_MIN     (40ull << 30)
#define STREAM_CONTAINER_MIN (4ull << 30)
#define STREAM_DIR_MIN      (2ull << 30)
#define STREAM_MAX_ENTRIES  3000000u

typedef struct {
  uint64_t data, container, sdir;
  char     exts[4][10];
  int      n_exts;
  char     dir_name[64];
  unsigned entries;
  unsigned max_name, max_path;          /* the longest file name and the longest path inside the source, in bytes */
} stream_scan_t;

static void
stream_note(stream_scan_t *x, const char *path, uint64_t size) {
  x->data += size;
  const char *sl = strrchr(path, '/');
  const char *name = sl ? sl + 1 : path;
  if(strlen(name) > x->max_name) x->max_name = (unsigned)strlen(name);
  if(strlen(path) > x->max_path) x->max_path = (unsigned)strlen(path);
  const char *dot = strrchr(name, '.');
  static const char *const cont[] = { ".ucas", ".utoc", ".pak", ".forge", ".streamdb", ".resources", ".cas", ".rpf", NULL };
  if(dot) {
    for(int i = 0; cont[i]; i++) {
      if(strcasecmp(dot, cont[i]) != 0) continue;
      x->container += size;
      int have = 0;
      for(int k = 0; k < x->n_exts; k++) if(!strcasecmp(x->exts[k], cont[i])) have = 1;
      if(!have && x->n_exts < 4) snprintf(x->exts[x->n_exts++], sizeof x->exts[0], "%s", cont[i]);
      break;
    }
  }
  /* a folder whose name says streaming: StreamingAssets, Streaming, streamed ... */
  for(const char *c = path; *c;) {
    while(*c == '/') c++;
    const char *e = strchr(c, '/');
    if(!e) break;                                       /* the last part is the file */
    if(!strncasecmp(c, "stream", 6)) {
      x->sdir += size;
      if(!x->dir_name[0]) snprintf(x->dir_name, sizeof x->dir_name, "%.*s", (int)(e - c), c);
      break;
    }
    c = e;
  }
}

static void
stream_walk_dir(stream_scan_t *x, const char *dir, const char *rel, int depth) {
  if(depth > 24) return;
  DIR *d = opendir(dir);
  if(!d) return;
  struct dirent *e;
  while((e = readdir(d)) && x->entries < STREAM_MAX_ENTRIES) {
    if(e->d_name[0] == '.' && (!e->d_name[1] || (e->d_name[1] == '.' && !e->d_name[2]))) continue;
    char full[PATH_MAX], r[PATH_MAX];
    struct stat st;
    if(snprintf(full, sizeof full, "%s/%s", dir, e->d_name) >= (int)sizeof full) continue;
    if(snprintf(r, sizeof r, "%s/%s", rel, e->d_name) >= (int)sizeof r) continue;
    if(lstat(full, &st) != 0) continue;
    x->entries++;
    if(S_ISDIR(st.st_mode)) stream_walk_dir(x, full, r, depth + 1);
    else if(S_ISREG(st.st_mode)) stream_note(x, r, (uint64_t)st.st_size);
  }
  closedir(d);
}

static int
stream_img_cb(const imgr_entry_t *e, void *ctx) {
  stream_scan_t *x = ctx;
  if(!e->is_dir) stream_note(x, e->path, e->size);
  return ++x->entries >= STREAM_MAX_ENTRIES;
}

typedef struct { const char *source; int folder; stream_scan_t res; } stream_job_t;

/* On a thread of its own with a large stack: an image goes through imgread.c, whose readers do not fit a connection thread's. */
static void *
stream_thread(void *arg) {
  stream_job_t *j = arg;
  if(j->folder) stream_walk_dir(&j->res, j->source, "", 0);
  else {
    char err[160];
    imgr_t *r = imgr_open(j->source, err, sizeof err);
    if(r) { imgr_walk(r, stream_img_cb, &j->res); imgr_close(r); }
  }
  return NULL;
}

/* {risky, data_bytes, big_data, container_bytes, containers:[".pak"...], stream_dir, stream_dir_bytes}; never fails: when the
   source cannot be read the answer is "not risky" (the page then does not ask). */
static cJSON *
stream_risk_json(const char *source, int folder, uint64_t raw_bytes) {
  stream_job_t *j = calloc(1, sizeof *j);
  cJSON *o = cJSON_CreateObject();
  if(!j) return o;
  j->source = source;
  j->folder = folder;
  pthread_t th;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setstacksize(&at, 1u << 20);
  if(pthread_create(&th, &at, stream_thread, j) == 0) pthread_join(th, NULL);
  pthread_attr_destroy(&at);
  stream_scan_t *x = &j->res;
  uint64_t data = x->data ? x->data : raw_bytes;
  int big = data >= STREAM_DATA_MIN, cont = x->container >= STREAM_CONTAINER_MIN, sdir = x->sdir >= STREAM_DIR_MIN;
  cJSON_AddBoolToObject(o, "risky", big || cont || sdir);
  cJSON_AddNumberToObject(o, "data_bytes", (double)data);
  cJSON_AddBoolToObject(o, "big_data", big);
  cJSON_AddNumberToObject(o, "container_bytes", cont ? (double)x->container : 0);
  cJSON *ex = cJSON_AddArrayToObject(o, "containers");
  if(cont) for(int k = 0; k < x->n_exts; k++) cJSON_AddItemToArray(ex, cJSON_CreateString(x->exts[k]));
  cJSON_AddStringToObject(o, "stream_dir", sdir ? x->dir_name : "");
  cJSON_AddNumberToObject(o, "stream_dir_bytes", sdir ? (double)x->sdir : 0);
  cJSON_AddNumberToObject(o, "max_name", x->max_name);
  cJSON_AddNumberToObject(o, "max_path", x->max_path);
  free(j);
  return o;
}

/* AMPR packs in a game (zstd: ampr_zstd.index, LZ4: ampr_assets.index; 17.11.2026). Kraken Mount refuses a package whose folder holds one of them
   ("a pkg made from an ampr-packed folder is refused", its cache.rs): the debug FPKG made from such a game would end as "Fehlgeschlagen" in its
   list. So the plan says so before the format is chosen, the check and the start refuse with the same words. 0 none, 1 LZ4, 2 zstd, -1 the
   source could not be looked into (a drive that hangs is not "no packs", audit 17.11.2026). */
typedef struct { const char *source; int packs; } packs_job_t;

static int
packs_names_cb(const char *name, int is_dir, void *ctx) {
  int *found = ctx;
  if(is_dir) return 0;
  if(!strcasecmp(name, "ampr_zstd.index")) *found |= 2;
  else if(!strcasecmp(name, "ampr_assets.index")) *found |= 1;
  return 0;
}

static void *
packs_thread(void *arg) {
  packs_job_t *j = arg;
  j->packs = -1;
  imgr_t *r = imgr_open(j->source, NULL, 0);
  if(r) {
    int found = 0;
    if(imgr_list(r, "/", packs_names_cb, &found) == 0) j->packs = found;      /* the listing of the root: a failed read is not "no packs" */
    imgr_close(r);
  }
  return NULL;
}

/* The AMPR packs a game holds: bit 1 = LZ4 (ampr_assets.index), bit 2 = zstd (ampr_zstd.index); 0 none, -1 when it could not be looked at. */
static int
source_packs(const char *source, int folder) {
  if(folder) {
    static const struct { const char *name; int packs; } idx[] = { { "ampr_zstd.index", 2 }, { "ampr_assets.index", 1 } };
    int found = 0;
    for(unsigned i = 0; i < sizeof(idx) / sizeof(idx[0]); i++) {
      char p[300];
      struct stat st;
      if(snprintf(p, sizeof(p), "%s/%s", source, idx[i].name) >= (int)sizeof(p)) return -1;
      if(stat(p, &st) == 0) found |= idx[i].packs;
      else if(errno != ENOENT) return -1;              /* not "there is none": it could not be looked at */
    }
    return found;
  }
  packs_job_t j = { source, -1 };                      /* an image goes through imgread.c: on a thread of its own with a large stack, like the walk above */
  pthread_t th;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setstacksize(&at, 1u << 20);
  int rc = pthread_create(&th, &at, packs_thread, &j);
  if(rc == 0) pthread_join(th, NULL);
  pthread_attr_destroy(&at);
  return rc == 0 ? j.packs : -1;
}

/* The pictures of the home screen (22.11.2026, wish of the user after reading fpkg-cli 0.6.8): a dump can carry a damaged icon0/pic0/pic1/pic2.png
   (pngcheck.h). The app takes the files over as they are, so the check before the start names such a picture, with a .dds of the same name when one
   lies beside it. Only a warning: what the console does with a damaged picture is not known. A picture that is not there is not named. */
#define ART_N 4
static const char *const k_art[ART_N] = { "icon0", "pic0", "pic1", "pic2" };
typedef struct {
  int           n;                              /* damaged pictures found */
  char          name[ART_N][8];                 /* "pic2" */
  unsigned char dds[ART_N];                     /* sce_sys/<name>.dds is there (and not empty) */
} art_bad_t;

static long
art_fd_read(void *ctx, uint64_t off, void *buf, size_t n) {
  ssize_t r = pread(*(int *)ctx, buf, n, (off_t)off);
  return r < 0 ? -1 : (long)r;
}

/* A picture inside an image is read through a window of ART_WINDOW bytes (pngcheck_window_t): every imgr_pread looks the path up again
   (and, in a .ffpfsc, unpacks those blocks again), and pngcheck reads chunk by chunk, so a picture of a million empty chunks would
   otherwise cost millions of look-ups and hold the plan for hours (review of 22.11.2026). With the window it is one look-up per MiB. */
#define ART_WINDOW (1u << 20)
typedef struct { imgr_t *r; const char *path; } art_img_t;

static long
art_img_read(void *ctx, uint64_t off, void *buf, size_t n) {
  const art_img_t *a = ctx;
  return imgr_pread(a->r, a->path, off, buf, n);
}

/* A folder: the files under sce_sys/ as they lie. */
static void
art_check_folder(const char *source, art_bad_t *out) {
  for(int i = 0; i < ART_N; i++) {
    char p[400];
    struct stat st;
    if(snprintf(p, sizeof(p), "%s/sce_sys/%s.png", source, k_art[i]) >= (int)sizeof(p)) continue;
    /* a regular file only, as the file manager reads one: no link followed, and a FIFO of that name must not hold the plan */
    if(lstat(p, &st) != 0 || !S_ISREG(st.st_mode)) continue;   /* not there (or not a plain file): nothing to say */
    int fd = open(p, O_RDONLY | O_NONBLOCK | O_NOFOLLOW);
    if(fd < 0) continue;
    const int bad = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && ps5tm_pngcheck(art_fd_read, &fd) == 1;
    close(fd);
    if(!bad) continue;
    snprintf(out->name[out->n], sizeof(out->name[out->n]), "%s", k_art[i]);
    snprintf(p, sizeof(p), "%s/sce_sys/%s.dds", source, k_art[i]);
    out->dds[out->n] = stat(p, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
    out->n++;
  }
}

typedef struct { const char *source; art_bad_t *out; } art_job_t;

static void *
art_thread(void *arg) {
  art_job_t *j = arg;
  imgr_t *r = imgr_open(j->source, NULL, 0);
  if(!r) return NULL;
  uint8_t *window = malloc(ART_WINDOW);
  for(int i = 0; i < ART_N; i++) {
    char png[32], dds[32];
    uint8_t b;
    snprintf(png, sizeof(png), "/sce_sys/%s.png", k_art[i]);
    snprintf(dds, sizeof(dds), "/sce_sys/%s.dds", k_art[i]);
    if(imgr_pread(r, png, 0, &b, 1) < 0) continue;     /* not there */
    art_img_t a = { r, png };
    pngcheck_window_t w = { art_img_read, &a, window, ART_WINDOW, 0, 0, 0 };
    if((window ? ps5tm_pngcheck(pngcheck_window_read, &w) : ps5tm_pngcheck(art_img_read, &a)) != 1) continue;   /* no memory for the window: read as asked */
    art_bad_t *o = j->out;
    snprintf(o->name[o->n], sizeof(o->name[o->n]), "%s", k_art[i]);
    o->dds[o->n] = imgr_pread(r, dds, 0, &b, 1) > 0;
    o->n++;
  }
  free(window);
  imgr_close(r);
  return NULL;
}

/* The damaged pictures of a game, into *out (cleared first). A source that cannot be read gives none: the check names only what it saw. */
static void
source_art(const char *source, int folder, art_bad_t *out) {
  memset(out, 0, sizeof(*out));
  if(folder) { art_check_folder(source, out); return; }
  art_job_t j = { source, out };                       /* an image goes through imgread.c: on a thread of its own with a large stack, like the packs above */
  pthread_t th;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setstacksize(&at, 1u << 20);
  if(pthread_create(&th, &at, art_thread, &j) == 0) pthread_join(th, NULL);
  pthread_attr_destroy(&at);
}

/* The reason a game cannot become a FPKG because of its packs; "" for none. Kraken Mount takes no package with AMPR packs in it, so Dump Forge decodes a
   game's packs before it writes the package (ps5tm_dumpforge_job_start, unpack): that is not a reason, only a note (fpkg_unpack_*). What stays: packs
   that could not be looked at, and a game with both kinds (Dump Forge takes one kind of unpacking at a time). */
static void
fpkg_packs_why(int packs, char *out, size_t n) {
  if(packs < 0)
    snprintf(out, n, "Ob das Spiel AMPR-Packs enthält, ließ sich nicht prüfen (die Quelle ist gerade nicht lesbar). Bitte später noch einmal versuchen.");
  else if(packs == 3)
    snprintf(out, n, "Es enthält zstd- und LZ4-Packs, und Dump Forge löst beim Umwandeln nur eine Art auf. "
                     "Erst eine Art entpacken (Knopf bei den Asset-Packs des Spiels), dann konvertieren.");
  else if(n) out[0] = 0;
}

static const char *
unpack_kind_name(int unpack) {
  return unpack == 2 ? "zstd" : "LZ4";
}

/* Why a game cannot be packed while it is converted into an image (19.11.2026); "" for none. A game that lies in packs already is not packed a second
   time (Dump Forge writes it as it is, and "pack" would be a second round); it has to be unpacked first, a button of the game's asset packs. */
static void
pack_source_why(int packs, char *out, size_t n) {
  if(packs < 0)
    snprintf(out, n, "Ob das Spiel AMPR-Packs enthält, ließ sich nicht prüfen (die Quelle ist gerade nicht lesbar). Bitte später noch einmal versuchen.");
  else if(packs == 1)
    snprintf(out, n, "Das Spiel liegt schon in LZ4-Packs. Erst entpacken (Knopf bei den Asset-Packs des Spiels), dann konvertieren.");
  else if(packs == 2)
    snprintf(out, n, "Das Spiel liegt schon in zstd-Packs. Erst entpacken (Knopf bei den Asset-Packs des Spiels), dann konvertieren.");
  else if(packs == 3)
    snprintf(out, n, "Das Spiel liegt schon in zstd- und LZ4-Packs. Erst entpacken (Knopf bei den Asset-Packs des Spiels), dann konvertieren.");
  else if(n) out[0] = 0;
}

/* What the game takes once its packs are decoded (the folder's image size without the packs' own bytes, plus the files inside them); 0 when it is not
   known (an image: its packs lie inside it, out of reach here). Only an estimate to warn in time; Dump Forge checks the room itself too. */
static uint64_t
unpacked_size(const char *source, int folder, int unpack, uint64_t raw) {
  if(!folder) return 0;
  if(unpack == 1) {                                    /* lzp_info reads the whole manifest and holds it twice over: not for a big one on the thread of a page request */
    char ix[300];
    struct stat st;
    if(snprintf(ix, sizeof(ix), "%s/ampr_assets.index", source) >= (int)sizeof(ix) || stat(ix, &st) != 0 || st.st_size > (off_t)(16u << 20)) return 0;
  }
  lzp_info_t inf;
  if(!(unpack == 2 ? zsp_info(source, &inf, NULL) : lzp_info(source, &inf)) || inf.logical_bytes == 0) return 0;
  const uint64_t rest = raw > inf.stored_bytes ? raw - inf.stored_bytes : 0;
  return rest + inf.logical_bytes;
}

/* ---------------------------------------------------------- DLC as packages of their own (30.11.2026) */

/* Dump Forge 0.6.1 builds a debug package of its own for a DLC the game's dlc_emu.ini lists ([PSAC] with its data folder, [PSAL] a licence
   alone): "dlc" of /api/start_job, a job of its own after the game's package (it builds only the DLC then, into the folder "output", as
   <content id>.pkg, one that is already there is kept). Kraken Mount needs none of them (the DLC are in the game's package and dlc_emu
   answers for them); they are for installing game and DLC on the console. A game in AMPR packs gets none: Dump Forge cannot decode packs
   in that job and would build a licence alone where the data lies in the packs. */
#define DLC_WALK_MAX 200000u                    /* entries looked at when the bytes of a DLC folder are counted */
typedef struct { ps5tm_dlc_t e; int data; uint64_t bytes; int icon; } cv_dlc_t;   /* icon: the game has sce_sys/icon0.png or .dds */

static int
dlc_ini_cb(const char *name, int is_dir, void *ctx) {
  if(is_dir || strcasecmp(name, "dlc_emu.ini") != 0) return 0;
  snprintf((char *)ctx, 64, "%s", name);
  return 1;
}

/* The bytes of the files under top (links not followed, at most DLC_WALK_MAX entries); *files counts them. A list of folders on the
   heap, not recursion: this runs on the thread of a page request. */
static uint64_t
dlc_walk(const char *top, unsigned *files, int first_only) {
  size_t cap = 32, n = 0, at = 0;
  unsigned budget = DLC_WALK_MAX;
  char **q = malloc(cap * sizeof(*q));
  char *p = malloc(PATH_MAX);
  uint64_t sum = 0;
  if(!q || !p) { free(q); free(p); return 0; }
  q[n++] = strdup(top);
  while(at < n && budget) {
    const char *dir = q[at++];
    DIR *d = dir ? opendir(dir) : NULL;
    if(!d) continue;
    struct dirent *de;
    while(budget && (de = readdir(d)) != NULL) {
      if(!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
      budget--;
      if(snprintf(p, PATH_MAX, "%s/%s", dir, de->d_name) >= PATH_MAX) continue;
      struct stat st;
      if(lstat(p, &st) != 0) continue;
      if(S_ISREG(st.st_mode)) {
        sum += (uint64_t)st.st_size;
        (*files)++;
        if(first_only) budget = 0;                       /* whether there is a file at all: the first one says it */
      }
      else if(S_ISDIR(st.st_mode)) {
        if(n == cap) {
          char **g = realloc(q, cap * 2 * sizeof(*q));
          if(!g) continue;
          q = g;
          cap *= 2;
        }
        q[n++] = strdup(p);
      }
    }
    closedir(d);
  }
  for(size_t i = 0; i < n; i++) free(q[i]);
  free(q);
  free(p);
  return sum;
}

/* The bytes of the DLC data folders in an image: one walk over its tree (at most DLC_IMG_WALK_MAX entries, past that the sums are what
   was seen). */
#define DLC_IMG_WALK_MAX 2000000u
typedef struct { int n, first_only; const char *folder[PS5TM_DLC_MAX]; uint64_t bytes[PS5TM_DLC_MAX]; unsigned files[PS5TM_DLC_MAX]; unsigned seen; } dlc_img_t;

static int
dlc_img_cb(const imgr_entry_t *e, void *ctx) {
  dlc_img_t *x = ctx;
  if(++x->seen >= DLC_IMG_WALK_MAX) return 1;
  if(e->is_dir || e->path[0] != '/') return 0;
  for(int i = 0; i < x->n; i++) {
    const size_t fl = x->folder[i] ? strlen(x->folder[i]) : 0;   /* with regard to case, as Dump Forge's data_folder (review 30.11.2026) */
    if(fl && !strncmp(e->path + 1, x->folder[i], fl) && e->path[1 + fl] == '/') { x->bytes[i] += e->size; x->files[i]++; }
  }
  if(x->first_only) {                                  /* every folder asked for has a file: enough */
    for(int i = 0; i < x->n; i++) if(x->folder[i] && !x->files[i]) return 0;
    return 1;
  }
  return 0;
}

/* Whether folder (parts separated by "/") lies under top with the exact case of every part: exFAT finds "dlc1" for "DLC1", Dump Forge's list
   of the game's files does not (review 30.11.2026). */
static int
exact_case_dir(const char *top, const char *folder) {
  char cur[PATH_MAX], part[256];
  snprintf(cur, sizeof(cur), "%s", top);
  for(const char *f = folder; *f; ) {
    const char *slash = strchr(f, '/');
    const size_t n = slash ? (size_t)(slash - f) : strlen(f);
    if(!n || n >= sizeof(part)) return 0;
    memcpy(part, f, n);
    part[n] = 0;
    DIR *d = opendir(cur);
    if(!d) return 0;
    int found = 0;
    struct dirent *de;
    while(!found && (de = readdir(d)) != NULL) found = !strcmp(de->d_name, part);
    closedir(d);
    if(!found) return 0;
    const size_t l = strlen(cur);
    if(snprintf(cur + l, sizeof(cur) - l, "/%s", part) >= (int)(sizeof(cur) - l)) return 0;
    f = slash ? slash + 1 : f + n;
  }
  return 1;
}

/* The DLC of the game's dlc_emu.ini (its name in any case, at most PS5TM_DLC_INI_MAX bytes; a folder or an image), at most max. look: whether a
   [PSAC] entry's data folder holds files, with their bytes; 0 = the list only. Returns how many. Runs on dlc_list's thread. */
static int
dlc_list_run(const char *source, int folder, cv_dlc_t *out, int max, int look) {
  char *text = malloc(PS5TM_DLC_INI_MAX + 1);
  ps5tm_dlc_t *e = malloc(sizeof(*e) * PS5TM_DLC_MAX);
  long len = -1;
  imgr_t *r = NULL;
  if(!text || !e) { free(text); free(e); return 0; }
  if(folder) {
    char name[64] = "", path[PATH_MAX];
    DIR *d = opendir(source);
    if(d) {
      struct dirent *de;
      while((de = readdir(d)) != NULL)
        if(!strcasecmp(de->d_name, "dlc_emu.ini")) { snprintf(name, sizeof(name), "%s", de->d_name); break; }
      closedir(d);
    }
    if(name[0] && snprintf(path, sizeof(path), "%s/%s", source, name) < (int)sizeof(path)) {
      int fd = open(path, O_RDONLY | O_NOFOLLOW);
      struct stat st;
      if(fd >= 0 && fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size <= PS5TM_DLC_INI_MAX) {
        size_t got = 0;
        ssize_t k;
        while(got < (size_t)st.st_size && (k = read(fd, text + got, (size_t)st.st_size - got)) > 0) got += (size_t)k;
        len = (long)got;
      }
      if(fd >= 0) close(fd);
    }
  } else if((r = imgr_open(source, NULL, 0)) != NULL) {
    char name[64] = "";
    imgr_list(r, "/", dlc_ini_cb, name);
    if(name[0]) {
      char path[80];
      snprintf(path, sizeof(path), "/%s", name);
      long got = 0, k;
      while(got <= PS5TM_DLC_INI_MAX && (k = imgr_pread(r, path, (uint64_t)got, text + got, (size_t)(PS5TM_DLC_INI_MAX + 1 - got))) > 0) got += k;
      if(got <= PS5TM_DLC_INI_MAX) len = got;            /* a bigger one is no list of DLC (Dump Forge ignores it too) */
    }
  }
  const int n = len > 0 ? ps5tm_dlc_parse(text, (size_t)len, e, max < PS5TM_DLC_MAX ? max : PS5TM_DLC_MAX) : 0;
  /* Whether the game has an icon of its own: Dump Forge 0.6.1 packs it into a package that is a licence alone, and refuses that package in its
     own verification ("unexpected: sce_sys/icon0.png"; live test on the Slim, 30.11.2026) */
  int icon = 0;
  if(n > 0 && folder) {
    static const char *const k_icon[] = { "sce_sys/icon0.png", "sce_sys/icon0.dds" };
    for(int k = 0; k < 2 && !icon; k++) {
      char ip[PATH_MAX];
      struct stat ist;
      icon = snprintf(ip, sizeof(ip), "%s/%s", source, k_icon[k]) < (int)sizeof(ip) && stat(ip, &ist) == 0 && S_ISREG(ist.st_mode);
    }
  } else if(n > 0 && r) {
    char b;
    icon = imgr_pread(r, "/sce_sys/icon0.png", 0, &b, 1) > 0 || imgr_pread(r, "/sce_sys/icon0.dds", 0, &b, 1) > 0;
  }
  for(int i = 0; i < n; i++) {
    out[i].e = e[i];
    out[i].data = 0;
    out[i].bytes = 0;
    out[i].icon = icon;
    if(!look || !e[i].folder[0]) continue;
    if(folder) {
      char p[PATH_MAX];
      unsigned files = 0;
      if(snprintf(p, sizeof(p), "%s/%s", source, e[i].folder) >= (int)sizeof(p)) continue;
      if(!exact_case_dir(source, e[i].folder)) continue;      /* another case: Dump Forge sees no data there */
      out[i].bytes = dlc_walk(p, &files, look == 2);
      out[i].data = files > 0;
    }
  }
  /* an image: one walk for all data folders, whether a file lies under each and how many bytes (audit 30.11.2026: the room check counted
     1 MiB for each, however big the DLC; review: an empty subfolder counted as data, Dump Forge then built a licence alone) */
  int any_folder = 0;
  for(int i = 0; i < n; i++) any_folder |= look && e[i].folder[0];
  dlc_img_t *x = r && any_folder ? calloc(1, sizeof(*x)) : NULL;
  if(x) {
    x->n = n;
    x->first_only = look == 2;
    for(int i = 0; i < n; i++) x->folder[i] = e[i].folder[0] ? e[i].folder : NULL;
    imgr_walk2(r, dlc_img_cb, x, NULL);
    for(int i = 0; i < n; i++) {
      out[i].data = x->files[i] > 0;
      out[i].bytes = x->bytes[i];
    }
    free(x);
  }
  if(r) imgr_close(r);
  free(text);
  free(e);
  return n;
}

/* Which DLC without data the Dump Forge in use does not build well from the game, so that the helper folder is used (dlc_helper_make), asked once per list:
   1 = up to 0.6.1, those of a game with an icon; 2 = 0.7.4, all of them (a licence key without data gives a package the console refuses); 0 = none.
   One that does not answer now: 2, the helper folder works with every version. A new version: look whether quer3q/ps5-dump-forge#142 is fixed in it. */
static int
dlc_df_way(void) {
  const int old = ps5tm_dumpforge_older_than("0.6.2", 1, NULL, 0);
  if(old) return old > 0 ? 1 : 2;
  return !ps5tm_dumpforge_older_than("0.7.4", 1, NULL, 0) && ps5tm_dumpforge_older_than("0.7.5", 1, NULL, 0) ? 2 : 0;
}

static int
dlc_needs_helper(const cv_dlc_t *d, int way) {
  return !d->data && (way == 2 || (way == 1 && d->icon));
}

typedef struct { const char *source; int folder; cv_dlc_t *out; int max, look, n; } dlc_job_t;

static void *
dlc_thread(void *arg) {
  dlc_job_t *j = arg;
  j->n = dlc_list_run(j->source, j->folder, j->out, j->max, j->look);
  return NULL;
}

/* dlc_list_run on a thread of its own with a large stack: an image goes through imgread.c, whose readers do not fit a connection
   thread's 512 KiB (as source_art and the packs above; audit 30.11.2026). 0 when the thread cannot be made. */
static int
dlc_list(const char *source, int folder, cv_dlc_t *out, int max, int look) {
  dlc_job_t j = { source, folder, out, max, look, 0 };
  pthread_t th;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setstacksize(&at, 1u << 20);
  if(pthread_create(&th, &at, dlc_thread, &j) == 0) pthread_join(th, NULL);
  pthread_attr_destroy(&at);
  return j.n;
}

/* --------------------------------------------------------------- interface */

/* What the last plan worked out (the walk over the source is the costly part): the check before the start (ps5tm_gameconvert_check) and
   the queue use it instead of walking again. It is for one title at a time and goes stale after PLAN_KEEP_MS. */
#define PLAN_KEEP_MS (30ull * 60 * 1000)
typedef struct {
  int      valid;
  char     title_id[12], name[128], source[256], version[40];
  int      folder, ps4;
  uint64_t raw, ffpkg_bytes, files;
  uint64_t payload;                             /* the bytes of the game's files (0 = not known): what Dump Forge counts of a game it packs */
  char     ffpkg_why[700];
  char     fpkg_why[400];                       /* why no debug FPKG (packs that cannot be looked at, both kinds), "" when there can be one */
  int      ps4_update;                          /* fpkg_why is the one of a PS4 source marked as an update: the person's word "whole game" lifts it */
  char     pack_why[400];                       /* why the game cannot be packed while it is written into an image (a PS4 game, packs already, unreadable), "" when it can */
  int      unpack;                              /* a debug FPKG of this game decodes its packs first: 1 LZ4, 2 zstd, else 0 */
  uint64_t unpack_bytes;                        /* ... and then takes this much (0 = not known) */
  char     exfat_why[400];                      /* why no exFAT image (and so no .exfat / .ffpfsc) of this folder, "" when there is one */
  unsigned skip_special, skip_system;           /* entries the images leave out on purpose; skip_eg: the first of them */
  char     skip_eg[96];
  unsigned max_name, max_path;
  art_bad_t art;                                /* damaged pictures under sce_sys/ (only a warning in the check) */
  int      ndlc;                                /* the DLC that can get a package of their own (format FPKG), with the bytes of their data */
  char     dlc_id[PS5TM_DLC_MAX][PS5TM_DLC_ID_LEN + 1];
  uint64_t dlc_bytes[PS5TM_DLC_MAX];
  unsigned char dlc_blocked[PS5TM_DLC_MAX];     /* one that goes through the helper folder (dlc_needs_helper) */
  uint64_t at_ms;
} plan_cache_t;
static pthread_mutex_t g_pc_lock = PTHREAD_MUTEX_INITIALIZER;
#define PLAN_SLOTS 4
static pthread_mutex_t g_plan_run_lock = PTHREAD_MUTEX_INITIALIZER;   /* one walk over a game for the check at a time */
static plan_cache_t    g_pc[PLAN_SLOTS];             /* the last few titles: two windows or the queue asking about two games do not push each other out */

static void
game_version(const char *title_id, char *out, size_t n) {
  ps5tm_libdel_t d;
  out[0] = 0;
  if(ps5tm_library_delete_info(title_id, &d) == 0) snprintf(out, n, "%s", d.version);
}

static cJSON *plan_body(const char *title_id, char *err, size_t err_len);

/* The plan walks the game (image plan, packs, stream risk, unsigned files): through the gate on the game's drive, so that an eject waits for it
   or the plan is not made while the drive is ejected (review of 21.11.2026, R1). */
cJSON *
ps5tm_gameconvert_plan(const char *title_id, char *err, size_t err_len) {
  char name[128], source[256];
  if(ps5tm_library_copy_info(title_id, name, sizeof(name), source, sizeof(source)) != 0) return plan_body(title_id, err, err_len);   /* says why */
  int gate = ps5tm_drive_enter(source);
  if(gate == 0) {
    snprintf(err, err_len, "Das Laufwerk wird gerade ausgeworfen. Bitte gleich noch einmal.");
    return NULL;
  }
  /* a change inside the image that broke off goes back before it is looked at (imgundo.c, 17.12.2026) */
  cJSON *o = ps5tm_image_settle_idle(source, PS5TM_JOB_GAMECONVERT, err, err_len) != 0 ? NULL : plan_body(title_id, err, err_len);
  ps5tm_drive_leave(gate);
  return o;
}

static cJSON *
plan_body(const char *title_id, char *err, size_t err_len) {
  char name[128], source[256];
  if(ps5tm_library_copy_info(title_id, name, sizeof(name), source, sizeof(source)) != 0) {
    snprintf(err, err_len, "Dieses Spiel lässt sich nicht konvertieren.");
    return NULL;
  }
  int can_exfat, can_ffpfsc, can_ffpkg, can_fpkg, can_ps4pkg;
  ops_for(source, title_id, &can_exfat, &can_ffpfsc, &can_ffpkg, &can_fpkg, &can_ps4pkg);
  int folder = is_dir(source);
  int ps4 = folder && ps4_folder(source);
  if(ps4) {
    dimg_info_t pi;
    if(dimg_check(source, NULL, &pi, err, err_len) != 0) return NULL;
    if(strcmp(pi.title_id, title_id) != 0) {
      snprintf(err, err_len, "Die param.sfo im Ordner nennt %s, nicht %s.", pi.title_id, title_id);
      return NULL;
    }
  }

  uint64_t raw = 0, payload = 0;
  unsigned files = 1;
  char     exfat_why[400] = "", skip_eg[96] = "";
  unsigned skip_special = 0, skip_system = 0;
  if(folder) {
    exfat_image_t *img = exfat_image_plan(source, serial_for(title_id), err, err_len);
    if(img) {
      raw   = exfat_image_size(img);
      payload = exfat_image_payload(img);
      files = exfat_image_files(img);
      exfat_image_skipped(img, &skip_special, &skip_system, skip_eg, sizeof(skip_eg));
      exfat_image_free(img);
      if(ps4) raw += 1ull << 20;                       /* room for the param.json laid over it (dump_image.c) */
    } else if(can_ffpkg) {
      /* exFAT refuses what UFS2 can hold (names that differ in case only, characters exFAT forbids): the .ffpkg is planned
         on its own below and decides; only the two exFAT-based results are left out then. */
      snprintf(exfat_why, sizeof(exfat_why), "%s", err);
    } else {
      return NULL;
    }
  } else {
    struct stat st;
    if(stat(source, &st) != 0) {
      snprintf(err, err_len, "Die Spieldaten sind nicht erreichbar.");
      return NULL;
    }
    raw = (uint64_t)st.st_size;
  }

  /* What an .ffpkg of this folder takes: its own image size, not the exFAT
     image's. 0 when that cannot be worked out here, with the reason in
     ffpkg_why (a folder with too many entries, a file too big): the page says
     so before anything is chosen, and the conversion refuses with the same
     words. */
  uint64_t ffpkg_bytes = 0;
  char ffpkg_why[700] = "";
  if(folder && can_ffpkg) {
    ufs2_plan_info_t pi;
    if(ufs2_plan_info(source, NULL, &pi, ffpkg_why, sizeof(ffpkg_why)) != 0) {
      ffpkg_bytes = 0;
    } else {
      ffpkg_why[0] = 0;
      ffpkg_bytes = pi.image_size;
      if(ps4) ffpkg_bytes += 1ull << 20;
      if(exfat_why[0]) {                               /* no exFAT plan: the sizes and counts are this one's */
        raw   = ffpkg_bytes;
        files = pi.files > 0xFFFFFFFFu ? 0xFFFFFFFFu : (unsigned)pi.files;
        skip_special = pi.skipped_special;
        skip_system  = pi.skipped_system;
        snprintf(skip_eg, sizeof(skip_eg), "%s", pi.skipped_example);
      }
    }
  }
  if(exfat_why[0]) {
    if(!ffpkg_bytes) {                                 /* neither image can be made of this folder */
      snprintf(err, err_len, "%s (als ffpkg: %s)", exfat_why, ffpkg_why);
      return NULL;
    }
    can_exfat = can_ffpfsc = 0;                        /* the page offers .ffpkg only */
  }
  char fpkg_why[400] = "";                             /* packs that could not be looked at, or both kinds (source_packs above) */
  int fpkg_unpack = 0;                                 /* a game with packs: Dump Forge decodes them first, Kraken Mount refuses a package with packs */
  uint64_t fpkg_unpack_bytes = 0;
  int ps4_update = 0;                                  /* ... and whether that reason is "an update" (the page then shows the switch "Das ist das ganze Spiel") */
  if(can_ps4pkg) ps4pkg_category_why(source, folder, fpkg_why, sizeof(fpkg_why), &ps4_update);   /* a PS4 update, add-on or PS2 classic: "ps4pkg" greyed out with the reason */
  char pack_why[400] = "";                             /* why this game cannot be packed while it is converted into an image (Dump Forge packs it, 19.11.2026) */
  if(folder && ps4) snprintf(pack_why, sizeof(pack_why), "PS4-Spiele haben keine AMPR-Packs: Packen geht nur bei PS5-Spielen.");
  if(can_fpkg) {
    const int packs = source_packs(source, folder);
    if(folder) pack_source_why(packs, pack_why, sizeof(pack_why));
    fpkg_packs_why(packs, fpkg_why, sizeof(fpkg_why));
    if(packs == 1 || packs == 2) {
      fpkg_unpack = packs;
      fpkg_unpack_bytes = unpacked_size(source, folder, packs, raw);
    }
  }

  art_bad_t art;
  source_art(source, folder, &art);

  /* DLC as packages of their own (format FPKG): not for a game in packs (the reason goes to the page instead) */
  cv_dlc_t *dlc = NULL;
  int ndlc = 0;
  char dlc_note[300] = "";
  if(can_fpkg && !fpkg_why[0] && (dlc = calloc(PS5TM_DLC_MAX, sizeof(*dlc))) != NULL) {
    ndlc = dlc_list(source, folder, dlc, PS5TM_DLC_MAX, !fpkg_unpack);
    if(ndlc && fpkg_unpack) {
      snprintf(dlc_note, sizeof(dlc_note), "Die dlc_emu.ini nennt %d DLC, aber das Spiel liegt in AMPR-Packs: Eigene DLC-Pakete baut Dump Forge nur aus "
               "einem ungepackten Spiel.", ndlc);
      ndlc = 0;
    }
  }

  const int df_way = ndlc ? dlc_df_way() : 0;          /* asked once: the cache and the page say the same (review 30.11.2026) */
  char stem[200];
  stem_of(source, folder, stem, sizeof(stem));
  ps5tm_gamestate_t gs;
  ps5tm_gamestate_get(&gs);
  pthread_mutex_lock(&g_lock);
  int busy = active_locked();
  pthread_mutex_unlock(&g_lock);

  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject  (root, "ok", 1);
  cJSON_AddStringToObject(root, "title_id", title_id);
  cJSON_AddStringToObject(root, "name", name);
  cJSON_AddStringToObject(root, "source", source);
  cJSON_AddStringToObject(root, "kind", folder ? "folder" : "file");
  /* A PS4 folder: only USB/M.2 targets are listed (a PS4 title from the console's own storage panics it), no AMPR
     index (a PS5 thing), and a param.json from the param.sfo goes into the image. */
  cJSON_AddBoolToObject  (root, "ps4", ps4);
  cJSON_AddStringToObject(root, "stem", stem);
  char version[40];
  game_version(title_id, version, sizeof(version));
  cJSON_AddStringToObject(root, "version", version);
  cJSON_AddNumberToObject(root, "raw_bytes", (double)raw);
  cJSON *srisk = stream_risk_json(source, folder, raw);
  cJSON_AddItemToObject  (root, "stream_risk", srisk);
  {
    const cJSON *mn = cJSON_GetObjectItem(srisk, "max_name"), *mp = cJSON_GetObjectItem(srisk, "max_path");
    pthread_mutex_lock(&g_pc_lock);
    int slot = 0;                                    /* this title's slot, else a free one, else the oldest */
    for(int i = 0; i < PLAN_SLOTS; i++) {
      if(g_pc[i].valid && !strcmp(g_pc[i].title_id, title_id)) { slot = i; break; }
      if(!g_pc[i].valid) { slot = i; break; }
      if(g_pc[i].at_ms < g_pc[slot].at_ms) slot = i;
    }
    plan_cache_t *pcs = &g_pc[slot];
    memset(pcs, 0, sizeof(*pcs));
    pcs->valid = 1;
    snprintf(pcs->title_id, sizeof(pcs->title_id), "%s", title_id);
    snprintf(pcs->name, sizeof(pcs->name), "%s", name);
    snprintf(pcs->source, sizeof(pcs->source), "%s", source);
    snprintf(pcs->version, sizeof(pcs->version), "%s", version);
    pcs->folder = folder;
    pcs->ps4 = ps4;
    pcs->raw = raw;
    pcs->ffpkg_bytes = ffpkg_bytes;
    pcs->payload = payload;
    pcs->files = files;
    snprintf(pcs->ffpkg_why, sizeof(pcs->ffpkg_why), "%s", ffpkg_why);
    snprintf(pcs->fpkg_why, sizeof(pcs->fpkg_why), "%s", fpkg_why);
    pcs->ps4_update = ps4_update;
    snprintf(pcs->pack_why, sizeof(pcs->pack_why), "%s", pack_why);
    pcs->unpack = fpkg_unpack;
    pcs->unpack_bytes = fpkg_unpack_bytes;
    pcs->ndlc = ndlc;
    for(int i = 0; i < ndlc; i++) {
      snprintf(pcs->dlc_id[i], sizeof(pcs->dlc_id[i]), "%s", dlc[i].e.content_id);
      pcs->dlc_bytes[i] = dlc[i].bytes;
      pcs->dlc_blocked[i] = (unsigned char)dlc_needs_helper(&dlc[i], df_way);
    }
    snprintf(pcs->exfat_why, sizeof(pcs->exfat_why), "%s", exfat_why);
    pcs->skip_special = skip_special;
    pcs->skip_system = skip_system;
    snprintf(pcs->skip_eg, sizeof(pcs->skip_eg), "%s", skip_eg);
    pcs->art = art;
    pcs->max_name = cJSON_IsNumber(mn) ? (unsigned)mn->valuedouble : 0;
    pcs->max_path = cJSON_IsNumber(mp) ? (unsigned)mp->valuedouble : 0;
    pcs->at_ms = ps5tm_mono_ms();
    pthread_mutex_unlock(&g_pc_lock);
  }
  /* A folder with plain ELF executables: the image or package gets them as FSELF (fsign.c, Dump Forge), the page says so before the start. */
  cJSON_AddItemToObject  (root, "unsigned_exec", ps5tm_fsign_info(folder ? source : NULL));
  cJSON_AddNumberToObject(root, "ffpkg_bytes", (double)ffpkg_bytes);
  if(ffpkg_why[0]) cJSON_AddStringToObject(root, "ffpkg_error", ffpkg_why);
  if(fpkg_why[0]) cJSON_AddStringToObject(root, "fpkg_error", fpkg_why);        /* "fpkg" stays in "ops"; the page shows it greyed out with this reason */
  /* ... of a PS4 source marked as an update. A game dumped with its update installed is marked the same, so the page shows the switch "Das ist das ganze
     Spiel": with it ("whole_game" of the check and the start) the package can be chosen (Dump Forge 0.7.3, 28.12.2026). */
  if(ps4_update) cJSON_AddBoolToObject(root, "ps4_update", 1);
  /* exfat and ffpkg of a PS5 game folder can pack the game into LZ4 / zstd packs on the way (Dump Forge writes the image): "pack_ok", else the reason
     (the page greys the choice out and says it); an image or a PS4 folder offers no packing. Whether Dump Forge is there is in "dumpforge" below. */
  cJSON_AddBoolToObject  (root, "pack_ok", folder && (can_exfat || can_ffpkg) && !pack_why[0]);
  if(folder && pack_why[0]) cJSON_AddStringToObject(root, "pack_error", pack_why);
  if(ndlc) {                                                                     /* the dialog lists them under the format FPKG; none is chosen at first */
    cJSON *da = cJSON_AddArrayToObject(root, "dlc");
    for(int i = 0; i < ndlc; i++) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddStringToObject(o, "content_id", dlc[i].e.content_id);
      cJSON_AddStringToObject(o, "name", dlc[i].e.name);
      cJSON_AddStringToObject(o, "section", dlc[i].e.section);
      cJSON_AddBoolToObject(o, "data", dlc[i].data);
      cJSON_AddNumberToObject(o, "bytes", (double)dlc[i].bytes);
      /* one without data that Dump Forge does not build well from the game is built from a helper folder (cv_run_dlc): nothing is blocked any more;
         "helper" says it, for the page's information */
      if(dlc_needs_helper(&dlc[i], df_way)) cJSON_AddBoolToObject(o, "helper", 1);
      cJSON_AddItemToArray(da, o);
    }
  }
  if(dlc_note[0]) cJSON_AddStringToObject(root, "dlc_note", dlc_note);
  free(dlc);
  if(fpkg_unpack) {                                                              /* the page says so beside the choice: the packs are decoded first, the package gets as big as the game without them */
    cJSON_AddStringToObject(root, "fpkg_unpack", fpkg_unpack == 2 ? "zstd" : "lz4");
    cJSON_AddNumberToObject(root, "fpkg_unpack_bytes", (double)fpkg_unpack_bytes);
  }
  if(exfat_why[0]) cJSON_AddStringToObject(root, "exfat_error", exfat_why);      /* no .exfat / .ffpfsc for this folder; "ops" has no more than .ffpkg */
  if(skip_special || skip_system) {
    char sn[300];
    skip_note(sn, sizeof(sn), skip_special, skip_system, skip_eg);
    cJSON_AddStringToObject(root, "skipped_note", sn);
  }
  cJSON_AddNumberToObject(root, "files", files);
  cJSON *ops = cJSON_AddArrayToObject(root, "ops");
  /* The order is the one the pages show, and they start on the first format that can be chosen: the exFAT image, which a game plays from without
     anything being unpacked (28.12.2026; until then the compressed .ffpfsc was first and marked "recommended", which is true for room, not for playing). */
  if(can_exfat)  cJSON_AddItemToArray(ops, cJSON_CreateString("exfat"));
  if(can_ffpkg)  cJSON_AddItemToArray(ops, cJSON_CreateString("ffpkg"));
  if(can_ffpfsc) cJSON_AddItemToArray(ops, cJSON_CreateString("ffpfsc"));
  if(can_fpkg)   cJSON_AddItemToArray(ops, cJSON_CreateString("fpkg"));
  if(can_ps4pkg) cJSON_AddItemToArray(ops, cJSON_CreateString("ps4pkg"));   /* a PS4 game: its PS4 package (trophies); its target is the "fpkg" one below */
  if(can_ps4pkg) cJSON_AddBoolToObject(root, "ps4pkg_levels", 1);           /* "ps4pkg-bal", "ps4pkg-min" and "ps4pkg-raw" are known too (22.12.2026) */
  if(can_ps4pkg && folder && ps4_npbind_bad(source)) cJSON_AddBoolToObject(root, "ps4_npbind_bad", 1);
  cJSON_AddItemToObject  (root, "dumpforge", ps5tm_dumpforge_state());      /* the engine of the formats "fpkg" and "ps4pkg": there, running? */
  cJSON_AddBoolToObject  (root, "running", gs.title_id[0] && !strcmp(gs.title_id, title_id));
  cJSON_AddBoolToObject  (root, "busy", busy);
  /* A copy runs: no conversion starts beside it (the start says so too). */
  cJSON_AddBoolToObject  (root, "other_busy", ps5tm_gamecopy_busy());

  ps5tm_sysinfo_t info;
  ps5tm_sysinfo_get(&info);
  uint64_t need = raw + SPACE_RESERVE;
  uint64_t need_ffpkg = ffpkg_bytes ? ffpkg_bytes + SPACE_RESERVE : need;
  uint64_t need_fpkg = fpkg_unpack_bytes ? fpkg_unpack_bytes + SPACE_RESERVE : need;      /* without Kraken's compression: the package gets smaller than that */
  cJSON *arr = cJSON_AddArrayToObject(root, "targets");
  for(unsigned i = 0; i < info.volume_count; i++) {
    char base[64], label[40], fs[16];
    uint64_t avail = 0;
    /* A PS4 folder: every drive is listed, the console's own storage for Kraken Mount only (13.12.2026); the pages turn the other ways away
       there (image_drive_ok), and the check and the start refuse them too */
    if(drive_base(info.volumes[i].path, base, sizeof(base), label, sizeof(label)) != 0)
      continue;
    int gate = ps5tm_drive_enter(info.volumes[i].path);   /* a drive that is being ejected is not offered (review F2) */
    if(gate == 0) continue;
    if(drive_space(base, &avail, fs, sizeof(fs)) != 0) { ps5tm_drive_leave(gate); continue; }
    cJSON *d = cJSON_CreateObject();
    cJSON_AddStringToObject(d, "mount", info.volumes[i].path);
    cJSON_AddStringToObject(d, "label", label);
    cJSON_AddStringToObject(d, "base", base);
    cJSON_AddStringToObject(d, "fs", fs);
    cJSON_AddNumberToObject(d, "free_bytes", (double)avail);
    size_t bl = strlen(base);
    cJSON_AddBoolToObject  (d, "source_here", !strncmp(source, base, bl) && source[bl] == '/');
    cJSON_AddBoolToObject  (d, "fat32_too_big", !strcmp(fs, "msdosfs") && raw > FAT32_MAX_FILE);
    /* An .ffpkg is its own size, which is bigger than the exFAT image's (every file rounded up to whole blocks):
       a stick it would not fit on as one file is named before the start, as the job would refuse it. */
    cJSON_AddBoolToObject  (d, "fat32_too_big_ffpkg",
                            !strcmp(fs, "msdosfs") && (ffpkg_bytes ? ffpkg_bytes : raw) > FAT32_MAX_FILE);
    static const char *const modes[] = { "homebrew", "kraken", "backup" };
    static const char *const exts[]  = { ".ffpfsc", ".ffpkg", ".exfat", ".pkg" };
    static const char *const keys[]  = { "ffpfsc", "ffpkg", "exfat", "fpkg" };
    const int offered[4] = { can_ffpfsc, can_ffpkg, can_exfat, can_fpkg || can_ps4pkg };   /* "fpkg": the .pkg of either kind */
    /* What is promised here is what the job will find: it deletes this app's
       own leftover first, so the room that leftover holds counts as free for
       THAT target (enough_space inside the target). The drive-wide
       enough_space is true when at least one offered target fits. */
    int fits_any = avail >= need;
    for(int m = 0; m < 3; m++) {
      char dir[128];
      if(dest_dir(base, modes[m], dir, sizeof(dir)) != 0) continue;
      cJSON *o = cJSON_AddObjectToObject(d, modes[m]);
      cJSON_AddStringToObject(o, "dir", dir);
      for(int e = 0; e < 4; e++) {
        char path[400], fdir[128];
        if(e == 3 && dest_dir_op(base, modes[m], "fpkg", fdir, sizeof(fdir)) != 0) continue;
        snprintf(path, sizeof(path), "%s/%s%s", e == 3 ? fdir : dir, stem, exts[e]);
        int      ts   = target_state(path);
        uint64_t back = ts == 2 ? leftover_bytes(path) : 0;
        int      fits = avail + back >= (e == 1 ? need_ffpkg : e == 3 ? need_fpkg : need);
        if(fits && offered[e]) fits_any = 1;
        cJSON *t = cJSON_AddObjectToObject(o, keys[e]);
        cJSON_AddStringToObject(t, "path", path);
        cJSON_AddBoolToObject  (t, "exists", ts == 1);
        cJSON_AddBoolToObject  (t, "unfinished", ts == 2);
        cJSON_AddNumberToObject(t, "unfinished_bytes", (double)back);
        cJSON_AddBoolToObject  (t, "enough_space", fits);
      }
    }
    cJSON_AddBoolToObject  (d, "enough_space", fits_any);
    cJSON_AddItemToArray(arr, d);
    ps5tm_drive_leave(gate);
  }
  return root;
}


/* ------------------------------------------------------ the check before the start (13.11.2026) */

static void
chk_add(cJSON *arr, const char *id, const char *level, const char *hint, const char *fmt, ...) __attribute__((format(printf, 5, 6)));

static void
chk_add(cJSON *arr, const char *id, const char *level, const char *hint, const char *fmt, ...) {
  char text[400];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(text, sizeof(text), fmt, ap);
  va_end(ap);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "id", id);
  cJSON_AddStringToObject(o, "level", level);
  cJSON_AddStringToObject(o, "text", text);
  if(hint && hint[0]) cJSON_AddStringToObject(o, "hint", hint);
  cJSON_AddItemToArray(arr, o);
}

static const char *
size_text(uint64_t b, char *buf, size_t n) {
  char d[32];
  if(b >= (1ull << 30)) snprintf(buf, n, "%s GB", ps5tm_decimal(d, sizeof(d), (double)b / (double)(1ull << 30), 1));
  else snprintf(buf, n, "%llu MB", (unsigned long long)(b >> 20));
  return buf;
}

/* The ending of the result for op. */
static const char *
op_ext(const char *op) {
  return is_fpkg_op(op) ? ".pkg" : !strcmp(op, "exfat") ? ".exfat" : !strcmp(op, "ffpkg") ? ".ffpkg" : ".ffpfsc";
}

/* The stem of the result name from the template tpl for this game: 0, or -1 with the reason in err. bytes: its length with the ending. */
static int
result_stem(const char *tpl, const char *op, const char *title_id, const char *name, const char *version, const char *source, int folder,
            char *stem, size_t stem_len, size_t *bytes, char *err, size_t err_len) {
  char quelle[200];
  stem_of(source, folder, quelle, sizeof(quelle));
  ps5tm_cvname_fields_t f = { name, title_id, version, quelle };
  return ps5tm_cvname_expand(tpl, &f, strlen(op_ext(op)), stem, stem_len, bytes, err, err_len);
}

cJSON *
ps5tm_gameconvert_check(const char *title_id, const char *op, const char *mount, const char *mode, const char *name_tpl, int whole,
                        const ps5tm_cvpack_t *pack, const ps5tm_cvdlc_t *dlc, char *err, size_t err_len) {
  if(!title_id || !op || !mount || !mode) { snprintf(err, err_len, "Angaben fehlen."); return NULL; }
  const int packing = pack && pack->kind != 0;
  if(packing && strcmp(op, "exfat") && strcmp(op, "ffpkg")) { snprintf(err, err_len, "Packen geht nur bei exFAT und ffpkg."); return NULL; }
  plan_cache_t pc;
  for(int tries = 0; tries < 2; tries++) {
    pthread_mutex_lock(&g_pc_lock);
    pc.valid = 0;
    for(int i = 0; i < PLAN_SLOTS; i++) if(g_pc[i].valid && !strcmp(g_pc[i].title_id, title_id)) { pc = g_pc[i]; break; }
    if(pc.valid && ps5tm_mono_ms() - pc.at_ms < PLAN_KEEP_MS) {
      for(int i = 0; i < PLAN_SLOTS; i++) if(g_pc[i].valid && !strcmp(g_pc[i].title_id, title_id)) g_pc[i].at_ms = ps5tm_mono_ms();   /* in use: stays fresh */
      pthread_mutex_unlock(&g_pc_lock);
      break;
    }
    pthread_mutex_unlock(&g_pc_lock);
    pc.valid = 0;
    if(tries == 0) {                                    /* no plan of this game at hand: work it out (the same walk the plan does), but only one at a time */
      if(pthread_mutex_trylock(&g_plan_run_lock) != 0) {
        snprintf(err, err_len, "Das Spiel wird gerade vermessen. Einen Moment, die Prüfung folgt gleich.");
        return NULL;
      }
      cJSON *pj = ps5tm_gameconvert_plan(title_id, err, err_len);
      pthread_mutex_unlock(&g_plan_run_lock);
      if(!pj) return NULL;
      cJSON_Delete(pj);
    }
  }
  if(!pc.valid) { snprintf(err, err_len, "Das Spiel ließ sich nicht vermessen."); return NULL; }

  int can_exfat, can_ffpfsc, can_ffpkg, can_fpkg, can_ps4pkg;
  ops_for(pc.source, title_id, &can_exfat, &can_ffpfsc, &can_ffpkg, &can_fpkg, &can_ps4pkg);
  if(!op_offered(op, can_exfat, can_ffpfsc, can_ffpkg, can_fpkg, can_ps4pkg)) {
    snprintf(err, err_len, "Diese Umwandlung gibt es für dieses Spiel nicht.");
    return NULL;
  }

  cJSON *root = cJSON_CreateObject();
  cJSON *arr = cJSON_AddArrayToObject(root, "checks");
  char b1[32], b2[32];
  int errors = 0;

  /* the source */
  if(pc.folder && !strcmp(op, "exfat")) chk_add(arr, "source", "ok", NULL, "Quelle lesbar: %llu Dateien, als exFAT-Abbild %s",
                                                (unsigned long long)pc.files, size_text(pc.raw, b1, sizeof(b1)));
  else if(pc.folder) chk_add(arr, "source", "ok", NULL, "Quelle lesbar: %llu Dateien", (unsigned long long)pc.files);
  else chk_add(arr, "source", "ok", NULL, "Abbild-Datei lesbar: %s", size_text(pc.raw, b1, sizeof(b1)));
  for(int i = 0; i < pc.art.n && i < ART_N; i++) {     /* damaged pictures: a warning, the start stays open */
    char png[24], dds[16], hint[240];
    snprintf(png, sizeof(png), "sce_sys/%s.png", pc.art.name[i]);
    snprintf(dds, sizeof(dds), "%s.dds", pc.art.name[i]);
    if(pc.art.dds[i])
      snprintf(hint, sizeof(hint), "Das Bild wird unverändert übernommen und kann auf dem Startbildschirm fehlen. Im Ordner sce_sys liegt dieselbe Grafik als %s.", dds);
    else
      snprintf(hint, sizeof(hint), "Das Bild wird unverändert übernommen und kann auf dem Startbildschirm fehlen.");
    chk_add(arr, "artwork", "warn", hint, "Kein gültiges PNG: %s", png);
  }
  if(!strcmp(op, "ffpkg") && pc.ffpkg_why[0]) {
    chk_add(arr, "ffpkg", "error", pc.ffpkg_why, "Ein ffpkg-Abbild ist bei diesem Spiel nicht möglich.");
    errors++;
  }
  /* the person's word that a PS4 source marked as an update is the whole game: only for the package, and only where the plan found that mark */
  const int whole_game = whole && is_ps4pkg_op(op) && pc.ps4_update;
  if(is_fpkg_op(op) && pc.fpkg_why[0] && !whole_game) {
    chk_add(arr, "fpkg", "error", pc.fpkg_why, is_ps4pkg_op(op) ? "Ein PS4-Paket ist bei diesem Spiel nicht möglich." : "Ein FPKG ist bei diesem Spiel nicht möglich.");
    errors++;
  }
  if(whole_game)
    chk_add(arr, "whole_game", "ok", NULL, "%s", "Das ganze Spiel mit installiertem Update: Im Paket steht es als Spiel, nicht als Update.");
  if(is_ps4pkg_op(op)) {                               /* what the PS4 package is for, and what it needs to be for it */
    chk_add(arr, "ps4pkg", "ok", "Aus einem Ordner oder Abbild meldet die Konsole bei jedem Start „Trophy registration failed“.",
            "Ein PS4-Paket mit den Trophäen des Spiels: Kraken Mount richtet es ein, die Trophäen werden angemeldet.");
    if(strcmp(mode, "kraken"))
      chk_add(arr, "ps4pkg_mode", "warn", "Wähle „Kraken Mount“, damit das Paket gleich eingerichtet wird.",
              "Als Sicherung abgelegt: Kraken Mount sucht dort nicht, das Spiel kommt so nicht auf den Startbildschirm.");
    if(pc.folder && ps4_npbind_bad(pc.source))
      chk_add(arr, "ps4_npbind", "warn", "Die Abbilder dieser App korrigieren die Prüfsumme, das Paket nimmt die Datei, wie sie ist.",
              "Die npbind.dat des Ordners hat eine falsche Prüfsumme: Die Trophäen werden dann womöglich nicht angemeldet.");
    char odd[40] = "";
    if(ps4pkg_sfo_odd(pc.source, odd, sizeof(odd))) {      /* as the start refuses it */
      chk_add(arr, "ps4pkg_sfo", "error", "Als Abbild konvertieren: Es übernimmt die Datei, wie sie ist.",
              "Das Feld %s der param.sfo hat nicht die übliche Form: Ein PS4-Paket damit kann die Konsole bei der Installation ausschalten.", odd);
      errors++;
    }
  }
  if(is_ps4pkg_op(op) && dlc && dlc->n) {
    chk_add(arr, "dlc", "error", "Nimm die Haken bei den DLC heraus.", "Eigene DLC-Pakete gibt es nur beim Format FPKG eines PS5-Spiels.");
    errors++;
  }
  if(packing && pc.pack_why[0]) {
    chk_add(arr, "pack", "error", pc.pack_why, "Packen ist bei diesem Spiel nicht möglich.");
    errors++;
  } else if(packing) {                                 /* not a reason against: it takes longer, which the person is told */
    chk_add(arr, "pack", "warn", "Dump Forge liest die Quelle zweimal (erst messen, dann schreiben): Das dauert länger als ohne Packen. Das Original bleibt unverändert.",
            "Das Spiel wird beim Schreiben in %s-Packs gepackt.", pack_name(pack->kind));
  }
  if(is_fpkg_op(op) && pc.unpack) {                    /* not a reason against: the way it is made says what happens to the packs */
    const char *hint = "Das dauert länger als bei einem Spiel ohne Packs. Das Original bleibt unverändert.";
    if(pc.unpack_bytes)
      chk_add(arr, "unpack", "warn", hint, "Die AMPR-Packs (%s) werden vor dem Umwandeln ausgepackt: Das Paket enthält das ungepackte Spiel (%s).",
              unpack_kind_name(pc.unpack), size_text(pc.unpack_bytes, b1, sizeof(b1)));
    else
      chk_add(arr, "unpack", "warn", hint, "Die AMPR-Packs (%s) werden vor dem Umwandeln ausgepackt: Das Paket enthält das ungepackte Spiel, wie groß es wird, weiß erst Dump Forge.",
              unpack_kind_name(pc.unpack));
  }
  uint64_t dlc_need = 0, dlc_max = 0;                  /* the DLC packages need room beside the game's; the biggest one for FAT32 */
  if(dlc && dlc->n) {
    int unknown = -1;
    for(int i = 0; i < dlc->n && unknown < 0; i++) {
      int k = -1;
      for(int m = 0; m < pc.ndlc; m++) if(!strcmp(pc.dlc_id[m], dlc->id[i])) k = m;
      if(k < 0) unknown = i;
      else {
        dlc_need += pc.dlc_bytes[k] + (1ull << 20);
        if(pc.dlc_bytes[k] > dlc_max) dlc_max = pc.dlc_bytes[k];
      }
    }
    char dfv[40] = "";
    if(is_ps4pkg_op(op)) {
      /* said above */
    } else if(!is_fpkg_op(op)) {
      chk_add(arr, "dlc", "error", "Wähle das Format FPKG oder nimm die Haken bei den DLC heraus.", "Eigene DLC-Pakete gibt es nur beim Format FPKG.");
      errors++;
    } else if(pc.unpack) {
      chk_add(arr, "dlc", "error", "Eigene DLC-Pakete baut Dump Forge nur aus einem ungepackten Spiel.", "Das Spiel liegt in AMPR-Packs.");
      errors++;
    } else if(unknown >= 0) {
      chk_add(arr, "dlc", "error", "Öffne das Fenster neu: Die Liste der DLC hat sich geändert.", "Das DLC %s steht nicht in der dlc_emu.ini des Spiels.", dlc->id[unknown]);
      errors++;
    } else if(ps5tm_dumpforge_older_than("0.6.1", 1, dfv, sizeof(dfv)) == 1) {   /* as the start refuses it (review 30.11.2026: the queue took it, then it failed) */
      chk_add(arr, "dlc", "error", "Dump Forge beenden (dann startet die App die eingebaute Fassung) oder die Haken bei den DLC herausnehmen.", "Dump Forge %s baut noch keine eigenen DLC-Pakete.", dfv);
      errors++;
    } else {
      chk_add(arr, "dlc", "ok", "Ein Paket, das es dort schon gibt, bleibt und wird nicht neu gebaut.",
              "Danach %d DLC-Paket(e) als Content-ID.pkg neben das Paket des Spiels", dlc->n);
    }
  }
  if(pc.exfat_why[0] && (!strcmp(op, "exfat") || !strcmp(op, "ffpfsc"))) {
    chk_add(arr, "exfat", "error", pc.exfat_why, "Ein exFAT-Abbild ist bei diesem Spiel nicht möglich.");
    errors++;
  }
  if(pc.skip_special || pc.skip_system) {
    char sn[300];
    skip_note(sn, sizeof(sn), pc.skip_special, pc.skip_system, pc.skip_eg);
    chk_add(arr, "skipped", "warn", pc.skip_special ? "Die Abbilder nehmen nur Ordner und gewöhnliche Dateien auf. Das Original bleibt danach liegen, auch wenn „Original danach“ etwas anderes sagt."
                                                    : "Die Abbilder nehmen nur Ordner und gewöhnliche Dateien auf.", "%s", sn);
  }
  if(pc.max_name > 240 || pc.max_path > 800)
    chk_add(arr, "names", "warn", "exFAT erlaubt 255 Zeichen je Name und diese App 1024 Bytes je Pfad.",
            "Ein Dateiname (%u Bytes) oder ein Pfad (%u Bytes) im Spiel kommt nah an die Grenze.", pc.max_name, pc.max_path);

  /* the engine of a debug FPKG, and of an image that packs the game on the way: Dump Forge. It is built into the app and only that one is started (27.12.2026),
     so it is always there and new enough; what can still be older is one a person started by hand and that runs (asked with probe_running). */
  if(is_fpkg_op(op) || packing) {
    char dv[40] = "";
    /* the version of the one the job goes to: one that runs already is used as it is, and a person's own may be another version than the built-in one */
    if(ps5tm_dumpforge_job_version(dv, sizeof(dv)) < 0)      /* it runs and is busy: which version it is cannot be said now; the start asks again */
      chk_add(arr, "engine", "warn", NULL, "%s", "Dump Forge antwortet gerade nicht (es arbeitet vermutlich). Bitte gleich noch einmal versuchen.");
    else chk_add(arr, "engine", "ok", NULL, packing ? "Dump Forge %s schreibt das Abbild" : "Dump Forge %s schreibt das Paket", dv[0] ? dv : "?");
    if(is_ps4pkg_op(op) && ps5tm_dumpforge_builds_ps4pkg(1, dv, sizeof(dv)) == 0) {   /* the one that runs says it, as the start asks it (review 22.12.2026); one that does not answer now is asked again at the start */
      chk_add(arr, "ps4pkg_engine", "error", "Dump Forge beenden: Dann startet die App die eingebaute Fassung, und die kann es.",
              "Dump Forge %s baut keine PS4-Pakete mit Trophäen.", dv);   /* the official ones since 0.7.0: without them; older: none */
      errors++;
    } else if(is_ps4pkg_op(op) && !fpkg_stored(op) && ps5tm_dumpforge_older_than("0.7.1", 1, dv, sizeof(dv)) == 1) {
      chk_add(arr, "ps4pkg_level", "warn", "Das Paket wird so groß wie das Spiel. Dump Forge beenden: Dann startet die App die eingebaute Fassung.",
              "Dump Forge %s komprimiert PS4-Pakete noch nicht.", dv);
    }
    /* as the start refuses it: one of the person's own from before 0.7.3 does not know "whole_game" and would refuse the source as an update */
    if(whole_game && ps5tm_dumpforge_older_than("0.7.3", 1, dv, sizeof(dv)) == 1) {
      chk_add(arr, "whole_engine", "error", "Dump Forge beenden: Dann startet die App die eingebaute Fassung, und die kann es.",
              "Dump Forge %s kennt „Das ist das ganze Spiel“ noch nicht, es braucht Version 0.7.3 oder neuer.", dv);
      errors++;
    }
    /* as the start refuses it: one that runs and is too old for the packing or for zstd packs (till 27.12.2026 the file in the folder was asked here). One
       that does not answer now is asked again at the start, which refuses it then. */
    if(packing && ps5tm_dumpforge_lacks_image_pack(1, dv, sizeof(dv)) == 1) {
      chk_add(arr, "pack_engine", "error", "Dump Forge beenden: Dann startet die App die eingebaute Fassung, und die kann es.", "Dump Forge %s kann beim Konvertieren noch nicht packen, es braucht Version 0.5.6 oder neuer.", dv);
      errors++;
    }
    if(pc.unpack == 2 && ps5tm_dumpforge_lacks_zstd_unpack(1, dv, sizeof(dv)) == 1) {
      chk_add(arr, "unpack_engine", "error", "Dump Forge beenden: Dann startet die App die eingebaute Fassung, und die kann es.", "Dump Forge %s kennt das Auspacken von zstd-Packs noch nicht, es braucht Version 0.5.0 oder neuer.", dv);
      errors++;
    }
  }

  /* the game must not run */
  ps5tm_gamestate_t gs;
  ps5tm_gamestate_get(&gs);
  if(gs.title_id[0] && !strcmp(gs.title_id, title_id)) {
    chk_add(arr, "running", "error", "Beende das Spiel, dann geht es weiter.", "Das Spiel läuft gerade.");
    errors++;
  }

  /* Kraken Mount plays PS4 games too since 0.5.0 (13.12.2026), from every drive (kraken_ps4 was the check for the M.2 expansion until a PS4 image
     and a PS4 folder from there started on the Slim, the same day): no check for it. */
  /* for ShadowMountPlus and as a backup, the image of a PS4 title (a folder, or an image known by its id) only goes to a plugged-in drive; its PS4
     package is no image ShadowMountPlus mounts, and Kraken Mount fake-installs it from every drive */
  if((pc.ps4 || !strncmp(title_id, "CUSA", 4)) && !is_fpkg_op(op) && strcmp(mode, "kraken") && !image_drive_ok(mount)) {
    chk_add(arr, "ps4", "error", "Ein PS4-Titel aus dem Speicher der Konsole bringt sie zum Absturz.",
            "Das Abbild eines PS4-Spiels darf nur auf ein USB- oder M.2-Laufwerk.");
    errors++;
  }

  /* the target: drive, name, room, file system */
  char base[64], label[40], dir[128];
  char stem[PS5TM_CVNAME_MAX + 1] = "", eerr[200] = "";
  size_t name_bytes = 0;
  int have_target = 0;
  cJSON_AddStringToObject(root, "target", "");
  if(drive_base(mount, base, sizeof(base), label, sizeof(label)) != 0 || dest_dir_op(base, mode, op, dir, sizeof(dir)) != 0) {
    chk_add(arr, "drive", "error", NULL, "Dieses Ziel gibt es nicht.");
    errors++;
  } else if(result_stem(name_tpl, op, title_id, pc.name, pc.version, pc.source, pc.folder, stem, sizeof(stem), &name_bytes, eerr, sizeof(eerr)) != 0) {
    chk_add(arr, "name", "error", NULL, "%s", eerr);
    errors++;
  } else {
    char target[400];
    snprintf(target, sizeof(target), "%s/%s%s", dir, stem, op_ext(op));
    cJSON_ReplaceItemInObject(root, "target", cJSON_CreateString(target));
    have_target = 1;
    char fname[300];
    snprintf(fname, sizeof(fname), "%s%s", stem, op_ext(op));
    chk_add(arr, "name", "ok", NULL, "Name der Ausgabe: %s (%zu von %d Bytes)", fname, name_bytes, PS5TM_CVNAME_MAX - PS5TM_CVNAME_SUFFIX);
    /* Kraken Mount registers what lies in the folders it searches. The app gives it Kraken-Games when it writes its config, but a config
       that was there before (or changed on its own page) may not name this one: the result would be written and never registered. One that
       still names the folder's old name FPKG-Games (Kraken Mount ran when the app was updated) is moved at the next start by the app. */
    const int for_kraken = !strcmp(mode, "kraken") || (is_fpkg_op(op) && !strcmp(mode, "homebrew"));
    const int searched = for_kraken ? ps5tm_kraken_searches(dir) : 1;
    /* Off (or just starting): the result stays unregistered until it runs. With "Original danach" on "Verschieben" the game would be gone from the
       home screen until then, and nothing said so before the start (review 16.12.2026). -1 is also a busy one: that runs, and is not named here. */
    char kv[40] = "";
    const int kr = !for_kraken ? 1 : searched < 0 || is_ps4pkg_op(op) ? ps5tm_kraken_running_version(kv, sizeof(kv)) : 1;
    if(kr == 0)
      chk_add(arr, "kraken_off", "warn", "Kraken Mount im Reiter KrakenMount einschalten.",
              "Kraken Mount läuft gerade nicht: Das Ergebnis richtet es erst ein, wenn es läuft.");
    else if(is_ps4pkg_op(op) && kr == 1 && ps5tm_ver_known(kv) && ps5tm_ver_newer(KRAKEN_PS4, kv))
      chk_add(arr, "kraken_old", "warn", NULL,          /* an older one still running after an update of the app, as ps4old.c says it */
              "Das laufende Kraken Mount (%s) spielt noch keine PS4-Pakete. Bitte Kraken Mount im Reiter KrakenMount aus- und wieder einschalten; die App bringt eine neuere Fassung mit.", kv);
    if(searched == 0) {
      /* only the app's own list is moved by toggling; a list changed by hand that names FPKG-Games stays (review 28.11.2026) */
      const int old_name = ps5tm_kraken_config_old();
      chk_add(arr, "kraken_dir", "warn", old_name
              ? "Kraken Mount einmal aus- und wieder einschalten (Reiter KrakenMount): Die App benennt den Ordner FPKG-Games dann in Kraken-Games um und stellt seine Suchordner um. Läuft dabei ein Spiel oder ein Auftrag, oder hält Kraken Mount noch ein Abbild aus FPKG-Games, wartet sie damit; im zweiten Fall bis nach einem Neustart der Konsole."
              : "Den Ordner auf der Seite von Kraken Mount (Port 8097) bei den Suchordnern eintragen, sonst meldet es das Spiel nicht an.",
              "Kraken Mount sucht in %s nicht.", dir);
    }
    if(is_fpkg_op(op) && strlen(stem) > FPKG_NAME_MAX) {
      chk_add(arr, "name_len", "error", "Kürze den Namen, zum Beispiel mit einer Vorlage wie {id} v{version}.",
              "Dump Forge nimmt nur Namen bis %d Bytes ohne „.pkg“; dieser hat %zu.", FPKG_NAME_MAX, strlen(stem));
      errors++;
    } else if(packing && strlen(stem) > FPKG_NAME_MAX) {
      chk_add(arr, "name_len", "error", "Kürze den Namen, zum Beispiel mit einer Vorlage wie {id} v{version}.",
              "Dump Forge nimmt beim Packen nur Namen bis %d Bytes ohne „%s“; dieser hat %zu.", FPKG_NAME_MAX, op_ext(op), strlen(stem));
      errors++;
    }

    uint64_t avail = 0;
    char fs[16];
    int ts = target_state(target);
    uint64_t back = ts == 2 ? leftover_bytes(target) : 0;
    const uint64_t own = !strcmp(op, "ffpkg") && pc.ffpkg_bytes ? pc.ffpkg_bytes : is_fpkg_op(op) && pc.unpack_bytes ? pc.unpack_bytes : pc.raw;
    uint64_t need = own + dlc_need;                     /* room: the game's package and its DLC packages; FAT32 below: each file on its own */
    if(ts == 1) {
      chk_add(arr, "exists", "error", "Ändere den Namen oder wähle einen anderen Ordner.", "Am Ziel gibt es %s schon.", fname);
      errors++;
    } else if(ts == 2) {
      chk_add(arr, "leftover", "ok", NULL, "Dort liegt eine unfertige Datei dieser App. Sie wird ersetzt (%s werden frei).", size_text(back, b1, sizeof(b1)));
    }
    if(drive_space(base, &avail, fs, sizeof(fs)) != 0) {
      chk_add(arr, "drive", "error", NULL, "Das Ziel %s ist nicht erreichbar.", label);
      errors++;
    } else {
      if(avail + back < need + SPACE_RESERVE) {
        chk_add(arr, "space", "error", "Wähle ein anderes Laufwerk oder schaffe Platz.",
                "Auf %s ist nicht genug Platz: %s frei, gebraucht werden bis zu %s.", label, size_text(avail + back, b1, sizeof(b1)),
                size_text(need + SPACE_RESERVE, b2, sizeof(b2)));
        errors++;
      } else if(is_fpkg_op(op) && pc.unpack && !pc.unpack_bytes) {      /* an image with packs: its own size is all that is known, the unpacked game is more */
        chk_add(arr, "space", "warn", "Das ungepackte Spiel kann mehr brauchen als das gepackte; wie viel, weiß erst Dump Forge.",
                "Platz auf %s: %s frei, gebraucht mindestens %s", label, size_text(avail + back, b1, sizeof(b1)), size_text(need, b2, sizeof(b2)));
      } else {
        chk_add(arr, "space", "ok", NULL, "Platz auf %s: %s frei, gebraucht höchstens %s", label, size_text(avail + back, b1, sizeof(b1)),
                size_text(need, b2, sizeof(b2)));
      }
      /* what FAT32 means for this result: cvops_fat32, tested on the PC */
      const int fat = !strcmp(fs, "msdosfs") && own > FAT32_MAX_FILE ? cvops_fat32(op, packing) : 0;
      if(fat == CVOPS_FAT_ERROR && is_ps4pkg_op(op) && !fpkg_stored(op)) {
        /* compressed, but Dump Forge lays the file out for every block stored first and cuts it afterwards (its ps4_pkg_write.rs): FAT32 refuses that size */
        chk_add(arr, "fat32", "error", "Wähle ein Laufwerk mit exFAT.",
                "Das Ziel ist mit FAT32 formatiert und nimmt keine Datei über 4 GB auf. Dump Forge legt das PS4-Paket erst in voller Größe an (%s) und verkleinert es dann.",
                size_text(own, b1, sizeof(b1)));
        errors++;
      } else if(fat == CVOPS_FAT_WARN && is_fpkg_op(op)) {
        chk_add(arr, "fat32", "warn", "Wähle ein Laufwerk mit exFAT, wenn das Paket über 4 GB wird.",
                "Das Ziel ist mit FAT32 formatiert und nimmt keine Datei über 4 GB auf. Das Paket wird kleiner als das Spiel (%s), aber wie viel, weiß erst Dump Forge.",
                size_text(own, b1, sizeof(b1)));
      } else if(fat == CVOPS_FAT_WARN) {                    /* packed, the image gets smaller than the game: not a reason, a warning */
        chk_add(arr, "fat32", "warn", "Wähle ein Laufwerk mit exFAT, wenn das Abbild über 4 GB wird.",
                "Das Ziel ist mit FAT32 formatiert und nimmt keine Datei über 4 GB auf. Das Abbild wird kleiner als das Spiel (%s), aber wie viel, weiß erst Dump Forge.",
                size_text(own, b1, sizeof(b1)));
      } else if(fat == CVOPS_FAT_ERROR) {
        chk_add(arr, "fat32", "error", "Wähle ein Laufwerk mit exFAT.", "Das Ziel ist mit FAT32 formatiert und nimmt keine Datei über 4 GB auf. Das Abbild wird %s groß.",
                size_text(own, b1, sizeof(b1)));
        errors++;
      } else if(ps5tm_fs_unsure(fs) && (own > FAT32_MAX_FILE || dlc_max + (1ull << 20) > FAT32_MAX_FILE)) {
        /* around an eject the drive is not asked (fskind.c): said here, the start refuses it for a file of 4 GiB or more until it is known */
        chk_add(arr, "fat32", "warn", "In einer Minute noch einmal prüfen.", "%s", PS5TM_FS_UNSURE_WORDS);
      }
      /* a DLC package and FAT32, by the rule of the game's package: compressed (a level), a warning; stored (fpkg-raw), it holds the data and
         the package's own blocks, an error (review 30.11.2026); the same limit for both, the package's own blocks counted (1 MiB), so that a DLC just
         under 4 GB is not refused where a compressed one only warns (review 30.11.2026, second round) */
      const int dlc_fat32 = !strcmp(fs, "msdosfs") && dlc_max + (1ull << 20) > FAT32_MAX_FILE;
      if(dlc_fat32 && strcmp(op, "fpkg-raw")) {
        chk_add(arr, "fat32_dlc", "warn", "Wähle ein Laufwerk mit exFAT, wenn ein DLC-Paket über 4 GB wird.",
                "Das Ziel ist mit FAT32 formatiert und nimmt keine Datei über 4 GB auf. Ein gewähltes DLC hat %s Daten; wie klein sein Paket wird, weiß erst Dump Forge.",
                size_text(dlc_max, b1, sizeof(b1)));
      } else if(dlc_fat32) {
        chk_add(arr, "fat32_dlc", "error", "Wähle ein Laufwerk mit exFAT oder nimm den Haken bei diesem DLC heraus.",
                "Das Ziel ist mit FAT32 formatiert und nimmt keine Datei über 4 GB auf. Ein gewähltes DLC hat %s Daten.", size_text(dlc_max, b1, sizeof(b1)));
        errors++;
      }
    }
  }

  /* another job: the start has to wait, the queue can take it */
  int busy = 0;
  char why[160] = "";
  if(ps5tm_gameconvert_busy()) { busy = 1; snprintf(why, sizeof(why), "Es läuft gerade eine Konvertierung"); }
  else if(ps5tm_jobs_busy_except(PS5TM_JOB_GAMECONVERT, PS5TM_JOBS_NO_SMP, why, sizeof(why))) busy = 1;   /* no question to ShadowMountPlus at every key typed */
  if(busy) chk_add(arr, "busy", "warn", "In die Warteschlange gestellt, beginnt der Auftrag danach von selbst.", "%s. Der Start geht erst danach.", why);

  cJSON_AddBoolToObject  (root, "ok", 1);
  cJSON_AddBoolToObject  (root, "can_queue", errors == 0 && have_target);
  cJSON_AddBoolToObject  (root, "can_start", errors == 0 && have_target && !busy);
  cJSON_AddStringToObject(root, "stem", have_target ? stem : "");
  cJSON_AddNumberToObject(root, "name_bytes", (double)name_bytes);
  cJSON_AddNumberToObject(root, "name_limit", PS5TM_CVNAME_MAX - PS5TM_CVNAME_SUFFIX);
  return root;
}

/* The unsigned executables of a game folder, for the windows of converting and of packing into a new folder. */
cJSON *
ps5tm_fsign_info(const char *folder) {
  fsign_list_t l;
  memset(&l, 0, sizeof(l));
  if(folder && folder[0] == '/') ps5tm_fsign_scan(folder, NULL, &l);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddNumberToObject(o, "count", l.n);
  cJSON_AddNumberToObject(o, "refused", l.refused);
  cJSON_AddBoolToObject  (o, "capped", l.capped);
  cJSON_AddNumberToObject(o, "bytes", (double)l.elf_bytes);
  cJSON *a = cJSON_AddArrayToObject(o, "files");
  for(unsigned i = 0; i < l.n && i < 8; i++) cJSON_AddItemToArray(a, cJSON_CreateString(l.it[i].rel));
  ps5tm_fsign_free(&l);
  return o;
}

/* 1 while a conversion is under way. For the other file jobs' starts: only one
   of copy, conversion and ShadowMountPlus move/unpack runs at a time. */
int
ps5tm_gameconvert_busy(void) {
  pthread_mutex_lock(&g_lock);
  int busy = active_locked();
  pthread_mutex_unlock(&g_lock);
  return busy;
}

/* The reason in err when a copy or a ShadowMountPlus move/unpack is running; 0
   when none is. No lock of this file is held while asking: the others take
   theirs, and two jobs asking each other with their own lock held would wait
   on each other forever. */
static int
other_job_active(int ask_smp, char *err, size_t err_len) {
  char w[160];
  if(ps5tm_jobs_busy_except(PS5TM_JOB_GAMECONVERT, ask_smp ? 0 : PS5TM_JOBS_NO_SMP, w, sizeof(w))) {
    snprintf(err, err_len, "%s. Kopieren, Konvertieren und Verschieben laufen nicht gleichzeitig.", w);
    return 1;
  }
  return 0;
}

/* Claims the one place for a file job and starts the worker. Takes over a; frees it on every refusal. qid: the queue entry it runs for, or 0. */
static int
cv_launch(cv_args_t *a, const char *title_id, const char *name, const char *source, const char *op, const char *mode,
          const char *label, int qid, char *err, size_t err_len) {
  /* One file job at a time. Asked before this one is claimed, so a refusal
     leaves the last job's result on the page untouched. */
  if(other_job_active(1, err, err_len)) {
    free(a);
    return 409;
  }

  pthread_mutex_lock(&g_lock);
  if(active_locked()) {
    pthread_mutex_unlock(&g_lock);
    free(a);
    snprintf(err, err_len, "Es läuft schon eine Konvertierung.");
    return 409;
  }
  memset(&g_job, 0, sizeof(g_job));
  memset(&g_hints, 0, sizeof(g_hints));                /* the hints of the job before are not this one's */
  g_thread_live = 1;
  g_job.state = CV_SCANNING;
  snprintf(g_job.title_id, sizeof(g_job.title_id), "%s", title_id);
  snprintf(g_job.name, sizeof(g_job.name), "%s", name);
  snprintf(g_job.op, sizeof(g_job.op), "%s", op);
  snprintf(g_job.mode, sizeof(g_job.mode), "%s", mode);
  snprintf(g_job.source, sizeof(g_job.source), "%s", source);
  snprintf(g_job.target, sizeof(g_job.target), "%s", a->target);
  snprintf(g_job.drive, sizeof(g_job.drive), "%s", label);
  g_job.quick = a->quick;
  g_job.pack_kind = a->pack.kind;
  g_job.pack_level = a->pack.level;
  g_job.pack_runtime = a->pack.runtime;
  g_job.dlc_total = a->ndlc;
  g_job.qid = qid;
  if(qid && g_qres.qid == qid) g_qres.qid = 0;       /* an entry tried again: its earlier result is not this job's */
  g_job.started_ms = ps5tm_mono_ms();
  __atomic_store_n(&g_cancel, 0, __ATOMIC_RELEASE);
  pthread_mutex_unlock(&g_lock);

  /* A copy that claimed ITS place in the same instant: each of the two sees
     the other now, and both stand down — neither runs, which is safe, and the
     person starts again. (The check above and the claim are not one step; this
     closes the gap.) */
  if(other_job_active(0, err, err_len)) {
    pthread_mutex_lock(&g_lock);
    memset(&g_job, 0, sizeof(g_job));              /* idle again */
    g_thread_live = 0;
    pthread_mutex_unlock(&g_lock);
    free(a);
    return 409;
  }

  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  /* the AMPR index walk (amprindex.c) recurses with ~4 KB per folder level: never the small default stack */
  pthread_attr_setstacksize(&attr, 1024 * 1024);
  pthread_t th;
  char target_log[sizeof(g_job.target)];             /* for the log line: the thread owns a and g_job from here on */
  snprintf(target_log, sizeof(target_log), "%s", a->target);
  int rc = pthread_create(&th, &attr, cv_thread, a);
  pthread_attr_destroy(&attr);
  if(rc != 0) {
    free(a);
    cv_fail("Das Konvertieren ließ sich nicht starten.");
    pthread_mutex_lock(&g_lock);
    g_thread_live = 0;
    pthread_mutex_unlock(&g_lock);
    snprintf(err, err_len, "Das Konvertieren ließ sich nicht starten.");
    return 500;
  }
  PS5TM_INFO("game_convert_started", "Konvertieren von %s (%s) nach %s gestartet.",
             title_id, source, target_log);
  return 200;
}

/* What the plan worked out for this game and op: the game's own size, the number an image with packs is compared with (0 = no plan at hand); *payload
   (if given) the bytes of the game's files, which the bar of the measure pass is worked out from (0 = not known). */
static uint64_t
plan_raw_for(const char *title_id, const char *op, uint64_t *payload) {
  uint64_t v = 0, pl = 0;
  pthread_mutex_lock(&g_pc_lock);
  for(int i = 0; i < PLAN_SLOTS; i++) {
    if(!g_pc[i].valid || strcmp(g_pc[i].title_id, title_id)) continue;
    v = !strcmp(op, "ffpkg") && g_pc[i].ffpkg_bytes ? g_pc[i].ffpkg_bytes : g_pc[i].raw;
    pl = g_pc[i].payload;
    break;
  }
  pthread_mutex_unlock(&g_pc_lock);
  if(payload) *payload = pl;
  return v;
}

/* The links or special files the plan found in the game's folder (0: none; UINT_MAX: no plan at hand, the job counts them itself). */
static unsigned
plan_skip_for(const char *title_id) {
  unsigned v = UINT_MAX;
  pthread_mutex_lock(&g_pc_lock);
  for(int i = 0; i < PLAN_SLOTS; i++)
    if(g_pc[i].valid && !strcmp(g_pc[i].title_id, title_id)) { v = g_pc[i].skip_special; break; }
  pthread_mutex_unlock(&g_pc_lock);
  return v;
}

int
ps5tm_gameconvert_start(const char *title_id, const char *op, int ampr_index, const char *mount,
                        const char *mode, int quick, int whole, const char *name_tpl, const ps5tm_cvpack_t *pack, const ps5tm_cvdlc_t *dlc, int qid,
                        char *err, size_t err_len) {
  char name[128], source[256];
  if(!title_id || !op || !mount || !mode ||
     ps5tm_library_copy_info(title_id, name, sizeof(name), source, sizeof(source)) != 0) {
    snprintf(err, err_len, "Dieses Spiel lässt sich nicht konvertieren.");
    return 404;
  }
  if(ps5tm_image_settle_idle(source, PS5TM_JOB_GAMECONVERT, err, err_len) != 0) return 409;
  int can_exfat, can_ffpfsc, can_ffpkg, can_fpkg, can_ps4pkg;
  ops_for(source, title_id, &can_exfat, &can_ffpfsc, &can_ffpkg, &can_fpkg, &can_ps4pkg);
  int want_exfat = !strcmp(op, "exfat"), want_ffpkg = !strcmp(op, "ffpkg"), want_fpkg = is_fpkg_op(op), want_ps4pkg = is_ps4pkg_op(op);
  if(!op_offered(op, can_exfat, can_ffpfsc, can_ffpkg, can_fpkg, can_ps4pkg)) {
    snprintf(err, err_len, "Diese Umwandlung gibt es für dieses Spiel nicht.");
    return 400;
  }
  int whole_game = 0;                                        /* the PS4 package of a source marked as an update, by the person's word */
  if(want_ps4pkg) {
    char dv[40] = "";
    const int p4ok = ps5tm_dumpforge_builds_ps4pkg(1, dv, sizeof(dv));
    if(p4ok < 0) {                                           /* it runs and is busy: not known, so not begun */
      snprintf(err, err_len, "Dump Forge antwortet gerade nicht (es arbeitet vermutlich). Bitte gleich noch einmal versuchen.");
      return 409;
    }
    if(!p4ok) {      /* the one that runs too: a Dump Forge of the person's own may lack it */
      snprintf(err, err_len, "Dump Forge %s baut keine PS4-Pakete mit Trophäen. Dump Forge beenden: Dann startet die App die eingebaute Fassung, und die kann es.", dv);
      return 409;
    }
    /* What the plan greys out, the start refuses too, before Dump Forge is loaded only to say the same: a PS4 update, an add-on, a PS2 classic (read
       afresh: a queue entry may be hours old). "Das ist das ganze Spiel" lifts the one of an update, and the word goes to Dump Forge only for a source
       that says "update" now: a game needs no such word, and Dump Forge refuses it for anything else (28.12.2026). */
    char cw[400];
    int upd = 0;
    ps4pkg_category_why(source, is_dir(source), cw, sizeof(cw), &upd);
    if(cvops_ps4pkg_refused(cw, upd, whole)) {
      snprintf(err, err_len, "%s", cw);
      return 409;
    }
    whole_game = whole && upd;
    if(whole_game) {
      const int old = ps5tm_dumpforge_older_than("0.7.3", 1, dv, sizeof(dv));   /* the one that runs too, as above */
      if(old < 0) {
        snprintf(err, err_len, "Dump Forge antwortet gerade nicht (es arbeitet vermutlich). Bitte gleich noch einmal versuchen.");
        return 409;
      }
      if(old) {
        snprintf(err, err_len, "Dump Forge %s kennt „Das ist das ganze Spiel“ noch nicht, es braucht Version 0.7.3 oder neuer. Dump Forge beenden: Dann startet die App die eingebaute Fassung, und die kann es.", dv);
        return 409;
      }
    }
    if(dlc && dlc->n) {
      snprintf(err, err_len, "Eigene DLC-Pakete gibt es nur beim Format FPKG eines PS5-Spiels.");
      return 400;
    }
  }
  /* Packing while an image is written (19.11.2026): exfat and ffpkg of a PS5 game folder that is not in packs yet, written by Dump Forge */
  ps5tm_cvpack_t pk = { 0, 0, 0 };
  if(pack && pack->kind) {
    if(!want_exfat && !want_ffpkg) {
      snprintf(err, err_len, "Packen geht nur bei exFAT und ffpkg.");
      return 400;
    }
    if(!is_dir(source) || !can_fpkg) {                 /* a PS5 folder: an image has nothing to pack, a PS4 folder has no AMPR packs */
      snprintf(err, err_len, "PS4-Spiele haben keine AMPR-Packs: Packen geht nur bei PS5-Spielen.");
      return 409;
    }
    char why[400];
    pack_source_why(source_packs(source, 1), why, sizeof(why));
    if(why[0]) {
      snprintf(err, err_len, "%s", why);
      return 409;
    }
    char dv[40] = "";
    const int too_old = ps5tm_dumpforge_lacks_image_pack(1, dv, sizeof(dv));      /* the one that runs too: a Dump Forge of the person's own may be an old one */
    if(too_old < 0) {                                        /* it runs and is busy: not known, so not begun (28.12.2026) */
      snprintf(err, err_len, "Dump Forge antwortet gerade nicht (es arbeitet vermutlich). Bitte gleich noch einmal versuchen.");
      return 409;
    }
    if(too_old) {
      snprintf(err, err_len, "Dump Forge %s kann beim Konvertieren noch nicht packen, es braucht Version 0.5.6 oder neuer. Dump Forge beenden: Dann startet die App die eingebaute Fassung, und die kann es.", dv);
      return 409;
    }
    pk = *pack;
  }
  int unpack = 0;                                      /* packs in the game: Dump Forge decodes them first, Kraken Mount would refuse a package with packs */
  if(want_fpkg && !want_ps4pkg) {                      /* a PS4 game has no AMPR packs */
    const int packs = source_packs(source, is_dir(source));
    char why[400];
    fpkg_packs_why(packs, why, sizeof(why));           /* packs that cannot be looked at, or both kinds: the page greys the choice out too */
    if(why[0]) {
      snprintf(err, err_len, "%s", why);
      return 409;
    }
    if(packs == 1 || packs == 2) unpack = packs;
    char dv[40] = "";
    const int too_old = unpack == 2 ? ps5tm_dumpforge_lacks_zstd_unpack(1, dv, sizeof(dv)) : 0;   /* the one that runs too: a Dump Forge of the person's own may be an old one */
    if(too_old < 0) {                                        /* it runs and is busy: not known, so not begun (28.12.2026) */
      snprintf(err, err_len, "Dump Forge antwortet gerade nicht (es arbeitet vermutlich). Bitte gleich noch einmal versuchen.");
      return 409;
    }
    if(too_old) {
      snprintf(err, err_len, "Dump Forge %s kennt das Auspacken von zstd-Packs noch nicht, es braucht Version 0.5.0 oder neuer. Dump Forge beenden: Dann startet die App die eingebaute Fassung, und die kann es.", dv);
      return 409;
    }
  }

  /* DLC packages (format FPKG): each one listed in the game's dlc_emu.ini, and not of a game in packs (the DLC job cannot decode them) */
  unsigned char dlc_lic[PS5TM_CVDLC_MAX];                 /* which go through the helper folder (cv_run_dlc) */
  memset(dlc_lic, 0, sizeof(dlc_lic));
  if(dlc && dlc->n) {
    if(!want_fpkg) {
      snprintf(err, err_len, "Eigene DLC-Pakete gibt es nur beim Format FPKG.");
      return 400;
    }
    if(unpack) {
      snprintf(err, err_len, "Das Spiel liegt in AMPR-Packs: Eigene DLC-Pakete baut Dump Forge nur aus einem ungepackten Spiel.");
      return 409;
    }
    char dv[40] = "";
    const int too_old = ps5tm_dumpforge_older_than("0.6.1", 1, dv, sizeof(dv));   /* an older one ignores "dlc" and would scan the whole game again (audit 30.11.2026) */
    if(too_old < 0) {                                        /* it runs and is busy: not known, so not begun (28.12.2026) */
      snprintf(err, err_len, "Dump Forge antwortet gerade nicht (es arbeitet vermutlich). Bitte gleich noch einmal versuchen.");
      return 409;
    }
    if(too_old) {
      snprintf(err, err_len, "Dump Forge %s baut noch keine eigenen DLC-Pakete, es braucht Version 0.6.1 oder neuer. Dump Forge beenden: Dann startet die App die eingebaute Fassung, und die kann es.", dv);
      return 409;
    }
    cv_dlc_t *have = calloc(PS5TM_DLC_MAX, sizeof(*have));
    if(!have) { snprintf(err, err_len, "Kein Speicher."); return 500; }
    /* the DLC folders are looked into only when a DLC without data takes another way (dlc_df_way), and then only for a first file:
       the start runs on a connection thread with the drive gate held (review 30.11.2026) */
    const int df_way = dlc_df_way();
    int gate = ps5tm_drive_enter(source);
    const int nh = gate == 0 ? -1 : dlc_list(source, is_dir(source), have, PS5TM_DLC_MAX, df_way ? 2 : 0);
    ps5tm_drive_leave(gate);
    int unknown = nh < 0 ? 0 : -1;
    for(int i = 0; i < dlc->n && unknown < 0; i++) {
      int found = 0;
      for(int m = 0; m < nh; m++)
        if(!strcmp(have[m].e.content_id, dlc->id[i])) {
          found = 1;
          if(i < PS5TM_CVDLC_MAX && dlc_needs_helper(&have[m], df_way)) dlc_lic[i] = 1;   /* built from a helper folder (cv_run_dlc) */
        }
      if(!found) unknown = i;
    }
    free(have);
    if(nh < 0) { snprintf(err, err_len, "Das Laufwerk wird gerade ausgeworfen. Bitte gleich noch einmal."); return 409; }
    if(unknown >= 0) {
      snprintf(err, err_len, "Das DLC %s steht nicht in der dlc_emu.ini des Spiels.", dlc->id[unknown]);
      return 400;
    }
  }

  int ps4 = ps4_folder(source);
  /* a PS4 image (known by its id) as well as a PS4 folder: for ShadowMountPlus and as a backup only on a plugged-in drive (review 14.12.2026); not the
     PS4 package (an image of nothing ShadowMountPlus mounts) */
  if((ps4 || !strncmp(title_id, "CUSA", 4)) && !want_fpkg && strcmp(mode, "kraken") && !image_drive_ok(mount)) {
    snprintf(err, err_len, "Das Abbild eines PS4-Spiels darf nur auf ein USB- oder M.2-Laufwerk, nie in den "
             "Speicher der Konsole: Ein PS4-Titel von dort bringt die Konsole zum Absturz.");
    return 400;
  }
  dimg_info_t pi;
  if(ps4) {
    if(dimg_check(source, NULL, &pi, err, err_len) != 0) return 409;
    if(strcmp(pi.title_id, title_id) != 0) {
      snprintf(err, err_len, "Die param.sfo im Ordner nennt %s, nicht %s.", pi.title_id, title_id);
      return 409;
    }
  }

  if(want_ps4pkg) {                                    /* said before the package is written, not after it (ps4pkg_sfo_odd) */
    char odd[40] = "";
    if(ps4pkg_sfo_odd(source, odd, sizeof(odd))) {
      snprintf(err, err_len, "Das Feld %s der param.sfo dieses Spiels hat nicht die übliche Form. Ein PS4-Paket damit kann die Konsole bei der Installation ausschalten: bitte als Abbild konvertieren.", odd);
      return 409;
    }
  }
  /* Every job of Dump Forge, also the plain package that asks for no version above: one that runs and is silent takes no job, and the thread would find that
     out only after the start was answered with "started" (the queue then gave the entry up at once instead of trying again, 28.12.2026). Not while a
     conversion of the app runs: that is said first, in cv_launch. */
  if((want_fpkg || pk.kind) && !ps5tm_gameconvert_busy() && ps5tm_dumpforge_probe() < 0) {
    snprintf(err, err_len, "Dump Forge antwortet gerade nicht (es arbeitet vermutlich). Bitte gleich noch einmal versuchen.");
    return 409;
  }
  cv_args_t *a = calloc(1, sizeof(*a));
  if(!a) { snprintf(err, err_len, "Kein Speicher."); return 500; }
  char label[40], dir[128], stem[PS5TM_CVNAME_MAX + 1];
  a->folder = is_dir(source);
  a->ampr = a->folder && ampr_index && !ps4 && !want_fpkg && !pk.kind;   /* Dump Forge writes the AMPR index into its package and into packs itself */
  a->quick = quick ? 1 : 0;
  a->unpack = unpack;
  a->whole = whole_game;
  a->pack = pk;
  a->pack_raw = pk.kind ? plan_raw_for(title_id, op, &a->pack_src) : 0;
  a->plan_skip_special = a->folder ? plan_skip_for(title_id) : 0;
  if(dlc && want_fpkg) {
    a->ndlc = dlc->n > PS5TM_CVDLC_MAX ? PS5TM_CVDLC_MAX : dlc->n;
    for(int i = 0; i < a->ndlc; i++) { snprintf(a->dlc[i], sizeof(a->dlc[i]), "%s", dlc->id[i]); a->dlc_lic[i] = dlc_lic[i]; }
  }
  {
    char version[40], eerr[200] = "";
    game_version(title_id, version, sizeof(version));
    if(result_stem(name_tpl, op, title_id, name, version, source, a->folder, stem, sizeof(stem), NULL, eerr, sizeof(eerr)) != 0) {
      free(a);
      snprintf(err, err_len, "%s", eerr);
      return 400;
    }
    if(want_fpkg && strlen(stem) > FPKG_NAME_MAX) {
      free(a);
      snprintf(err, err_len, "Dump Forge nimmt nur Namen bis %d Bytes ohne „.pkg“; dieser hat %zu. Bitte den Namen kürzen.", FPKG_NAME_MAX, strlen(stem));
      return 400;
    }
    if(pk.kind && strlen(stem) > FPKG_NAME_MAX) {
      free(a);
      snprintf(err, err_len, "Dump Forge nimmt beim Packen nur Namen bis %d Bytes ohne „%s“; dieser hat %zu. Bitte den Namen kürzen.", FPKG_NAME_MAX, op_ext(op), strlen(stem));
      return 400;
    }
  }
  if(drive_base(mount, a->base, sizeof(a->base), label, sizeof(label)) != 0 ||
     dest_dir_op(a->base, mode, op, dir, sizeof(dir)) != 0 ||
     snprintf(a->target, sizeof(a->target), "%s/%s%s", dir, stem,
              want_fpkg ? ".pkg" : want_exfat ? ".exfat" : want_ffpkg ? ".ffpkg" : ".ffpfsc") >= (int)sizeof(a->target)) {
    free(a);
    snprintf(err, err_len, "Dieses Ziel gibt es nicht.");
    return 400;
  }
  if(target_state(a->target) == 1) {
    snprintf(err, err_len, "Am Ziel gibt es %s schon.", a->target);
    free(a);
    return 409;
  }
  ps5tm_gamestate_t gs;
  ps5tm_gamestate_get(&gs);
  if(gs.title_id[0] && !strcmp(gs.title_id, title_id)) {
    free(a);
    snprintf(err, err_len, "Das Spiel läuft gerade. Bitte erst beenden.");
    return 409;
  }

  snprintf(a->title_id, sizeof(a->title_id), "%s", title_id);
  snprintf(a->op, sizeof(a->op), "%s", op);
  snprintf(a->source, sizeof(a->source), "%s", source);
  /* The one file inside the container, named after the title id as MkPFS
     does; the extension says what it is. */
  if(a->folder) snprintf(a->inner, sizeof(a->inner), "%s.exfat", title_id);
  else {
    char e[12];
    snprintf(e, sizeof(e), "%s", ext_of(source));
    for(char *p = e; *p; p++) if(*p >= 'A' && *p <= 'Z') *p = (char)(*p + 32);
    snprintf(a->inner, sizeof(a->inner), "%s%s", title_id, e);
  }
  /* A folder of a PS4 title with a param.json of its own is no "PS4 folder" (ps4_folder), but its param.sfo goes into the image too: an overlay with that
     file alone, when it has add-on service ids to blank (sfosafe.h; review 22.12.2026: only the folder without a param.json got them blanked) */
  int lay = cvops_overlay(ps4, a->folder, a->folder && ps4_sfo(source), op, a->pack.kind != 0, title_id);
  /* An image with packs is written by Dump Forge from the folder as it is: a blanked param.sfo of ours would not reach it. A field that would have to be
     blanked is therefore a reason against this start, said before anything is written (review 22.12.2026, second round). */
  if(lay == CVOPS_OVERLAY_SFO_CHECK) {
    if(dimg_sfo_addcont_bad(source)) {
      free(a);
      snprintf(err, err_len, "Die param.sfo dieses Spiels hat ein fehlerhaftes Feld SERVICE_ID_ADDCONT_ADD. Beim Packen lässt es sich nicht leeren, und ein Abbild damit kann die Konsole ausschalten: bitte ohne Packen konvertieren.");
      return 409;
    }
    lay = CVOPS_OVERLAY_NONE;
  }
  const int sfo_only = lay == CVOPS_OVERLAY_SFO;
  /* the PS4 package reads the folder as it is (Dump Forge 0.7.1 reads its param.sfo and blanks them itself, and the finished package is read once more:
     df_result_ok; the param.json overlay is for the images) */
  if(lay == CVOPS_OVERLAY_NONE) return cv_launch(a, title_id, name, source, op, mode, label, qid, err, err_len);

  /* A PS4 folder: the folder with our param.json (and a repaired npbind.dat, if needed) laid over it, as for a dump; a folder of a PS4 title that has a
     param.json of its own: only its param.sfo, when a field in it is to be blanked (sfo_only).
     The overlay is written only once this job may start, and the worker removes it when it is over.
     One start at a time: the overlay folder is named after the title, so two starts of the same title at once (a double
     click, the page and the fullscreen app) would both write it, and the one that is then refused would delete it under
     the one that runs. The first start has claimed the place when cv_launch returns; the second then sees it busy. */
  static pthread_mutex_t ps4_start_lock = PTHREAD_MUTEX_INITIALIZER;
  pthread_mutex_lock(&ps4_start_lock);
  int rc, busy, repaired = 0, blanked = 0;
  char overlay[256];
  if(other_job_active(1, err, err_len)) { free(a); rc = 409; goto ps4_done; }
  pthread_mutex_lock(&g_lock);
  busy = active_locked();
  pthread_mutex_unlock(&g_lock);
  if(busy) { snprintf(err, err_len, "Es läuft schon eine Konvertierung."); free(a); rc = 409; goto ps4_done; }
  snprintf(a->overlay, sizeof(a->overlay), "%s/dump-image/%s", PS5TM_DATA_DIR, title_id);
  /* what a job that was cut off (power) left in the folder would be laid over this one too: only the param.sfo is written here (review 22.12.2026).
     No job runs, and this start holds the lock. */
  if(sfo_only) dimg_remove_overlay(a->overlay);
  const int wrc = sfo_only ? dimg_write_sfo_overlay(source, a->overlay, &blanked, err, err_len)
                           : dimg_write_overlay(source, NULL, a->overlay, &pi, &repaired, &blanked, err, err_len);
  if(wrc != 0) {
    dimg_remove_overlay(a->overlay);
    free(a);
    rc = wrc == DIMG_ERR_APP ? 500 : 409;             /* the game's own files are the reason, or the app could not write its own (review 22.12.2026: 500 for both) */
    goto ps4_done;
  }
  if(sfo_only && !blanked) a->overlay[0] = 0;          /* nothing to lay over: the folder as it is, as before */
  else {
    snprintf(a->roots[0], sizeof(a->roots[0]), "%s", source);
    snprintf(a->roots[1], sizeof(a->roots[1]), "%s", a->overlay);
    a->nroots = 2;
  }
  {
    /* an id or version field that is not as the tools write it: the installer refuses a package with such a file. The image keeps the dump's file, said here. */
    char odd[40] = "";
    const int what = dimg_sfo_odd_field(source, a->overlay[0] ? a->overlay : NULL, odd, sizeof(odd));
    if(what == 1)
      PS5TM_WARN("ps4_image_sfo_odd", "PS4-Ordner %s: Das Feld %s der param.sfo hat nicht die übliche Form; das Abbild übernimmt die Datei, wie sie ist.", title_id, odd);
    else if(what == 2)                                 /* only a folder with its own param.json comes this far with one (dimg_write_sfo_overlay) */
      PS5TM_WARN("ps4_image_sfo_damaged", "PS4-Ordner %s: Die param.sfo ist beschädigt und lässt sich nicht prüfen; das Abbild übernimmt die Datei, wie sie ist.", title_id);
  }
  if(!sfo_only)
    PS5TM_INFO("ps4_image", "PS4-Ordner %s: param.json aus der param.sfo gebaut%s.", title_id,
               repaired ? ", npbind.dat-Prüfsumme korrigiert" : "");
  if(blanked)
    PS5TM_INFO("ps4_image_sfo", "PS4-Ordner %s: %d fehlerhafte(s) Feld(er) SERVICE_ID_ADDCONT_ADD in der param.sfo des Abbilds geleert; der Ordner bleibt, wie er ist.", title_id, blanked);
  snprintf(overlay, sizeof(overlay), "%s", a->overlay);
  rc = cv_launch(a, title_id, name, source, op, mode, label, qid, err, err_len);
  if(rc != 200 && overlay[0]) dimg_remove_overlay(overlay);        /* cv_launch freed a; the worker would have removed it otherwise */
ps4_done:
  pthread_mutex_unlock(&ps4_start_lock);
  return rc;
}


cJSON *
ps5tm_gameconvert_status(void) {
  pthread_mutex_lock(&g_lock);
  cv_job_t j = g_job;
  pthread_mutex_unlock(&g_lock);

  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject  (root, "ok", 1);
  cJSON_AddStringToObject(root, "state", k_state[j.state]);
  cJSON_AddBoolToObject  (root, "active", j.state >= CV_SCANNING && j.state <= CV_VERIFYING);
  if(j.state == CV_IDLE) return root;
  cJSON_AddStringToObject(root, "title_id", j.title_id);
  cJSON_AddStringToObject(root, "name", j.name);
  cJSON_AddStringToObject(root, "op", j.op);
  cJSON_AddStringToObject(root, "verify", j.quick ? "quick" : "full");
  if(j.pack_kind) {                                        /* the game is packed while it is written (Dump Forge): the pages say so, and show no sizes of the writing bar */
    cJSON_AddStringToObject(root, "pack", j.pack_kind == 2 ? "zstd" : "lz4");
    cJSON_AddNumberToObject(root, "pack_level", j.pack_level);
    if(j.pack_kind == 1) cJSON_AddStringToObject(root, "pack_runtime", j.pack_runtime == 1 ? "ampr_emu" : "ng");
  }
  cJSON_AddStringToObject(root, "mode", j.mode);
  cJSON_AddStringToObject(root, "source", j.source);
  cJSON_AddStringToObject(root, "target", j.target);
  cJSON_AddStringToObject(root, "drive", j.drive);
  cJSON_AddNumberToObject(root, "total_bytes", (double)j.total_bytes);
  cJSON_AddNumberToObject(root, "done_bytes", (double)j.done_bytes);
  cJSON_AddNumberToObject(root, "files", j.files);
  if(j.output_bytes) cJSON_AddNumberToObject(root, "output_bytes", (double)j.output_bytes);
  if(j.error[0]) cJSON_AddStringToObject(root, "error", j.error);
  /* The result read back: how big it is and how far the reading has come. */
  if(j.check_total) {
    cJSON_AddNumberToObject(root, "check_total_bytes", (double)j.check_total);
    cJSON_AddNumberToObject(root, "check_done_bytes", (double)j.check_done);
  }
  /* The measure pass of an image with packs: an estimate of how far it has come, in Dump Forge's own count, not the game's bytes (the pages show a percentage and a time to go). */
  if(j.state == CV_SCANNING && j.pack_kind && j.meas_total) {
    cJSON_AddNumberToObject(root, "measure_done_bytes", (double)j.meas_done);
    cJSON_AddNumberToObject(root, "measure_total_bytes", (double)j.meas_total);
  }
  if(j.dlc_total) {                                         /* DLC packages after the game's package (30.11.2026) */
    static const char *const k_dlc[] = { "waiting", "running", "done", "failed", "cancelled" };
    cJSON *d = cJSON_AddObjectToObject(root, "dlc");
    cJSON_AddNumberToObject(d, "total", j.dlc_total);
    cJSON_AddNumberToObject(d, "done", j.dlc_done);
    cJSON_AddNumberToObject(d, "built", j.dlc_built);
    cJSON_AddStringToObject(d, "state", k_dlc[j.dlc_state >= 0 && j.dlc_state <= 4 ? j.dlc_state : 0]);
    if(j.dlc_cur[0]) cJSON_AddStringToObject(d, "current", j.dlc_cur);
    if(j.dlc_msg[0]) cJSON_AddStringToObject(d, "message", j.dlc_msg);
  }
  if(j.sums[0]) cJSON_AddStringToObject(root, "sums", j.sums);
  if(j.note[0]) cJSON_AddStringToObject(root, "note", j.note);
  {
    /* what Dump Forge said that the person should hear (dfhints.h): while the job runs and after it, until the next one starts */
    pthread_mutex_lock(&g_lock);
    cJSON *ha = j.started_ms == g_job.started_ms ? ps5tm_dfhints_json(&g_hints) : NULL;    /* not those of a job that started since the copy above */
    pthread_mutex_unlock(&g_lock);
    if(ha) cJSON_AddItemToObject(root, "hints", ha);
  }
  uint64_t end = j.finished_ms ? j.finished_ms : ps5tm_mono_ms();
  cJSON_AddNumberToObject(root, "elapsed_s", (double)((end - j.started_ms) / 1000));
  cJSON_AddNumberToObject(root, "started_ms", (double)j.started_ms);   /* the monotonic clock: which "Original danach" entry is this job's (armed_ms) */
  if(j.qid) cJSON_AddNumberToObject(root, "queue_id", j.qid);
  /* The steps with the time each took (13.11.2026): "done", "now" (running), "stopped" (the job ended in it) or "todo". */
  {
    static const char *const k_stage[5] = { "scan", "write", "verify", "rename", "dlc" };
    uint64_t at[5] = { j.started_ms, j.t_write_ms, j.t_verify_ms, j.t_rename_ms, j.t_dlc_ms };
    /* the DLC packages (format FPKG, 30.11.2026): a step of their own when some were chosen; left out of a job that ended before them */
    const int n_stages = j.dlc_total && (j.t_dlc_ms || !j.finished_ms) ? 5 : 4;
    cJSON *sa = cJSON_AddArrayToObject(root, "stages");
    for(int i = 0; i < n_stages; i++) {
      uint64_t to = 0;                                    /* when the step ended: the start of the next one that began, else the job's end */
      for(int k = i + 1; k < n_stages && !to; k++) if(at[k]) to = at[k];
      int begun = at[i] != 0, later = to != 0;
      const char *st = !begun ? "todo" : later ? "done" : j.finished_ms ? (j.state == CV_DONE ? "done" : "stopped") : "now";
      if(i == 4 && begun && j.finished_ms && (j.dlc_state == 3 || j.dlc_state == 4)) st = "stopped";   /* the job is done, its DLC are not */
      if(!to) to = end;
      cJSON *o = cJSON_CreateObject();
      cJSON_AddStringToObject(o, "id", k_stage[i]);
      cJSON_AddStringToObject(o, "state", st);
      cJSON_AddNumberToObject(o, "ms", begun && to > at[i] ? (double)(to - at[i]) : 0);
      cJSON_AddItemToArray(sa, o);
    }
  }
  if(j.state == CV_WRITING && j.rate > 0) {
    cJSON_AddNumberToObject(root, "bytes_per_s", j.rate);
    if(j.total_bytes > j.done_bytes)
      cJSON_AddNumberToObject(root, "eta_s", (double)(j.total_bytes - j.done_bytes) / j.rate);
  } else if(j.state == CV_SCANNING && j.pack_kind && j.meas_total > j.meas_done && j.rate > 0) {
    /* only the time to go: the pass counts zstd's files twice, so its speed in bytes would not be the game's */
    cJSON_AddNumberToObject(root, "eta_s", (double)(j.meas_total - j.meas_done) / j.rate);
  } else if(j.state == CV_VERIFYING && j.crate > 0) {
    cJSON_AddNumberToObject(root, "bytes_per_s", j.crate);
    if(j.check_total > j.check_done)
      cJSON_AddNumberToObject(root, "eta_s", (double)(j.check_total - j.check_done) / j.crate);
  }
  return root;
}

int
ps5tm_gameconvert_cancel(int expect_qid) {
  /* set under the lock that saw the job: a cancel arriving as one job ends must not hit the next */
  pthread_mutex_lock(&g_lock);
  int active = state_active_locked();                /* not the place held for the thread's cleanup: that job has ended */
  /* expect_qid >= 0: the entry of the queue the person saw (0 = a job that is not from the queue); another job is not cancelled */
  int other = active && expect_qid >= 0 && g_job.qid != expect_qid;
  if(active && !other) __atomic_store_n(&g_cancel, 1, __ATOMIC_RELEASE);
  pthread_mutex_unlock(&g_lock);
  return other ? -2 : active ? 0 : -1;
}
