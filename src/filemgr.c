/* The file manager (06.10.2026). The user chose all of it: looking and downloading, uploading and new folders,
 * copying, moving and renaming, and deleting. Until 01.11.2026 only on the drives and in /data; since then, as the
 * user asked, everywhere, the system folders and the app's own folder included. What the console's file systems
 * refuse (a read-only /system, say) comes back as their error.
 *
 * Since 11.12.2026, as the user asked ("wirklich alles"), the system itself too: "/", the folders right below "/" and
 * /mnt, and a mounted drive as a whole (/user, /system, /data, /mnt/usb0 ...) may be changed; the pages warn in the
 * system area (system_area: everything but /data, the USB and M.2 drives and NTFS). What stays out of reach is only
 * what no one can mean (write_root, no_links, special_fs, drive_absent): renaming or deleting "/" itself, /dev and /proc
 * and every device or process file system, any path with a link in it (a link pointing elsewhere must not carry a
 * change there), and the folder of a USB or M.2 drive that is not plugged in (what is written there fills the small
 * system partition). A path to be changed must be plain (absolute, no "." or ".." parts, no doubled slashes). Copying
 * and deleting never follow a link and never enter another drive: deleting a drive as a whole empties it, its folder
 * stays (the kernel keeps a mount point).
 *
 * Looking is allowed everywhere: listing a folder, downloading a regular file (a device file is refused, so /dev
 * cannot be read endlessly).
 *
 * Copying, moving and deleting run as one job at a time on a thread of their own, with a bar (bytes done of total),
 * the current file and Abbrechen. A name that is taken is asked about first (Ersetzen / Beide behalten / Überspringen / Abbrechen, FM_C_*), so
 * nothing is overwritten without that answer.
 * A copy that fails or is cancelled removes what it had written of the item it was at (that item's target is the
 * job's own: it did not exist before). Moving within one drive is a rename; across drives it is a copy, and the
 * source is deleted only when its copy is complete. Deleting needs the token of its plan, which the page gets after
 * showing what goes (one use, ten minutes, exactly that list), like deleting a game (gamedelete.c).
 *
 * Paths in the API are the console's; FM_ROOT puts them below a folder of a host test's own. */

#include <ctype.h>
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
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "archive.h"
#include "ioerr.h"
#include "ntfsvol.h"
#include "smbvol.h"
#include "ps5tm.h"
#include "syncdir.h"
#include "third_party/cJSON.h"
#include "third_party/ntfsb/ntfs.h"

#ifndef FM_ROOT
#define FM_ROOT          ""
#endif
#ifndef FM_TOKEN_MS
#define FM_TOKEN_MS      600000          /* a delete plan's token is good for ten minutes */
#endif
#ifndef FM_TRUNC_STEP
#define FM_TRUNC_STEP    (512ll << 20)   /* a big file is shortened in such steps before it is removed (the bar moves) */
#endif
#define FM_PATH          1024
#define FM_NAME          256
#define FM_LIST_MAX      3000            /* entries shown of one folder */
#define FM_SEL_MAX       100             /* items in one copy, move or delete */
#define FM_DEPTH         64
#define FM_COUNT_MAX     1000000         /* entries counted for one job */
#define FM_BUF           (1u << 20)
#define FM_SPACE_SPARE   (4ull << 20)    /* left free on the target beyond what is copied */
#define UPLOAD_EXT       ".ps5cc-hochladen"

enum { FM_IDLE, FM_COUNTING, FM_COPYING, FM_DELETING, FM_DONE, FM_FAILED, FM_CANCELLED };
static const char *const k_state[] = { "idle", "counting", "copying", "deleting", "done", "failed", "cancelled" };

typedef struct {
  int      state;
  char     kind[8];                       /* "copy", "move", "delete", "unpack" */
  char     dest[FM_PATH];
  char     from[FM_PATH];                 /* the folder all entries come from; "" when they come from several */
  char     current[FM_PATH];
  char     error[800];
  char     note[800];                     /* up to four sentences after a copy or move (NTFS: also originals kept because they were read) */
  uint64_t bytes_total, bytes_done, files_total, files_done;
  /* folders (test 13.12.2026: 200,000 empty folders showed "0 von 0 Dateien" for ten minutes): counted by the job's own count, gone in a delete */
  uint64_t folders_total, folders_done;
  unsigned items, items_done, skipped;
  unsigned secrets;                       /* of skipped: the saved passwords (fm_secret) */
  uint64_t started_ms, finished_ms;
  /* speed (04.11.2026): a sample of the bytes done every second or more, smoothed; rate_ms/rate_bytes are the last sample */
  double   rate_bps;
  uint64_t rate_ms, rate_bytes;
  /* it writes to an NTFS drive (its target is one, or it deletes there): stopped when a Kraken Mount sent by hand takes the drives over, and
     kraken_stop says that this was the reason (ps5tm_filemgr_ntfs_taken, 19.12.2026) */
  int      ntfs_writes, kraken_stop;
} fm_job_t;

/* Why a job or an upload onto an NTFS drive stopped without "Abbrechen" (ps5tm_filemgr_ntfs_taken). The dictionaries have it as "<this> {0}",
   with the note of the cancel behind it. */
#define FM_KRAKEN_STOP "Ein selbst geladenes Kraken Mount hat die NTFS-Laufwerke übernommen; die App schreibt nicht weiter darauf."

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_upload_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_up_sweeping;                 /* atomic: up_left_sweep holds g_upload_lock (a short look, no upload): an upload waits for it */
/* Uploads under way (under g_lock). Counted as a file-manager job towards everyone else, so that a move, copy,
   conversion or delete does not start beside a file that is still arriving (audit 11.11.2026, F-04). */
static int g_uploads;
/* Requests under way that read from the console's files for their whole time: folder list, view, size and download (under g_lock; with_read below).
   They run in the thread of the request and are no job, so nothing knew of them: an eject of a drive, started in the file manager while the page stood in
   a folder of that drive (a size count of up to eight seconds, a long download), cut the drive off under a read (21.11.2026). */
static int g_reads;
static fm_job_t        g_job;
static int             g_cancel;

static struct {
  char     token[33];
  char    *list;                          /* the plan's paths, one per line */
  char    *ids;                           /* their device and inode, one "dev:ino" per line (review 31.10.2026) */
  uint64_t until_ms;
  uint64_t files, bytes;                  /* what the plan counted (12.12.2026: the delete takes them for its bar instead of counting again) */
  uint64_t folders;                       /* all folders below the paths, these included (13.12.2026: the bar of a delete of only folders) */
  int      partial;                       /* the plan ran out of time: the job counts first */
} g_tok;

/* What to do with a name the target already has (04.11.2026): nothing asked yet (the request is refused with the list),
   replace (a file is written beside and renamed over; a folder is merged, its files replaced), keep both (the new one gets
   "name (2)"), skip (the entry is left out). */
enum { FM_C_NONE = 0, FM_C_REPLACE, FM_C_KEEP, FM_C_SKIP };

typedef struct {
  char     kind[8];
  char     dest[FM_PATH];
  int      conflict;
  unsigned n;
  char   (*src)[FM_PATH];
  char    *buf;                       /* this job's copy buffer; the job frees it (not g_buf: a next job may own that by then) */
  /* Copy and move count what they take in the job, not in the request (12.12.2026: a folder of 205,000 files on a USB stick took the
     request past the two minutes the pages wait; the full-screen app stood still and nothing was copied). */
  int      count_first;
  unsigned char how[FM_SEL_MAX];      /* per entry: 1 = counted for the room it needs, 2 = for the bar only (a rename), 0 = not at all */
  int      needs_room;                /* the counted bytes must fit into the target (not for renames on one drive) */
  uint64_t folders_total;             /* a delete: the folders its plan counted (all of them, for the bar); 0 when unknown */
  /* what job_count found per entry (14.12.2026): a move on one drive adds these after its rename instead of counting the moved tree again
     (that second count had no deadline and no "Abbrechen", and ran minutes on a tree of 205,000 files) */
  uint64_t cnt_files[FM_SEL_MAX], cnt_bytes[FM_SEL_MAX];
  unsigned char counted[FM_SEL_MAX];
  /* its NTFS drives, held from its start to its end, also through a hand-over to a Kraken Mount sent by hand (ps5tm_ntfs_pin, 19.12.2026) */
  ps5tm_ntfsvol_t *pins[PS5TM_NTFS_MAX];
  unsigned npins;
  /* unpacking an archive (fm_unpack.inc): the room it takes, and whether the archive goes afterwards */
  uint64_t need;
  int      del_after;
} fm_args_t;

/* NTFS drives (/ntfsN/..., 23.11.2026) and network shares and FTP servers (/smb/<name>/..., /ftp/<name>/..., /dav/<name>/..., 21.12.2026): fm_ntfs.inc, included further down where the job's
   parts are defined; the connections themselves: fm_net.inc. */
static int  fmn_away_path(const char *p);
static int  smb_refused(int fd, const char *p, const char *what);
static const char *net_read_only(const char *p);  /* the sentence for a share or a server */
static const char *net_copy_first(const char *p);
static void fmnet_places(cJSON *arr);
static void fmn_places(cJSON *arr);
static void fmn_handle_list(int fd, const char *p);
static void fmn_handle_download(int fd, const char *p);
static void fmn_handle_view(int fd, const char *p, size_t max);
static void fmn_handle_size(int fd, const char *p);
static void fmn_handle_mkdir(int fd, const char *dir, const char *name);
/* The answer to an upload. The upload functions only fill it; the caller sends it once the upload lock and the count are given back
   (audit 30.11.2026): the page sends the next file of its queue the moment it has an answer, and found the last one still counted
   ("upload_busy"). */
typedef struct { int status; cJSON *obj; char code[24]; char msg[500]; } up_reply_t;
static void up_err(up_reply_t *r, int status, const char *code, const char *msg);
static void up_left_sweep(void);
static void mkdir_taken(int fd, const char *path, int is_dir);
static int fmn_upload_check(const char *dir, const char *name_in, const char *conflict, uint64_t total, int *status, const char **code,
                            char *msg, size_t mn);
static void fmn_receive_upload(int fd, const char *dir, const char *name, const char *conflict, const char *prefix, size_t prefix_len,
                               size_t total, up_reply_t *rep);
static int  fmn_job_has_ntfs(const fm_args_t *a);
static int  fmn_copy_check(fm_args_t *a, int move, cJSON *conflicts, uint64_t *bytes, uint64_t *files, char *err, size_t en);
static int  fmn_delete_check(const fm_args_t *a, int count, uint64_t deadline_ms, int *partial, uint64_t *bytes, uint64_t *files, uint64_t *dirs, uint64_t *tree, char *err,
                             size_t en);
static void fmn_identity(const char *vpath, char *out, size_t n);
static void fmn_run_copy(fm_args_t *a, int move);
static void fmn_run_delete(fm_args_t *a);


/* ------------------------------------------------------------------ paths */

static int
ends_with(const char *s, const char *tail) {
  size_t a = strlen(s), b = strlen(tail);
  return a >= b && !strcmp(s + a - b, tail);
}

/* Absolute, plain, short enough, no control characters. "/" itself is plain. */
static int
path_plain(const char *p) {
  if(!p || p[0] != '/' || strlen(p) >= FM_PATH - 64) return 0;
  if(!strcmp(p, "/")) return 1;
  if(strstr(p, "//") || strstr(p, "/./") || strstr(p, "/../") || ends_with(p, "/.") || ends_with(p, "/..") ||
     ends_with(p, "/"))
    return 0;
  for(const unsigned char *c = (const unsigned char *)p; *c; c++)
    if(*c < 0x20 || *c == 0x7f) return 0;
  return 1;
}

/* A name for a new file or folder: one part, not "." or "..", no slash, no control character. */
static int
name_ok(const char *n) {
  if(!n || !n[0] || strlen(n) >= FM_NAME || !strcmp(n, ".") || !strcmp(n, "..")) return 0;
  for(const unsigned char *c = (const unsigned char *)n; *c; c++)
    if(*c < 0x20 || *c == 0x7f || *c == '/' || *c == '\\') return 0;
  return 1;
}

/* A name as the page gets it in a JSON answer: every byte that is not well-formed UTF-8 (a stick written by a tool with another code
   page, a hostile image) becomes U+FFFD. cJSON copies bytes as they are, and a JSON text that is no UTF-8 breaks strict readers
   (Python's json, a native client) for the whole folder. 1 when something was replaced; such a name cannot be addressed again by the
   page (the path it would send holds the replacement), so the entry is shown but not offered for changing. */
static int
name_for_json(char *out, size_t n, const char *s) {
  size_t o = 0;
  int bad = 0;
  const unsigned char *p = (const unsigned char *)s;
  while(*p && o + 4 < n) {
    int len = 0;
    if(*p < 0x80) len = 1;
    else {
      int k = 0;
      unsigned cp = 0;
      if(*p >= 0xC2 && *p <= 0xDF)      { k = 1; cp = *p & 0x1F; }
      else if(*p >= 0xE0 && *p <= 0xEF) { k = 2; cp = *p & 0x0F; }
      else if(*p >= 0xF0 && *p <= 0xF4) { k = 3; cp = *p & 0x07; }
      int good = k > 0;
      for(int i = 1; good && i <= k; i++) {
        if((p[i] & 0xC0) != 0x80) good = 0;
        else cp = (cp << 6) | (p[i] & 0x3F);
      }
      if(good && ((k == 2 && (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF))) || (k == 3 && (cp < 0x10000 || cp > 0x10FFFF)))) good = 0;
      len = good ? k + 1 : 0;
    }
    if(len) { memcpy(out + o, p, (size_t)len); o += (size_t)len; p += len; }
    else { memcpy(out + o, "\xEF\xBF\xBD", 3); o += 3; p++; bad = 1; }
  }
  out[o] = 0;
  return bad || *p;
}

/* Where the console's path p lies on this system (FM_ROOT before it). */
static int
real_path(const char *p, char *out, size_t n) {
  int w = snprintf(out, n, "%s%s", FM_ROOT, p);
  return w > 0 && (size_t)w < n ? 0 : -1;
}

static int
join(const char *dir, const char *name, char *out, size_t n) {
  int w = snprintf(out, n, "%s/%s", strcmp(dir, "/") ? dir : "", name);
  return w > 0 && (size_t)w < n ? 0 : -1;
}

static const char *
base_name(const char *p) {
  const char *s = strrchr(p, '/');
  return s ? s + 1 : p;
}

static void
dir_name(const char *p, char *out, size_t n) {
  snprintf(out, n, "%s", p);
  char *s = strrchr(out, '/');
  if(s == out) out[1] = 0;
  else if(s) *s = 0;
}

/* Where the link check for p starts: the drive it is on when that is one of the known mounts (their own mount paths
   may be links on the console), else "/". NULL when p may not be changed at all: "/" itself, /dev and /proc.
   Until 11.12.2026 also every folder right below "/" and /mnt and the drives' own folders (the mount places); the user
   opened them ("wirklich alles"), the pages warn there instead. */
static const char *
write_root(const char *p) {
  static const char *const fixed[] = { "/mnt/ext0", "/mnt/ext1", "/data" };
  static const char *const never[] = { "/dev", "/proc" };
  if(!path_plain(p) || !strcmp(p, "/")) return NULL;
  for(size_t i = 0; i < sizeof(never) / sizeof(never[0]); i++) {
    size_t l = strlen(never[i]);
    if(!strncmp(p, never[i], l) && (p[l] == 0 || p[l] == '/')) return NULL;
  }
  for(size_t i = 0; i < sizeof(fixed) / sizeof(fixed[0]); i++) {
    size_t l = strlen(fixed[i]);
    if(!strncmp(p, fixed[i], l) && p[l] == '/' && p[l + 1]) return fixed[i];
  }
  const size_t ul = strlen("/mnt/usb");
  if(!strncmp(p, "/mnt/usb", ul) && p[ul] >= '0' && p[ul] <= '9') {
    size_t l = ul + 1;
    while(p[l] >= '0' && p[l] <= '9') l++;
    if(p[l] == '/' && p[l + 1]) return "/mnt/usb";
  }
  return "/";
}

/* The system area: everything but /data, the USB and M.2 drives, the NTFS sticks, the network shares and the servers. Changes there are allowed (since 11.12.2026), and both
   pages warn while such a folder is open ("system" in files/list). */
static int
system_area(const char *p) {
  static const char *const user[] = { "/data", "/mnt/usb", "/mnt/ext", "/ntfs" };
  if(ps5tm_smb_path(p)) return 0;
  for(size_t i = 0; i < sizeof(user) / sizeof(user[0]); i++) {
    size_t l = strlen(user[i]);
    if(strncmp(p, user[i], l)) continue;
    if(i == 0) { if(p[l] == 0 || p[l] == '/') return 0; continue; }
    size_t k = l;
    while(p[k] >= '0' && p[k] <= '9') k++;
    if(k > l && (p[k] == 0 || p[k] == '/')) return 0;
  }
  return 1;
}

/* No part of p from the mount point on is a link (the last part may be missing: a target yet to be made). The
   folders on the way must exist and be folders. */
static int
no_links(const char *p) {
  const char *root = write_root(p);
  if(!root) return 0;
  char part[FM_PATH], real[FM_PATH + 64];
  size_t start = strlen(root);
  if(!strcmp(root, "/mnt/usb")) while(p[start] >= '0' && p[start] <= '9') start++;
  for(size_t i = start; ; i++) {
    if(p[i] != '/' && p[i] != 0) continue;
    memcpy(part, p, i);
    part[i] = 0;
    if(real_path(part, real, sizeof(real)) != 0) return 0;
    struct stat st;
    if(lstat(real, &st) != 0) return p[i] == 0 && errno == ENOENT;   /* only the last part may be missing */
    if(S_ISLNK(st.st_mode)) return 0;
    if(p[i] != 0 && !S_ISDIR(st.st_mode)) return 0;
    if(p[i] == 0) return 1;
  }
}

#ifndef PS5TM_HOST_TEST
/* Device and process file systems are not files to change, wherever they hang (each app's sandbox has a /dev of its
   own). A name yet to be made is judged by the folder it would go into. */
static int
special_fs(const char *p) {
  char real[FM_PATH + 64], parent[FM_PATH];
  struct statfs sf;
  if(real_path(p, real, sizeof(real)) != 0) return 1;
  if(statfs(real, &sf) != 0) {
    if(errno != ENOENT) return 1;
    dir_name(p, parent, sizeof(parent));
    if(real_path(parent, real, sizeof(real)) != 0 || statfs(real, &sf) != 0) return 1;
  }
  return !strcmp(sf.f_fstypename, "devfs") || !strcmp(sf.f_fstypename, "procfs") ||
         !strcmp(sf.f_fstypename, "fdescfs");
}

/* A path on a USB drive or an M.2 extension that is not mounted right now (ejected, pulled, never there): its folder,
   /mnt/usb0 say, is then an empty folder on the system partition, and what is written there fills that small partition
   (1.7 MB free on the Slim right after an eject, review of 21.11.2026). Nothing is made or changed there. */
static int
drive_absent(const char *p) {
  if((strncmp(p, "/mnt/usb", 8) && strncmp(p, "/mnt/ext", 8)) || p[8] < '0' || p[8] > '9') return 0;
  size_t l = 9;
  while(p[l] >= '0' && p[l] <= '9') l++;
  if(p[l] != 0 && p[l] != '/') return 0;                /* "/mnt/usb0x" is no drive's place */
  char mount[24], real[FM_PATH + 64];
  if(l >= sizeof(mount)) return 1;
  memcpy(mount, p, l);
  mount[l] = 0;
  struct statfs sf;
  if(real_path(mount, real, sizeof(real)) != 0) return 1;
  return statfs(real, &sf) != 0 || strcmp(sf.f_mntonname, real) != 0;
}
#else
static int special_fs(const char *p) { (void)p; return 0; }
static int drive_absent(const char *p) { (void)p; return 0; }
#endif

/* May p be changed (created, renamed, deleted)? A mounted drive as a whole and a folder something hangs below may (since 11.12.2026,
   mounted_here and holds_mount are gone): deleting walks only the drive it starts on, what is mounted below stays, and the kernel refuses
   to remove or rename a folder something is mounted on. */
static int
writable(const char *p) {
  return write_root(p) && no_links(p) && !special_fs(p) && !drive_absent(p);
}

/* May something be made inside the folder dir? A name below it must be writable; the name used to ask is one nobody
   has (a link of that name would only make the answer a cautious no). */
static int
dir_writable(const char *dir) {
  char probe[FM_PATH];
  return join(dir, ".ps5cc-schreibprobe", probe, sizeof(probe)) == 0 && write_root(probe) && no_links(probe) &&
         !special_fs(probe) && !drive_absent(probe);
}

static int
space_free(const char *dir, uint64_t *avail) {
  char real[FM_PATH + 64];
  struct statvfs sv;
  if(real_path(dir, real, sizeof(real)) != 0 || statvfs(real, &sv) != 0) return -1;
  *avail = (uint64_t)sv.f_bavail * (sv.f_frsize ? sv.f_frsize : sv.f_bsize);
  return 0;
}

/* A FAT32 drive ("msdosfs" is the kernel's name for it) takes no file of 4 GiB or more (gamecopy.c's FAT32_MAX_FILE). The upload asks this
   before it reads a byte: the write itself fails only at 4 GiB, with most of the file still on its way, and the page then saw a broken connection
   instead of the reason (04.12.2026). One statfs of the folder the free room is asked of right after, nothing new for the drive.
   Measured on a console the same evening (firmware 12.00, a FAT32 stick beside an exFAT one): the console mounts FAT32 through its exFAT driver and
   calls it "exfatfs" too, f_type and every other statfs field are alike, and pathconf has no _PC_FILESIZEBITS there. So the name alone never answered
   1 on a console; since 05.12.2026 the name comes from fskind.c, which reads the drive's first sector once per plugged-in drive (through the drive
   gate, never around an eject). A drive whose first sector could not be read keeps the name "exfatfs": the write then fails at the limit, as before.
   A drive that may not be asked right now (around an eject, up to a minute; PS5TM_FS_UNSURE) answers 2: the upload is told to wait (files_busy, the
   code the page waits on), not let through to break off at the limit (05.12.2026). */
#define FM_FAT32_MAX     0xFFFFFFFFull
#ifdef FM_TEST_FSTYPE
const char *FM_TEST_FSTYPE(const char *dir);      /* host test only: the file system the folder is said to lie on */
#endif
static int
fat32_too_big(const char *dir, uint64_t total) {
  if(total <= FM_FAT32_MAX) return 0;
#ifdef FM_TEST_FSTYPE
  const char *fs = FM_TEST_FSTYPE(dir);
  return !strcmp(fs, "msdosfs") ? 1 : ps5tm_fs_unsure(fs) ? 2 : 0;
#elif !defined(PS5TM_HOST_TEST)
  char real[FM_PATH + 64];
  struct statfs sf;
  if(real_path(dir, real, sizeof(real)) != 0 || statfs(real, &sf) != 0) return 0;
  const char *fs = ps5tm_fskind_name(&sf);
  return !strcmp(fs, "msdosfs") ? 1 : ps5tm_fs_unsure(fs) ? 2 : 0;
#else
  (void)dir;
  return 0;
#endif
}
#define FM_FAT32_WORDS   "Die Datei ist zu groß für dieses Laufwerk (FAT32 nimmt höchstens 4 GB je Datei; exFAT kann mehr)."
#define FM_NESTED        "In „%.200s“ liegt noch einmal ein Ordner mit demselben Namen; beim Ersetzen gingen Dateien verloren. Benenne ihn vorher um oder wähle „Beide behalten“."
#define FM_DIR_WORDS     "Im Ziel ist das ein Ordner und lässt sich nicht durch eine Datei ersetzen."

/* A name that is taken, for the upload and the question before it: 409 "exists", and whether a folder has the name. The page then does not
   offer "replace" for it (04.12.2026: it did, and the console refused only after the whole file had come). */
static cJSON *
taken_obj(int is_dir) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 0);
  cJSON_AddStringToObject(o, "code", "exists");
  cJSON_AddStringToObject(o, "message", is_dir ? "Einen Ordner dieses Namens gibt es hier schon." : "Eine Datei dieses Namens gibt es hier schon.");
  cJSON_AddBoolToObject(o, "is_dir", is_dir);
  return o;
}

/* The words for a failed write, with the case people meet: a file over 4 GB on a FAT32 stick. */
static const char *
io_words(int e) {
  if(e == EFBIG) return FM_FAT32_WORDS;
  if(e == ENOSPC) return "Auf dem Laufwerk ist kein Platz mehr.";
  if(e == EROFS) return "Das Laufwerk ist schreibgeschützt.";
  if(e == E2BIG) return "Zu viele Dateien für einen Vorgang (höchstens eine Million).";
  if(e == ELOOP) return "Zu tief verschachtelt.";
  if(e == ENAMETOOLONG) return "Ein Pfad darin ist zu lang.";
  return ps5tm_io_strerror(e);
}


/* ------------------------------------------------------------------ http helpers */

static void
send_obj(int fd, int status, cJSON *o) {
  char *s = o ? cJSON_PrintUnformatted(o) : NULL;
  cJSON_Delete(o);
  if(!s) { ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
  ps5tm_http_send_json(fd, status, s);
  free(s);
}

static int
hexval(int c) {
  if(c >= '0' && c <= '9') return c - '0';
  if(c >= 'a' && c <= 'f') return c - 'a' + 10;
  if(c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

/* key=value among the query parameters, percent-decoded (encodeURIComponent). -1 when missing, broken, too long
   or holding a NUL. */
static int
query_value(const char *query, const char *key, char *out, size_t n) {
  size_t kl = strlen(key);
  out[0] = 0;
  for(const char *p = query; p && *p; ) {
    if(!strncmp(p, key, kl) && p[kl] == '=') {
      const char *v = p + kl + 1;
      size_t o = 0;
      for(; *v && *v != '&'; v++) {
        int c = (unsigned char)*v;
        if(c == '%') {
          int h = hexval(v[1]), l = h >= 0 ? hexval(v[2]) : -1;
          if(h < 0 || l < 0) { out[0] = 0; return -1; }
          c = h * 16 + l;
          v += 2;
          if(c == 0) { out[0] = 0; return -1; }
        }
        if(o + 1 >= n) { out[0] = 0; return -1; }
        out[o++] = (char)c;
      }
      out[o] = 0;
      return 0;
    }
    p = strchr(p, '&');
    if(p) p++;
  }
  return -1;
}

static const char *
jstr(const cJSON *o, const char *k) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  return cJSON_IsString(v) ? v->valuestring : NULL;
}


/* ------------------------------------------------------------------ places and listing */

static void
add_place(cJSON *arr, const char *label, const char *path, int writable_here) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "label", label);
  cJSON_AddStringToObject(o, "path", path);
  uint64_t fr = 0;
  /* "Systembereich" (/, called "Ganzes System" until 20.12.2026) has no free space of its own to show: statvfs of / answers for the small system
     area the top folder lies on (804 KB on a user's console, about 760 KB on the Slim), not for the drives hung below it, and a user read it as
     "the whole console is full". */
  if(!strcmp(path, "/")) {
    cJSON_AddNumberToObject(o, "free_bytes", -1);
  } else {
    /* The drive that is being ejected, or settles, is not asked for its free space; one that is asked is counted by the gate (drivegate.c), so that an eject waits
       for this statvfs, too: the page asks the places every 4 s while it is open (and the Vollbild-App every 3 s), and that was an access the eject did not know. */
    int gate = ps5tm_drive_enter(path);
    cJSON_AddNumberToObject(o, "free_bytes", gate != 0 && space_free(path, &fr) == 0 ? (double)fr : -1);
    ps5tm_drive_leave(gate);
  }
  cJSON_AddBoolToObject(o, "writable", writable_here);
  cJSON_AddBoolToObject(o, "ejectable", ps5tm_usbeject_path_ok(path));  /* a USB drive: the file manager offers "eject safely" (usbeject.c) */
  cJSON_AddItemToArray(arr, o);
}

static void bm_json(cJSON *o);                     /* the bookmarks (fm_bookmarks.inc) */

static cJSON *
places_json(void) {
  up_left_sweep();                                    /* a part file left on a drive that was pulled goes once the drive is back */
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddBoolToObject(o, "eject_blocked", ps5tm_usbeject_blocked());     /* the last eject did not come back: no drive is offered for ejecting until it is allowed again */
  cJSON *arr = cJSON_AddArrayToObject(o, "places");
  ps5tm_pkgdrive_t dr[PS5TM_MAX_VOLUMES];
  unsigned nd = ps5tm_pkg_drives(dr, PS5TM_MAX_VOLUMES);
  int have_data = 0;
  for(unsigned i = 0; i < nd; i++) {
    if(dr[i].internal) { add_place(arr, "Interne SSD (/data)", "/data", 1); have_data = 1; continue; }
    add_place(arr, dr[i].label[0] ? dr[i].label : dr[i].mount, dr[i].mount, 1);
  }
  if(!have_data) add_place(arr, "Interne SSD (/data)", "/data", 1);
  fmn_places(arr);                                    /* NTFS sticks (ntfsvol.c): looked for here, at most every 3 s */
  fmnet_places(arr);                                  /* network shares: from the saved list, no server is asked */
  /* a Kraken Mount sent by hand mounts NTFS sticks itself: the app shows none meanwhile, and the page says why (19.12.2026) */
  if(ps5tm_ntfs_yielding()) cJSON_AddBoolToObject(o, "ntfs_kraken", 1);
  add_place(arr, "Systembereich", "/", dir_writable("/"));   /* "Ganzes System" until 20.12.2026 (wish of the owner) */
  bm_json(o);                                         /* the user's own folders (20.12.2026), without asking any drive */
  return o;
}

#include "fm_title.inc"                          /* the games of entries named after a title ID (25.11.2026) */

typedef struct {
  char     name[FM_NAME + 8];     /* a name of 255 bytes fits: name_for_json stops four bytes before the end (review 04.12.2026, it cut 253 to 255) */
  char     bad;                           /* the name is no UTF-8: shown cleaned, not offered for changing */
  char     type;                          /* 'd', 'f', 'l', 'o' */
  uint64_t size;
  int64_t  mtime;
  unsigned mode;                          /* the access bits (st_mode & 07777) */
} entry_t;

static int
entry_cmp(const void *a, const void *b) {
  const entry_t *x = a, *y = b;
  int dx = x->type == 'd', dy = y->type == 'd';
  if(dx != dy) return dy - dx;                       /* folders first */
  int c = strcasecmp(x->name, y->name);
  return c ? c : strcmp(x->name, y->name);
}

static void undo_note(cJSON *o, const char *dir);

static void
handle_list(int fd, const ps5tm_request_t *req) {
  char p[FM_PATH], real[FM_PATH + 64];
  if(query_value(req->query, "path", p, sizeof(p)) != 0 || !path_plain(p) || real_path(p, real, sizeof(real)) != 0) {
    ps5tm_http_send_error(fd, 400, "bad_path", "Ungültiger Pfad.");
    return;
  }
  if(fmn_away_path(p)) { fmn_handle_list(fd, p); return; }
  up_left_sweep();                                    /* before the folder is read: the list does not show what goes anyway */
  DIR *d = opendir(real);
  if(!d) {
    int e = errno;
    char msg[400];
    snprintf(msg, sizeof(msg), "Der Ordner lässt sich nicht öffnen: %s", ps5tm_io_strerror(e));
    ps5tm_http_send_error(fd, e == ENOENT || e == ENOTDIR ? 404 : 403, "list_failed", msg);
    return;
  }
  entry_t *v = malloc(sizeof(entry_t) * FM_LIST_MAX);
  if(!v) { closedir(d); ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
  unsigned n = 0, total = 0;
  struct dirent *e;
  char child[FM_PATH + FM_NAME + 64];
  while((e = readdir(d)) != NULL) {
    if(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    total++;
    if(n >= FM_LIST_MAX || strlen(e->d_name) >= FM_NAME) continue;
    entry_t *x = &v[n];
    x->bad = (char)name_for_json(x->name, sizeof(x->name), e->d_name);
    snprintf(child, sizeof(child), "%s/%s", real, e->d_name);
    struct stat st;
    if(lstat(child, &st) != 0) { x->type = 'o'; x->size = 0; x->mtime = 0; x->mode = 0; n++; continue; }
    x->mode = (unsigned)(st.st_mode & 07777);
    x->type = S_ISDIR(st.st_mode) ? 'd' : S_ISREG(st.st_mode) ? 'f' : S_ISLNK(st.st_mode) ? 'l' : 'o';
    x->size = S_ISREG(st.st_mode) ? (uint64_t)st.st_size : 0;
    x->mtime = (int64_t)st.st_mtime;
    if(x->type == 'l') {                             /* a link to a folder opens like one; it is marked as a link */
      struct stat ts;
      if(stat(child, &ts) == 0 && S_ISDIR(ts.st_mode)) x->type = 'L';
    }
    n++;
  }
  closedir(d);
  qsort(v, n, sizeof(entry_t), entry_cmp);

  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "path", p);
  char parent[FM_PATH];
  dir_name(p, parent, sizeof(parent));
  cJSON_AddStringToObject(o, "parent", strcmp(p, "/") ? parent : "");
  int here = dir_writable(p);
  cJSON_AddBoolToObject(o, "writable", here);
  cJSON_AddBoolToObject(o, "system", system_area(p));
  undo_note(o, p);
  uint64_t fr = 0;
  cJSON_AddNumberToObject(o, "free_bytes", space_free(p, &fr) == 0 ? (double)fr : -1);
  cJSON_AddNumberToObject(o, "total", total);
  cJSON_AddBoolToObject(o, "truncated", total > n);
  cJSON *arr = cJSON_AddArrayToObject(o, "entries");
  char vp[FM_PATH + FM_NAME + 8];
  for(unsigned i = 0; i < n; i++) {
    cJSON *x = cJSON_CreateObject();
    cJSON_AddStringToObject(x, "name", v[i].name);
    const char *t = v[i].type == 'd' ? "dir" : v[i].type == 'f' ? "file" : v[i].type == 'L' ? "dirlink" :
                    v[i].type == 'l' ? "link" : "other";
    cJSON_AddStringToObject(x, "type", t);
    cJSON_AddNumberToObject(x, "size", (double)v[i].size);
    cJSON_AddNumberToObject(x, "mtime", (double)v[i].mtime);
    cJSON_AddNumberToObject(x, "mode", v[i].mode);
    /* may this entry be renamed, moved away or deleted? (a link only as a link, which no_links refuses: no) */
    int w = here && snprintf(vp, sizeof(vp), "%s/%s", strcmp(p, "/") ? p : "", v[i].name) < (int)sizeof(vp) &&
            v[i].type != 'l' && v[i].type != 'L' && !v[i].bad && writable(vp);
    cJSON_AddBoolToObject(x, "writable", w);
    fmt_add(x, real, v[i].name, v[i].type);
    cJSON_AddItemToArray(arr, x);
  }
  free(v);
  send_obj(fd, 200, o);
}


/* ------------------------------------------------------------------ download */

/* The head of a download of `size` bytes named nm (also for the NTFS drives, fm_ntfs.inc). 0 when it went out, -1 when not (a name too
   long is answered with an error; a broken connection is not). */
static int
download_head(int fd, const char *nm, long long size) {
  /* the name twice: plain ASCII for old clients (others become "_"), and UTF-8 percent-encoded (RFC 5987) */
  char ascii[FM_NAME], enc[FM_NAME * 3 + 1];
  size_t a = 0, e = 0;
  for(const unsigned char *c = (const unsigned char *)nm; *c && a + 1 < sizeof(ascii); c++) {
    if(*c >= 0x80 && *c < 0xc0) continue;          /* one "_" per character, not per byte of its UTF-8 */
    ascii[a++] = (*c >= 0x20 && *c < 0x7f && *c != '"' && *c != '\\' && *c != ';' && *c != '%') ? (char)*c : '_';
  }
  ascii[a] = 0;
  static const char hex[] = "0123456789ABCDEF";
  for(const unsigned char *c = (const unsigned char *)nm; *c && e + 4 < sizeof(enc); c++) {
    if((*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || strchr("-._~", *c))
      enc[e++] = (char)*c;
    else { enc[e++] = '%'; enc[e++] = hex[*c >> 4]; enc[e++] = hex[*c & 15]; }
  }
  enc[e] = 0;
  char head[FM_NAME * 5 + 400];
  int n = snprintf(head, sizeof(head),
                   "HTTP/1.1 200 OK\r\n"
                   "Content-Type: application/octet-stream\r\n"
                   "Content-Length: %lld\r\n"
                   "Content-Disposition: attachment; filename=\"%s\"; filename*=UTF-8''%s\r\n"
                   "Cache-Control: no-store\r\n"
                   "X-Content-Type-Options: nosniff\r\n"
                   "Connection: close\r\n\r\n",
                   size, ascii, enc);
  if(n < 0 || n >= (int)sizeof(head)) { ps5tm_http_send_error(fd, 500, "name_too_long", "Name zu lang."); return -1; }
  return ps5tm_http_write_all(fd, head, (size_t)n);
}

/* The network connections' passwords (HANDBUCH: kept as they are, for the console itself) lie in one file of the app's folder. Every device in the
   network can use this page, so the file manager neither shows nor hands out nor carries off that one file (review 30.12.2026). */
#define FM_SECRET_MOVE "Darin liegen die gespeicherten Kennwörter der Netzwerk-Verbindungen. Die App braucht sie an dieser Stelle; umbenennen und verschieben geht nicht."
#define FM_SECRET "Diese Datei enthält die gespeicherten Kennwörter der Netzwerk-Verbindungen. Der Dateimanager gibt sie nicht heraus."
static int fm_secret(const struct stat *st);
static int fm_secret_dir(const struct stat *st);

static void
handle_download(int fd, const ps5tm_request_t *req) {
  char p[FM_PATH], real[FM_PATH + 64];
  if(query_value(req->query, "path", p, sizeof(p)) != 0 || !path_plain(p) || !strcmp(p, "/") ||
     real_path(p, real, sizeof(real)) != 0) {
    ps5tm_http_send_error(fd, 400, "bad_path", "Ungültiger Pfad.");
    return;
  }
  if(fmn_away_path(p)) { fmn_handle_download(fd, p); return; }
  struct stat pre;                                  /* only a regular file is opened: a device node's open() already runs its driver (review S2) */
  int in = stat(real, &pre) == 0 && S_ISREG(pre.st_mode) ? open(real, O_RDONLY | O_NONBLOCK) : -1;   /* a FIFO must not hold the thread until someone writes */
  struct stat st;
  if(in < 0 || fstat(in, &st) != 0 || !S_ISREG(st.st_mode) || st.st_dev != pre.st_dev || st.st_ino != pre.st_ino) {
    if(in >= 0) close(in);
    ps5tm_http_send_error(fd, 404, "not_a_file", "Das ist keine Datei, die sich herunterladen lässt.");
    return;
  }
  if(fm_secret(&st)) { close(in); ps5tm_http_send_error(fd, 403, "secret", FM_SECRET); return; }
  char *buf = malloc(256 * 1024);
  if(!buf) { close(in); ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
  if(download_head(fd, base_name(p), (long long)st.st_size) != 0) { free(buf); close(in); return; }
  /* a long download: the browser may read slowly, so a send may wait a while */
  struct timeval tv = { 60, 0 };
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
  off_t left = st.st_size;
  while(left > 0) {
    ssize_t r = read(in, buf, 256 * 1024);
    if(r <= 0) break;
    /* at least 64 KiB in every 30 s, as every answer (review 24.11.2026): a trickling reader held the thread for ever */
    if(ps5tm_http_write_all(fd, buf, (size_t)r) != 0) break;
    left -= r;
  }
  free(buf);
  close(in);
}


/* ------------------------------------------------------------------ mkdir, rename */

static cJSON *
parse_body(const ps5tm_request_t *req) {
  /* "\u0000" in a string is a NUL byte for cJSON, so "/ntfs0/Saves\u0000/x" arrived as "/ntfs0/Saves" (review 24.11.2026, after upstream
     PR #14). No name or path holds one: such a request is refused as a whole (NULL, the callers answer 400). */
  if(!req->body || strstr(req->body, "\\u0000")) return NULL;
  return cJSON_Parse(req->body);
}

static int other_job_active(char *err, size_t n);

static void
handle_mkdir(int fd, const ps5tm_request_t *req) {
  cJSON *b = parse_body(req);
  const char *dir = jstr(b, "path"), *name = jstr(b, "name");
  char t[FM_PATH], real[FM_PATH + 64];
  if(!dir || !name || !path_plain(dir) || !name_ok(name) || join(dir, name, t, sizeof(t)) != 0) {
    cJSON_Delete(b);
    ps5tm_http_send_error(fd, 400, "bad_name", "Ungültiger Ordner oder Name.");
    return;
  }
  if(smb_refused(fd, dir, NULL)) { cJSON_Delete(b); return; }
  if(ps5tm_ntfs_path(dir)) {
    char d2[FM_PATH], n2[FM_NAME];
    snprintf(d2, sizeof(d2), "%s", dir);
    snprintf(n2, sizeof(n2), "%s", name);
    cJSON_Delete(b);
    fmn_handle_mkdir(fd, d2, n2);
    return;
  }
  if(!dir_writable(dir) || !writable(t)) {
    cJSON_Delete(b);
    ps5tm_http_send_error(fd, 403, "read_only", "Hier darf nichts angelegt werden (geschützt sind nur „/“, /dev, /proc und Verknüpfungen).");
    return;
  }
  cJSON_Delete(b);
  /* not beside a copy, move or delete: a move deletes its source at the end, with what was made in it meanwhile */
  if(ps5tm_filemgr_busy()) {
    ps5tm_http_send_error(fd, 409, "files_busy", "Der Dateimanager arbeitet gerade (Kopieren, Verschieben oder Löschen). Bitte danach noch einmal.");
    return;
  }
  {
    char jerr[300];                                    /* nor beside a conversion, move or dump of the app (as with the uploads) */
    if(other_job_active(jerr, sizeof(jerr))) {
      ps5tm_http_send_error(fd, 409, "job_busy", jerr);
      return;
    }
  }
  if(real_path(t, real, sizeof(real)) != 0 || mkdir(real, 0777) != 0) {
    int e = errno;
    if(e == EEXIST) {
      struct stat ls;
      mkdir_taken(fd, t, lstat(real, &ls) == 0 && S_ISDIR(ls.st_mode));
      return;
    }
    char msg[500];
    snprintf(msg, sizeof(msg), e == EEXIST ? "Diesen Namen gibt es hier schon." : "Der Ordner ließ sich nicht anlegen: %s", io_words(e));
    ps5tm_http_send_error(fd, e == EEXIST ? 409 : 500, "mkdir_failed", msg);
    return;
  }
  PS5TM_INFO("files_mkdir", "Dateien: Ordner angelegt: %.150s", t);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "path", t);
  send_obj(fd, 200, o);
}

/* A new, empty file (20.12.2026, "Neue Textdatei" of both pages, which open it in the editor next): the same rules as a new folder. Not on
   NTFS: the app changes no file there, so the editor could never fill it. A name that is taken: 409 "exists" with is_dir, as for an upload. */
static void
handle_newfile(int fd, const ps5tm_request_t *req) {
  cJSON *b = parse_body(req);
  const char *dir = jstr(b, "path"), *name = jstr(b, "name");
  char t[FM_PATH], real[FM_PATH + 64];
  if(!dir || !name || !path_plain(dir) || !name_ok(name) || join(dir, name, t, sizeof(t)) != 0) {
    cJSON_Delete(b);
    ps5tm_http_send_error(fd, 400, "bad_name", "Ungültiger Ordner oder Name.");
    return;
  }
  char folder[FM_PATH];
  snprintf(folder, sizeof(folder), "%s", dir);
  cJSON_Delete(b);                                    /* the body goes now; the folder is copied */
  if(smb_refused(fd, folder, NULL)) return;
  if(ps5tm_ntfs_path(folder)) {
    ps5tm_http_send_error(fd, 403, "ntfs_no_change", "Auf einem NTFS-Laufwerk lassen sich Dateien nicht bearbeiten; eine neue Textdatei bliebe dort leer.");
    return;
  }
  if(!dir_writable(folder) || !writable(t)) {
    ps5tm_http_send_error(fd, 403, "read_only", "Hier darf nichts angelegt werden (geschützt sind nur „/“, /dev, /proc und Verknüpfungen).");
    return;
  }
  if(ps5tm_filemgr_busy()) {                          /* as for a new folder: not beside a copy, move or delete */
    ps5tm_http_send_error(fd, 409, "files_busy", "Der Dateimanager arbeitet gerade (Kopieren, Verschieben oder Löschen). Bitte danach noch einmal.");
    return;
  }
  {
    char jerr[300];
    if(other_job_active(jerr, sizeof(jerr))) {
      ps5tm_http_send_error(fd, 409, "job_busy", jerr);
      return;
    }
  }
  int out = real_path(t, real, sizeof(real)) == 0 ? open(real, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0666) : -1;
  if(out < 0) {
    int e = errno;
    if(e == EEXIST) {
      struct stat ls;
      cJSON *o = taken_obj(lstat(real, &ls) == 0 && S_ISDIR(ls.st_mode));
      cJSON_AddStringToObject(o, "path", t);
      send_obj(fd, 409, o);
      return;
    }
    char msg[500];
    snprintf(msg, sizeof(msg), "Die Datei ließ sich nicht anlegen: %s", io_words(e));
    ps5tm_http_send_error(fd, 500, "newfile_failed", msg);
    return;
  }
  close(out);
  PS5TM_INFO("files_newfile", "Dateien: Datei angelegt: %.150s", t);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "path", t);
  send_obj(fd, 200, o);
}

static void
handle_rename(int fd, const ps5tm_request_t *req) {
  cJSON *b = parse_body(req);
  const char *p = jstr(b, "path"), *name = jstr(b, "name");
  char dir[FM_PATH], t[FM_PATH], rs[FM_PATH + 64], rt[FM_PATH + 64];
  if(!p || !name || !path_plain(p) || !name_ok(name)) {
    cJSON_Delete(b);
    ps5tm_http_send_error(fd, 400, "bad_name", "Ungültiger Pfad oder Name.");
    return;
  }
  dir_name(p, dir, sizeof(dir));
  int ok = join(dir, name, t, sizeof(t)) == 0;
  char src[FM_PATH], nm[FM_NAME];
  snprintf(src, sizeof(src), "%s", p);
  snprintf(nm, sizeof(nm), "%s", name);
  name = nm;                                        /* the body goes now; what is still needed is copied */
  cJSON_Delete(b);
  if(smb_refused(fd, src, NULL)) return;
  if(ps5tm_ntfs_path(src)) {                        /* the NTFS driver never renames (fm_ntfs.inc) */
    ps5tm_http_send_error(fd, 403, "ntfs_no_rename", "Auf einem NTFS-Laufwerk kann die App nichts umbenennen.");
    return;
  }
  if(!ok || !writable(src) || !writable(t)) {
    ps5tm_http_send_error(fd, 403, "read_only", "Das lässt sich hier nicht umbenennen (geschützt sind nur „/“, /dev, /proc und Verknüpfungen).");
    return;
  }
  /* not while the file manager or another job of the app works: renaming a folder a job reads or writes pulls it from
     under it (review 31.10.2026) */
  {
    char jerr[300];
    if(ps5tm_filemgr_busy()) {
      ps5tm_http_send_error(fd, 409, "files_busy", "Der Dateimanager arbeitet gerade (Kopieren, Verschieben oder Löschen). Bitte danach noch einmal.");
      return;
    }
    if(other_job_active(jerr, sizeof(jerr))) {
      ps5tm_http_send_error(fd, 409, "job_busy", jerr);
      return;
    }
  }
  struct stat st;
  if(real_path(src, rs, sizeof(rs)) != 0 || real_path(t, rt, sizeof(rt)) != 0 || lstat(rs, &st) != 0) {
    ps5tm_http_send_error(fd, 404, "not_found", "Das gibt es nicht (mehr).");
    return;
  }
  if(!strcmp(rs, rt)) { ps5tm_http_send_json(fd, 200, "{\"ok\":true}"); return; }
  if(fm_secret(&st) || fm_secret_dir(&st)) { ps5tm_http_send_error(fd, 403, "secret", FM_SECRET_MOVE); return; }
  {
    char uerr[500];                                 /* a change inside the image that broke off goes back first: its .undo would stay under the old name */
    if(ps5tm_image_settle(rs, uerr, sizeof(uerr)) != 0) {
      ps5tm_http_send_error(fd, 409, "image_unfinished", uerr);
      return;
    }
  }
  struct stat ts;
  /* a name that only differs in case on a drive that ignores case (exFAT) is the same file: that one may go ahead */
  if(lstat(rt, &ts) == 0 && !(ts.st_ino == st.st_ino && ts.st_dev == st.st_dev)) {
    ps5tm_http_send_error(fd, 409, "exists", "Diesen Namen gibt es hier schon.");
    return;
  }
  /* rename() replaces a file that took the name after the look above. A file is therefore linked under the new name
     first (link refuses a taken name in one step) and the old name removed; where a drive has no links (exFAT) and for
     folders (rename refuses a folder with content) it stays rename (review 31.10.2026). */
  int moved = 0;
  if(S_ISREG(st.st_mode) && !(lstat(rt, &ts) == 0 && ts.st_ino == st.st_ino && ts.st_dev == st.st_dev)) {
    if(link(rs, rt) == 0) {
      if(unlink(rs) != 0) {
        int e = errno;
        unlink(rt);
        char msg[500];
        snprintf(msg, sizeof(msg), "Umbenennen ging nicht: %s", io_words(e));
        ps5tm_http_send_error(fd, 500, "rename_failed", msg);
        return;
      }
      moved = 1;
    } else if(errno == EEXIST) {
      ps5tm_http_send_error(fd, 409, "exists", "Diesen Namen gibt es hier schon.");
      return;
    }
  }
  if(!moved && rename(rs, rt) != 0) {
    char msg[500];
    snprintf(msg, sizeof(msg), "Umbenennen ging nicht: %s", io_words(errno));
    ps5tm_http_send_error(fd, 500, "rename_failed", msg);
    return;
  }
  PS5TM_INFO("files_rename", "Dateien: umbenannt: %.90s -> %.60s", src, name);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "path", t);
  send_obj(fd, 200, o);
}


/* ------------------------------------------------------------------ access rights (chmod) */

/* Access rights of an entry, on request of everything in it too (11.12.2026, suggestion of a user: an app's folder its owner
   could not replace, nor FTP, until its rights were changed). Links are never followed and no other drive below is entered.
   A folder keeps the right to be opened wherever reading is allowed (644 makes a folder 755): one that cannot be opened any
   more would end the walk below it and lock its owner out. */
#ifndef FM_CHMOD_MAX
#define FM_CHMOD_MAX 200000                       /* entries walked at most; the rest stays as it was and is said */
#endif
#define FM_CHMOD_MS  100000                       /* the page waits two minutes */

/* Undo (11.12.2026, suggestion of a user): the old rights of the last change are kept in memory, the folder itself and up to
   FM_UNDO_MAX entries inside it (more: no undo, and the message says so). One step only. Since 11.12.2026 (evening) also in a file of the app's
   own folder (FM_UNDO_FILE), read back after a restart of the app; the file goes when the step is used or replaced. */
#ifndef FM_UNDO_MAX
#define FM_UNDO_MAX   50000u
#endif
#define FM_UNDO_BYTES (8u << 20)                  /* the names of the entries, relative to the folder */

typedef struct {
  int       valid;
  char      path[FM_PATH];                        /* as the page gave it */
  char      real[FM_PATH + 64];                   /* with its links resolved, when it was changed */
  dev_t     dev;
  unsigned  root_old, root_new;                   /* the access bits before and after */
  unsigned  n, cap;                               /* entries inside */
  uint32_t *off;                                  /* name of entry i: names + off[i] */
  uint16_t *mode;                                 /* its bits before */
  char     *names;
  size_t    used, bcap;
  int       overflow;
  int64_t   when_s;                               /* wall clock: the record outlives a restart of the app */
} fm_undo_t;

static pthread_mutex_t g_undo_lock = PTHREAD_MUTEX_INITIALIZER;
static fm_undo_t       g_undo;
static int             g_undo_loaded;             /* the file was read (once, at the first use) */

#define FM_UNDO_FILE  PS5TM_DATA_DIR "/files-chmod-undo.bin"
#define FM_UNDO_MAGIC "PS5CCUN1"

static void
undo_free(fm_undo_t *u) {
  free(u->off); free(u->mode); free(u->names);
  memset(u, 0, sizeof(*u));
}

/* notes the old bits of one entry, `rel` relative to the folder; past the limits the record is dropped (overflow) */
static void
undo_add(fm_undo_t *u, const char *rel, unsigned old) {
  if(u->overflow) return;
  size_t l = strlen(rel) + 1;
  if(u->n >= FM_UNDO_MAX || u->used + l > FM_UNDO_BYTES) {
    u->overflow = 1;
    free(u->off); free(u->mode); free(u->names);
    u->off = NULL; u->mode = NULL; u->names = NULL; u->n = u->cap = 0; u->used = u->bcap = 0;
    return;
  }
  if(u->n == u->cap) {
    unsigned nc = u->cap ? u->cap * 2 : 256;
    uint32_t *o = realloc(u->off, nc * sizeof(*o));
    if(o) u->off = o;
    uint16_t *m = realloc(u->mode, nc * sizeof(*m));
    if(m) u->mode = m;
    if(!o || !m) { u->overflow = 1; return; }
    u->cap = nc;
  }
  if(u->used + l > u->bcap) {
    size_t nb = u->bcap ? u->bcap * 2 : 16384;
    while(nb < u->used + l) nb *= 2;
    char *nn = realloc(u->names, nb);
    if(!nn) { u->overflow = 1; return; }
    u->names = nn; u->bcap = nb;
  }
  memcpy(u->names + u->used, rel, l);
  u->off[u->n] = (uint32_t)u->used;
  u->mode[u->n] = (uint16_t)(old & 07777);
  u->used += l;
  u->n++;
}

/* The record as a file: magic, then the fields in a fixed order (host byte order; the file never leaves the console), then the tables. Written to
   a temporary name and renamed, so a cut-off write leaves the old file or none. Called with g_undo_lock held. */
static void
undo_save_locked(void) {
  char file[FM_PATH], tmp[FM_PATH + 8];
  if(real_path(FM_UNDO_FILE, file, sizeof(file)) != 0) return;
  if(!g_undo.valid) { (void)unlink(file); return; }
  snprintf(tmp, sizeof(tmp), "%s.tmp", file);
  FILE *f = fopen(tmp, "wb");
  if(!f) {
    char dir[FM_PATH];
    if(real_path(PS5TM_DATA_DIR, dir, sizeof(dir)) == 0) (void)mkdir(dir, 0777);
    f = fopen(tmp, "wb");
    if(!f) return;
  }
  const uint64_t dev = (uint64_t)g_undo.dev, used = g_undo.used;
  int ok = fwrite(FM_UNDO_MAGIC, 8, 1, f) == 1 &&
           fwrite(g_undo.path, sizeof(g_undo.path), 1, f) == 1 && fwrite(g_undo.real, sizeof(g_undo.real), 1, f) == 1 &&
           fwrite(&dev, sizeof(dev), 1, f) == 1 && fwrite(&g_undo.root_old, sizeof(unsigned), 1, f) == 1 &&
           fwrite(&g_undo.root_new, sizeof(unsigned), 1, f) == 1 && fwrite(&g_undo.n, sizeof(unsigned), 1, f) == 1 &&
           fwrite(&used, sizeof(used), 1, f) == 1 && fwrite(&g_undo.when_s, sizeof(g_undo.when_s), 1, f) == 1 &&
           (!g_undo.n || (fwrite(g_undo.off, sizeof(uint32_t), g_undo.n, f) == g_undo.n &&
                          fwrite(g_undo.mode, sizeof(uint16_t), g_undo.n, f) == g_undo.n)) &&
           (!used || fwrite(g_undo.names, 1, used, f) == used);
  ok = fflush(f) == 0 && ok;
  if(ok) (void)fsync(fileno(f));
  ok = fclose(f) == 0 && ok;
  if(!ok || rename(tmp, file) != 0) {
    (void)unlink(tmp);
    PS5TM_WARN("files_chmod_undo_save", "Dateien: Die alten Rechte für „Rückgängig“ ließen sich nicht sichern; nach einem Neustart der App fehlt der Schritt.");
  }
}

/* Reads the file of a run before, once. Anything that does not fit (other size, names out of range) is dropped with the file. With g_undo_lock held. */
static void
undo_load_locked(void) {
  if(g_undo_loaded) return;
  g_undo_loaded = 1;
  char file[FM_PATH];
  if(g_undo.valid || real_path(FM_UNDO_FILE, file, sizeof(file)) != 0) return;
  FILE *f = fopen(file, "rb");
  if(!f) return;
  fm_undo_t u;
  memset(&u, 0, sizeof(u));
  char magic[8];
  uint64_t dev = 0, used = 0;
  int ok = fread(magic, 8, 1, f) == 1 && !memcmp(magic, FM_UNDO_MAGIC, 8) &&
           fread(u.path, sizeof(u.path), 1, f) == 1 && fread(u.real, sizeof(u.real), 1, f) == 1 &&
           fread(&dev, sizeof(dev), 1, f) == 1 && fread(&u.root_old, sizeof(unsigned), 1, f) == 1 &&
           fread(&u.root_new, sizeof(unsigned), 1, f) == 1 && fread(&u.n, sizeof(unsigned), 1, f) == 1 &&
           fread(&used, sizeof(used), 1, f) == 1 && fread(&u.when_s, sizeof(u.when_s), 1, f) == 1 &&
           u.n <= FM_UNDO_MAX && used <= FM_UNDO_BYTES && (u.n == 0) == (used == 0);
  u.path[sizeof(u.path) - 1] = 0;
  u.real[sizeof(u.real) - 1] = 0;
  if(ok && u.n) {
    u.off = malloc(u.n * sizeof(uint32_t));
    u.mode = malloc(u.n * sizeof(uint16_t));
    u.names = malloc((size_t)used);
    ok = u.off && u.mode && u.names && fread(u.off, sizeof(uint32_t), u.n, f) == u.n &&
         fread(u.mode, sizeof(uint16_t), u.n, f) == u.n && fread(u.names, 1, (size_t)used, f) == used && u.names[used - 1] == 0;
    for(unsigned i = 0; ok && i < u.n; i++) ok = u.off[i] < used && (u.mode[i] & ~07777u) == 0;
  }
  ok = ok && fgetc(f) == EOF && u.path[0] == '/' && u.real[0] == '/';
  fclose(f);
  if(!ok) { undo_free(&u); (void)unlink(file); return; }
  u.cap = u.n;
  u.used = u.bcap = (size_t)used;
  u.dev = (dev_t)dev;
  u.root_old &= 07777;
  u.root_new &= 07777;
  u.valid = 1;
  g_undo = u;
}

#ifdef PS5TM_HOST_TEST
/* the host test's restart of the app: the record in memory goes, the file stays */
void fm_test_undo_restart(void);
void
fm_test_undo_restart(void) {
  pthread_mutex_lock(&g_undo_lock);
  undo_free(&g_undo);
  g_undo_loaded = 0;
  pthread_mutex_unlock(&g_undo_lock);
}
#endif

typedef struct {
  unsigned changed, failed, seen;
  int      first_err, partial;
  dev_t    dev;
  uint64_t until;
  size_t   root_len;                              /* strlen of the folder's real path: entries are noted relative to it */
  fm_undo_t *undo;
  char     path[FM_PATH + 64];
} chmod_walk_t;

static uint64_t
chmod_clock_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static mode_t
chmod_dir_mode(mode_t m) {
  return m | ((m & 0444) >> 2);
}

static void
chmod_one(chmod_walk_t *w, mode_t m, unsigned old) {
  if(chmod(w->path, m) == 0) {
    w->changed++;
    if(w->undo && (old & 07777) != (m & 07777)) undo_add(w->undo, w->path + w->root_len + 1, old);
  }
  else { w->failed++; if(!w->first_err) w->first_err = errno; }
}

static void
chmod_tree(chmod_walk_t *w, mode_t mode, int depth) {
  if(depth > 64) { w->partial = 1; return; }
  DIR *d = opendir(w->path);
  if(!d) { w->failed++; if(!w->first_err) w->first_err = errno; return; }
  size_t l = strlen(w->path);
  struct dirent *e;
  while(!w->partial && (e = readdir(d)) != NULL) {
    if(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    if(++w->seen > FM_CHMOD_MAX || ((w->seen & 255) == 0 && chmod_clock_ms() > w->until)) { w->partial = 1; break; }
    size_t nl = strlen(e->d_name);
    if(l + 1 + nl >= sizeof(w->path)) { w->failed++; continue; }
    w->path[l] = '/';
    memcpy(w->path + l + 1, e->d_name, nl + 1);
    struct stat st;
    if(lstat(w->path, &st) == 0 && st.st_dev == w->dev && (S_ISDIR(st.st_mode) || S_ISREG(st.st_mode))) {
      chmod_one(w, S_ISDIR(st.st_mode) ? chmod_dir_mode(mode) : mode, (unsigned)st.st_mode);
      if(S_ISDIR(st.st_mode)) chmod_tree(w, mode, depth + 1);
    }
    w->path[l] = 0;
  }
  closedir(d);
}

/* "755" or "0755": the nine access bits as octal digits; -1 when it is something else (no set-ID or sticky bits). */
static int
chmod_mode(const cJSON *v) {
  if(cJSON_IsNumber(v)) return v->valueint >= 0 && v->valueint <= 0777 ? v->valueint : -1;
  if(!cJSON_IsString(v)) return -1;
  const char *s = v->valuestring;
  size_t l = strlen(s);
  if(l < 3 || l > 4 || (l == 4 && s[0] != '0')) return -1;
  int m = 0;
  for(size_t i = 0; i < l; i++) {
    if(s[i] < '0' || s[i] > '7') return -1;
    m = m * 8 + (s[i] - '0');
  }
  return m;
}

static void
handle_chmod(int fd, const ps5tm_request_t *req) {
  cJSON *b = parse_body(req);
  const char *p0 = jstr(b, "path");
  int mode = chmod_mode(cJSON_GetObjectItem(b, "mode"));
  int deep = cJSON_IsTrue(cJSON_GetObjectItem(b, "recursive"));
  char src[FM_PATH];
  int ok = p0 && path_plain(p0) && strlen(p0) < sizeof(src);
  if(ok) snprintf(src, sizeof(src), "%s", p0);
  cJSON_Delete(b);
  if(!ok || mode < 0) {
    ps5tm_http_send_error(fd, 400, "bad_request", "Ungültiger Pfad oder ungültige Rechte (drei Ziffern 0 bis 7, z. B. 755).");
    return;
  }
  if(smb_refused(fd, src, NULL)) return;
  if(ps5tm_ntfs_path(src)) {
    ps5tm_http_send_error(fd, 403, "ntfs_no_chmod", "Auf einem NTFS-Laufwerk kann die App keine Rechte ändern.");
    return;
  }
  if(!writable(src)) {
    ps5tm_http_send_error(fd, 403, "read_only", "Hier lassen sich die Rechte nicht ändern (geschützt sind nur „/“, /dev, /proc und Verknüpfungen).");
    return;
  }
  {
    char jerr[300];
    if(ps5tm_filemgr_busy()) {
      ps5tm_http_send_error(fd, 409, "files_busy", "Der Dateimanager arbeitet gerade (Kopieren, Verschieben oder Löschen). Bitte danach noch einmal.");
      return;
    }
    if(other_job_active(jerr, sizeof(jerr))) {
      ps5tm_http_send_error(fd, 409, "job_busy", jerr);
      return;
    }
  }
  chmod_walk_t *w = calloc(1, sizeof(*w));
  if(!w) { ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
  struct stat st;
  if(real_path(src, w->path, sizeof(w->path)) != 0 || lstat(w->path, &st) != 0 || !(S_ISDIR(st.st_mode) || S_ISREG(st.st_mode))) {
    free(w);
    ps5tm_http_send_error(fd, 404, "not_found", "Das gibt es nicht (mehr).");
    return;
  }
  const int dir = S_ISDIR(st.st_mode);
  fm_undo_t *u = calloc(1, sizeof(*u));           /* the old rights, for "Rückgängig"; without memory there is just no undo */
  if(u) {
    snprintf(u->path, sizeof(u->path), "%s", src);
    snprintf(u->real, sizeof(u->real), "%s", w->path);
    u->dev = st.st_dev;
    u->root_old = (unsigned)st.st_mode & 07777;
    u->root_new = (unsigned)(dir ? chmod_dir_mode((mode_t)mode) : (mode_t)mode) & 07777;
  }
  if(chmod(w->path, dir ? chmod_dir_mode((mode_t)mode) : (mode_t)mode) != 0) {
    int e = errno;                                /* before the frees, which may change it */
    if(u) { undo_free(u); free(u); }
    free(w);
    char msg[500];
    snprintf(msg, sizeof(msg), "Die Rechte ließen sich nicht ändern: %s", io_words(e));
    ps5tm_http_send_error(fd, 500, "chmod_failed", msg);
    return;
  }
  if(dir && deep) {
    w->dev = st.st_dev;
    w->until = chmod_clock_ms() + FM_CHMOD_MS;
    w->root_len = strlen(w->path);
    w->undo = u;
    chmod_tree(w, (mode_t)mode, 0);
  }
  /* the record replaces the one before (one step); nothing changed at all (same bits, nothing inside): no undo */
  int undo_ok = 0, undo_full = 0;
  if(u) {
    undo_full = u->overflow;
    if(u->overflow || (u->root_old == u->root_new && u->n == 0)) { undo_free(u); free(u); u = NULL; }
    else {
      u->valid = 1;
      u->when_s = (int64_t)time(NULL);
      undo_ok = 1;
    }
  }
  pthread_mutex_lock(&g_undo_lock);
  g_undo_loaded = 1;                              /* a file of a run before is replaced, not read later over this one */
  if(u) { undo_free(&g_undo); g_undo = *u; free(u); undo_save_locked(); }
  else if(undo_full) { undo_free(&g_undo); undo_save_locked(); }   /* too many to keep: the step before is no longer the last change (review 16.12.2026: it was
                                                                      still offered, and gave the folder its old rights back while everything in it kept the new ones) */
  pthread_mutex_unlock(&g_undo_lock);
  char msg[400];
  int at = snprintf(msg, sizeof(msg), "Rechte %03o gesetzt", (unsigned)mode);
  if(dir && deep) at += w->changed == 1 ? snprintf(msg + at, sizeof(msg) - (size_t)at, ", dazu für 1 Eintrag darin")
                                     : snprintf(msg + at, sizeof(msg) - (size_t)at, ", dazu für %u Einträge darin", w->changed);
  if(w->failed && at < (int)sizeof(msg))
    at += snprintf(msg + at, sizeof(msg) - (size_t)at, "; %u nicht (%s)", w->failed, io_words(w->first_err));
  if(w->partial && at < (int)sizeof(msg))
    at += snprintf(msg + at, sizeof(msg) - (size_t)at, "; nicht alles erreicht (zu viele Einträge oder zu tief)");
  if(at < (int)sizeof(msg)) at += snprintf(msg + at, sizeof(msg) - (size_t)at, ".");
  if(!(dir && deep)) PS5TM_INFO("files_chmod", "Dateien: Rechte %03o für %.120s.", (unsigned)mode, src);
  else if(!w->partial) PS5TM_INFO("files_chmod", "Dateien: Rechte %03o für %.120s und alles darin: %u geändert, %u nicht.", (unsigned)mode, src, w->changed, w->failed);
  else PS5TM_INFO("files_chmod", "Dateien: Rechte %03o für %.120s und alles darin: %u geändert, %u nicht, nicht alles erreicht.", (unsigned)mode, src,
                  w->changed, w->failed);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddNumberToObject(o, "changed", w->changed);
  cJSON_AddNumberToObject(o, "failed", w->failed);
  cJSON_AddBoolToObject(o, "partial", w->partial);
  cJSON_AddBoolToObject(o, "undo", undo_ok);
  cJSON_AddBoolToObject(o, "undo_full", undo_full);   /* too many entries to keep their old rights */
  cJSON_AddStringToObject(o, "message", msg);
  free(w);
  send_obj(fd, 200, o);
}

/* GET chmod/undo: what "Rückgängig" would restore. POST chmod/undo {path}: restores it (path = the one of the last change; the
   page sends it, so a drive being ejected is refused as for every other change). */
/* "chmod_undo" {name, old_mode} in files/list when the remembered change is of an entry in this folder: the fullscreen app offers "Rückgängig"
   with it also after it was closed and opened again (11.12.2026). */
static void
undo_note(cJSON *o, const char *dir) {
  char parent[FM_PATH], name[FM_PATH], old[8];
  pthread_mutex_lock(&g_undo_lock);
  undo_load_locked();
  int have = g_undo.valid;
  if(have) {
    dir_name(g_undo.path, parent, sizeof(parent));
    const char *sl = strrchr(g_undo.path, '/');
    snprintf(name, sizeof(name), "%s", sl ? sl + 1 : g_undo.path);
    snprintf(old, sizeof(old), "%03o", g_undo.root_old);
    have = name[0] && !strcmp(parent, dir);
  }
  pthread_mutex_unlock(&g_undo_lock);
  if(!have) return;
  cJSON *u = cJSON_AddObjectToObject(o, "chmod_undo");
  if(!u) return;
  cJSON_AddStringToObject(u, "name", name);
  cJSON_AddStringToObject(u, "old_mode", old);
}

static cJSON *
undo_json(void) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  pthread_mutex_lock(&g_undo_lock);
  undo_load_locked();
  cJSON_AddBoolToObject(o, "available", g_undo.valid);
  if(g_undo.valid) {
    cJSON_AddStringToObject(o, "path", g_undo.path);
    char b[8];
    snprintf(b, sizeof(b), "%03o", g_undo.root_old); cJSON_AddStringToObject(o, "old_mode", b);
    snprintf(b, sizeof(b), "%03o", g_undo.root_new); cJSON_AddStringToObject(o, "new_mode", b);
    cJSON_AddNumberToObject(o, "entries", g_undo.n);
    const int64_t age = (int64_t)time(NULL) - g_undo.when_s;
    cJSON_AddNumberToObject(o, "age_s", (double)(age > 0 ? age : 0));
  }
  pthread_mutex_unlock(&g_undo_lock);
  return o;
}

static void
handle_chmod_undo(int fd, const ps5tm_request_t *req) {
  cJSON *b = parse_body(req);
  const char *p0 = jstr(b, "path");
  char want[FM_PATH];
  int ok = p0 && strlen(p0) < sizeof(want);
  if(ok) snprintf(want, sizeof(want), "%s", p0);
  cJSON_Delete(b);
  if(!ok) { ps5tm_http_send_error(fd, 400, "bad_request", "Ungültiger Pfad."); return; }
  {
    char jerr[300];
    if(ps5tm_filemgr_busy()) {
      ps5tm_http_send_error(fd, 409, "files_busy", "Der Dateimanager arbeitet gerade (Kopieren, Verschieben oder Löschen). Bitte danach noch einmal.");
      return;
    }
    if(other_job_active(jerr, sizeof(jerr))) { ps5tm_http_send_error(fd, 409, "job_busy", jerr); return; }
  }
  /* taken out under the lock: a second click does not restore twice */
  fm_undo_t u;
  pthread_mutex_lock(&g_undo_lock);
  undo_load_locked();
  int have = g_undo.valid && !strcmp(g_undo.path, want);
  if(have) { u = g_undo; memset(&g_undo, 0, sizeof(g_undo)); undo_save_locked(); }   /* the file goes too */
  pthread_mutex_unlock(&g_undo_lock);
  if(!have) { ps5tm_http_send_error(fd, 404, "no_undo", "Hier gibt es nichts mehr rückgängig zu machen."); return; }
  char real[FM_PATH + 64];
  struct stat st;
  if(!writable(u.path) || real_path(u.path, real, sizeof(real)) != 0 || strcmp(real, u.real) || lstat(real, &st) != 0 ||
     st.st_dev != u.dev || !(S_ISDIR(st.st_mode) || S_ISREG(st.st_mode))) {
    undo_free(&u);
    ps5tm_http_send_error(fd, 409, "undo_gone", "Der Eintrag ist nicht mehr derselbe (verschoben, gelöscht oder auf einem anderen Laufwerk).");
    return;
  }
  unsigned restored = 0, failed = 0;
  int first_err = 0;
  char path[FM_PATH + 64 + 1024];
  /* the entries inside first, the deepest last noted first; the folder itself at the end */
  for(unsigned i = u.n; i-- > 0;) {
    if(snprintf(path, sizeof(path), "%s/%s", real, u.names + u.off[i]) >= (int)sizeof(path)) { failed++; continue; }
    struct stat es;
    if(lstat(path, &es) != 0 || es.st_dev != u.dev || !(S_ISDIR(es.st_mode) || S_ISREG(es.st_mode))) {
      failed++; if(!first_err) first_err = ENOENT; continue;
    }
    if(chmod(path, (mode_t)u.mode[i]) == 0) restored++;
    else { failed++; if(!first_err) first_err = errno; }
  }
  int root_ok = chmod(real, (mode_t)u.root_old) == 0;
  if(!root_ok) { failed++; if(!first_err) first_err = errno; }
  char msg[400];
  int at = snprintf(msg, sizeof(msg), "Alte Rechte %03o wiederhergestellt", u.root_old);
  if(u.n) at += restored == 1 ? snprintf(msg + at, sizeof(msg) - (size_t)at, ", dazu für 1 Eintrag darin")
                              : snprintf(msg + at, sizeof(msg) - (size_t)at, ", dazu für %u Einträge darin", restored);
  if(failed && at < (int)sizeof(msg))
    at += snprintf(msg + at, sizeof(msg) - (size_t)at, "; %u nicht (%s)", failed, io_words(first_err));
  if(at < (int)sizeof(msg)) snprintf(msg + at, sizeof(msg) - (size_t)at, ".");
  PS5TM_INFO("files_chmod_undo", "Dateien: alte Rechte %03o für %.120s wiederhergestellt, %u Einträge darin, %u nicht.",
             u.root_old, u.path, restored, failed);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddNumberToObject(o, "restored", restored + (root_ok ? 1 : 0));
  cJSON_AddNumberToObject(o, "failed", failed);
  cJSON_AddStringToObject(o, "message", msg);
  undo_free(&u);
  send_obj(fd, 200, o);
}


/* ------------------------------------------------------------------ upload */

static int
read_some(int fd, char *buf, size_t n) {
  for(;;) {
    ssize_t r = read(fd, buf, n);
    if(r < 0 && errno == EINTR) continue;
    return (int)r;
  }
}

static int keep_both_name(const char *dest, const char *base, int is_dir, char *t, size_t tn, char *rt, size_t rn);

/* An upload's folder, name and choice for a taken name, out of its query. */
typedef struct { char dir[FM_PATH], name[FM_NAME * 3], conflict[16], t[FM_PATH], real[FM_PATH + 64]; } up_ask_t;

static int
query_has(const char *query, const char *key) {            /* the parameter itself, not "xkey=" (review 30.11.2026) */
  const size_t kl = strlen(key);
  for(const char *q = query; q && *q; q = strchr(q, '&') ? strchr(q, '&') + 1 : NULL)
    if(!strncmp(q, key, kl) && q[kl] == '=') return 1;
  return 0;
}

/* The first questions of an upload, one piece of code for the upload and for the page's question before it (upload/ready), in one order: folder and
   name, then the choice for a taken name. They were two copies (review 04.12.2026): a name too long or badly coded, and one with a backslash or a
   control character for an NTFS drive, was "ok" for the question and "bad_name" for the upload. 0, or -1 with the answer in rep. */
static int
upload_names(const char *query, up_ask_t *a, up_reply_t *rep) {
  memset(a, 0, sizeof(*a));
  if(query_value(query, "path", a->dir, sizeof(a->dir)) != 0 || query_value(query, "name", a->name, sizeof(a->name)) != 0 ||
     !path_plain(a->dir) || !name_ok(a->name) || join(a->dir, a->name, a->t, sizeof(a->t)) != 0 || real_path(a->t, a->real, sizeof(a->real)) != 0) {
    up_err(rep, 400, "bad_name", "Ungültiger Ordner oder Dateiname.");
    return -1;
  }
  if(ps5tm_smb_path(a->dir)) { up_err(rep, 403, "smb_read_only", net_read_only(a->dir)); return -1; }
  /* What to do about a name already taken: "" asks, or "replace", "keep", "skip". Anything else is refused, not taken as "ask"
     (audit 30.11.2026). */
  if(query_value(query, "conflict", a->conflict, sizeof(a->conflict)) != 0 && query_has(query, "conflict"))
    snprintf(a->conflict, sizeof(a->conflict), "?");           /* there, but broken or too long */
  if(a->conflict[0] && strcmp(a->conflict, "replace") && strcmp(a->conflict, "keep") && strcmp(a->conflict, "skip")) {
    up_err(rep, 400, "bad_conflict", "Unbekannte Wahl für einen Namen, den es schon gibt.");
    return -1;
  }
  return 0;
}

/* What an upload onto the console's own file systems is asked before a byte of its body is read (for an NTFS drive fmn_upload_check asks it), for
   the upload and for upload/ready alike. A name already taken is answered as copy/move answer it: "" asks (409 "exists"), "replace" writes over the
   existing file once the whole upload is in, "keep" saves it under a free "name (2)", "skip" leaves the target untouched and reports success without
   writing anything. 0 = it would be taken; 1 = the name is there and "skip" was chosen (the answer in rep, nothing to send); -1 = refused (in rep). */
static int
upload_room(const up_ask_t *a, uint64_t total, up_reply_t *rep) {
  if(!dir_writable(a->dir) || !writable(a->t)) {
    up_err(rep, 403, "read_only", "Hierhin darf nichts geladen werden (geschützt sind nur „/“, /dev, /proc und Verknüpfungen).");
    return -1;
  }
  struct stat st;
  const int exists = lstat(a->real, &st) == 0;
  if(exists && !strcmp(a->conflict, "skip")) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddBoolToObject(o, "skipped", 1);
    cJSON_AddStringToObject(o, "path", a->t);
    rep->status = 200;
    rep->obj = o;
    return 1;
  }
  if(exists && a->conflict[0] == 0) {
    rep->status = 409;
    rep->obj = taken_obj(S_ISDIR(st.st_mode));
    return -1;
  }
  /* a folder is not replaced by a file: said now, not after the whole file has come (again at the end, for a folder that appears meanwhile) */
  if(exists && S_ISDIR(st.st_mode) && !strcmp(a->conflict, "replace")) {
    up_err(rep, 409, "refused", FM_DIR_WORDS);
    return -1;
  }
  if(exists && !strcmp(a->conflict, "keep")) {              /* no free "name (2)" to "name (999)": said now, too */
    char t2[FM_PATH], rt2[FM_PATH + 64];
    if(keep_both_name(a->dir, a->name, 0, t2, sizeof(t2), rt2, sizeof(rt2)) != 0) {
      up_err(rep, 500, "name_failed", "Für diese Datei ließ sich im Ziel kein freier Name finden.");
      return -1;
    }
  }
  const int big = fat32_too_big(a->dir, total);
  if(big == 1) {
    up_err(rep, 409, "too_big", FM_FAT32_WORDS);
    return -1;
  }
  if(big == 2) {                                              /* known in a minute at most: the page waits on files_busy and asks again */
    up_err(rep, 409, "files_busy", PS5TM_FS_UNSURE_WORDS);
    return -1;
  }
  uint64_t fr = 0;
  if(space_free(a->dir, &fr) == 0 && (fr < FM_SPACE_SPARE || fr - FM_SPACE_SPARE < total)) {
    up_err(rep, 409, "no_space", "Auf dem Laufwerk ist dafür nicht genug Platz.");
    return -1;
  }
  return 0;
}

/* The last upload that ended with a write error or as too slow, while part of its body was still on the way: the console answers and closes with the
   rest unread, and the page then often sees only a broken connection. It asks upload/ready with broke=1 after that, and gets this reason once, instead
   of "ok" (it sent the whole file a second time and ended with "Die Verbindung brach ab"; review 04.12.2026). Kept for a minute, for this folder, name
   and size only; guarded by g_lock. */
static struct { int set; char dir[FM_PATH], name[FM_NAME]; uint64_t size, at_ms; int status; char code[24], msg[500]; } g_up_failed;

static void
up_failed_note(const char *dir, const char *name, uint64_t size, const up_reply_t *rep) {
  pthread_mutex_lock(&g_lock);
  g_up_failed.set = 1;
  snprintf(g_up_failed.dir, sizeof(g_up_failed.dir), "%s", dir);
  snprintf(g_up_failed.name, sizeof(g_up_failed.name), "%s", name);
  g_up_failed.size = size;
  g_up_failed.at_ms = ps5tm_mono_ms();
  g_up_failed.status = rep->status;
  snprintf(g_up_failed.code, sizeof(g_up_failed.code), "%s", rep->code);
  snprintf(g_up_failed.msg, sizeof(g_up_failed.msg), "%s", rep->msg);
  pthread_mutex_unlock(&g_lock);
}

static int
up_failed_take(const char *dir, const char *name, uint64_t size, up_reply_t *rep) {
  int hit = 0;
  pthread_mutex_lock(&g_lock);
  if(g_up_failed.set && ps5tm_mono_ms() - g_up_failed.at_ms > 60000) g_up_failed.set = 0;
  if(g_up_failed.set && g_up_failed.size == size && !strcmp(g_up_failed.dir, dir) && !strcmp(g_up_failed.name, name)) {
    up_err(rep, g_up_failed.status, g_up_failed.code, g_up_failed.msg);
    g_up_failed.set = 0;
    hit = 1;
  }
  pthread_mutex_unlock(&g_lock);
  return hit;
}

/* Part files the console could not remove (05.12.2026). When a stick is pulled while an upload writes to it, the write fails and the part file cannot
   be deleted: the drive is gone. Tried on a console: the old file stayed whole, but `<name>.ps5cc-hochladen` (79 MB there) lay on the stick when it
   was put in again, until the same name was uploaded once more. So the path is remembered here with the bytes the upload had written (the file on
   the drive is never bigger), and the next time the file manager asks for its places or lists a folder, the part file goes: only when the drive it
   lies on is there again, through the drive gate (refused while that drive is being ejected or settles, and an eject that begins waits for it), only
   a plain file of that very path and not bigger than what was written, and never while an upload runs (its part file may have the same name). Kept
   until the app ends; eight paths, the oldest gives way. Guarded by g_lock. */
#define UP_LEFT_MAX 8
static struct { char path[FM_PATH + 96]; uint64_t got; } g_up_left[UP_LEFT_MAX];
static unsigned g_up_left_n, g_up_left_next;

#ifdef FM_TEST_GONE
int FM_TEST_GONE(void);                           /* host test only: 1 while the test's drive is pulled (nothing on it can be deleted, it is not mounted),
                                                     2 while it is there but read-only (mounted, nothing on it can be deleted) */
#endif
static int
part_drive_present(const char *path) {
#ifdef FM_TEST_GONE
  (void)path;
  return FM_TEST_GONE() != 1;
#else
  return ps5tm_path_drive_present(path);
#endif
}
static int
part_unlink(const char *path) {
#ifdef FM_TEST_GONE
  const int gone = FM_TEST_GONE();
  if(gone) { errno = gone == 2 ? EROFS : EIO; return -1; }
#endif
  return unlink(path);
}

static void
up_left_forget(const char *path) {
  pthread_mutex_lock(&g_lock);
  for(int i = 0; i < UP_LEFT_MAX; i++)
    if(g_up_left[i].path[0] && !strcmp(g_up_left[i].path, path)) { g_up_left[i].path[0] = 0; g_up_left_n--; }
  pthread_mutex_unlock(&g_lock);
}

/* An upload's part file goes; one that cannot be deleted because its drive is gone is remembered for up_left_sweep. */
static void
part_drop(const char *tmp, uint64_t got) {
  if(part_unlink(tmp) == 0) return;
  const int e = errno;
  if(e == ENOENT && part_drive_present(tmp)) return;       /* not there, on a drive that is: nothing to remember */
  pthread_mutex_lock(&g_lock);
  int at = -1;
  for(int i = 0; i < UP_LEFT_MAX && at < 0; i++) if(!strcmp(g_up_left[i].path, tmp)) at = i;
  for(int i = 0; i < UP_LEFT_MAX && at < 0; i++) if(!g_up_left[i].path[0]) at = i;
  if(at < 0) at = (int)(g_up_left_next++ % UP_LEFT_MAX);
  if(!g_up_left[at].path[0]) g_up_left_n++;
  snprintf(g_up_left[at].path, sizeof(g_up_left[at].path), "%s", tmp);
  g_up_left[at].got = got;
  pthread_mutex_unlock(&g_lock);
  PS5TM_WARN("files_upload_part_left", "Dateien: Die Teil-Datei %.150s ließ sich nicht entfernen (%s). Die App entfernt sie, sobald das Laufwerk wieder da ist.", tmp,
             io_words(e));
}

static void
up_left_sweep(void) {
  pthread_mutex_lock(&g_lock);
  const unsigned n = g_up_left_n;
  pthread_mutex_unlock(&g_lock);
  if(!n) return;                                            /* the usual case: one look */
  if(pthread_mutex_trylock(&g_upload_lock) != 0) return;    /* an upload runs: next time */
  __atomic_store_n(&g_up_sweeping, 1, __ATOMIC_RELEASE);
  for(int i = 0; i < UP_LEFT_MAX; i++) {
    char path[FM_PATH + 96];
    pthread_mutex_lock(&g_lock);
    snprintf(path, sizeof(path), "%s", g_up_left[i].path);
    const uint64_t got = g_up_left[i].got;
    pthread_mutex_unlock(&g_lock);
    if(!path[0]) continue;
    const int gate = ps5tm_drive_enter(path);
    if(gate == 0) continue;                                 /* that drive is being ejected or settles */
    int done = 0, removed = 0;
    if(part_drive_present(path)) {
      struct stat st;
      if(lstat(path, &st) != 0) done = errno == ENOENT || errno == ENOTDIR;                 /* gone by itself (or with its folder) */
      else if(!S_ISREG(st.st_mode) || (uint64_t)st.st_size > got) done = 1;                 /* not what the upload left: never touched */
      else done = removed = part_unlink(path) == 0;                                         /* a drive that came back read-only: tried again later */
    }
    ps5tm_drive_leave(gate);
    if(done) up_left_forget(path);
    if(removed) PS5TM_INFO("files_upload_leftover", "Dateien: eine übrig gebliebene Teil-Datei vom Hochladen entfernt: %.150s", path);
  }
  __atomic_store_n(&g_up_sweeping, 0, __ATOMIC_RELEASE);
  pthread_mutex_unlock(&g_upload_lock);
}

/* The lock of the one upload: at once, or after the look for leftovers when that holds it (a few files on a slow stick; audit 08.12.2026: an upload
   started in that moment was refused as "already under way"). 0 taken. */
static int
upload_lock_take(void) {
  if(pthread_mutex_trylock(&g_upload_lock) == 0) return 0;
  if(!__atomic_load_n(&g_up_sweeping, __ATOMIC_ACQUIRE)) return -1;
  struct timespec until;
  clock_gettime(CLOCK_REALTIME, &until);
  until.tv_sec += 5;
  return pthread_mutex_timedlock(&g_upload_lock, &until) == 0 ? 0 : -1;
}

/* The part file an upload is written to: `<name>.ps5cc-hochladen` beside the target, and for a name too long for that ending (240 bytes and more
   failed with "name too long", though the name itself fits; review 04.12.2026) `.ps5cc-hochladen-1` in the same folder. A leftover of a crashed or
   killed upload under such a name (audit 11.11.2026, F-14) goes first: only one upload runs at a time (g_upload_lock is held here), so a plain file
   of this name is not under way any more; a link or folder of that name is left alone. The descriptor, or -1 and errno. */
static int
upload_part_open(const char *real, char *tmp, size_t tn) {
  for(int k = 0; k < 2; k++) {
    int n;
    if(k == 0) n = snprintf(tmp, tn, "%s" UPLOAD_EXT, real);
    else {
      const char *sl = strrchr(real, '/');
      n = snprintf(tmp, tn, "%.*s/" UPLOAD_EXT "-1", sl ? (int)(sl - real) : 0, real);
    }
    if(n < 0 || (size_t)n >= tn) { errno = ENAMETOOLONG; continue; }
    int out = open(tmp, O_WRONLY | O_CREAT | O_EXCL, 0777);          /* 0777 like a game file (lz4pack.h), as FTP does */
    if(out < 0 && errno == EEXIST) {
      struct stat ls;
      if(lstat(tmp, &ls) == 0 && S_ISREG(ls.st_mode) && unlink(tmp) == 0) {
        PS5TM_INFO("files_upload_leftover", "Dateien: eine übrig gebliebene Teil-Datei vom Hochladen entfernt: %.150s", tmp);
        out = open(tmp, O_WRONLY | O_CREAT | O_EXCL, 0777);
      } else errno = EEXIST;
    }
    if(out >= 0) up_left_forget(tmp);                       /* this name is the running upload's now, not a leftover to sweep */
    if(out >= 0 || errno != ENAMETOOLONG) return out;
  }
  return -1;
}

static void
receive_upload(int fd, const char *query, const char *prefix, size_t prefix_len, size_t total, up_reply_t *rep) {
  up_ask_t a;
  char tmp[FM_PATH + 96];
  if(upload_names(query, &a, rep) != 0) { ps5tm_http_drain(fd, prefix_len, total); return; }
  if(ps5tm_ntfs_path(a.dir)) {
    fmn_receive_upload(fd, a.dir, a.name, a.conflict, prefix, prefix_len, total, rep);
    return;
  }
  /* every refusal reads the body off first (budgeted, ps5tm_http_drain): else the answer is lost in a reset */
  if(upload_room(&a, (uint64_t)total, rep) != 0) { ps5tm_http_drain(fd, prefix_len, total); return; }
  int out = upload_part_open(a.real, tmp, sizeof(tmp));
  if(out < 0) {
    char msg[500];
    snprintf(msg, sizeof(msg), "Die Datei ließ sich nicht anlegen: %s", io_words(errno));
    ps5tm_http_drain(fd, prefix_len, total);                /* as every other refusal: else the answer is lost in a reset (audit 30.11.2026) */
    up_err(rep, 500, "create_failed", msg);
    return;
  }
  (void)fchmod(out, 0777);
  ps5tm_powerguard_hold();
  char *buf = malloc(FM_BUF);
  size_t got = 0;
  int werr = buf ? 0 : ENOMEM;
  size_t first = prefix_len < total ? prefix_len : total;
  if(!werr && first) {
    if(write(out, prefix, first) != (ssize_t)first) werr = errno ? errno : EIO;
    got = first;
  }
  uint64_t t0 = ps5tm_mono_ms();
  int too_slow = 0;
  while(!werr && got < total) {
    size_t want = total - got < FM_BUF ? total - got : FM_BUF;
    int r = read_some(fd, buf, want);
    if(r <= 0) break;
    /* a sender that trickles a few bytes now and then would hold the upload and the rest-mode guard for good: after two minutes
       at least 16 KB/s on average, else the upload ends (review 15.10.2026) */
    uint64_t el = ps5tm_mono_ms() - t0;
    if(el > 120000 && (uint64_t)got < (el / 1000) * 16384) { too_slow = 1; break; }
    ssize_t off = 0;
    while(off < r) {
      ssize_t k = write(out, buf + off, (size_t)(r - off));
      if(k < 0 && errno == EINTR) continue;
      if(k <= 0) { werr = errno ? errno : EIO; break; }
      off += k;
    }
    got += (size_t)r;
  }
  free(buf);
  if(!werr && got == total && fsync(out) != 0) werr = errno ? errno : EIO;   /* on the drive before it counts as saved */
  if(close(out) != 0 && !werr) werr = errno ? errno : EIO;
  ps5tm_powerguard_release();
  if(werr || got != total) {
    part_drop(tmp, (uint64_t)got);
    char msg[500];
    if(werr) snprintf(msg, sizeof(msg), "Schreiben ging nicht: %s", io_words(werr));
    else if(too_slow) snprintf(msg, sizeof(msg), "Die Übertragung war zu langsam und wurde nach %zu von %zu Bytes beendet. Nichts wurde gespeichert.", got, total);
    else snprintf(msg, sizeof(msg), "Die Übertragung brach nach %zu von %zu Bytes ab; nichts wurde gespeichert.", got, total);
    PS5TM_WARN("files_upload_failed", "Dateien: Hochladen von %.120s gescheitert: %.200s", a.t, msg);
    up_err(rep, werr ? 500 : 400, "upload_incomplete", msg);
    if((werr || too_slow) && got < total) up_failed_note(a.dir, a.name, (uint64_t)total, rep);   /* the answer may not reach the page */
    return;
  }
  /* The name may have been taken (or taken again) while the bytes came. "replace" and "keep" were asked for
     up front, so they apply to whatever is there now, not only to what was there at the start. */
  struct stat lst;
  int late_exists = lstat(a.real, &lst) == 0;
  if(late_exists && !strcmp(a.conflict, "replace")) {
    if(S_ISDIR(lst.st_mode)) {
      part_drop(tmp, (uint64_t)got);
      up_err(rep, 409, "refused", FM_DIR_WORDS);
      return;
    }
    if(rename(tmp, a.real) != 0) {
      part_drop(tmp, (uint64_t)got);
      char msg[300];
      snprintf(msg, sizeof(msg), "Ersetzen ging nicht: %s", io_words(errno));
      up_err(rep, 500, "rename_failed", msg);
      return;
    }
  } else if(late_exists && !strcmp(a.conflict, "keep")) {
    char t2[FM_PATH], rt2[FM_PATH + 64];
    if(keep_both_name(a.dir, a.name, 0, t2, sizeof(t2), rt2, sizeof(rt2)) != 0) {
      part_drop(tmp, (uint64_t)got);
      up_err(rep, 500, "name_failed", "Für diese Datei ließ sich im Ziel kein freier Name finden.");
      return;
    }
    if(rename(tmp, rt2) != 0) {
      part_drop(tmp, (uint64_t)got);
      char msg[300];
      snprintf(msg, sizeof(msg), "Speichern ging nicht: %s", io_words(errno));
      up_err(rep, 500, "rename_failed", msg);
      return;
    }
    snprintf(a.t, sizeof(a.t), "%s", t2);
  } else if(late_exists) {
    part_drop(tmp, (uint64_t)got);
    up_err(rep, 409, "exists", "Eine Datei dieses Namens ist inzwischen entstanden; nichts wurde überschrieben.");
    return;
  } else if(rename(tmp, a.real) != 0) {
    part_drop(tmp, (uint64_t)got);
    char msg[300];
    snprintf(msg, sizeof(msg), "Speichern ging nicht: %s", io_words(errno));
    up_err(rep, 500, "rename_failed", msg);
    return;
  }
  PS5TM_INFO("files_upload", "Dateien: hochgeladen: %.140s (%zu KB).", a.t, total / 1024);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "path", a.t);
  cJSON_AddNumberToObject(o, "bytes", (double)total);
  rep->status = 200;
  rep->obj = o;
}

static void
up_err(up_reply_t *r, int status, const char *code, const char *msg) {
  r->status = status;
  snprintf(r->code, sizeof(r->code), "%s", code);
  snprintf(r->msg, sizeof(r->msg), "%s", msg);
}

static void
up_send(int fd, up_reply_t *r) {
  if(r->obj) send_obj(fd, r->status ? r->status : 200, r->obj);
  else if(r->status) ps5tm_http_send_error(fd, r->status, r->code, r->msg);
  else ps5tm_http_send_error(fd, 500, "upload_failed", "Das Hochladen endete ohne Antwort.");
  r->obj = NULL;
}

static int other_job_active(char *err, size_t n);

/* GET /api/v1/files/upload/ready?path=&name=&size=&conflict=: whether the upload of this file would be taken now, the same questions as
   the upload asks before it reads the body (busy, the drive ejecting, and with a name: name, rights, a name taken, room), nothing claimed. A name that
   is there with conflict=skip is {ok, skipped}: nothing to send (it fell through to the room question; review 04.12.2026).
   The page asks it when an upload broke off without an answer (the refusal of a big file is read off only up to 64 MiB or 15 s, ps5tm_http_drain,
   then the connection closes) and, while it waits for a busy console, instead of sending the file again (review 30.11.2026). */
static void
upload_ready_answer(int fd, const ps5tm_request_t *req) {
  pthread_mutex_lock(&g_lock);
  const int job = g_job.state == FM_COUNTING || g_job.state == FM_COPYING || g_job.state == FM_DELETING;
  const int up = g_uploads > 0;
  pthread_mutex_unlock(&g_lock);
  if(job) { ps5tm_http_send_error(fd, 409, "files_busy", "Der Dateimanager arbeitet gerade (Kopieren, Verschieben oder Löschen). Bitte danach noch einmal."); return; }
  if(up) { ps5tm_http_send_error(fd, 409, "upload_busy", "Es wird gerade schon eine Datei hochgeladen."); return; }
  char why[200];
  if(other_job_active(why, sizeof(why))) { ps5tm_http_send_error(fd, 409, "files_busy", why); return; }
  char upath[FM_PATH], ureal[FM_PATH + 64];
  if(query_value(req->query, "path", upath, sizeof(upath)) == 0 && path_plain(upath) &&
     (ps5tm_usbeject_settling(upath) || (real_path(upath, ureal, sizeof(ureal)) == 0 && ps5tm_usbeject_settling(ureal)))) {
    ps5tm_http_send_error(fd, 409, "files_busy", "Das Laufwerk wird gerade ausgeworfen. Der Dateimanager liest in dieser Zeit nichts davon; danach geht es wieder.");
    return;
  }
  /* With a name: the questions the upload asks, from the same code and in its order (upload_names, upload_room; review 04.12.2026). */
  if(query_has(req->query, "name")) {
    up_ask_t a;
    up_reply_t rep;
    memset(&rep, 0, sizeof(rep));
    if(upload_names(req->query, &a, &rep) != 0) { up_send(fd, &rep); return; }
    char num[24] = "", broke[4] = "";
    query_value(req->query, "size", num, sizeof(num));
    const uint64_t total = num[0] ? strtoull(num, NULL, 10) : 0;
    /* asked after an upload that broke off without an answer: why the console ended it, when it did (g_up_failed) */
    if(query_value(req->query, "broke", broke, sizeof(broke)) == 0 && !strcmp(broke, "1") && up_failed_take(a.dir, a.name, total, &rep)) {
      up_send(fd, &rep);
      return;
    }
    if(ps5tm_ntfs_path(a.dir)) {
      int status = 0;
      const char *code = "";
      char msg[500];
      const int r = fmn_upload_check(a.dir, a.name, a.conflict, total, &status, &code, msg, sizeof(msg));
      if(r < 0) { ps5tm_http_send_error(fd, status, code, msg); return; }
      if(r > 0) { ps5tm_http_send_json(fd, 200, "{\"ok\":true,\"skipped\":true}"); return; }
    } else if(upload_room(&a, total, &rep) != 0) { up_send(fd, &rep); return; }
  }
  ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
}

/* The question reads the drive (the folder, the name, the room) and counts itself as a read for its whole time, entered before it looks at the eject
   as with_read does: an eject that starts beside it waits for it (review 30.11.2026). Its own answer while the drive settles stays files_busy, the
   code the upload gives, so that the page waits instead of failing. */
static void
handle_upload_ready(int fd, const ps5tm_request_t *req) {
  pthread_mutex_lock(&g_lock);
  g_reads++;
  pthread_mutex_unlock(&g_lock);
  upload_ready_answer(fd, req);
  pthread_mutex_lock(&g_lock);
  g_reads--;
  pthread_mutex_unlock(&g_lock);
}

/* A folder name that is taken: 409 with where it lies and whether it is a folder. The upload queue of the page then goes on into it (or stops
   when it is a file), and on NTFS learns the name the drive holds it under (audit 30.11.2026). */
static void
mkdir_taken(int fd, const char *path, int is_dir) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 0);
  cJSON_AddStringToObject(o, "code", "mkdir_failed");
  cJSON_AddStringToObject(o, "message", "Diesen Namen gibt es hier schon.");
  cJSON_AddBoolToObject(o, "exists", 1);
  cJSON_AddBoolToObject(o, "is_dir", is_dir);
  cJSON_AddStringToObject(o, "path", path);
  send_obj(fd, 409, o);
}

void
ps5tm_filemgr_receive_upload(int fd, const char *query, const char *prefix, size_t prefix_len, size_t total) {
  /* not beside a copy, move or delete of the file manager: a move deletes its source at the end, and a file
     uploaded into that folder meanwhile would go with it, never copied */
  /* the claim and the check are one step, as in start_job() */
  pthread_mutex_lock(&g_lock);
  int job = g_job.state == FM_COUNTING || g_job.state == FM_COPYING || g_job.state == FM_DELETING;
  int up  = g_uploads > 0;
  if(!job && !up) g_uploads++;
  pthread_mutex_unlock(&g_lock);
  /* A refusal reads off the body first (budgeted, see ps5tm_http_drain): an answer sent while the sender is still writing is lost in a connection
     reset, and the page shows a network error instead of the reason. */
  if(job) {
    ps5tm_http_drain(fd, prefix_len, total);
    ps5tm_http_send_error(fd, 409, "files_busy", "Der Dateimanager arbeitet gerade (Kopieren, Verschieben oder Löschen). Bitte danach noch einmal.");
    return;
  }
  if(up) {
    ps5tm_http_drain(fd, prefix_len, total);
    ps5tm_http_send_error(fd, 409, "upload_busy", "Es wird gerade schon eine Datei hochgeladen.");
    return;
  }
  /* the other jobs of the app write into the same folders, and a move or delete takes its source away at the end */
  char why[200];
  int other = other_job_active(why, sizeof(why));
  /* counted already (g_uploads: the eject waits for it); its target is asked before anything is written (review of 21.11.2026, R2) */
  char upath[FM_PATH], ureal[FM_PATH + 64];
  if(!other && query_value(query, "path", upath, sizeof(upath)) == 0 && path_plain(upath) &&
     (ps5tm_usbeject_settling(upath) || (real_path(upath, ureal, sizeof(ureal)) == 0 && ps5tm_usbeject_settling(ureal)))) {
    snprintf(why, sizeof(why), "Das Laufwerk wird gerade ausgeworfen. Der Dateimanager liest in dieser Zeit nichts davon; danach geht es wieder.");
    other = 1;
  }
  up_reply_t rep;
  memset(&rep, 0, sizeof(rep));
  if(!other && upload_lock_take() != 0) {
    snprintf(why, sizeof(why), "Es wird gerade schon eine Datei hochgeladen.");
    other = 1;
  } else if(!other) {
    receive_upload(fd, query, prefix, prefix_len, total, &rep);
    pthread_mutex_unlock(&g_upload_lock);
  }
  pthread_mutex_lock(&g_lock);
  g_uploads--;
  pthread_mutex_unlock(&g_lock);
  if(other) {
    ps5tm_http_drain(fd, prefix_len, total);
    ps5tm_http_send_error(fd, 409, "files_busy", why);
  } else up_send(fd, &rep);                          /* only now: the next upload of the queue finds the way free */
}


/* ------------------------------------------------------------------ the job: small things */

static int
cancelled(void) {
  return __atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE);
}

static void
job_current(const char *v) {
  pthread_mutex_lock(&g_lock);
  snprintf(g_job.current, sizeof(g_job.current), "%s", v);
  pthread_mutex_unlock(&g_lock);
}

#ifdef FM_TEST_HOOK
void FM_TEST_HOOK(void);                          /* host test only: may slow the job down to cancel it midway */
#endif

/* The folder the entries of a job lie in, for "von … nach …" in the display: their common parent, or "" when they differ. */
static void
common_parent(const fm_args_t *a, char *out, size_t n) {
  out[0] = 0;
  for(unsigned i = 0; i < a->n; i++) {
    char p[FM_PATH];
    snprintf(p, sizeof(p), "%s", a->src[i]);
    size_t len = strlen(p);
    while(len > 1 && p[len - 1] == '/') p[--len] = 0;
    char *slash = strrchr(p, '/');
    if(!slash) { out[0] = 0; return; }
    if(slash == p) p[1] = 0; else *slash = 0;
    if(i == 0) snprintf(out, n, "%s", p);
    else if(strcmp(out, p)) { out[0] = 0; return; }
  }
}

/* A folder a delete has removed: counted and shown, so a delete of many empty folders does not stand still on screen. */
static void
job_folder_gone(const char *vpath) {
  pthread_mutex_lock(&g_lock);
  snprintf(g_job.current, sizeof(g_job.current), "%s", vpath);
  g_job.folders_done++;
  pthread_mutex_unlock(&g_lock);
}

static void
job_add(uint64_t bytes, uint64_t files) {
#ifdef FM_TEST_HOOK
  FM_TEST_HOOK();
#endif
  pthread_mutex_lock(&g_lock);
  g_job.bytes_done += bytes;
  g_job.files_done += files;
  uint64_t now = ps5tm_mono_ms();
  if(!g_job.rate_ms) {
    g_job.rate_ms = now;
    g_job.rate_bytes = g_job.bytes_done;
  } else if(now - g_job.rate_ms >= 1000) {
    double inst = (double)(g_job.bytes_done - g_job.rate_bytes) * 1000.0 / (double)(now - g_job.rate_ms);
    g_job.rate_bps = g_job.rate_bps > 0 ? 0.7 * g_job.rate_bps + 0.3 * inst : inst;     /* a little smoothing: the bar is read, not measured */
    g_job.rate_ms = now;
    g_job.rate_bytes = g_job.bytes_done;
  }
  pthread_mutex_unlock(&g_lock);
}

static void
job_state(int s) {
  pthread_mutex_lock(&g_lock);
  g_job.state = s;
  pthread_mutex_unlock(&g_lock);
}

static int
other_job_active(char *err, size_t n) {
  char w[160];
  if(ps5tm_jobs_busy_except(PS5TM_JOB_FILEMGR, 0, w, sizeof(w))) {
    snprintf(err, n, "%s. Bitte danach noch einmal.", w);
    return 1;
  }
  return 0;
}

#define FM_PLAN_BUDGET_MS 60000u        /* the most that counting for a plan may take */
/* the most the delete plan counts before it answers (12.12.2026: 205,000 files on a USB stick took longer than the pages wait for the plan;
   the numbers are then "more than", and the delete job counts the rest first) */
#ifndef FM_DELPLAN_BUDGET_MS
#define FM_DELPLAN_BUDGET_MS 8000u
#else
unsigned fm_delplan_ms(void);                     /* host test only: -DFM_DELPLAN_BUDGET_MS=fm_delplan_ms() */
#endif

typedef struct {
  uint64_t files, bytes, seen;
  int      err;
  uint64_t dirs;                      /* folders below (and the start itself, when it is one) */
  uint64_t deadline_ms;               /* 0: none; else counting stops there, partial = 1 (the numbers are a lower bound) */
  int      partial;
  int      live;                      /* counted by a job: shown as it goes (g_job.*_total = base + counted) and stopped by "Abbrechen" (ECANCELED) */
  uint64_t base_files, base_bytes, base_dirs;
} count_t;

#ifdef FM_TEST_HOOK_COUNT
void FM_TEST_HOOK_COUNT(void);
#endif

static void
count_publish(count_t *c) {
#ifdef FM_TEST_HOOK_COUNT
  FM_TEST_HOOK_COUNT();                           /* host test only: a slow count, to cancel it midway */
#endif
  if(cancelled()) { c->err = ECANCELED; return; }
  pthread_mutex_lock(&g_lock);
  g_job.files_total = c->base_files + c->files;
  g_job.bytes_total = c->base_bytes + c->bytes;
  g_job.folders_total = c->base_dirs + c->dirs;
  pthread_mutex_unlock(&g_lock);
}

/* Files and bytes below real (not following links, not entering another drive). */
static void
count_tree(const char *real, dev_t dev, int depth, count_t *c) {
  if(c->err) return;
  if(depth > FM_DEPTH) { c->err = ELOOP; return; }
  if(++c->seen > FM_COUNT_MAX) { c->err = E2BIG; return; }
  if(c->deadline_ms && (c->seen & 255) == 0 && ps5tm_mono_ms() > c->deadline_ms) { c->partial = 1; c->err = ETIMEDOUT; return; }
  if((c->seen & 255) == 0) {
#ifdef FM_TEST_HOOK_COUNT
    if(!c->live) FM_TEST_HOOK_COUNT();            /* host test only: a slow plan, to run out of its time */
#endif
    if(c->live && (count_publish(c), c->err)) return;
  }
  struct stat st;
  if(lstat(real, &st) != 0) { c->err = errno; return; }
  if(S_ISREG(st.st_mode)) { c->files++; c->bytes += (uint64_t)st.st_size; return; }
  if(!S_ISDIR(st.st_mode) || st.st_dev != dev) { c->files++; return; }
  c->dirs++;
  DIR *d = opendir(real);
  if(!d) { c->err = errno; return; }
  struct dirent *e;
  char child[FM_PATH + 64];
  while(!c->err && (e = readdir(d)) != NULL) {
    if(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    if(snprintf(child, sizeof(child), "%s/%s", real, e->d_name) >= (int)sizeof(child)) { c->err = ENAMETOOLONG; break; }
    count_tree(child, dev, depth + 1, c);
  }
  closedir(d);
}


/* ------------------------------------------------------------------ view and size (07.10.2026) */

/* Looking, like the download, is allowed everywhere. A picture is sent as itself (types by extension only: never
   SVG, which can carry script), a text as plain text, cut at max bytes. Everything is "inline" and sealed with a
   header that lets the browser do nothing with it but show it. A file that is no text (a NUL byte or too many
   control characters in its first 8 KB) is refused with 415, so a binary never lands in the page as garbage. */
#define FM_VIEW_TEXT_DEFAULT  (256u * 1024)
#define FM_VIEW_TEXT_MAX      (1024u * 1024)
#define FM_VIEW_IMAGE_MAX     (16ull << 20)

static const char *
image_type(const char *name) {
  const char *dot = strrchr(name, '.');
  if(!dot) return NULL;
  static const struct { const char *ext, *type; } t[] = {
    { ".png", "image/png" }, { ".jpg", "image/jpeg" }, { ".jpeg", "image/jpeg" }, { ".gif", "image/gif" },
    { ".webp", "image/webp" }, { ".bmp", "image/bmp" }, { ".ico", "image/x-icon" },
  };
  for(size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++)
    if(!strcasecmp(dot, t[i].ext)) return t[i].type;
  return NULL;
}

static int
looks_like_text(const unsigned char *b, size_t n) {
  size_t ctl = 0;
  for(size_t i = 0; i < n; i++) {
    if(b[i] == 0) return 0;
    if(b[i] < 0x20 && b[i] != '\n' && b[i] != '\r' && b[i] != '\t' && b[i] != '\f' && b[i] != 0x1b) ctl++;
  }
  return n == 0 || ctl * 10 < n;
}

/* ------------------------------------------------------------------ write (text editor) */

static void
handle_write(int fd, const ps5tm_request_t *req) {
  char p[FM_PATH], real[FM_PATH + 64];
  if(query_value(req->query, "path", p, sizeof(p)) != 0 || !path_plain(p) || !strcmp(p, "/") ||
     real_path(p, real, sizeof(real)) != 0) {
    ps5tm_http_send_error(fd, 400, "bad_path", "Ungültiger Pfad.");
    return;
  }
  if(smb_refused(fd, p, NULL)) return;
  if(ps5tm_ntfs_path(p)) {                          /* the NTFS driver never changes a file that is there (fm_ntfs.inc) */
    ps5tm_http_send_error(fd, 403, "ntfs_no_change", "Auf einem NTFS-Laufwerk lassen sich Dateien nicht ändern, nur neu anlegen und löschen.");
    return;
  }
  if(!writable(p)) {
    ps5tm_http_send_error(fd, 403, "read_only", "Diese Datei ist schreibgeschützt (geschützt sind „/“, /dev, /proc und Verknüpfungen).");
    return;
  }
  struct stat st;
  if(stat(real, &st) != 0 || !S_ISREG(st.st_mode)) {
    ps5tm_http_send_error(fd, 404, "not_a_file", "Diese Datei gibt es nicht (mehr).");
    return;
  }
  if(ps5tm_filemgr_busy()) {
    ps5tm_http_send_error(fd, 409, "files_busy", "Der Dateimanager arbeitet gerade. Bitte danach noch einmal.");
    return;
  }
  {
    char jerr[300];
    if(other_job_active(jerr, sizeof(jerr))) {
      ps5tm_http_send_error(fd, 409, "job_busy", jerr);
      return;
    }
  }
  const char *content = req->body ? req->body : "";
  size_t len = req->body_len;
  char tmp[FM_PATH + 96];
  /* one name per request: the server runs a thread per connection, and two saves of the same file at once (the page and the full-screen
     app, a double click) would otherwise share one temporary file, the second one's unlink deleting the first one's under it */
  static unsigned g_write_seq;
  const unsigned seq = __atomic_add_fetch(&g_write_seq, 1, __ATOMIC_RELAXED);
  if(snprintf(tmp, sizeof(tmp), "%s.ps5cc-tmp-%d-%u", real, (int)getpid(), seq) >= (int)sizeof(tmp)) {
    ps5tm_http_send_error(fd, 500, "path_too_long", "Pfad zu lang.");
    return;
  }
  (void)unlink(tmp);                     /* a leftover of an earlier run, or a link put there: never written through */
  int out = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, st.st_mode & 0777u);
  if(out < 0 && errno == ENAMETOOLONG) {
    /* a name near the drive's limit has no room for the ending (from about 235 bytes saving failed, review 04.12.2026): a short name of its own in
       the same folder, as open_beside does it for a copy */
    const char *sl = strrchr(real, '/');
    if(snprintf(tmp, sizeof(tmp), "%.*s/.ps5cc-tmp-%d-%u", sl ? (int)(sl - real) : 0, real, (int)getpid(), seq) < (int)sizeof(tmp)) {
      (void)unlink(tmp);
      out = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, st.st_mode & 0777u);
    } else errno = ENAMETOOLONG;
  }
  if(out < 0) {
    char msg[300];
    snprintf(msg, sizeof(msg), "Datei ließ sich nicht schreiben: %s", io_words(errno));
    ps5tm_http_send_error(fd, 500, "write_failed", msg);
    return;
  }
  /* the owner and the rights of the file that was there: open's mode is cut by the umask (0777 became 0755), and an app could then no longer write its
     own settings file after an edit here (review 16.12.2026; as profile.c does it). Refused on exFAT, where neither exists. */
  (void)fchown(out, st.st_uid, st.st_gid);
  (void)fchmod(out, st.st_mode & 07777);
  size_t off = 0;
  int werr = 0;
  while(off < len) {
    ssize_t w = write(out, content + off, len - off);
    if(w < 0 && errno == EINTR) continue;
    if(w <= 0) { werr = errno ? errno : EIO; break; }
    off += (size_t)w;
  }
  /* on the drive before the rename replaces the old file: after a power cut the file is the old one or the new one, never an
     empty one (audit 11.11.2026, F-14); a failing close counts as a failed write */
  if(!werr && fsync(out) != 0) werr = errno ? errno : EIO;
  if(close(out) != 0 && !werr) werr = errno ? errno : EIO;
  if(werr) {
    unlink(tmp);
    char msg[300];
    snprintf(msg, sizeof(msg), "Schreiben fehlgeschlagen: %s", io_words(werr));
    ps5tm_http_send_error(fd, 500, "write_failed", msg);
    return;
  }
  if(rename(tmp, real) != 0) {
    int e = errno;
    unlink(tmp);
    char msg[300];
    snprintf(msg, sizeof(msg), "Speichern fehlgeschlagen: %s", io_words(e));
    ps5tm_http_send_error(fd, 500, "rename_failed", msg);
    return;
  }
  PS5TM_INFO("files_write", "Dateien: bearbeitet: %.150s (%zu Bytes).", p, len);
  ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
}

/* The head of a view (a picture of type img, or text when img is NULL) of send_n of size bytes (also for the NTFS drives). 0 when it went
   out, -1 when not (a head too long is answered with an error). */
static int
view_head(int fd, const char *img, size_t send_n, long long size) {
  char head[640];
  int n = snprintf(head, sizeof(head),
                   "HTTP/1.1 200 OK\r\n"
                   "Content-Type: %s\r\n"
                   "Content-Length: %zu\r\n"
                   "Content-Disposition: inline\r\n"
                   "Cache-Control: no-store\r\n"
                   "X-Content-Type-Options: nosniff\r\n"
                   "Content-Security-Policy: default-src 'none'; img-src 'self'; style-src 'unsafe-inline'; sandbox\r\n"
                   "X-Fm-Size: %lld\r\n"
                   "X-Fm-Truncated: %d\r\n"
                   "Connection: close\r\n\r\n",
                   img ? img : "text/plain; charset=utf-8", send_n, size, (long long)send_n < size);
  if(n < 0 || n >= (int)sizeof(head)) { ps5tm_http_send_error(fd, 500, "head_failed", "Antwort zu lang."); return -1; }
  return ps5tm_http_write_all(fd, head, (size_t)n);
}

static void
handle_view(int fd, const ps5tm_request_t *req) {
  char p[FM_PATH], real[FM_PATH + 64], num[24];
  if(query_value(req->query, "path", p, sizeof(p)) != 0 || !path_plain(p) || !strcmp(p, "/") ||
     real_path(p, real, sizeof(real)) != 0) {
    ps5tm_http_send_error(fd, 400, "bad_path", "Ungültiger Pfad.");
    return;
  }
  size_t max = FM_VIEW_TEXT_DEFAULT;
  if(query_value(req->query, "max", num, sizeof(num)) == 0 && num[0]) {
    char *end = NULL;
    unsigned long v = strtoul(num, &end, 10);
    if(!end || *end || v == 0) { ps5tm_http_send_error(fd, 400, "bad_max", "Ungültige Länge."); return; }
    max = v > FM_VIEW_TEXT_MAX ? FM_VIEW_TEXT_MAX : (size_t)v;
  }
  if(fmn_away_path(p)) { fmn_handle_view(fd, p, max); return; }
  struct stat pre;                                /* only a regular file is opened (review S2) */
  int in = stat(real, &pre) == 0 && S_ISREG(pre.st_mode) ? open(real, O_RDONLY | O_NONBLOCK) : -1;
  struct stat st;
  if(in < 0 || fstat(in, &st) != 0 || !S_ISREG(st.st_mode) || st.st_dev != pre.st_dev || st.st_ino != pre.st_ino) {
    if(in >= 0) close(in);
    ps5tm_http_send_error(fd, 404, "not_a_file", "Das ist keine Datei, die sich ansehen lässt.");
    return;
  }
  if(fm_secret(&st)) { close(in); ps5tm_http_send_error(fd, 403, "secret", FM_SECRET); return; }
  const char *img = image_type(base_name(p));
  size_t send_n;
  if(img) {
    if((uint64_t)st.st_size > FM_VIEW_IMAGE_MAX) {
      close(in);
      ps5tm_http_send_error(fd, 413, "too_big", "Das Bild ist zu groß für die Vorschau (über 16 MB).");
      return;
    }
    send_n = (size_t)st.st_size;
  } else {
    unsigned char probe[8192];
    ssize_t k = read(in, probe, sizeof(probe));
    if(k < 0 || !looks_like_text(probe, (size_t)k)) {
      close(in);
      ps5tm_http_send_error(fd, 415, "not_text", "Das ist keine Textdatei; sie lässt sich nur herunterladen.");
      return;
    }
    if(lseek(in, 0, SEEK_SET) < 0) { close(in); ps5tm_http_send_error(fd, 500, "seek_failed", "Lesen ging nicht."); return; }
    send_n = (uint64_t)st.st_size > max ? max : (size_t)st.st_size;
  }
  char *buf = malloc(128 * 1024);
  if(!buf) { close(in); ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
  if(view_head(fd, img, send_n, (long long)st.st_size) != 0) { free(buf); close(in); return; }
  struct timeval tv = { 30, 0 };
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
  int ok = 1;
  size_t left = send_n;
  while(ok && left > 0) {
    ssize_t r = read(in, buf, left < 128 * 1024 ? left : 128 * 1024);
    if(r <= 0) break;
    if(ps5tm_http_write_all(fd, buf, (size_t)r) != 0) ok = 0;   /* with the rule against a reader that takes nothing (audit 30.11.2026) */
    left -= (size_t)r;
  }
  free(buf);
  close(in);
}

/* The size of a file or a folder with everything below it, counted for at most FM_SIZE_BUDGET_MS: a folder too big
   for that comes back with partial=true and the numbers counted so far (a lower bound). Links are not followed and
   another drive below is not entered (as when copying and deleting). */
#ifndef FM_SIZE_BUDGET_MS
#define FM_SIZE_BUDGET_MS 8000
#endif

static void
handle_size(int fd, const ps5tm_request_t *req) {
  char p[FM_PATH], real[FM_PATH + 64];
  if(query_value(req->query, "path", p, sizeof(p)) != 0 || !path_plain(p) || !strcmp(p, "/") ||
     real_path(p, real, sizeof(real)) != 0) {
    ps5tm_http_send_error(fd, 400, "bad_path", "Ungültiger Pfad.");
    return;
  }
  if(fmn_away_path(p)) { fmn_handle_size(fd, p); return; }
  struct stat st;
  if(lstat(real, &st) != 0) { ps5tm_http_send_error(fd, 404, "not_found", "Das gibt es nicht (mehr)."); return; }
  count_t c = { 0 };
  c.deadline_ms = ps5tm_mono_ms() + FM_SIZE_BUDGET_MS;
  count_tree(real, st.st_dev, 0, &c);
  if(c.err && !c.partial) {
    char msg[300];
    snprintf(msg, sizeof(msg), "Die Größe ließ sich nicht ermitteln: %s", io_words(c.err));
    ps5tm_http_send_error(fd, c.err == E2BIG ? 413 : 500, "size_failed", msg);
    return;
  }
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "path", p);
  cJSON_AddNumberToObject(o, "bytes", (double)c.bytes);
  cJSON_AddNumberToObject(o, "files", (double)c.files);
  cJSON_AddNumberToObject(o, "folders", (double)(c.dirs > 0 ? c.dirs - 1 : 0));   /* without the start itself */
  cJSON_AddBoolToObject(o, "partial", c.partial);
  send_obj(fd, 200, o);
}


/* ------------------------------------------------------------------ deleting */

/* A big file, shortened from its end in steps (each counted), before it is removed: the bar moves while a single
   image of many gigabytes is freed. Only a file with one name, still the one looked at. Returns the bytes cut off
   (and counted); the rest counts when the file goes. */
static uint64_t
shrink_big(const char *real, const struct stat *st) {
  if(st->st_nlink != 1 || st->st_size <= (off_t)FM_TRUNC_STEP) return 0;
  int fd = open(real, O_WRONLY | O_NOFOLLOW | O_NONBLOCK);
  if(fd < 0) return 0;
  uint64_t cut = 0;
  struct stat fs;
  if(fstat(fd, &fs) == 0 && fs.st_dev == st->st_dev && fs.st_ino == st->st_ino && S_ISREG(fs.st_mode)) {
    off_t left = fs.st_size;
    while(left > (off_t)FM_TRUNC_STEP && !cancelled()) {
      left -= (off_t)FM_TRUNC_STEP;
      if(ftruncate(fd, left) != 0) break;
      cut += (uint64_t)FM_TRUNC_STEP;
      job_add((uint64_t)FM_TRUNC_STEP, 0);
    }
  }
  close(fd);
  return cut;
}

/* Removes real and all below it; vpath is what the page shows. 0 or an errno. live: this is the job's own deleting
   (counted, and Abbrechen stops it); not live: tidying up after a copy, which must finish even after Abbrechen. */
static int
delete_tree(const char *real, const char *vpath, dev_t dev, int depth, int live) {
  if(live && cancelled()) return ECANCELED;
  if(depth > FM_DEPTH) return ELOOP;
  struct stat st;
  if(lstat(real, &st) != 0) return errno;
  if(S_ISDIR(st.st_mode)) {
    if(st.st_dev != dev) return EXDEV;
    DIR *d = opendir(real);
    if(!d) return errno;
    struct dirent *e;
    char child[FM_PATH + 64], vchild[FM_PATH + 64];
    int rc = 0;
    while(!rc && (e = readdir(d)) != NULL) {
      if(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
      if(snprintf(child, sizeof(child), "%s/%s", real, e->d_name) >= (int)sizeof(child) ||
         snprintf(vchild, sizeof(vchild), "%s/%s", vpath, e->d_name) >= (int)sizeof(vchild)) { rc = ENAMETOOLONG; break; }
      rc = delete_tree(child, vchild, dev, depth + 1, live);
    }
    closedir(d);
    if(rc) return rc;
    if(rmdir(real) != 0) return errno;
    if(live) job_folder_gone(vpath);
    return 0;
  }
  if(live) job_current(vpath);
  uint64_t cut = 0;
  if(live && S_ISREG(st.st_mode)) {
    cut = shrink_big(real, &st);
    if(cancelled()) return ECANCELED;               /* the file stays, shortened: it was being deleted anyway */
  }
  if(unlink(real) != 0) return errno;
  if(live) job_add(S_ISREG(st.st_mode) && (uint64_t)st.st_size > cut ? (uint64_t)st.st_size - cut : 0, 1);
  return 0;
}


/* ------------------------------------------------------------------ copying */

static char *g_buf;                               /* the job's buffer, FM_BUF */
static int   g_replace;                           /* this item's name is taken in the target: files there are replaced */

/* Opens a file beside `rt` for a copy to be written under, put in its place at the end (finish_beside): a copy that breaks off (an error, a
   crash, a stick pulled) never leaves a file cut short under the real name (audit 30.11.2026, D2). Made with O_EXCL under a name of its
   own, `<name>.ps5cc-part`, then `.ps5cc-part2` to `9`: a file that is there under such a name, the user's own or the leftover of a crash,
   is never touched (D6d; it was `<name>.fm-tmp`, cleared when it was a file). 0777 whatever the umask says: a copied game whose eboot.bin
   lacks the execute bit crashes (lz4pack.h). A name too long for the suffix gets `.ps5cc-part-<n>` in the same folder. The descriptor, or -1
   and errno. */
static int
open_beside(const char *rt, char *tmp, size_t tn) {
  int too_long = 0;
  for(int i = 1; i <= 9 && !too_long; i++) {
    const int n = i == 1 ? snprintf(tmp, tn, "%s.ps5cc-part", rt) : snprintf(tmp, tn, "%s.ps5cc-part%d", rt, i);
    if(n < 0 || (size_t)n >= tn) { too_long = 1; break; }
    const int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL, 0777);
    if(fd >= 0) return fd;
    if(errno == ENAMETOOLONG) too_long = 1;
    else if(errno != EEXIST) return -1;
  }
  if(!too_long) { errno = EEXIST; return -1; }
  /* A name at the drive's limit has no room for the suffix (replacing it failed with "name too long", second review 30.11.2026): a short
     name of its own in the same folder, then. */
  const char *sl = strrchr(rt, '/');
  const int dl = sl ? (int)(sl - rt) : 0;
  for(int i = 1; i <= 99; i++) {
    const int n = snprintf(tmp, tn, "%.*s/.ps5cc-part-%d", dl, rt, i);
    if(n < 0 || (size_t)n >= tn) { errno = ENAMETOOLONG; return -1; }
    const int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL, 0777);
    if(fd >= 0 || errno != EEXIST) return fd;
  }
  errno = EEXIST;
  return -1;
}

/* Puts the copy written beside `rt` in its place: over the file that is there (replace), else only while the name is still free (a name
   taken meanwhile is EEXIST). 0 or an errno; on an error the copy beside it is gone. Between the look and the rename a name made by someone
   else in that instant would be replaced: exFAT has no link(), so no rename that refuses an existing name is at hand; the window is a
   single system call (audit 30.11.2026 abends, accepted). */
static int
finish_beside(const char *tmp, const char *rt, int replace) {
  struct stat ex;
  int rc = 0;
  if(!replace && lstat(rt, &ex) == 0) rc = EEXIST;
  else if(rename(tmp, rt) != 0) rc = errno ? errno : EIO;
  if(rc) unlink(tmp);
  return rc;
}

/* A copy is told from its source by the time, after a move (same_as_copied): it gets the time it was written at, so a source changed after the copy
   is newer. A source whose own time lies ahead of the console's clock (written at a PC whose clock or time zone is ahead, or the console's clock is
   behind) looked "changed" for good: everything was copied, nothing deleted, and the note said the entries had changed (review 04.12.2026). Such a
   copy now carries its source's time; 1 when it does. */
static int
keep_future_time(const char *path, int64_t mtime) {
  if(mtime <= (int64_t)time(NULL)) return 0;
  struct timeval tv[2] = { { (time_t)mtime, 0 }, { (time_t)mtime, 0 } };
  return utimes(path, tv) == 0;
}

/* Two looks at one and the same file or folder? The console hangs folders in at a second place (nullfs: /data/homebrew, the games below
   /system_ex/app); an entry seen through such a place keeps its inode and all its times but has another device number. Taken for two entries, a move
   with "Ersetzen" from one place to the other wrote every file over itself and then deleted "the original": the only one (review 30.12.2026). Two
   entries of different drives that are alike down to the nanosecond of their last change count as one as well: they are left where they are. */
static int
same_entry(const struct stat *x, const struct stat *y) {
  if(x->st_ino != y->st_ino) return 0;
  if(x->st_dev == y->st_dev) return 1;
  /* the top folder of a FAT drive has no times and the same number on every drive: two sticks are not one */
  if(S_ISDIR(x->st_mode) && x->st_ctim.tv_sec < 2 * 86400 + 315532800) return 0;
  return x->st_mode == y->st_mode && x->st_size == y->st_size && x->st_mtim.tv_sec == y->st_mtim.tv_sec && x->st_mtim.tv_nsec == y->st_mtim.tv_nsec &&
         x->st_ctim.tv_sec == y->st_ctim.tv_sec && x->st_ctim.tv_nsec == y->st_ctim.tv_nsec;
}

/* The file with the saved passwords, or the one being written for it, by whatever path it was reached */
static int
fm_secret(const struct stat *st) {
  static const char *const k_file[] = { PS5TM_SMB_FILE, PS5TM_SMB_FILE ".tmp" };
  struct stat s;
  if(!S_ISREG(st->st_mode)) return 0;
  for(unsigned i = 0; i < sizeof(k_file) / sizeof(*k_file); i++)
    if(lstat(k_file[i], &s) == 0 && same_entry(&s, st)) return 1;
  return 0;
}

/* A folder that holds it: a rename would take it along to where nobody looks after it */
static int
fm_secret_dir(const struct stat *st) {
  char p[] = PS5TM_SMB_FILE;
  struct stat s;
  if(!S_ISDIR(st->st_mode) || lstat(p, &s) != 0) return 0;
  for(char *c = strrchr(p, '/'); c && c != p; c = strrchr(p, '/')) {
    *c = 0;
    if(lstat(p, &s) == 0 && same_entry(&s, st)) return 1;
  }
  return 0;
}

/* Left out of a copy, and said so at its end */
static void
secret_skipped(void) {
  pthread_mutex_lock(&g_lock);
  g_job.skipped++;
  g_job.secrets++;
  g_job.files_done++;
  pthread_mutex_unlock(&g_lock);
}

static void
secret_note(char *note, size_t n, unsigned secrets) {
  const size_t l = strlen(note);
  if(secrets) snprintf(note + l, n - l, "%sDie gespeicherten Kennwörter der Netzwerk-Verbindungen wurden nicht mitkopiert.", l ? " " : "");
}

/* "Ersetzen" of a folder by one that lies inside it (/data/A replaced by /data/A/A): 1 when the source holds the way to itself once more
   (/data/A/A/A). The copy would then write into the very folder it is still reading, and a file of it would be gone at both places
   (review 30.12.2026). rs, rt: the real paths; ts: the lstat of the folder in the target. */
static int
nested_again(const char *rs, const char *rt, const struct stat *ts) {
  const size_t n = strlen(rt);
  char p[FM_PATH * 2 + 128];
  struct stat st;
  if(strlen(rs) <= n || rs[n] != '/' || snprintf(p, sizeof(p), "%.*s", (int)n, rs) >= (int)sizeof(p)) return 0;
  if(stat(p, &st) != 0 || !same_entry(&st, ts)) return 0;             /* rs does not lie in rt (the same length says nothing yet) */
  return snprintf(p, sizeof(p), "%s%s", rs, rs + n) < (int)sizeof(p) && lstat(p, &st) == 0;
}

/* After a move: is the source (size, time) still the file its copy (size, time) was made from? A copy dated ahead of the clock carries its source's
   time (keep_future_time): only that very time counts then (two seconds of slack for FAT's coarse times), and a source written to meanwhile, which
   gets the time of the clock, differs. Else the copy has the time it was written at, and a source that is not newer is the one copied. */
static int
same_as_copied(uint64_t ssize, int64_t smtime, uint64_t csize, int64_t cmtime) {
  if(ssize != csize) return 0;
  if(cmtime > (int64_t)time(NULL)) return smtime >= cmtime - 2 && smtime <= cmtime + 2;
  return smtime <= cmtime;
}

static int
copy_file(const char *rs, const char *rt, const char *vs) {
  job_current(vs);
  int in = open(rs, O_RDONLY | O_NONBLOCK);
  if(in < 0) return errno;
  struct stat ins;
  const int64_t src_mtime = fstat(in, &ins) == 0 ? (int64_t)ins.st_mtime : 0;
  /* Written beside the target and put in its place at the end (open_beside): a copy that fails half way leaves neither a cut file
     under the real name nor, when it replaces, the old file changed. */
  char tmp[FM_PATH + 96];
  int replace = 0, beside = 1;
  struct stat ex;
  if(lstat(rt, &ex) == 0) {
    if(!g_replace) { close(in); return EEXIST; }
    if(!S_ISREG(ex.st_mode)) { close(in); return S_ISDIR(ex.st_mode) ? EISDIR : EEXIST; }
    replace = 1;
  }
  int out = open_beside(rt, tmp, sizeof(tmp));
  if(out < 0 && errno == ENAMETOOLONG && !replace) {      /* a name at the drive's limit: written under it, as before (removed again on a failure) */
    beside = 0;
    out = open(rt, O_WRONLY | O_CREAT | O_EXCL, 0777);
  }
  if(out < 0) { int e = errno; close(in); return e; }
  (void)fchmod(out, 0777);
  int rc = 0;
  for(;;) {
    if(cancelled()) { rc = ECANCELED; break; }
    ssize_t r = read(in, g_buf, FM_BUF);
    if(r < 0 && errno == EINTR) continue;
    if(r < 0) { rc = errno; break; }
    if(r == 0) break;
    ssize_t off = 0;
    while(off < r) {
      ssize_t k = write(out, g_buf + off, (size_t)(r - off));
      if(k < 0 && errno == EINTR) continue;
      if(k <= 0) { rc = errno ? errno : EIO; break; }
      off += k;
    }
    if(rc) break;
    job_add((uint64_t)r, 0);
  }
  /* On the drive before it counts as copied: a move deletes the original right after, and a USB stick pulled
     a moment later must not take data with it that only sat in the cache. */
  if(!rc && fsync(out) != 0) rc = errno ? errno : EIO;
  if(close(out) != 0 && !rc) rc = errno ? errno : EIO;
  close(in);
  if(!rc) (void)keep_future_time(beside ? tmp : rt, src_mtime);
  if(beside) {
    if(!rc) rc = finish_beside(tmp, rt, replace);
    else unlink(tmp);
  } else if(rc) {
    /* made above with O_EXCL, so the half file is this job's: it goes again here. The clean-up of the job only removes a top folder it made itself; a
       folder merged into one that was there keeps what is in it, and a file cut short under its real name must not stay there (audit 26.11.2026). */
    unlink(rt);
  }
  if(!rc) job_add(0, 1);
  return rc;
}

/* The item's top folder was made by this job (review 31.10.2026): an EEXIST from deeper down then still leaves only
   what is ours, and it goes again. One job at a time, so one flag. */
static int g_made_top;

static int
copy_tree(const char *rs, const char *rt, const char *vs, dev_t dev, int depth) {
  if(cancelled()) return ECANCELED;
  if(depth > FM_DEPTH) return ELOOP;
  struct stat st;
  if(lstat(rs, &st) != 0) return errno;
  if(fm_secret(&st)) { secret_skipped(); return 0; }
  if(S_ISREG(st.st_mode)) return copy_file(rs, rt, vs);
  if(!S_ISDIR(st.st_mode) || st.st_dev != dev) {     /* links, devices, other drives inside: left out, and said so */
    pthread_mutex_lock(&g_lock);
    g_job.skipped++;
    g_job.files_done++;
    pthread_mutex_unlock(&g_lock);
    return 0;
  }
  if(mkdir(rt, 0777) != 0) {
    struct stat ex;
    if(errno != EEXIST || !g_replace) return errno ? errno : EEXIST;
    if(lstat(rt, &ex) != 0) return errno ? errno : EEXIST;
    if(!S_ISDIR(ex.st_mode)) return EEXIST;
    /* merged into the folder that is there: not ours, so a failure does not delete it */
  } else {
    if(depth == 0) g_made_top = 1;
    (void)chmod(rt, 0777);
  }
  DIR *d = opendir(rs);
  if(!d) return errno;
  struct dirent *e;
  char cs[FM_PATH + 64], ct[FM_PATH + 64], cv[FM_PATH + 64];
  int rc = 0;
  for(;;) {
    errno = 0;
    e = readdir(d);
    if(!e) { if(errno) rc = errno; break; }          /* a read error is not the end of the folder: a move would delete the rest */
    if(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    if(snprintf(cs, sizeof(cs), "%s/%s", rs, e->d_name) >= (int)sizeof(cs) ||
       snprintf(ct, sizeof(ct), "%s/%s", rt, e->d_name) >= (int)sizeof(ct) ||
       snprintf(cv, sizeof(cv), "%s/%s", vs, e->d_name) >= (int)sizeof(cv)) { rc = ENAMETOOLONG; break; }
    rc = copy_tree(cs, ct, cv, dev, depth + 1);
    if(rc) break;
  }
  closedir(d);
  return rc;
}


/* ------------------------------------------------------------------ the job */

static void
job_finish(int state, const char *error, const char *note) {
  pthread_mutex_lock(&g_lock);
  g_job.state = state;
  snprintf(g_job.error, sizeof(g_job.error), "%s", error ? error : "");
  if(state == FM_CANCELLED && g_job.kraken_stop)     /* nobody pressed "Abbrechen": the page says why */
    snprintf(g_job.note, sizeof(g_job.note), "%s %s", FM_KRAKEN_STOP, note && note[0] ? note : "Abgebrochen.");
  else snprintf(g_job.note, sizeof(g_job.note), "%s", note ? note : "");
  g_job.current[0] = 0;
  g_job.finished_ms = ps5tm_mono_ms();
  pthread_mutex_unlock(&g_lock);
}

/* What a copy or move says about entries of one name in the selection (run_copy, fmn_run_copy). */
static void
twins_note(char *note, size_t n, unsigned twins) {
  if(!twins) return;
  size_t nl = strlen(note);
  if(twins == 1) snprintf(note + nl, n - nl, "%s%u Eintrag heißt wie ein anderer der Auswahl; er liegt mit einer Nummer im Namen daneben.", nl ? " " : "", twins);
  else snprintf(note + nl, n - nl, "%s%u Einträge heißen wie ein anderer der Auswahl; sie liegen mit einer Nummer im Namen daneben.", nl ? " " : "", twins);
}

static int names_alike(const char *x, const char *y);

#include "fm_ntfs.inc"                           /* NTFS drives: listing, looking, uploading, and the jobs with them */
#include "fm_open.inc"                           /* what a file is for: a payload, a package, an NTFS image (21.12.2026) */
#include "fm_search.inc"                         /* the search: names in a folder and below it (25.11.2026) */
#include "fm_bookmarks.inc"                      /* the user's own folders beside the places (20.12.2026) */
#include "fm_net.inc"                            /* network shares: the connections (21.12.2026) */
static void make_token(char out[33]);             /* defined further down, used by the parts below */
static void cut_utf8(char *s);
static int  body_paths_settling(const ps5tm_request_t *req);
#include "fm_largest.inc"                        /* the largest files and folders below a folder (20.12.2026) */
#include "fm_tar.inc"                            /* several entries downloaded as one TAR file (20.12.2026) */
static int  paths_settling(const fm_args_t *a, const char *dest, char *err, size_t n);
#include "fm_unpack.inc"                         /* archives: what is in them, and unpacking (21.12.2026) */
#include "fm_handoff.inc"                        /* a folder and its selection handed to a phone by a QR code (20.12.2026) */

/* What was deleted may have been a save: then the console's save database follows (savebackup.c, 19.12.2026). Deleted here and left in that
   list, the console said at the game's next start that data was removed because it was damaged - the very message the tab "Spielstände" avoids
   since 18.12.2026. note keeps the first reason why the list could not follow. Not after a rename or a move: the files still exist, and
   whoever puts them back finds their rows as they were. */
static void
saves_flush(char *held, char *note, size_t nl) {
  char why[900];
  if(!held[0]) return;
  if(ps5tm_saves_rows_follow(held, why, sizeof(why)) < 0 && note && nl && !note[0]) snprintf(note, nl, "%s", why);
  held[0] = 0;
}

/* Fifty saves of one title chosen: the list is brought in line once (each time is a check and a copy of the database). held is the path
   of the title that still waits; it is settled as soon as an entry of another title was deleted, and by saves_flush on every way out of the
   job. Waiting for "the next entry of the same title" instead lost the title when that entry was gone already - the folder and a file in it
   chosen together (second review of 19.12.2026). */
static void
saves_follow(const char *real, char *held, size_t hl, char *note, size_t nl) {
  char k1[40], k2[40];
  if(!ps5tm_saves_title_of(real, k1, sizeof(k1))) return;
  if(held[0] && !(ps5tm_saves_title_of(held, k2, sizeof(k2)) && !strcmp(k1, k2))) saves_flush(held, note, nl);
  snprintf(held, hl, "%s", real);
}

static void
run_delete(fm_args_t *a) {
  job_state(FM_DELETING);
  char real[FM_PATH + 64], held[FM_PATH + 64] = "", err[800] = "", note[900] = "";
  for(unsigned i = 0; i < a->n; i++) {
    struct stat st;
    if(real_path(a->src[i], real, sizeof(real)) != 0) continue;
    if(lstat(real, &st) != 0) {
      if(errno == ENOENT) continue;                           /* gone already */
      /* an unplugged stick (ENXIO, EIO) is no "deleted" (review 15.10.2026) */
      const int e = errno;
      saves_flush(held, note, sizeof(note));
      snprintf(err, sizeof(err), "Beim Löschen von %.300s: %s", a->src[i], io_words(e));
      PS5TM_WARN("files_delete_failed", "Dateien: %.170s", err);
      job_finish(FM_FAILED, err, note[0] ? note : NULL);
      return;
    }
    int rc = delete_tree(real, a->src[i], st.st_dev, 0, 1);
    saves_follow(real, held, sizeof(held), note, sizeof(note));   /* whatever went, also of a delete that broke off */
    if(rc) {
      saves_flush(held, note, sizeof(note));
      if(rc == ECANCELED) {
        char end[1100];
        snprintf(end, sizeof(end), "Abgebrochen. Was bis dahin gelöscht war, ist weg; der Rest ist noch da.%s%s", note[0] ? " " : "", note);
        job_finish(FM_CANCELLED, NULL, end);
        PS5TM_INFO("files_delete_cancelled", "Dateien: Löschen abgebrochen bei %.120s", a->src[i]);
        return;
      }
      snprintf(err, sizeof(err), "Beim Löschen von %.300s: %s", a->src[i],
               rc == EXDEV ? "Ein Teil liegt auf einem anderen Laufwerk und wurde nicht angefasst." : io_words(rc));
      PS5TM_WARN("files_delete_failed", "Dateien: %.170s", err);
      job_finish(FM_FAILED, err, note[0] ? note : NULL);
      return;
    }
    pthread_mutex_lock(&g_lock);
    g_job.items_done++;
    pthread_mutex_unlock(&g_lock);
  }
  saves_flush(held, note, sizeof(note));
  pthread_mutex_lock(&g_lock);
  uint64_t files = g_job.files_done, bytes = g_job.bytes_done;
  pthread_mutex_unlock(&g_lock);
  PS5TM_INFO("files_delete_done", "Dateien: %u Einträge gelöscht (%llu Dateien, %llu MB).", a->n,
             (unsigned long long)files, (unsigned long long)(bytes >> 20));
  job_finish(FM_DONE, NULL, note[0] ? note : NULL);
}

/* After a move between drives: removes from the source exactly what the copy holds (same name, a file of the same size), then
   the folders that became empty. What was made or changed in the source meanwhile (an upload, a renamed entry, a file that
   grew) is not in the copy and stays; *kept counts it (review 15.10.2026: the source used to be walked anew and deleted
   whole). A file counts as the one copied only if it is not newer than its copy (same_as_copied: the copy gets the time it was
   written at, so a source changed after the copy is newer, even when its size did not change). s and d are PATH_MAX buffers that grow while going down. 0 or an errno. */
static int
delete_copied(char *s, size_t sl, char *d, size_t dl, int depth, unsigned *kept) {
  if(depth > 64) return ELOOP;
  DIR *dir = opendir(d);
  if(!dir) return errno ? errno : EIO;
  struct dirent *e;
  int rc = 0;
  while(!rc && (e = readdir(dir)) != NULL) {
    if(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    size_t n = strlen(e->d_name);
    if(sl + 1 + n >= PATH_MAX || dl + 1 + n >= PATH_MAX) { rc = ENAMETOOLONG; break; }
    s[sl] = '/'; memcpy(s + sl + 1, e->d_name, n + 1);
    d[dl] = '/'; memcpy(d + dl + 1, e->d_name, n + 1);
    struct stat dst, sst;
    if(lstat(d, &dst) != 0) rc = errno ? errno : EIO;
    else if(lstat(s, &sst) != 0) { if(errno != ENOENT) rc = errno ? errno : EIO; }
    else if(S_ISDIR(dst.st_mode) && S_ISDIR(sst.st_mode)) {
      rc = delete_copied(s, sl + 1 + n, d, dl + 1 + n, depth + 1, kept);
      if(!rc && rmdir(s) != 0) {
        if(errno == ENOTEMPTY || errno == EEXIST) (*kept)++;
        else rc = errno ? errno : EIO;
      }
    } else if(S_ISREG(dst.st_mode) && S_ISREG(sst.st_mode) && !same_entry(&sst, &dst) &&
              same_as_copied((uint64_t)sst.st_size, (int64_t)sst.st_mtime, (uint64_t)dst.st_size, (int64_t)dst.st_mtime)) {
      if(unlink(s) != 0) rc = errno ? errno : EIO;
    } else (*kept)++;
    s[sl] = 0;
    d[dl] = 0;
  }
  closedir(dir);
  return rc;
}

static int
move_cleanup(const char *rs, const char *rt, unsigned *kept) {
  struct stat ss, ts;
  if(lstat(rs, &ss) != 0) return errno == ENOENT ? 0 : (errno ? errno : EIO);
  if(lstat(rt, &ts) != 0) return errno ? errno : EIO;
  if(!S_ISDIR(ss.st_mode)) {
    if(S_ISREG(ss.st_mode) && S_ISREG(ts.st_mode) && !same_entry(&ss, &ts) && same_as_copied((uint64_t)ss.st_size, (int64_t)ss.st_mtime, (uint64_t)ts.st_size, (int64_t)ts.st_mtime))
      return unlink(rs) == 0 ? 0 : (errno ? errno : EIO);
    (*kept)++;
    return 0;
  }
  char *s = malloc(PATH_MAX), *d = malloc(PATH_MAX);
  int rc = ENOMEM;
  if(s && d) {
    snprintf(s, PATH_MAX, "%s", rs);
    snprintf(d, PATH_MAX, "%s", rt);
    rc = delete_copied(s, strlen(s), d, strlen(d), 0, kept);
    if(!rc && rmdir(rs) != 0) {
      if(errno == ENOTEMPTY || errno == EEXIST) (*kept)++;
      else rc = errno ? errno : EIO;
    }
  }
  free(s);
  free(d);
  return rc;
}

/* "name (2)", "name (3)" … beside the name that is taken ("a.txt" becomes "a (2).txt"; a folder has no extension). */
static int
keep_both_name(const char *dest, const char *base, int is_dir, char *t, size_t tn, char *rt, size_t rn) {
  const char *dot = is_dir ? NULL : strrchr(base, '.');
  if(dot == base) dot = NULL;
  int stem = dot ? (int)(dot - base) : (int)strlen(base);
  for(int k = 2; k < 1000; k++) {
    char name[FM_NAME + 16];
    if(snprintf(name, sizeof(name), "%.*s (%d)%s", stem, base, k, dot ? dot : "") >= (int)sizeof(name)) return -1;
    struct stat st;
    if(join(dest, name, t, tn) != 0 || real_path(t, rt, rn) != 0) return -1;
    if(lstat(rt, &st) != 0 && errno == ENOENT) return 0;
  }
  return -1;
}

/* May two names be one on a drive that takes upper and lower case for the same? Letters outside ASCII count as possibly equal; what is really there
   decides then (the identity of the entry). */
static int
names_alike(const char *x, const char *y) {
  for(; *x && *y; x++, y++) {
    const unsigned char p = (unsigned char)*x, q = (unsigned char)*y;
    if(p == q || (p >= 0x80 && q >= 0x80)) continue;
    if(tolower(p) != tolower(q)) return 0;
  }
  return *x == *y;
}

/* 1 when what has the name of entry i in the target (ts) belongs to this very selection: an entry before it was put there, or one that is yet to come lies
   there itself. "Ersetzen" is about what was in the target; one selected entry must never replace another. (Review 16.12.2026: "save.dat" found by the
   search in three folders and moved together with "Ersetzen": only the last one was left, the job said "fertig".) */
static int
own_selection(const fm_args_t *a, unsigned i, const struct stat *ts) {
  const char *base = base_name(a->src[i]);
  char t[FM_PATH], r[FM_PATH + 64];
  for(unsigned k = 0; k < a->n; k++) {
    struct stat st;
    if(k == i) continue;
    if(k < i) {
      const char *bk = base_name(a->src[k]);
      if(!strcmp(bk, base)) return 1;
      if(!names_alike(bk, base) || join(a->dest, bk, t, sizeof(t)) != 0 || real_path(t, r, sizeof(r)) != 0) continue;
    } else if(!names_alike(base_name(a->src[k]), base) || fmn_away_path(a->src[k]) || real_path(a->src[k], r, sizeof(r)) != 0) continue;
    if(lstat(r, &st) == 0 && same_entry(&st, ts)) return 1;
  }
  return 0;
}

/* Copy and move, before anything is counted: a change inside a selected image that broke off is taken back (imgundo.c, 17.12.2026), so that no
   half-written image goes anywhere without its .undo, onto an NTFS drive neither. Its .undo is gone then; selected too, it leaves the selection (as two
   entries of their own they could part: "Beide behalten" renames only one of them). 0 to go on; else the job has ended, nothing was copied. */
static int
settle_selected(fm_args_t *a) {
  char rs[FM_PATH + 64], uerr[500], err[800];
  struct stat st;
  for(unsigned i = 0; i < a->n; i++) {
    if(fmn_away_path(a->src[i]) || real_path(a->src[i], rs, sizeof(rs)) != 0 || lstat(rs, &st) != 0 || !S_ISREG(st.st_mode) ||
       !ps5tm_image_undo_there(rs)) continue;
    if(ps5tm_image_settle(rs, uerr, sizeof(uerr)) != 0) {
      snprintf(err, sizeof(err), "Bei %.200s: %s", a->src[i], uerr);
      PS5TM_WARN("files_copy_failed", "Dateien: %.170s", err);
      job_finish(FM_FAILED, err, NULL);
      return -1;
    }
    const size_t n = strlen(a->src[i]);
    for(unsigned k = a->n; k-- > 0;) {
      if(k == i || strncmp(a->src[k], a->src[i], n) || (strcmp(a->src[k] + n, ".undo") && strcmp(a->src[k] + n, ".undo.neu")) ||
         real_path(a->src[k], rs, sizeof(rs)) != 0 || lstat(rs, &st) == 0) continue;
      memmove(a->src[k], a->src[k + 1], sizeof(a->src[0]) * (a->n - k - 1));
      memmove(&a->how[k], &a->how[k + 1], a->n - k - 1);
      a->n--;
      if(k < i) i--;
      pthread_mutex_lock(&g_lock);
      g_job.items = a->n;
      pthread_mutex_unlock(&g_lock);
    }
  }
  return 0;
}

static void
run_copy(fm_args_t *a, int move) {
  job_state(FM_COPYING);
  unsigned conflict_skipped = 0;                  /* names that were taken, and the person chose to leave them */
  unsigned twins = 0;                             /* entries that got a number into their name, because another selected one has the same */
  unsigned move_kept = 0;                         /* entries the source got or changed meanwhile: left where they are */
  char rd[FM_PATH + 64], rs[FM_PATH + 64], rt[FM_PATH + 64], t[FM_PATH], err[800] = "";
  struct stat ds;
  if(real_path(a->dest, rd, sizeof(rd)) != 0 || stat(rd, &ds) != 0) {
    job_finish(FM_FAILED, "Der Zielordner ist nicht mehr da.", NULL);
    return;
  }
  for(unsigned i = 0; i < a->n; i++) {
    struct stat ss;
    if(real_path(a->src[i], rs, sizeof(rs)) != 0 || join(a->dest, base_name(a->src[i]), t, sizeof(t)) != 0 ||
       real_path(t, rt, sizeof(rt)) != 0 || lstat(rs, &ss) != 0) {
      snprintf(err, sizeof(err), "%.300s ist nicht mehr da.", a->src[i]);
      job_finish(FM_FAILED, err, NULL);
      return;
    }
    struct stat now;
    if(stat(rd, &now) != 0 || now.st_dev != ds.st_dev) {      /* the drive went away (or another one sits there now) */
      snprintf(err, sizeof(err), "Das Ziellaufwerk ist nicht mehr da.%s", i ? " Die Einträge davor sind fertig." : "");
      job_finish(FM_FAILED, err, NULL);
      return;
    }
    struct stat ts;
    int replacing = 0;
    int merged = 0;                             /* a folder that went into one that was there: what is done of it stays in the target */
    if(lstat(rt, &ts) == 0) {
      if(a->conflict == FM_C_SKIP || (a->conflict == FM_C_REPLACE && same_entry(&ts, &ss))) {
        conflict_skipped++;                     /* left out, or already the very same entry */
        pthread_mutex_lock(&g_lock);
        g_job.items_done++;
        pthread_mutex_unlock(&g_lock);
        continue;
      }
      const int twin = a->conflict != FM_C_KEEP && own_selection(a, i, &ts);
      if(a->conflict == FM_C_KEEP || twin) {
        if(keep_both_name(a->dest, base_name(a->src[i]), S_ISDIR(ss.st_mode), t, sizeof(t), rt, sizeof(rt)) != 0) {
          snprintf(err, sizeof(err), "Für „%.200s“ ließ sich im Ziel kein freier Name finden.", base_name(a->src[i]));
          job_finish(FM_FAILED, err, NULL);
          return;
        }
        twins += (unsigned)twin;
      } else if(a->conflict == FM_C_REPLACE && S_ISDIR(ss.st_mode) == S_ISDIR(ts.st_mode) && !S_ISLNK(ts.st_mode)) {
        replacing = 1;
      } else {
        snprintf(err, sizeof(err), "Im Ziel gibt es inzwischen schon „%.200s“. Nichts wurde überschrieben.", base_name(t));
        job_finish(FM_FAILED, err, NULL);
        return;
      }
    }
    int rc;
    g_replace = replacing;
    /* a rename puts a file over a file; a folder over a folder has to be merged, so it is copied (and the original
       cleaned up afterwards, as for a move between drives) */
    if(move && ss.st_dev == ds.st_dev && !(replacing && S_ISDIR(ss.st_mode))) {
      job_current(a->src[i]);
      rc = rename(rs, rt) == 0 ? 0 : errno;
      if(!rc) {
        if(i < FM_SEL_MAX && a->counted[i]) job_add(a->cnt_bytes[i], a->cnt_files[i]);   /* counted before the rename (job_count) */
        else {
          count_t c = { 0 };
          c.deadline_ms = ps5tm_mono_ms() + FM_PLAN_BUDGET_MS;    /* only for the bar: never minutes without an end */
          count_tree(rt, ss.st_dev, 0, &c);
          job_add(c.err ? 0 : c.bytes, c.files);
        }
      }
    } else {
      pthread_mutex_lock(&g_lock);
      unsigned skipped_before = g_job.skipped;
      pthread_mutex_unlock(&g_lock);
      g_made_top = 0;
      rc = copy_tree(rs, rt, a->src[i], ss.st_dev, 0);
      pthread_mutex_lock(&g_lock);
      int skipped_some = g_job.skipped != skipped_before;
      pthread_mutex_unlock(&g_lock);
      if(rc) {
        /* What this item left behind is its own and goes again – unless the very first step found the name taken
           (EEXIST at the top): then someone else made it in the meantime, and it is not ours to delete. An EEXIST
           from inside a folder this job made does not count as that (review 31.10.2026). */
        struct stat ps;
        /* A replaced file is not ours either: the copy went to a temporary file beside it (copy_file), so the name still holds
           the old file, and the clean-up deleted it (review 24.11.2026: "Ersetzen" and a source that could not be read). */
        /* A single file is never written under its final name (copy_file: open_beside, and its rare fallback removes what it
           wrote itself), so whatever has that name after a failure or a cancel was made by someone else (audit 30.11.2026). */
        int ours = S_ISDIR(ss.st_mode) ? g_made_top : 0;
        merged = S_ISDIR(ss.st_mode) && !g_made_top;
        if(ours && lstat(rt, &ps) == 0) delete_tree(rt, t, ps.st_dev, 0, 0);
      } else if(move && skipped_some) {
        snprintf(err, sizeof(err), "%.250s wurde kopiert, aber Verknüpfungen oder Gerätedateien darin ließen sich nicht "
                 "mitnehmen. Das Original bleibt deshalb liegen (es liegt jetzt an beiden Orten).", a->src[i]);
        PS5TM_WARN("files_move_kept", "Dateien: %.170s", err);
        job_finish(FM_FAILED, err, NULL);
        return;
      } else if(move) {
        job_current(a->src[i]);
        ps5tm_sync_dir_of(rt);                          /* its name on the drive before the original goes (review 30.12.2026) */
        int drc = move_cleanup(rs, rt, &move_kept);
        if(drc) {
          snprintf(err, sizeof(err), "%.250s wurde kopiert, aber das Original ließ sich nicht ganz löschen: %s. Es liegt "
                   "jetzt an beiden Orten (das Original vielleicht nur noch zum Teil).", a->src[i], io_words(drc));
          PS5TM_WARN("files_move_failed", "Dateien: %.170s", err);
          job_finish(FM_FAILED, err, NULL);
          return;
        }
      }
    }
    if(rc) {
      if(rc == ECANCELED) {
        char note[400];
        /* a folder merged into one that was there is not taken out again (what lay there before is not this job's): the note says so instead of
           claiming it was removed (audit 26.11.2026); the file that was being written is gone either way (copy_file) */
        snprintf(note, sizeof(note), merged
                 ? "Abgebrochen. %u von %u Einträgen sind fertig; der angefangene Ordner wurde mit dem vorhandenen zusammengeführt und ist im Ziel unvollständig."
                 : "Abgebrochen. %u von %u Einträgen sind fertig; der angefangene wurde im Ziel wieder entfernt.",
                 i, a->n);
        job_finish(FM_CANCELLED, NULL, note);
        PS5TM_INFO("files_copy_cancelled", "Dateien: %s abgebrochen bei %.120s", move ? "Verschieben" : "Kopieren", a->src[i]);
        return;
      }
      snprintf(err, sizeof(err), "Bei %.300s: %s%s", a->src[i], io_words(rc),
               i ? " Die Einträge davor sind fertig." : "");
      PS5TM_WARN("files_copy_failed", "Dateien: %.170s", err);
      job_finish(FM_FAILED, err, NULL);
      return;
    }
    pthread_mutex_lock(&g_lock);
    g_job.items_done++;
    pthread_mutex_unlock(&g_lock);
  }
  char note[800] = "";
  pthread_mutex_lock(&g_lock);
  const unsigned secrets = g_job.secrets, skipped = g_job.skipped - secrets;
  uint64_t done = g_job.bytes_done;
  pthread_mutex_unlock(&g_lock);
  g_replace = 0;
  if(skipped == 1)
    snprintf(note, sizeof(note), "Ein Eintrag wurde ausgelassen (eine Verknüpfung, eine Gerätedatei oder ein anderes Laufwerk darin).");
  else if(skipped)
    snprintf(note, sizeof(note), "%u Einträge wurden ausgelassen (Verknüpfungen, Gerätedateien oder ein anderes Laufwerk darin).", skipped);
  secret_note(note, sizeof(note), secrets);
  if(conflict_skipped) {
    size_t nl = strlen(note);
    if(conflict_skipped == 1) snprintf(note + nl, sizeof(note) - nl, "%sEinen Eintrag gab es im Ziel schon; er blieb unverändert.", nl ? " " : "");
    else snprintf(note + nl, sizeof(note) - nl, "%s%u Einträge gab es im Ziel schon; sie blieben unverändert.", nl ? " " : "", conflict_skipped);
  }
  twins_note(note, sizeof(note), twins);
  if(move_kept) {
    size_t nl = strlen(note);
    snprintf(note + nl, sizeof(note) - nl, "%s%u Einträge sind während des Verschiebens im Original neu entstanden oder haben sich "
             "geändert; sie blieben dort liegen.", nl ? " " : "", move_kept);
    PS5TM_WARN("files_move_kept", "Dateien: %u Einträge blieben im Original, weil sie neu waren oder sich geändert hatten.", move_kept);
  }
  PS5TM_INFO("files_copy_done", "Dateien: %u Einträge %s nach %.100s (%llu MB).", a->n, move ? "verschoben" : "kopiert",
             a->dest, (unsigned long long)(done >> 20));
  job_finish(FM_DONE, NULL, note);
}

/* Copy and move: first count what the entries take, as the job's first step ("counting", shown as it goes and stopped by "Abbrechen"), then
   check the room in the target. Until 12.12.2026 this ran in the request: a folder of 205,000 files on a USB stick took longer than the two
   minutes the pages wait, the full-screen app stood still meanwhile, and nothing was copied. 0 to go on; else the job has ended. */
static int
job_count(fm_args_t *a, int ntfs, int move) {
  const int del = !strcmp(a->kind, "delete");
  uint64_t bytes = 0, files = 0, dirs = 0;
  uint64_t room = 0;                              /* what must fit into the target: only entries that are copied, not renamed (14.12.2026) */
  char err[800] = "", rs[FM_PATH + 64];
  /* a count only for the bar (a delete, a rename) stops after FM_PLAN_BUDGET_MS for all entries together, on NTFS too (review 13.12.2026: it was
     per entry, and an NTFS delete had none) */
  const uint64_t bar_deadline = ps5tm_mono_ms() + FM_PLAN_BUDGET_MS;
  for(unsigned i = 0; !err[0] && i < a->n && i < FM_SEL_MAX; i++) {
    count_t c = { 0 };
    c.live = 1;
    c.base_files = files;
    c.base_bytes = bytes;
    c.base_dirs = dirs;
    int bar_only = 0;
    if(ntfs) {
      fmn_node_t sn;
      fmn_st_t ss;
      int rc = fmn_make(a->src[i], &sn);
      if(!rc && (rc = fmn_stat(&sn, &ss)) != 0) fmn_unmake(&sn);
      if(rc && del) continue;
      if(rc) {
        if(ps5tm_smb_is_error(rc)) snprintf(err, sizeof(err), "%s", ntfs_words(rc));
        else snprintf(err, sizeof(err), "%.300s gibt es nicht (mehr).", a->src[i]);
        break;
      }
      bar_only = del;
      if(bar_only) c.deadline_ms = bar_deadline;
      job_current(a->src[i]);
      fmn_count(&sn, ss.dev, 0, &c);
      fmn_unmake(&sn);
    } else {
      struct stat ss;
      if(!del && !a->how[i]) continue;
      if(real_path(a->src[i], rs, sizeof(rs)) != 0 || lstat(rs, &ss) != 0) {
        if(del) continue;                         /* gone already: nothing to delete there */
        snprintf(err, sizeof(err), "%.300s gibt es nicht (mehr).", a->src[i]);
        break;
      }
      bar_only = del || a->how[i] == 2;           /* a delete takes no room: its count is only for the bar */
      if(bar_only) c.deadline_ms = bar_deadline;  /* a rename takes no room: a lower bound for the bar is enough */
      job_current(a->src[i]);
      count_tree(rs, ss.st_dev, 0, &c);
    }
    if(c.err == ECANCELED || cancelled()) {
      job_finish(FM_CANCELLED, NULL, del ? "Abgebrochen, bevor etwas gelöscht wurde." : move ? "Abgebrochen, bevor etwas verschoben wurde." :
                                     "Abgebrochen, bevor etwas kopiert wurde.");
      return -1;
    }
    if(c.err && !bar_only) {
      snprintf(err, sizeof(err), "%.300s ließ sich nicht durchzählen: %s", a->src[i], ntfs ? ntfs_words(c.err) : io_words(c.err));
      break;
    }
    files += c.files;
    dirs += c.dirs;
    bytes += c.err ? 0 : c.bytes;
    if(ntfs || del || a->how[i] != 2) room += c.err ? 0 : c.bytes;   /* a rename on one drive takes no room */
    if(!ntfs && i < FM_SEL_MAX) {
      a->cnt_files[i] = c.files;
      a->cnt_bytes[i] = c.err ? 0 : c.bytes;      /* as in the totals: a cut count adds no bytes */
      a->counted[i] = 1;
    }
  }
  if(!err[0] && !del && (ntfs || a->needs_room)) {
    uint64_t fr = 0;
    int have = -1;
    if(ntfs) {
      fmn_node_t t;
      if(fmn_make(a->dest, &t) == 0) { have = fmn_free_space(&t, &fr); fmn_unmake(&t); }
    } else have = space_free(a->dest, &fr);
    if(have == 0 && (fr < FM_SPACE_SPARE || fr - FM_SPACE_SPARE < room))
      snprintf(err, sizeof(err), "Im Ziel ist nicht genug Platz: gebraucht %llu MB, frei %llu MB.",
               (unsigned long long)(room >> 20), (unsigned long long)(fr >> 20));
  }
  if(err[0]) { job_finish(FM_FAILED, err, NULL); return -1; }
  pthread_mutex_lock(&g_lock);
  g_job.files_total = files;
  g_job.bytes_total = bytes;
  g_job.folders_total = dirs;
  g_job.current[0] = 0;
  pthread_mutex_unlock(&g_lock);
  PS5TM_INFO("files_job_counted", "Dateien: %s gezählt: %llu Dateien, %llu MB.", a->kind, (unsigned long long)files, (unsigned long long)(bytes >> 20));
  return 0;
}

/* A text cut by snprintf may end in half a character: that half goes. */
static void
cut_utf8(char *s) {
  size_t n = strlen(s), k = 0;
  while(k < 3 && k < n && ((unsigned char)s[n - 1 - k] & 0xC0) == 0x80) k++;
  if(k == n) return;
  const unsigned char lead = (unsigned char)s[n - 1 - k];
  if(lead < 0xC0) { if(k) s[n - k] = 0; return; }   /* stray bytes after a plain one */
  const size_t want = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
  if(want != k + 1) s[n - 1 - k] = 0;
}

static void *
job_thread(void *arg) {
  fm_args_t *a = arg;
  ps5tm_ntfs_adopt(a->pins, a->npins);            /* the drives start_job pinned: this thread's now (ps5tm_ntfs_pin) */
  ps5tm_powerguard_hold();
  int ntfs = fmn_job_has_ntfs(a);                 /* an NTFS drive in it: the node layer of fm_ntfs.inc; else as before */
  if(!strcmp(a->kind, "delete")) {
    if(a->count_first && job_count(a, ntfs, 0) != 0) { /* ended while counting (job_count) */ }
    else if(ntfs) fmn_run_delete(a);
    else run_delete(a);
  }
  else if(!strcmp(a->kind, "unpack")) run_unpack(a);
  else if(settle_selected(a) != 0) { /* ended: an image that cannot be taken back now */ }
  else if(a->count_first && job_count(a, ntfs, !strcmp(a->kind, "move")) != 0) { /* ended while counting (job_count) */ }
  else if(ntfs) fmn_run_copy(a, !strcmp(a->kind, "move"));
  else run_copy(a, !strcmp(a->kind, "move"));
  ps5tm_ntfs_unpin_all();
  ps5tm_powerguard_release();
  /* one line in the history (jobhist.c); since 20.12.2026 with the fields the file manager's "Ergebnisse" show: the first entry, where from, where to,
     what was left out (the note of the job, shortened) */
  {
    pthread_mutex_lock(&g_lock);
    int st = g_job.state;
    char title[64], detail[FM_PATH + 16], error[800], from[FM_PATH], dest[FM_PATH], note[400];
    snprintf(title, sizeof(title), "%u %s", g_job.items, g_job.items == 1 ? "Eintrag" : "Einträge");
    snprintf(detail, sizeof(detail), "%s%s", g_job.dest[0] ? "nach " : "", g_job.dest);
    snprintf(error, sizeof(error), "%s", g_job.error);
    snprintf(from, sizeof(from), "%s", g_job.from);
    snprintf(dest, sizeof(dest), "%s", g_job.dest);
    snprintf(note, sizeof(note), "%s", g_job.note);
    unsigned items = g_job.items, skipped = g_job.skipped;
    uint64_t bytes = g_job.bytes_done, dur = g_job.finished_ms > g_job.started_ms ? g_job.finished_ms - g_job.started_ms : 0;
    char kind[24];
    snprintf(kind, sizeof(kind), "files_%s", g_job.kind);
    pthread_mutex_unlock(&g_lock);
    cut_utf8(note);
    if(st == FM_DONE || st == FM_FAILED || st == FM_CANCELLED) {
      cJSON *more = cJSON_CreateObject();
      if(more) {
        char first[FM_NAME * 2];
        name_for_json(first, sizeof(first), a->n ? base_name(a->src[0]) : "");
        cJSON_AddStringToObject(more, "first", first);
        cJSON_AddNumberToObject(more, "items", items);
        char pj[FM_PATH * 2];
        if(from[0]) { name_for_json(pj, sizeof(pj), from); cJSON_AddStringToObject(more, "from", pj); }
        if(dest[0]) { name_for_json(pj, sizeof(pj), dest); cJSON_AddStringToObject(more, "dest", pj); }
        if(skipped) cJSON_AddNumberToObject(more, "skipped", skipped);
        if(note[0]) cJSON_AddStringToObject(more, "note", note);
      }
      ps5tm_hist_add_more(kind, title, detail, st == FM_DONE ? "done" : st == FM_FAILED ? "failed" : "cancelled", error, bytes, dur, more);
    }
  }
  pthread_mutex_lock(&g_lock);
  if(g_buf == a->buf) g_buf = NULL;                 /* a job started after this one finished owns g_buf now: leave it */
  pthread_mutex_unlock(&g_lock);
  free(a->buf);
  free(a->src);
  free(a);
  return NULL;
}

/* The paths of a body's "paths": plain, distinct, at most FM_SEL_MAX; none inside another one of them. */
static int
read_paths(const cJSON *b, fm_args_t *a, char *err, size_t n) {
  const cJSON *arr = cJSON_GetObjectItem(b, "paths");
  int cnt = cJSON_IsArray(arr) ? cJSON_GetArraySize(arr) : 0;
  if(cnt <= 0) { snprintf(err, n, "Es ist nichts ausgewählt."); return 400; }
  if(cnt > FM_SEL_MAX) { snprintf(err, n, "Höchstens %d Einträge auf einmal.", FM_SEL_MAX); return 400; }
  a->src = calloc((size_t)cnt, FM_PATH);
  if(!a->src) { snprintf(err, n, "Kein Speicher."); return 500; }
  for(int i = 0; i < cnt; i++) {
    const cJSON *it = cJSON_GetArrayItem(arr, i);
    if(!cJSON_IsString(it) || !path_plain(it->valuestring) || !strcmp(it->valuestring, "/")) {
      snprintf(err, n, "Ein ausgewählter Pfad ist ungültig.");
      return 400;
    }
    snprintf(a->src[i], FM_PATH, "%s", it->valuestring);
    for(int k = 0; k < i; k++) {
      size_t l = strlen(a->src[k]), m = strlen(a->src[i]);
      if(!strcmp(a->src[k], a->src[i]) || (m > l && !strncmp(a->src[i], a->src[k], l) && a->src[i][l] == '/') ||
         (l > m && !strncmp(a->src[k], a->src[i], m) && a->src[k][m] == '/')) {
        snprintf(err, n, "Ein Eintrag ist doppelt oder liegt in einem anderen ausgewählten.");
        return 400;
      }
    }
  }
  a->n = (unsigned)cnt;
  return 0;
}

/* Starts the job a describes (taken over, freed by the job). 200, or an error with the reason. */
static int
start_job(fm_args_t *a, uint64_t bytes_total, uint64_t files_total, char *err, size_t n) {
  /* the claim and the check are one step: two requests in the same moment cannot both start */
  pthread_mutex_lock(&g_lock);
  int busy = g_job.state == FM_COUNTING || g_job.state == FM_COPYING || g_job.state == FM_DELETING;
  int uploading = g_uploads > 0;
  fm_job_t before = g_job;
  if(!busy && !uploading) g_job.state = FM_COUNTING;
  pthread_mutex_unlock(&g_lock);
  if(uploading && !busy) { snprintf(err, n, "Es wird gerade eine Datei hochgeladen. Bitte danach noch einmal."); return 409; }
  if(busy) { snprintf(err, n, "Der Dateimanager ist gerade schon beschäftigt."); return 409; }
  int other = other_job_active(err, n);
  char *buf = !other && strcmp(a->kind, "delete") ? malloc(FM_BUF) : NULL;
  if(other || (strcmp(a->kind, "delete") && !buf)) {
    if(!other) snprintf(err, n, "Kein Speicher.");
    pthread_mutex_lock(&g_lock);
    g_job = before;                                 /* the last job's result stays on show */
    pthread_mutex_unlock(&g_lock);
    return other ? 409 : 500;
  }
  a->buf = buf;
  /* its NTFS drives are held from here, in the request: a hand-over to a Kraken Mount sent by hand in the moment before the job's thread runs
     cannot take them (ps5tm_ntfs_pin; host test 19.12.2026) */
  if(fmn_job_has_ntfs(a)) {
    ps5tm_ntfs_pin(a->dest, a->pins, &a->npins);
    for(unsigned i = 0; i < a->n; i++) ps5tm_ntfs_pin(a->src[i], a->pins, &a->npins);
  }
  pthread_mutex_lock(&g_lock);
  g_buf = buf;
  memset(&g_job, 0, sizeof(g_job));
  g_job.state = FM_COUNTING;
  snprintf(g_job.kind, sizeof(g_job.kind), "%s", a->kind);
  snprintf(g_job.dest, sizeof(g_job.dest), "%s", a->dest);
  common_parent(a, g_job.from, sizeof(g_job.from));
  g_job.bytes_total = bytes_total;
  g_job.files_total = files_total;
  g_job.folders_total = a->folders_total;
  g_job.items = a->n;
  g_job.started_ms = ps5tm_mono_ms();
  g_job.ntfs_writes = fmn_job_writes_ntfs(a);
  const int ntfs_writes = g_job.ntfs_writes;
  __atomic_store_n(&g_cancel, 0, __ATOMIC_RELEASE);
  pthread_mutex_unlock(&g_lock);
  /* The watcher hands the drives over first and stops the writing job after that (kraken.c ntfs_foreign_look). A job that pinned its
     drive before the hand-over and became visible only now was missed by that stop, and wrote until the next look: it stops itself
     (review 22.12.2026). It ends as the watcher's stop ends it, with the reason. */
  if(ntfs_writes && ps5tm_ntfs_yielding()) (void)ps5tm_filemgr_ntfs_taken();
  PS5TM_INFO("files_job_start", "Dateien: %s beginnt: %u Einträge, %llu MB%s%.100s.", a->kind, a->n,
             (unsigned long long)(bytes_total >> 20), a->dest[0] ? " nach " : "", a->dest);
  pthread_t th;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
  /* copy_tree / delete_tree / count_tree recurse with a few KB per folder level (up to 64): never the small default stack */
  pthread_attr_setstacksize(&at, 1024 * 1024);
  int rc = pthread_create(&th, &at, job_thread, a);
  pthread_attr_destroy(&at);
  if(rc != 0) {
    pthread_mutex_lock(&g_lock);
    if(g_buf == buf) g_buf = NULL;
    pthread_mutex_unlock(&g_lock);
    free(buf);
    a->buf = NULL;
    for(unsigned i = 0; i < a->npins; i++) ps5tm_ntfs_put(a->pins[i]);
    a->npins = 0;
    job_finish(FM_FAILED, "Der Vorgang ließ sich nicht starten.", NULL);
    snprintf(err, n, "Der Vorgang ließ sich nicht starten.");
    return 500;
  }
  return 200;
}

/* 1 (with the message in err) when one of the selected paths or the target (as given and below the root) lies on a drive that is being ejected or
   settles after it. Copy, move and delete count the tree (the delete plan before, copy and move since 12.12.2026 as the job's first step); they are
   entered as reads first (with_count), so an eject that starts beside them sees them, and they ask here before the first look at a drive (review of
   21.11.2026, F1). */
static int
paths_settling(const fm_args_t *a, const char *dest, char *err, size_t n) {
  char real[FM_PATH + 64];
  for(unsigned i = 0; i <= a->n; i++) {
    const char *p = i < a->n ? a->src[i] : dest;
    if(!p || !*p) continue;
    if(ps5tm_usbeject_settling(p) || (real_path(p, real, sizeof(real)) == 0 && ps5tm_usbeject_settling(real))) {
      snprintf(err, n, "Das Laufwerk wird gerade ausgeworfen. Der Dateimanager liest in dieser Zeit nichts davon; danach geht es wieder.");
      return 1;
    }
  }
  return 0;
}

/* 1 when the folder `src` (its lstat) is the target folder rd itself or one of the folders above it, compared by device and inode. The check by
   name in handle_copy misses a source chosen through a link to a folder (/x/L/A with L -> /data, target /data/A/sub): the copy would then read its
   own growing copy back until the depth or the path length stops it (review of 03.12.2026, D-4). The target has no links (dir_writable). */
static int
dest_inside(const char *rd, const struct stat *src) {
  char p[FM_PATH + 64];
  if(snprintf(p, sizeof(p), "%s", rd) >= (int)sizeof(p)) return 0;
  for(;;) {
    struct stat st;
    if(stat(p, &st) == 0 && same_entry(&st, src)) return 1;
    char *s = strrchr(p, '/');
    if(!s || s == p) return 0;
    *s = 0;
  }
}

/* POST copy/move {paths, dest} */
static void
handle_copy(int fd, const ps5tm_request_t *req, int move) {
  cJSON *b = parse_body(req);
  fm_args_t *a = calloc(1, sizeof(*a));
  char err[800] = "";
  int http = a ? 0 : 500;
  if(!a) snprintf(err, sizeof(err), "Kein Speicher.");
  const char *dest = b ? jstr(b, "dest") : NULL;
  const char *choice = b ? jstr(b, "conflict") : NULL;
  if(!http && choice && *choice) {
    a->conflict = !strcmp(choice, "replace") ? FM_C_REPLACE : !strcmp(choice, "keep") ? FM_C_KEEP : !strcmp(choice, "skip") ? FM_C_SKIP : -1;
    if(a->conflict < 0) { http = 400; snprintf(err, sizeof(err), "Unbekannte Wahl für vorhandene Namen."); }
  }
  if(!http) {
    snprintf(a->kind, sizeof(a->kind), "%s", move ? "move" : "copy");
    if(!dest || !path_plain(dest)) { http = 400; snprintf(err, sizeof(err), "Ungültiger Zielordner."); }
    else { snprintf(a->dest, sizeof(a->dest), "%s", dest); http = read_paths(b, a, err, sizeof(err)); }
  }
  cJSON_Delete(b);
  if(!http && paths_settling(a, a->dest, err, sizeof(err))) http = 409;
  int ntfs = !http && fmn_job_has_ntfs(a);         /* an NTFS drive in it: checked on nodes (fm_ntfs.inc) */
  char rd[FM_PATH + 64], rs[FM_PATH + 64], t[FM_PATH], rt[FM_PATH + 64];
  struct stat ds;
  if(!http && !ntfs && (!dir_writable(a->dest) || real_path(a->dest, rd, sizeof(rd)) != 0 || stat(rd, &ds) != 0 || !S_ISDIR(ds.st_mode))) {
    http = 403;
    snprintf(err, sizeof(err), "In diesen Ordner darf nichts %s werden (geschützt sind nur „/“, /dev, /proc und Verknüpfungen).", move ? "verschoben" : "kopiert");
  }
  uint64_t bytes = 0, files = 0;
  int merge_room = 0;                              /* a folder is merged by copying: it needs room even on the same drive */
  unsigned char how[FM_SEL_MAX] = { 0 };           /* per entry: 1 = counted for the room it needs, 2 = for the bar only (a rename) */
  cJSON *conflicts = cJSON_CreateArray();
  if(!http && ntfs) http = fmn_copy_check(a, move, conflicts, &bytes, &files, err, sizeof(err));
  for(unsigned i = 0; !http && !ntfs && i < a->n; i++) {
    struct stat ss;
    size_t sl = strlen(a->src[i]);
    if(real_path(a->src[i], rs, sizeof(rs)) != 0 || lstat(rs, &ss) != 0) {
      http = 404; snprintf(err, sizeof(err), "%.300s gibt es nicht (mehr).", a->src[i]); break;
    }
    if(S_ISLNK(ss.st_mode)) { http = 400; snprintf(err, sizeof(err), "%.300s ist eine Verknüpfung; die wird nicht kopiert.", a->src[i]); break; }
    if(fm_secret(&ss) || (move && fm_secret_dir(&ss))) { http = 403; snprintf(err, sizeof(err), "%s", move ? FM_SECRET_MOVE : FM_SECRET); break; }
    if(move && !writable(a->src[i])) {
      http = 403; snprintf(err, sizeof(err), "%.300s darf nicht verschoben werden (geschützt sind nur „/“, /dev, /proc und Verknüpfungen).", a->src[i]); break;
    }
    if((!strncmp(a->dest, a->src[i], sl) && (a->dest[sl] == 0 || a->dest[sl] == '/')) || (S_ISDIR(ss.st_mode) && dest_inside(rd, &ss))) {
      http = 400; snprintf(err, sizeof(err), "Ein Ordner kann nicht in sich selbst %s werden.", move ? "verschoben" : "kopiert"); break;
    }
    if(join(a->dest, base_name(a->src[i]), t, sizeof(t)) != 0 || !writable(t) || real_path(t, rt, sizeof(rt)) != 0) {
      http = 403; snprintf(err, sizeof(err), "Dorthin darf „%.200s“ nicht.", base_name(a->src[i])); break;
    }
    struct stat ts;
    int merging = 0;                               /* a folder copied over a folder: no rename possible */
    if(lstat(rt, &ts) == 0) {
      if(a->conflict == FM_C_NONE) { cJSON_AddItemToArray(conflicts, cJSON_CreateString(base_name(a->src[i]))); continue; }
      if(a->conflict == FM_C_SKIP) continue;
      if(a->conflict == FM_C_REPLACE) {
        if(same_entry(&ts, &ss)) continue;                                   /* the very same entry */
        if(S_ISDIR(ss.st_mode) != S_ISDIR(ts.st_mode) || S_ISLNK(ts.st_mode)) {
          http = 409;
          snprintf(err, sizeof(err), "„%.200s“ ist im Ziel %s und lässt sich nicht durch %s ersetzen. Wähle „Beide behalten“ oder „Überspringen“.",
                   base_name(a->src[i]), S_ISDIR(ts.st_mode) ? "ein Ordner" : "eine Datei oder Verknüpfung",
                   S_ISDIR(ss.st_mode) ? "einen Ordner" : "eine Datei");
          break;
        }
        if(S_ISDIR(ss.st_mode) && nested_again(rs, rt, &ts)) {
          http = 409;
          snprintf(err, sizeof(err), FM_NESTED, base_name(a->src[i]));
          break;
        }
        merging = S_ISDIR(ss.st_mode);
        if(merging) merge_room = 1;
      }
    }
    if(i < FM_SEL_MAX) how[i] = !move || ss.st_dev != ds.st_dev || merging ? 1 : 2;
  }
  if(!http && cJSON_GetArraySize(conflicts) > 0) {
    http = 409;
    snprintf(err, sizeof(err), "Im Ziel gibt es schon Einträge mit diesen Namen; nichts wurde überschrieben.");
  }
  /* What the entries take is counted by the job (job_count), with the room it needs: a tree of 205,000 files on a USB stick took the request
     longer than the pages wait (12.12.2026). Here only what is quick: the names above. */
  int needs_room = merge_room;
  for(unsigned i = 0; !http && !ntfs && i < a->n; i++) {
    struct stat ss;
    if(real_path(a->src[i], rs, sizeof(rs)) == 0 && lstat(rs, &ss) == 0 && (!move || ss.st_dev != ds.st_dev)) needs_room = 1;
  }
  if(!http) {
    a->count_first = 1;
    memcpy(a->how, how, sizeof(a->how));
    a->needs_room = needs_room;
  }
  if(!http) http = start_job(a, bytes, files, err, sizeof(err));
  if(http != 200) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", 0);
    cJSON_AddStringToObject(o, "code", http == 409 && cJSON_GetArraySize(conflicts) ? "exists" : "refused");
    cJSON_AddStringToObject(o, "message", err);
    cJSON_AddItemToObject(o, "conflicts", conflicts);
    if(a) { free(a->src); free(a); }
    send_obj(fd, http ? http : 500, o);
    return;
  }
  cJSON_Delete(conflicts);
  ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
}

static void
make_token(char out[33]) {
  unsigned char r[16];
  int fd = open("/dev/urandom", O_RDONLY);
  ssize_t got = fd >= 0 ? read(fd, r, sizeof(r)) : -1;
  if(fd >= 0) close(fd);
  if(got != (ssize_t)sizeof(r)) {
    uint64_t t = ps5tm_mono_ms() * 6364136223846793005ull + (uint64_t)getpid() + (uint64_t)(uintptr_t)out;
    for(size_t i = 0; i < sizeof(r); i++) { t = t * 6364136223846793005ull + 1442695040888963407ull; r[i] = (unsigned char)(t >> 33); }
  }
  static const char hex[] = "0123456789abcdef";
  for(size_t i = 0; i < sizeof(r); i++) { out[2 * i] = hex[r[i] >> 4]; out[2 * i + 1] = hex[r[i] & 15]; }
  out[32] = 0;
}

static char *
joined(const fm_args_t *a) {
  size_t len = 1;
  for(unsigned i = 0; i < a->n; i++) len += strlen(a->src[i]) + 1;
  char *s = malloc(len), *p = s;
  if(!s) return NULL;
  for(unsigned i = 0; i < a->n; i++) p += sprintf(p, "%s\n", a->src[i]);
  *p = 0;
  return s;
}

/* What each path is, not only what it is called: "dev:ino" per line ("-" for one that is not there). A folder swapped for
   another under the same name after the plan is then refused, not deleted on the old confirmation. */
static char *
identities(const fm_args_t *a) {
  size_t cap = (size_t)a->n * 48 + 1;
  char *s = malloc(cap), *p = s;
  if(!s) return NULL;
  char rs[FM_PATH + 64];
  for(unsigned i = 0; i < a->n; i++) {
    struct stat st;
    if(ps5tm_ntfs_path(a->src[i])) {                /* on an NTFS drive: its serial number and the file's record */
      char id[48];
      fmn_identity(a->src[i], id, sizeof(id));
      p += snprintf(p, cap - (size_t)(p - s), "%s\n", id);
    } else if(real_path(a->src[i], rs, sizeof(rs)) == 0 && lstat(rs, &st) == 0)
      p += snprintf(p, cap - (size_t)(p - s), "%llu:%llu\n", (unsigned long long)st.st_dev, (unsigned long long)st.st_ino);
    else
      p += snprintf(p, cap - (size_t)(p - s), "-\n");
  }
  return s;
}

/* POST delete/plan {paths}: what goes, and the token to start it with. Counts the tree of each path until FM_DELPLAN_BUDGET_MS (then "more than":
   partial, and the job counts for its bar first, 12.12.2026), so it is a long read on a drive: it counts itself as a read for its whole time (with_read
   below, 22.11.2026; until then it had no check at all) and is refused for a drive that is being ejected. A tree of more than FM_COUNT_MAX entries
   is no reason to refuse a delete (it needs no list of them): its count stops there and is "more than" too (review 13.12.2026; before, such a tree
   was refused when counting was fast and deleted when it was slow). */
static void
delete_plan_body(int fd, const ps5tm_request_t *req) {
  cJSON *b = parse_body(req);
  fm_args_t a;
  memset(&a, 0, sizeof(a));
  char err[800] = "";
  int http = read_paths(b, &a, err, sizeof(err));
  cJSON_Delete(b);
  uint64_t bytes = 0, files = 0, dirs = 0, tree = 0;
  char rs[FM_PATH + 64];
  int ntfs = !http && fmn_job_has_ntfs(&a);
  const uint64_t deadline = ps5tm_mono_ms() + FM_DELPLAN_BUDGET_MS;
  int partial = 0;
  if(ntfs) http = fmn_delete_check(&a, 1, deadline, &partial, &bytes, &files, &dirs, &tree, err, sizeof(err));
  for(unsigned i = 0; !http && !ntfs && i < a.n; i++) {
    struct stat st;
    if(!writable(a.src[i])) {
      http = 403;
      snprintf(err, sizeof(err), "%.300s darf nicht gelöscht werden (geschützt sind nur „/“, /dev, /proc und Verknüpfungen).", a.src[i]);
      break;
    }
    const char *eject_msg = "Das Laufwerk wird gerade ausgeworfen. Der Dateimanager liest in dieser Zeit nichts davon; danach geht es wieder.";
    if(ps5tm_usbeject_settling(a.src[i])) { http = 409; snprintf(err, sizeof(err), "%s", eject_msg); break; }   /* settling: also the 30 s after the eject (F7) */
    if(real_path(a.src[i], rs, sizeof(rs)) != 0 || lstat(rs, &st) != 0) {
      http = 404; snprintf(err, sizeof(err), "%.300s gibt es nicht (mehr).", a.src[i]); break;
    }
    if(ps5tm_usbeject_settling(rs)) { http = 409; snprintf(err, sizeof(err), "%s", eject_msg); break; }   /* a link may lead onto the drive */
    if(S_ISDIR(st.st_mode)) dirs++;
    count_t c = { 0 };
    c.deadline_ms = deadline;
    count_tree(rs, st.st_dev, 0, &c);
    files += c.files;
    bytes += c.bytes;
    tree += c.dirs;
    if(c.partial) partial = 1;
    if(c.err) partial = 1;                       /* E2BIG, or a folder that could not be read: the numbers are a lower bound (review 14.12.2026) */
  }
  if(http) {
    free(a.src);
    ps5tm_http_send_error(fd, http, "refused", err);
    return;
  }
  char *list = joined(&a);
  char *ids = identities(&a);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddNumberToObject(o, "items", a.n);
  cJSON_AddNumberToObject(o, "folders", (double)dirs);
  cJSON_AddNumberToObject(o, "files", (double)files);
  cJSON_AddNumberToObject(o, "bytes", (double)bytes);
  cJSON_AddBoolToObject(o, "partial", partial);      /* not all counted in time: files and bytes are "at least" */
  cJSON *arr = cJSON_AddArrayToObject(o, "paths");
  for(unsigned i = 0; i < a.n; i++) cJSON_AddItemToArray(arr, cJSON_CreateString(a.src[i]));
  pthread_mutex_lock(&g_lock);
  free(g_tok.list);
  free(g_tok.ids);
  g_tok.list = list;
  g_tok.ids = ids;
  make_token(g_tok.token);
  g_tok.until_ms = ps5tm_mono_ms() + FM_TOKEN_MS;
  g_tok.files = files;
  g_tok.bytes = bytes;
  g_tok.folders = tree;
  g_tok.partial = partial;
  if(list && ids) cJSON_AddStringToObject(o, "confirm", g_tok.token);
  pthread_mutex_unlock(&g_lock);
  free(a.src);
  send_obj(fd, 200, o);
}

/* POST delete {paths, confirm} */
static void
handle_delete(int fd, const ps5tm_request_t *req) {
  cJSON *b = parse_body(req);
  fm_args_t *a = calloc(1, sizeof(*a));
  char err[800] = "";
  int http = a ? read_paths(b, a, err, sizeof(err)) : 500;
  if(!http && paths_settling(a, NULL, err, sizeof(err))) http = 409;
  const char *tok = b ? jstr(b, "confirm") : NULL;
  uint64_t planned_files = 0, planned_bytes = 0, planned_folders = 0;
  int planned_partial = 1;
  char token[40] = "";
  if(tok) snprintf(token, sizeof(token), "%s", tok);
  cJSON_Delete(b);
  if(!http) {
    snprintf(a->kind, sizeof(a->kind), "delete");
    char *list = joined(a);
    char *ids = identities(a);
    pthread_mutex_lock(&g_lock);
    int ok = list && g_tok.list && g_tok.token[0] && strlen(token) == 32 && !strcmp(token, g_tok.token) &&
             !strcmp(list, g_tok.list) && ps5tm_mono_ms() < g_tok.until_ms;
    int same = ok && ids && g_tok.ids && !strcmp(ids, g_tok.ids);
    if(ok) { planned_files = g_tok.files; planned_bytes = g_tok.bytes; planned_folders = g_tok.folders; planned_partial = g_tok.partial; }
    if(ok) { free(g_tok.list); free(g_tok.ids); memset(&g_tok, 0, sizeof(g_tok)); }   /* one use */
    pthread_mutex_unlock(&g_lock);
    free(list);
    free(ids);
    if(!ok) { http = 403; snprintf(err, sizeof(err), "Die Bestätigung fehlt oder ist abgelaufen. Bitte das Löschen noch einmal öffnen und bestätigen."); }
    else if(!same) { http = 409; snprintf(err, sizeof(err), "Seit der Bestätigung wurde an dieser Stelle etwas ausgetauscht. Es wurde nichts gelöscht; bitte das Löschen noch einmal öffnen."); }
  }
  /* No second count here (12.12.2026): the plan's numbers are the bar; a plan that ran out of time lets the job count first. What may go is
     asked again on the paths themselves (the identities above, and the job's own checks). */
  if(!http && fmn_job_has_ntfs(a)) {
    uint64_t d0 = 0, b0 = 0, f0 = 0, t0 = 0;
    http = fmn_delete_check(a, 0, 0, NULL, &b0, &f0, &d0, &t0, err, sizeof(err));
  } else for(unsigned i = 0; !http && i < a->n; i++)
    if(!writable(a->src[i])) { http = 403; snprintf(err, sizeof(err), "%.300s darf nicht gelöscht werden.", a->src[i]); break; }
  if(!http) a->count_first = planned_partial;
  uint64_t bytes = planned_partial ? 0 : planned_bytes, files = planned_partial ? 0 : planned_files;
  if(!http) a->folders_total = planned_partial ? 0 : planned_folders;
  if(!http) http = start_job(a, bytes, files, err, sizeof(err));     /* 200: the job owns a now */
  if(http != 200) {
    if(a) { free(a->src); free(a); }
    ps5tm_http_send_error(fd, http, "refused", err);
    return;
  }
  ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
}

static cJSON *
job_json(void) {
  pthread_mutex_lock(&g_lock);
  fm_job_t j = g_job;
  pthread_mutex_unlock(&g_lock);
  uint64_t now = ps5tm_mono_ms();
  int active = j.state == FM_COUNTING || j.state == FM_COPYING || j.state == FM_DELETING;
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "state", k_state[j.state]);
  cJSON_AddBoolToObject(o, "active", active);
  cJSON_AddStringToObject(o, "kind", j.kind);
  cJSON_AddStringToObject(o, "dest", j.dest);
  cJSON_AddStringToObject(o, "from", j.from);
  cJSON_AddStringToObject(o, "current", j.current);
  cJSON_AddStringToObject(o, "error", j.error);
  cJSON_AddStringToObject(o, "note", j.note);
  uint64_t done = j.bytes_done < j.bytes_total ? j.bytes_done : j.bytes_total;
  /* A delete goes by its entries, files and folders alike, once it knows its folders: each takes about as long, and 200,000 empty folders stood
     on 0 % for a quarter of an hour (13.12.2026); by bytes, one file with content among them would carry the whole bar (review 13.12.2026). */
  const uint64_t ent_total = j.files_total + j.folders_total, ent_done = j.files_done + j.folders_done;
  const int by_entries = !strcmp(j.kind, "delete") && j.folders_total;
  double pct = j.state == FM_DONE ? 100 : by_entries ? 100.0 * (double)(ent_done < ent_total ? ent_done : ent_total) / (double)ent_total :
               j.bytes_total ? 100.0 * (double)done / (double)j.bytes_total :
               j.files_total ? 100.0 * (double)(j.files_done < j.files_total ? j.files_done : j.files_total) / (double)j.files_total : 0;
  if(j.state != FM_DONE && pct > 99) pct = 99;
  cJSON_AddNumberToObject(o, "percent", (double)(int)pct);
  cJSON_AddNumberToObject(o, "bytes_total", (double)j.bytes_total);
  cJSON_AddNumberToObject(o, "bytes_done", (double)done);
  cJSON_AddNumberToObject(o, "files_total", (double)j.files_total);
  cJSON_AddNumberToObject(o, "files_done", (double)j.files_done);
  cJSON_AddNumberToObject(o, "folders_total", (double)j.folders_total);
  cJSON_AddNumberToObject(o, "folders_done", (double)j.folders_done);
  cJSON_AddNumberToObject(o, "items", j.items);
  cJSON_AddNumberToObject(o, "items_done", j.items_done);
  cJSON_AddNumberToObject(o, "skipped", j.skipped);
  /* Speed and the time left, while data is going from one place to another. A copy that has delivered nothing for a few
     seconds (a slow stick, a big file being flushed) is no longer as fast as its last sample: what came since is all there is. */
  double rate = 0, eta = 0;
  if(j.state == FM_COPYING && j.rate_ms && j.rate_bps > 0) {
    rate = j.rate_bps;
    uint64_t idle = now > j.rate_ms ? now - j.rate_ms : 0;
    if(idle > 4000) {
      double cur = (double)(j.bytes_done - j.rate_bytes) * 1000.0 / (double)idle;
      if(cur < rate) rate = cur;
    }
    if(rate > 0 && j.bytes_total > j.bytes_done) eta = (double)(j.bytes_total - j.bytes_done) / rate;
  }
  cJSON_AddNumberToObject(o, "rate_bps", (double)(long long)rate);
  cJSON_AddNumberToObject(o, "eta_s", eta > 0 ? (double)(long long)(eta + 0.5) : 0);
  cJSON_AddNumberToObject(o, "elapsed_s", j.started_ms ? (double)(((j.finished_ms ? j.finished_ms : now) - j.started_ms) / 1000) : 0);
  cJSON_AddNumberToObject(o, "finished_ago_s", j.finished_ms ? (double)((now - j.finished_ms) / 1000) : -1);
  return o;
}

/* The app ends: a copy, move or delete of the file manager is asked to stop (as with the button "Abbrechen"). */
void
ps5tm_filemgr_shutdown(void) {
  pthread_mutex_lock(&g_lock);
  if(g_job.state == FM_COUNTING || g_job.state == FM_COPYING || g_job.state == FM_DELETING) __atomic_store_n(&g_cancel, 1, __ATOMIC_RELEASE);
  pthread_mutex_unlock(&g_lock);
  ps5tm_filemgr_search_stop(NULL);                /* and a search, and a walk for the largest files */
  ft_stop_all();                                  /* and the TAR files being sent */
}

int
ps5tm_filemgr_busy(void) {
  pthread_mutex_lock(&g_lock);
  int b = g_job.state == FM_COUNTING || g_job.state == FM_COPYING || g_job.state == FM_DELETING || g_uploads > 0;
  pthread_mutex_unlock(&g_lock);
  return b;
}

int
ps5tm_filemgr_ntfs_taken(void) {
  char kind[8] = "";
  pthread_mutex_lock(&g_lock);
  const int stop = g_job.ntfs_writes && !g_job.kraken_stop &&
                   (g_job.state == FM_COUNTING || g_job.state == FM_COPYING || g_job.state == FM_DELETING);
  if(stop) {
    g_job.kraken_stop = 1;
    snprintf(kind, sizeof(kind), "%s", g_job.kind);
    __atomic_store_n(&g_cancel, 1, __ATOMIC_RELEASE);   /* as "Abbrechen": the file begun is removed, what was done stays */
  }
  pthread_mutex_unlock(&g_lock);
  if(stop) PS5TM_WARN("files_ntfs_kraken_stop", "Dateien: %s abgebrochen, weil ein selbst geladenes Kraken Mount NTFS-Laufwerke selbst einhängt und der Auftrag auf eines schreibt.", kind);
  return stop;
}

/* 1 while a folder list, view, size or download is under way (an eject waits for them: jobreg.c, PS5TM_JOB_FILEREAD). */
int
ps5tm_filemgr_reading(void) {
  pthread_mutex_lock(&g_lock);
  int b = g_reads > 0;
  pthread_mutex_unlock(&g_lock);
  return b;
}

#ifdef FM_TEST_HOOK_READ
void FM_TEST_HOOK_READ(void);                     /* host test only: runs while the read is entered, so that it can look at ps5tm_filemgr_reading() */
#endif

/* A request that reads files (folder list, download, view, size) is entered for its whole time and refused while the drive it reads is being ejected.
   Entered first, asked afterwards, so that of an eject and a read that start together one sees the other: the eject claims its job before it looks at
   the readers, the read counts itself before it looks at the eject - the eject is held back (ps5tm_usbeject_start) or the read is refused, and the
   drive is never cut off under a read. The path is looked at as the page gave it and with its links resolved (a link may lead onto the drive); a path
   the handler refuses anyway goes on to it. */
static void
with_read(int fd, const ps5tm_request_t *req, void (*handler)(int, const ps5tm_request_t *)) {
  pthread_mutex_lock(&g_lock);
  g_reads++;
  pthread_mutex_unlock(&g_lock);
  char p[FM_PATH], real[FM_PATH + 64];
  if(query_value(req->query, "path", p, sizeof(p)) == 0 && path_plain(p) &&
     (ps5tm_usbeject_settling(p) || (real_path(p, real, sizeof(real)) == 0 && ps5tm_usbeject_settling(real)))) {   /* settling: the eject AND the 30 s after it (21.11.2026; it was covers: only while the job ran) */
    pthread_mutex_lock(&g_lock);
    g_reads--;
    pthread_mutex_unlock(&g_lock);
    ps5tm_http_send_error(fd, 409, "drive_ejecting",
                          "Das Laufwerk wird gerade ausgeworfen. Der Dateimanager liest in dieser Zeit nichts davon; danach geht es wieder.");
    return;
  }
#ifdef FM_TEST_HOOK_READ
  FM_TEST_HOOK_READ();
#endif
  handler(fd, req);
  pthread_mutex_lock(&g_lock);
  g_reads--;
  pthread_mutex_unlock(&g_lock);
}


/* mkdir, rename and write: short, but they write on the drive, and an eject that starts beside them must see them (F-353, 22.11.2026). Entered before anything
   else, left at the end; the eject refuses to start while they run, and they refuse to start while it runs (other_job_active in each). */
static int
body_path_settling(const cJSON *v) {
  char real[FM_PATH + 64];
  if(cJSON_IsString(v) && v->valuestring[0] == '/' && strlen(v->valuestring) < FM_PATH)
    return ps5tm_usbeject_settling(v->valuestring) || (real_path(v->valuestring, real, sizeof(real)) == 0 && ps5tm_usbeject_settling(real));
  return 0;
}

/* Any path the body names (a string, or strings in an array, at the top level: path, dir, dest, paths ...) on a drive that is being ejected or settles. Asked
   after the request is counted and before the handler looks at a drive (review of 21.11.2026, F5). */
static int
body_paths_settling(const ps5tm_request_t *req) {
  cJSON *b = parse_body(req);
  if(!b) return 0;
  int hit = 0;
  const cJSON *it;
  cJSON_ArrayForEach(it, b) {
    if(cJSON_IsArray(it)) { const cJSON *e; cJSON_ArrayForEach(e, it) if(body_path_settling(e)) hit = 1; }
    else if(body_path_settling(it)) hit = 1;
  }
  cJSON_Delete(b);
  return hit;
}

static void
with_count(int fd, const ps5tm_request_t *req, void (*handler)(int, const ps5tm_request_t *)) {
  pthread_mutex_lock(&g_lock);
  g_reads++;
  pthread_mutex_unlock(&g_lock);
  if(body_paths_settling(req)) {
    pthread_mutex_lock(&g_lock);
    g_reads--;
    pthread_mutex_unlock(&g_lock);
    ps5tm_http_send_error(fd, 409, "drive_ejecting",
                          "Das Laufwerk wird gerade ausgeworfen. Der Dateimanager liest in dieser Zeit nichts davon; danach geht es wieder.");
    return;
  }
  handler(fd, req);
  pthread_mutex_lock(&g_lock);
  g_reads--;
  pthread_mutex_unlock(&g_lock);
}

/* The plan counts itself as a read for its whole time, entered first and asked afterwards, as with_read does (an eject that starts beside it sees it and is
   held back, ps5tm_usbeject_start; or the plan sees the eject and is refused). */
static void
handle_delete_plan(int fd, const ps5tm_request_t *req) {
  pthread_mutex_lock(&g_lock);
  g_reads++;
  pthread_mutex_unlock(&g_lock);
  delete_plan_body(fd, req);
  pthread_mutex_lock(&g_lock);
  g_reads--;
  pthread_mutex_unlock(&g_lock);
}


static void handle_copy_plain(int fd, const ps5tm_request_t *req) { handle_copy(fd, req, 0); }
static void handle_move_plain(int fd, const ps5tm_request_t *req) { handle_copy(fd, req, 1); }

/* ------------------------------------------------------------------ the API */

int
ps5tm_filemgr_api(int fd, const ps5tm_request_t *req) {
  const char *p = req->path;
  if(strncmp(p, "/api/v1/files/", 14) && strcmp(p, "/api/v1/files")) return 0;
  int get = !strcmp(req->method, "GET"), post = !strcmp(req->method, "POST");
  struct { const char *path; int post; } routes[] = {
    { "/api/v1/files/places", 0 }, { "/api/v1/files/list", 0 }, { "/api/v1/files/download", 0 },
    { "/api/v1/files/job", 0 }, { "/api/v1/files/mkdir", 1 }, { "/api/v1/files/rename", 1 },
    { "/api/v1/files/copy", 1 }, { "/api/v1/files/move", 1 }, { "/api/v1/files/delete/plan", 1 },
    { "/api/v1/files/delete", 1 }, { "/api/v1/files/job/cancel", 1 },
    { "/api/v1/files/view", 0 }, { "/api/v1/files/size", 0 },
    { "/api/v1/files/write", 1 }, { "/api/v1/files/eject", 1 },
    { "/api/v1/files/search", 2 }, { "/api/v1/files/search/cancel", 1 },
    { "/api/v1/files/upload/ready", 0 }, { "/api/v1/files/chmod", 1 },
    { "/api/v1/files/chmod/undo", 2 }, { "/api/v1/files/newfile", 1 },
    { "/api/v1/files/bookmark", 1 },
    { "/api/v1/files/largest", 2 }, { "/api/v1/files/largest/cancel", 1 },
    { "/api/v1/files/download/prepare", 1 }, { "/api/v1/files/download/state", 0 },
    { "/api/v1/files/download/cancel", 1 }, { "/api/v1/files/handoff", 2 },
    { "/api/v1/files/payload", 1 }, { "/api/v1/files/package", 1 }, { "/api/v1/files/image", 1 },
    { "/api/v1/files/archive", 0 }, { "/api/v1/files/unpack", 1 },
    { "/api/v1/files/network", 2 },
  };
  for(size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
    if(strcmp(p, routes[i].path)) continue;
    if(routes[i].post == 2 ? !(get || post) : routes[i].post ? !post : !get) {
      ps5tm_http_send_error(fd, 405, "method_not_allowed", routes[i].post ? "Nur POST erlaubt." : "Nur GET erlaubt.");
      return 1;
    }
    switch(i) {
      case 0: send_obj(fd, 200, places_json()); break;
      case 1: with_read(fd, req, handle_list); break;
      case 2: {
        char id[24];
        if(query_value(req->query, "id", id, sizeof(id)) == 0) ft_send(fd, id);   /* a TAR file prepared before (fm_tar.inc) */
        else with_read(fd, req, handle_download);
        break;
      }
      case 3: send_obj(fd, 200, job_json()); break;
      case 4: with_count(fd, req, handle_mkdir); break;
      case 5: with_count(fd, req, handle_rename); break;
      case 6: with_count(fd, req, handle_copy_plain); break;
      case 7: with_count(fd, req, handle_move_plain); break;
      case 8: handle_delete_plan(fd, req); break;
      case 9: with_count(fd, req, handle_delete); break;
      case 10: {
        /* set under the lock that saw the job: a cancel arriving as one job ends must not hit the next */
        pthread_mutex_lock(&g_lock);
        int busy = g_job.state == FM_COUNTING || g_job.state == FM_COPYING || g_job.state == FM_DELETING;
        if(busy) __atomic_store_n(&g_cancel, 1, __ATOMIC_RELEASE);
        pthread_mutex_unlock(&g_lock);
        if(!busy) { ps5tm_http_send_error(fd, 409, "not_running", "Es läuft gerade nichts."); break; }
        ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
        break;
      }
      case 11: with_read(fd, req, handle_view); break;
      case 12: with_read(fd, req, handle_size); break;
      case 13: with_read(fd, req, handle_write); break;    /* the query's path is asked (the body is the file's content, not paths: review R2) */
      case 14: fmn_handle_eject(fd, req); break;          /* NTFS sticks only (fm_ntfs.inc) */
      case 15: if(get) send_obj(fd, 200, fs_json()); else fs_start(fd, req); break;   /* the search (fm_search.inc) */
      case 16: fs_cancel(fd); break;
      case 17: handle_upload_ready(fd, req); break;
      case 18: with_count(fd, req, handle_chmod); break;
      case 19: if(get) send_obj(fd, 200, undo_json()); else with_count(fd, req, handle_chmod_undo); break;
      case 20: with_count(fd, req, handle_newfile); break;
      case 21: handle_bookmark(fd, req); break;           /* the app's own file only: no drive is asked */
      case 22: if(get) send_obj(fd, 200, fl_json()); else fl_start(fd, req); break;   /* the largest files (fm_largest.inc) */
      case 23: fl_cancel(fd); break;
      case 24: ft_prepare(fd, req); break;                /* a TAR file (fm_tar.inc) */
      case 25: {
        char id[24];
        if(query_value(req->query, "id", id, sizeof(id)) != 0) ps5tm_http_send_error(fd, 400, "bad_id", "Welcher Download?");
        else ft_state(fd, id);
        break;
      }
      case 26: ft_cancel(fd, req); break;
      case 27: if(get) fh_get(fd, req); else fh_put(fd, req); break;   /* the QR code of the Vollbild-App (fm_handoff.inc) */
      case 28: with_count(fd, req, handle_payload); break;    /* what a file is for (fm_open.inc) */
      case 29: with_count(fd, req, handle_package); break;
      case 30: with_count(fd, req, handle_image); break;
      case 31: with_read(fd, req, handle_archive); break;     /* archives (fm_unpack.inc) */
      case 32: with_count(fd, req, handle_unpack); break;
      case 33: if(get) fmnet_get(fd); else fmnet_post(fd, req); break;   /* network shares (fm_net.inc) */
    }
    return 1;
  }
  ps5tm_http_send_error(fd, 404, "not_found", "Unbekannte Anfrage.");
  return 1;
}
