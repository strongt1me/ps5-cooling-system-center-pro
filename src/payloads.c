/* Payload files: the folder /data/PS5-Cooling-Center/payloads and the ELF
 * files on USB drives, and starting one of them.
 *
 * Starting a payload on this console means what a person does from a PC:
 * connect to the ELF loader (elfldr, port 9021), write the file, and close the
 * sending side — the loader takes the end of the stream as the end of the
 * file, runs it and answers with whatever the payload prints. That is all
 * start() does, from the console itself, so a payload can be started without
 * a PC and without a network connection to the console.
 *
 * Where files are looked for, and nowhere else:
 *   - /data/PS5-Cooling-Center/payloads   (made when the app starts, if it is
 *                                          not there; an existing one is left
 *                                          alone)
 *   - the root of every USB drive, and the folder "payloads" in that root
 *
 * The page never names a path. It names a place (internal, or a USB mount
 * point from this module's own list of mounts), a folder (the root, or the
 * folder "payloads") and a plain file name, and every one of the three is
 * checked again here before anything is opened. The file itself must be a
 * regular file (never followed through a link), end in ".elf", and begin with
 * the header of a 64-bit x86-64 ELF — a file that does not is listed, marked,
 * and refused: the loader answers a stray file with nothing a person can read.
 *
 * PS4Mount is in the app (ps4m_core.c). A stand-alone PS4Mount (ps4mount.elf) is not started while a PS4Mount already runs,
 * the app's own or a stand-alone one: two of them would register, mount and unmount the same games (15.10.2026). It is known
 * by its content, not by its name: the mark "PS4Mount 0." without the app's own name, which the app's ELF carries as well.
 *
 * Starting, copying and deleting take one lock, so two clicks (or two tabs)
 * cannot interleave their work. Listing reads USB drives, which can hang on a
 * bad stick: one scan at a time, answers kept for a few seconds, and a request
 * that finds a scan running gets the last answer instead of starting a second
 * scan behind the first. */

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <time.h>
#include <unistd.h>

#include "ps4m.h"
#include "ps5tm.h"
#include "third_party/cJSON.h"

#define PL_DIR_NAME   "payloads"
#define PL_DIR        PS5TM_DATA_DIR "/" PL_DIR_NAME

/* The ELF loader. Overridable like PS5TM_DATA_DIR, so the host test can stand a
   fake loader up on another port. */
#ifndef PS5TM_LOADER_PORT
#define PS5TM_LOADER_PORT 9021
#endif

#define PL_NAME_MAX    200                 /* bytes of a file name, with the NUL     */
#define PL_PATH_MAX    512
#define PL_MAX_FILES   64                  /* per folder; more is a mess, not a list */
#define PL_MIN_SIZE    64u                 /* an ELF header                           */
#define PL_MAX_SIZE    (128ull << 20)      /* the largest payload worth sending       */
#define PL_CACHE_MS    3000
/* Two starts of one file closer together than this are a double click. */
#define PL_START_GAP_MS 1500

#define PL_CONNECT_MS  5000                /* a refusing loader is retried until then (elfldr just replaced itself) */
#define PL_SEND_MS     60000
#define PL_REPLY_MS    1500                /* how long to listen for the payload's first words */
#define PL_COPY_MS     120000
#define PL_CHUNK       (64u * 1024)
#define PL_FREE_MARGIN (16ull << 20)       /* kept free on /data after a copy        */

typedef struct {
  char        name[PL_NAME_MAX];
  char        dir[PL_NAME_MAX];            /* "" = the root of the drive             */
  uint64_t    size;
  int64_t     mtime;
  int         valid;
  const char *why;                         /* when not valid: the reason, in German  */
} pl_file_t;

static pthread_mutex_t g_op_lock    = PTHREAD_MUTEX_INITIALIZER;   /* start, copy, delete */
static pthread_mutex_t g_scan_lock  = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_cache_lock = PTHREAD_MUTEX_INITIALIZER;
static char     *g_cache_json;
static uint64_t  g_cache_ms;
/* The payload folder as it was when the cache was filled (11.12.2026): a file put there by another way – the import of the
   payload page (files/upload), the file manager, FTP, the payload store – changes the folder, and the next list reads it
   again instead of answering the old one for up to 3 s (the page asked right after the upload and showed the new
   payload only after a reload; reported by a user). */
static struct { int ok; long long sec, nsec; unsigned long long ino; } g_cache_dir;
/* ---- which file a running payload came from (29.10.2026) ----
   Every start is noted with the time in /data/PS5-Cooling-Center/payload-starts.json (the last 32), so it is still
   known after a restart of the app. A process matches the newest start of a file with the same name key that was sent
   shortly before the process began (the loader runs it within seconds). */
#define PL_STARTS_FILE "/data/PS5-Cooling-Center/payload-starts.json"
#define PL_STARTS_MAX  32

static pthread_mutex_t g_starts_lock = PTHREAD_MUTEX_INITIALIZER;
static struct { char file[PL_NAME_MAX]; long long at; } g_starts[PL_STARTS_MAX];
static int g_nstarts = -1; /* -1: not read yet */

/* "ShadowMountPlus_1.7beta10.elf" -> "shadowmountplus"; the same rule as the web page and the fullscreen app */
static void
name_key(const char *name, char *key, size_t n) {
  char low[PL_NAME_MAX];
  size_t l = 0;
  for(; name[l] && l + 1 < sizeof(low); l++) low[l] = (char)tolower((unsigned char)name[l]);
  low[l] = 0;
  static const char *const ext[] = { ".elf", ".bin", ".self" };
  for(size_t e = 0; e < sizeof(ext) / sizeof(ext[0]); e++) {
    size_t el = strlen(ext[e]);
    if(l > el && !strcmp(low + l - el, ext[e])) { l -= el; low[l] = 0; }
  }
  for(size_t i = 1; i < l; i++) {
    if(low[i] != '_' && low[i] != '-' && low[i] != ' ') continue;
    size_t d = i + 1 < l && low[i + 1] == 'v' ? i + 2 : i + 1;
    if(d < l && isdigit((unsigned char)low[d])) { low[i] = 0; break; }
  }
  size_t k = 0;
  for(size_t i = 0; low[i] && k + 1 < n; i++)
    if(isalnum((unsigned char)low[i])) key[k++] = low[i];
  key[k] = 0;
}

static int
same_key(const char *a, const char *b) {
  char x[PL_NAME_MAX], y[PL_NAME_MAX];
  name_key(a, x, sizeof(x));
  name_key(b, y, sizeof(y));
  if(!x[0] || !y[0]) return 0;
  if(!strcmp(x, y)) return 1;
  size_t lx = strlen(x), ly = strlen(y);
  size_t s = lx < ly ? lx : ly;
  return s >= 6 && !strncmp(x, y, s);
}

static void
starts_read_locked(void) {
  if(g_nstarts >= 0) return;
  g_nstarts = 0;
  FILE *f = fopen(PL_STARTS_FILE, "r");
  if(!f) return;
  /* as large as the file (32 starts with names of up to 199 bytes, escaped, can pass 8 KB: review of 03.12.2026, T-2), but bounded */
  struct stat st;
  if(fstat(fileno(f), &st) != 0 || st.st_size <= 0 || st.st_size > (256 << 10)) { fclose(f); return; }
  char *buf = malloc((size_t)st.st_size + 1);
  if(!buf) { fclose(f); return; }
  size_t got = fread(buf, 1, (size_t)st.st_size, f);
  fclose(f);
  buf[got] = 0;
  cJSON *root = cJSON_Parse(buf);
  free(buf);
  const cJSON *e = NULL;
  cJSON_ArrayForEach(e, root) {
    const cJSON *fi = cJSON_GetObjectItem(e, "file"), *at = cJSON_GetObjectItem(e, "at");
    if(!cJSON_IsString(fi) || !cJSON_IsNumber(at) || g_nstarts >= PL_STARTS_MAX) continue;
    snprintf(g_starts[g_nstarts].file, sizeof(g_starts[0].file), "%s", fi->valuestring);
    g_starts[g_nstarts].at = (long long)at->valuedouble;
    g_nstarts++;
  }
  cJSON_Delete(root);
}

static void
note_start(const char *file) {
  pthread_mutex_lock(&g_starts_lock);
  starts_read_locked();
  if(g_nstarts == PL_STARTS_MAX) {
    memmove(&g_starts[0], &g_starts[1], sizeof(g_starts[0]) * (PL_STARTS_MAX - 1));
    g_nstarts--;
  }
  snprintf(g_starts[g_nstarts].file, sizeof(g_starts[0].file), "%s", file);
  g_starts[g_nstarts].at = (long long)time(NULL);
  g_nstarts++;
  cJSON *arr = cJSON_CreateArray();
  for(int i = 0; i < g_nstarts; i++) {
    cJSON *e = cJSON_CreateObject();
    cJSON_AddStringToObject(e, "file", g_starts[i].file);
    cJSON_AddNumberToObject(e, "at", (double)g_starts[i].at);
    cJSON_AddItemToArray(arr, e);
  }
  char *txt = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  /* Written under the lock (review of 03.12.2026, T-2): two starts close together wrote the same .tmp at once, or renamed an older list over a
     newer one. One writer at a time, in the order of the list; the file is small. Renamed only once it is all on the drive. */
  if(txt) {
    FILE *f = fopen(PL_STARTS_FILE ".tmp", "w");
    if(f) {
      int ok = fputs(txt, f) >= 0;
      if(fflush(f) != 0 || ferror(f) || fsync(fileno(f)) != 0) ok = 0;
      if(fclose(f) != 0) ok = 0;
      if(!ok || rename(PL_STARTS_FILE ".tmp", PL_STARTS_FILE) != 0) unlink(PL_STARTS_FILE ".tmp");
    }
    free(txt);
  }
  pthread_mutex_unlock(&g_starts_lock);
}

int
ps5tm_payload_file_of(const char *proc_name, long long proc_start_s, char *file, size_t n) {
  int found = 0;
  pthread_mutex_lock(&g_starts_lock);
  starts_read_locked();
  for(int i = g_nstarts - 1; i >= 0 && !found; i--) {
    /* sent at most 2 minutes before the process began, never after (a little slack for the clocks) */
    long long d = proc_start_s - g_starts[i].at;
    if(proc_start_s > 0 && (d < -5 || d > 120)) continue;
    if(!same_key(g_starts[i].file, proc_name)) continue;
    snprintf(file, n, "%s", g_starts[i].file);
    found = 1;
  }
  pthread_mutex_unlock(&g_starts_lock);
  return found;
}

static uint64_t  g_last_start_ms;
static char      g_last_start_name[PL_NAME_MAX];


/* ------------------------------------------------------------- results */

static int
fail(ps5tm_payload_result_t *r, int status, const char *code, const char *msg) {
  snprintf(r->code, sizeof(r->code), "%s", code);
  snprintf(r->msg,  sizeof(r->msg),  "%s", msg);
  return status;
}

static void
cache_drop(void) {
  pthread_mutex_lock(&g_cache_lock);
  g_cache_ms = 0;
  pthread_mutex_unlock(&g_cache_lock);
}


/* --------------------------------------------------------------- names */

/* UTF-8 that a page and a JSON string can carry: no stray continuation bytes,
   no overlong forms, no surrogates, no control characters. */
static int
utf8_seq(const unsigned char *p) {            /* length of the sequence at p, 0 = invalid */
  if(*p < 0x80) return 1;
  int n;
  unsigned cp;
  if(*p >= 0xC2 && *p <= 0xDF)      { n = 1; cp = *p & 0x1F; }
  else if(*p >= 0xE0 && *p <= 0xEF) { n = 2; cp = *p & 0x0F; }
  else if(*p >= 0xF0 && *p <= 0xF4) { n = 3; cp = *p & 0x07; }
  else return 0;
  for(int i = 1; i <= n; i++) {
    if((p[i] & 0xC0) != 0x80) return 0;           /* also stops at the NUL */
    cp = (cp << 6) | (p[i] & 0x3F);
  }
  if(n == 2 && (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF))) return 0;
  if(n == 3 && (cp < 0x10000 || cp > 0x10FFFF)) return 0;
  return n + 1;
}

static int
utf8_ok(const char *s) {
  const unsigned char *p = (const unsigned char *)s;
  while(*p) {
    if(*p < 0x20 || *p == 0x7F) return 0;
    int n = utf8_seq(p);
    if(!n) return 0;
    p += n;
  }
  return 1;
}

/* ".elf", and ".bin" since 19.10.2026: the payload store has payloads named so (etaHEN). The content check (an x86-64
   ELF) is the same for both. */
static int
has_elf_ext(const char *name) {
  size_t n = strlen(name);
  return n > 4 && (!strcasecmp(name + n - 4, ".elf") || !strcasecmp(name + n - 4, ".bin"));
}

/* A name this module will handle: one path component, no hidden files (the
   "._name.elf" shadows macOS leaves on exFAT drives would otherwise be
   listed), valid UTF-8, ending in ".elf". */
static int
name_ok(const char *name) {
  size_t n = name ? strlen(name) : 0;
  if(n == 0 || n >= PL_NAME_MAX) return 0;
  if(name[0] == '.') return 0;
  if(strchr(name, '/') || strchr(name, '\\')) return 0;
  if(!utf8_ok(name)) return 0;
  return has_elf_ext(name);
}

/* The folder on a drive: the root, or "payloads" however the drive spells it
   (an exFAT stick formatted on a PC often says "Payloads"). */
static int
dir_ok(const char *dir) {
  return dir && (dir[0] == 0 || !strcasecmp(dir, PL_DIR_NAME));
}

/* Text another program printed, made fit for a JSON string and the page:
   valid UTF-8 stays, every other byte becomes '?', control characters other
   than the line break go. */
static void
sanitize(char *dst, size_t dst_len, const unsigned char *src, size_t n) {
  size_t o = 0, i = 0;
  while(i < n && o + 5 < dst_len) {
    unsigned char c = src[i];
    if(c == '\n' || c == '\t') { dst[o++] = (char)c; i++; continue; }
    if(c < 0x20 || c == 0x7F)  { i++; continue; }
    if(c < 0x80)               { dst[o++] = (char)c; i++; continue; }
    unsigned char tmp[5] = { c, 0, 0, 0, 0 };
    int len = (c >= 0xF0) ? 4 : (c >= 0xE0) ? 3 : 2;
    if(i + (size_t)len <= n) memcpy(tmp, src + i, (size_t)len);
    int ok = (i + (size_t)len <= n) ? utf8_seq(tmp) : 0;
    if(ok && ok == len) { memcpy(dst + o, tmp, (size_t)len); o += (size_t)len; i += (size_t)len; }
    else                { dst[o++] = '?'; i++; }
  }
  dst[o] = 0;
}


/* A file name as it goes into a log line. The log is mirrored into the kernel
   message buffer, and other parts of this app read that buffer for markers
   such as "Battery level : " and "[onPSButtonPressed] value=" — without skipping
   this app's own lines. A stick holding a file named "Battery level : 5.elf"
   must not be able to write one of them. So only letters, digits, space and
   ._-+ stay (and UTF-8 text, for names in other scripts); the rest is '?'. */
static const char *
log_name(const char *name, char *out, size_t out_len) {
  size_t o = 0;
  for(const unsigned char *p = (const unsigned char *)name; *p && o + 1 < out_len; p++) {
    int keep = (*p >= '0' && *p <= '9') || (*p >= 'A' && *p <= 'Z') ||
               (*p >= 'a' && *p <= 'z') || *p == ' ' || *p == '.' || *p == '_' ||
               *p == '-' || *p == '+' || *p >= 0x80;
    out[o++] = keep ? (char)*p : '?';
  }
  out[o] = 0;
  return out;
}


/* -------------------------------------------------------------- the ELF */

/* The first 64 bytes of a file. NULL when it is an ELF a loader on this
   console can run: ELF64, little endian, x86-64, an executable or a PIE;
   otherwise the reason, in German. */
static const char *
check_header(int fd, uint64_t size) {
  if(size < PL_MIN_SIZE)  return "zu klein für ein ELF";
  if(size > PL_MAX_SIZE)  return "zu groß (über 128 MB)";
  unsigned char h[64];
  ssize_t n = pread(fd, h, sizeof(h), 0);
  if(n != (ssize_t)sizeof(h)) return "nicht lesbar";
  if(memcmp(h, "\x7f" "ELF", 4) != 0) return "kein ELF (falscher Anfang)";
  if(h[4] != 2 || h[5] != 1)         return "kein 64-Bit-ELF für die PS5";
  unsigned type    = h[16] | (unsigned)(h[17] << 8);
  unsigned machine = h[18] | (unsigned)(h[19] << 8);
  if(machine != 62)                  return "für einen anderen Prozessor gebaut";
  if(type != 2 && type != 3)         return "kein ausführbares ELF";
  return NULL;
}


/* -------------------------------------------------------------- listing */

static int
cmp_file(const void *a, const void *b) {
  const pl_file_t *x = a, *y = b;
  int c = strcasecmp(x->name, y->name);
  return c ? c : strcmp(x->name, y->name);
}

/* The ELF files directly in dir_path (not below it). `dir_label` is what the
   page sends back to name this folder. Returns how many it put into out. */
static unsigned
scan_dir(const char *dir_path, const char *dir_label, pl_file_t *out, unsigned room) {
  int gate = ps5tm_drive_enter(dir_path);                 /* a folder on a drive: through the gate (drivegate.c, 21.11.2026) */
  if(gate == 0) return 0;
  DIR *d = opendir(dir_path);
  if(!d) { ps5tm_drive_leave(gate); return 0; }
  unsigned n = 0;
  struct dirent *de;
  while(n < room && (de = readdir(d)) != NULL) {
    if(!name_ok(de->d_name)) continue;
    char path[PL_PATH_MAX];
    if(snprintf(path, sizeof(path), "%s/%s", dir_path, de->d_name) >= (int)sizeof(path)) continue;
    struct stat st;
    if(lstat(path, &st) != 0 || !S_ISREG(st.st_mode)) continue;   /* never through a link */

    pl_file_t *f = &out[n];
    memset(f, 0, sizeof(*f));
    snprintf(f->name, sizeof(f->name), "%s", de->d_name);
    snprintf(f->dir,  sizeof(f->dir),  "%s", dir_label);
    f->size  = (uint64_t)st.st_size;
    f->mtime = (int64_t)st.st_mtime;

    int fd = open(path, O_RDONLY | O_NOFOLLOW);
    if(fd < 0) {
      f->why = "nicht lesbar";
    } else {
      f->why = check_header(fd, f->size);
      close(fd);
    }
    f->valid = (f->why == NULL);
    n++;
  }
  closedir(d);
  ps5tm_drive_leave(gate);
  qsort(out, n, sizeof(*out), cmp_file);
  return n;
}

/* Mount points of USB drives, with the label the page shows. */
typedef struct { char mount[40]; char label[40]; } pl_usb_t;

static unsigned
usb_mounts(pl_usb_t *out, unsigned room) {
  unsigned n = 0;
#ifdef PS5TM_HOST_TEST
  /* No USB on a PC: the test names scratch folders instead, "path[,path…]". */
  const char *env = getenv("PS5TM_TEST_USB");
  if(env && *env) {
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s", env);
    char *save = NULL;
    for(char *tok = strtok_r(tmp, ",", &save); tok && n < room;
        tok = strtok_r(NULL, ",", &save)) {
      snprintf(out[n].mount, sizeof(out[n].mount), "%s", tok);
      snprintf(out[n].label, sizeof(out[n].label), "usb%u", n);
      n++;
    }
  }
#else
  ps5tm_sysinfo_t info;
  ps5tm_sysinfo_get(&info);
  for(unsigned i = 0; i < info.volume_count && n < room; i++) {
    if(strncmp(info.volumes[i].path, "/mnt/usb", 8) != 0) continue;
    if(ps5tm_usbeject_settling(info.volumes[i].path)) continue;     /* a drive that is being ejected is not read (22.11.2026) */
    snprintf(out[n].mount, sizeof(out[n].mount), "%s", info.volumes[i].path);
    snprintf(out[n].label, sizeof(out[n].label), "%s", info.volumes[i].label);
    n++;
  }
#endif
  return n;
}

static int
usb_known(const char *mount) {
  pl_usb_t usb[8];
  unsigned n = usb_mounts(usb, 8);
  for(unsigned i = 0; i < n; i++)
    if(!strcmp(usb[i].mount, mount)) return 1;
  return 0;
}

static void
add_file(cJSON *arr, const pl_file_t *f) {
  cJSON *e = cJSON_CreateObject();
  cJSON_AddStringToObject(e, "name",  f->name);
  cJSON_AddStringToObject(e, "dir",   f->dir);
  cJSON_AddNumberToObject(e, "size",  (double)f->size);
  cJSON_AddNumberToObject(e, "mtime", (double)f->mtime);
  cJSON_AddBoolToObject  (e, "valid", f->valid);
  if(f->why) cJSON_AddStringToObject(e, "why", f->why);
  cJSON_AddItemToArray(arr, e);
}

/* The folder named "payloads" in the root of a drive, as the drive spells it.
   "" when there is none. */
static void
usb_payload_dir(const char *mount, char *out, size_t out_len) {
  out[0] = 0;
  int gate = ps5tm_drive_enter(mount);                    /* through the gate (drivegate.c, 21.11.2026) */
  if(gate == 0) return;
  DIR *d = opendir(mount);
  if(!d) { ps5tm_drive_leave(gate); return; }
  struct dirent *de;
  while((de = readdir(d)) != NULL) {
    if(strcasecmp(de->d_name, PL_DIR_NAME) != 0) continue;
    char path[PL_PATH_MAX];
    struct stat st;
    if(snprintf(path, sizeof(path), "%s/%s", mount, de->d_name) < (int)sizeof(path) &&
       lstat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
      snprintf(out, out_len, "%s", de->d_name);
      break;
    }
  }
  closedir(d);
  ps5tm_drive_leave(gate);
}

/* Creates the payload folder when it is not there. An existing folder is left
   exactly as it is — no mkdir, no chmod, no message. A name taken by something
   that is not a folder is reported and left alone too. Called when the app
   starts, and before a copy lands in it. */
void
ps5tm_payloads_init(void) {
  struct stat st;
  if(stat(PL_DIR, &st) == 0) {
    if(!S_ISDIR(st.st_mode)) {
      static int told = 0;
      if(!__atomic_exchange_n(&told, 1, __ATOMIC_RELAXED))
        PS5TM_WARN("payload_dir_blocked",
                   "%s ist kein Ordner, sondern eine Datei — die Seite „Payloads“ "
                   "findet deshalb keine eigenen Payloads. Die Datei umbenennen "
                   "oder löschen, dann legt die App den Ordner beim nächsten "
                   "Start an.", PL_DIR);
    }
    return;
  }
  if(errno != ENOENT) return;                 /* unreadable: not ours to guess at */

  mkdir(PS5TM_DATA_DIR, 0755);                /* the parent; a no-op when it exists */
  if(mkdir(PL_DIR, 0777) == 0) {
    chmod(PL_DIR, 0777);                      /* the umask must not narrow it: FTP writes here */
    PS5TM_INFO("payload_dir_created",
               "Ordner für eigene Payloads angelegt: %s", PL_DIR);
  } else if(errno != EEXIST) {
    PS5TM_WARN("payload_dir_failed",
               "Der Ordner %s ließ sich nicht anlegen (Fehler %d: %s).",
               PL_DIR, errno, strerror(errno));
  }
}

/* The JSON answer of GET /api/v1/payload-files, built from scratch. Caller
   frees. NULL: out of memory. g_scan_lock must be held (the file table below
   is shared). */
static char *
build_listing(void) {
  static pl_file_t files[PL_MAX_FILES];
  pl_usb_t usb[8];
  unsigned usb_n = usb_mounts(usb, 8);

  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "ok", 1);
  cJSON_AddStringToObject(root, "dir", PL_DIR);

  struct stat st;
  int exists = (stat(PL_DIR, &st) == 0 && S_ISDIR(st.st_mode));
  cJSON_AddBoolToObject(root, "dir_exists", exists);

  cJSON *internal = cJSON_AddArrayToObject(root, "internal");
  if(exists) {
    unsigned n = scan_dir(PL_DIR, "", files, PL_MAX_FILES);
    for(unsigned i = 0; i < n; i++) add_file(internal, &files[i]);
  }

  cJSON *drives = cJSON_AddArrayToObject(root, "usb");
  for(unsigned u = 0; u < usb_n; u++) {
    cJSON *dj = cJSON_CreateObject();
    cJSON_AddStringToObject(dj, "mount", usb[u].mount);
    cJSON_AddStringToObject(dj, "label", usb[u].label);
    cJSON *items = cJSON_AddArrayToObject(dj, "items");

    /* The root, and the folder "payloads" in it. */
    unsigned n = scan_dir(usb[u].mount, "", files, PL_MAX_FILES);
    for(unsigned i = 0; i < n; i++) add_file(items, &files[i]);

    char sub[PL_NAME_MAX];
    usb_payload_dir(usb[u].mount, sub, sizeof(sub));
    if(sub[0]) {
      char path[PL_PATH_MAX];
      if(snprintf(path, sizeof(path), "%s/%s", usb[u].mount, sub) < (int)sizeof(path)) {
        n = scan_dir(path, sub, files, PL_MAX_FILES);
        for(unsigned i = 0; i < n; i++) add_file(items, &files[i]);
      }
    }
    cJSON_AddItemToArray(drives, dj);
  }

  cJSON_AddNumberToObject(root, "usb_count", usb_n);
  char *txt = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  return txt;
}

/* the folder's change time and inode; ok 0 when it cannot be read */
static void
pl_dir_mark(int *ok, long long *sec, long long *nsec, unsigned long long *ino) {
  struct stat st;
  *ok = stat(PL_DIR, &st) == 0;
  *sec  = *ok ? (long long)st.st_mtim.tv_sec : 0;
  *nsec = *ok ? (long long)st.st_mtim.tv_nsec : 0;
  *ino  = *ok ? (unsigned long long)st.st_ino : 0;
}

char *
ps5tm_payload_list(void) {
  uint64_t now = ps5tm_mono_ms();
  int dok; long long dsec, dnsec; unsigned long long dino;
  pl_dir_mark(&dok, &dsec, &dnsec, &dino);

  pthread_mutex_lock(&g_cache_lock);
  if(g_cache_json && g_cache_ms && now - g_cache_ms < PL_CACHE_MS &&
     g_cache_dir.ok == dok && g_cache_dir.sec == dsec && g_cache_dir.nsec == dnsec && g_cache_dir.ino == dino) {
    char *copy = strdup(g_cache_json);
    pthread_mutex_unlock(&g_cache_lock);
    return copy;
  }
  /* the folder changed since the cached list: a scan running now may have started before the new file, so wait up to 2 s
     for it before falling back to the old answer */
  int changed = g_cache_json && !(g_cache_dir.ok == dok && g_cache_dir.sec == dsec && g_cache_dir.nsec == dnsec &&
                                  g_cache_dir.ino == dino);
  pthread_mutex_unlock(&g_cache_lock);

  int locked = pthread_mutex_trylock(&g_scan_lock) == 0;
  for(int i = 0; !locked && changed && i < 40; i++) {
    usleep(50 * 1000);
    locked = pthread_mutex_trylock(&g_scan_lock) == 0;
  }
  if(!locked) {
    /* A scan is running — or stuck on a drive that does not answer. The last
       answer, however old, beats a second thread behind the first. */
    pthread_mutex_lock(&g_cache_lock);
    char *copy = g_cache_json ? strdup(g_cache_json) : NULL;
    pthread_mutex_unlock(&g_cache_lock);
    return copy;
  }
  /* marked before the scan: a file that arrives during it changes the folder again, and the next list reads anew */
  pl_dir_mark(&dok, &dsec, &dnsec, &dino);
  char *txt = build_listing();
  pthread_mutex_unlock(&g_scan_lock);
  if(!txt) return NULL;

  pthread_mutex_lock(&g_cache_lock);
  free(g_cache_json);
  g_cache_json = strdup(txt);
  g_cache_ms   = ps5tm_mono_ms();
  g_cache_dir.ok = dok; g_cache_dir.sec = dsec; g_cache_dir.nsec = dnsec; g_cache_dir.ino = dino;
  pthread_mutex_unlock(&g_cache_lock);
  return txt;
}


/* ----------------------------------------------------------- resolution */

/* The full path a request names, after checking every part of it. 0 when it
   is fine; otherwise an HTTP status, with the reason in r. */
static int
resolve(const char *source, const char *mount, const char *dir, const char *name,
        char *path, size_t path_len, ps5tm_payload_result_t *r) {
  if(!name_ok(name))
    return fail(r, 400, "invalid_name",
                "Der Dateiname ist ungültig (erlaubt: ein Name auf .elf oder .bin, ohne Pfad).");
  if(!source || (strcmp(source, "internal") && strcmp(source, "usb")))
    return fail(r, 400, "invalid_source", "Ort fehlt oder ist unbekannt.");

  if(!strcmp(source, "internal")) {
    if(snprintf(path, path_len, "%s/%s", PL_DIR, name) >= (int)path_len)
      return fail(r, 400, "invalid_name", "Der Dateiname ist zu lang.");
    return 0;
  }

  if(!mount || !usb_known(mount))
    return fail(r, 404, "usb_not_found",
                "Dieser USB-Speicher ist nicht (mehr) angeschlossen.");
  if(!dir_ok(dir))
    return fail(r, 400, "invalid_dir",
                "Gesucht wird nur im Hauptverzeichnis und im Ordner „payloads“.");
  int n = dir[0] ? snprintf(path, path_len, "%s/%s/%s", mount, dir, name)
                 : snprintf(path, path_len, "%s/%s", mount, name);
  if(n >= (int)path_len)
    return fail(r, 400, "invalid_name", "Der Dateiname ist zu lang.");
  return 0;
}

static int open_payload_file(const char *path, int *status, uint64_t *size, ps5tm_payload_result_t *r);

/* Opens the file for reading and checks it is a payload. fd >= 0 and 0 on
   success; otherwise -1 and an HTTP status in *status.
   A file on a USB drive is opened through the drive gate (audit 26.11.2026): resolve() asked once whether the drive is being ejected, but an eject that
   began after that saw nobody on the drive until the file was open. Counted first and asked afterwards, either the eject waits for this open or the open is
   refused. Once the file is open the gate is left again: the open file itself holds an eject back (driveholders.c), for a copy of any length. */
static int
open_payload(const char *path, int *status, uint64_t *size, ps5tm_payload_result_t *r) {
  int gate = ps5tm_drive_enter(path);
  if(!gate) {
    *status = fail(r, 409, "drive_ejecting", "Das Laufwerk wird gerade ausgeworfen. Danach geht es wieder.");
    return -1;
  }
  int fd = open_payload_file(path, status, size, r);
  ps5tm_drive_leave(gate);
  return fd;
}

static int
open_payload_file(const char *path, int *status, uint64_t *size, ps5tm_payload_result_t *r) {
  struct stat st;
  if(lstat(path, &st) != 0) {
    *status = fail(r, 404, "file_not_found", "Die Datei gibt es nicht (mehr).");
    return -1;
  }
  if(!S_ISREG(st.st_mode)) {
    *status = fail(r, 400, "not_a_file", "Das ist keine gewöhnliche Datei.");
    return -1;
  }
  int fd = open(path, O_RDONLY | O_NOFOLLOW);
  if(fd < 0) {
    *status = fail(r, 400, "unreadable", "Die Datei lässt sich nicht öffnen.");
    return -1;
  }
  struct stat fst;
  if(fstat(fd, &fst) != 0 || !S_ISREG(fst.st_mode)) {
    close(fd);
    *status = fail(r, 400, "not_a_file", "Das ist keine gewöhnliche Datei.");
    return -1;
  }
  const char *why = check_header(fd, (uint64_t)fst.st_size);
  if(why) {
    close(fd);
    char msg[160];
    snprintf(msg, sizeof(msg), "Das ist kein startbares Payload: %s.", why);
    *status = fail(r, 400, "not_a_payload", msg);
    return -1;
  }
  *size = (uint64_t)fst.st_size;
  return fd;
}

/* Does the text needle (m bytes) occur in the n bytes at hay? (memmem is not in this system's C library, see pkgparse.c) */
static int
has_bytes(const char *hay, size_t n, const char *needle, size_t m) {
  if(m == 0 || n < m) return 0;
  for(size_t i = 0; i + m <= n; i++) {
    const char *p = memchr(hay + i, needle[0], n - m + 1 - i);
    if(!p) return 0;
    i = (size_t)(p - hay);
    if(!memcmp(p, needle, m)) return 1;
  }
  return 0;
}

/* 1 when the file is a stand-alone PS4Mount: it carries "PS4Mount 0." (the version text of every release) and not the name of
   this app (whose ELF holds PS4Mount too). Read with pread, the offset of fd stays where it is. */
static int
is_ps4mount(int fd, uint64_t size) {
  static const char mark[] = "PS4Mount 0.", app[] = "PS5 Cooling & System Center";
  enum { CH = 256 * 1024, KEEP = 64 };
  char *buf = malloc(CH + KEEP);
  if(!buf) return 0;
  int found = 0, ours = 0;
  size_t have = 0;                                  /* bytes kept from the chunk before, so a mark across the edge is found */
  for(uint64_t off = 0; off < size && !ours;) {
    ssize_t n = pread(fd, buf + have, CH, (off_t)off);
    if(n <= 0) break;
    size_t len = have + (size_t)n;
    if(!found && has_bytes(buf, len, mark, sizeof(mark) - 1)) found = 1;
    if(has_bytes(buf, len, app, sizeof(app) - 1)) ours = 1;
    have = len < KEEP ? len : KEEP;
    memmove(buf, buf + len - have, have);
    off += (uint64_t)n;
  }
  free(buf);
  return found && !ours;
}


/* ------------------------------------------------------------ the loader */

/* Waits for fd until events or the deadline; 1 ready, 0 timeout, -1 error. */
static int
wait_fd(int fd, short events, uint64_t deadline) {
  for(;;) {
    uint64_t now = ps5tm_mono_ms();
    if(now >= deadline) return 0;
    struct pollfd p = { fd, events, 0 };
    int r = poll(&p, 1, (int)(deadline - now));
    if(r > 0) return (p.revents & (events | POLLHUP)) ? 1 : -1;
    if(r == 0) return 0;
    if(errno != EINTR) return -1;
  }
}

/* One connection attempt to the loader. The socket, or -1 with errno = the cause (ECONNREFUSED also when the refusal comes
   later through SO_ERROR). */
static int
loader_connect_once(uint64_t deadline) {
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if(fd < 0) return -1;
  int fl = fcntl(fd, F_GETFL, 0);
  fcntl(fd, F_SETFL, fl | O_NONBLOCK);
#ifdef SO_NOSIGPIPE
  int one = 1;
  setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
  struct sockaddr_in sa;
  memset(&sa, 0, sizeof(sa));
  sa.sin_family      = AF_INET;
  sa.sin_port        = htons(PS5TM_LOADER_PORT);
  sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if(connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0 && errno != EINPROGRESS) {
    int e = errno;
    close(fd);
    errno = e;
    return -1;
  }
  int soerr = 0;
  socklen_t sl = sizeof(soerr);
  int w = wait_fd(fd, POLLOUT, deadline);
  if(getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl) != 0) soerr = errno ? errno : EIO;
  if(w != 1 || soerr != 0) {
    close(fd);
    errno = soerr ? soerr : ETIMEDOUT;
    return -1;
  }
  return fd;
}

/* The loader, retried while it refuses until the deadline. Sending elfldr itself replaces the running loader, and port
   9021 refuses connections until the new one has started (1-1.5 s): a payload profile sends its next entry 400 ms later,
   which then failed at once with "the loader does not answer". ps5-payload-manager 0.6.4 found the same (#154) and
   retries refusals for up to 5 s; any other error still fails at once (29.11.2026). */
static int
loader_connect(uint64_t deadline) {
  for(int attempt = 1;; attempt++) {
    int fd = loader_connect_once(deadline);
    if(fd >= 0) {
      if(attempt > 1) PS5TM_INFO("payload_loader_retry", "Der Payload-Lader nahm die Verbindung beim %d. Versuch an.", attempt);
      return fd;
    }
    if(errno != ECONNREFUSED) return -1;
    uint64_t resume = ps5tm_mono_ms() + 250;
    if(resume >= deadline) { errno = ECONNREFUSED; return -1; }
    while(ps5tm_mono_ms() < resume) usleep(25 * 1000);
  }
}

/* All of buf, or the deadline. 0 on success. */
static int
send_all(int fd, const char *buf, size_t len, uint64_t deadline) {
  size_t off = 0;
  while(off < len) {
    ssize_t w = send(fd, buf + off, len - off, 0);
    if(w > 0) { off += (size_t)w; continue; }
    if(w < 0 && (errno == EAGAIN || errno == EINTR) && wait_fd(fd, POLLOUT, deadline) == 1)
      continue;
    return -1;
  }
  return 0;
}

/* Injects an in-memory ELF blob directly to the local loader (127.0.0.1:9021).
   Returns 0 on success, -1 if the loader is unreachable, -2 on a send error. */
int
ps5tm_loader_inject_mem(const unsigned char *data, unsigned long len, const char **why)
{
  if(why) *why = NULL;
  uint64_t now = ps5tm_mono_ms();
  int sock = loader_connect(now + 3000);
  if(sock < 0) {
    if(why) *why = "Der Payload-Lader (Port 9021) antwortet nicht. Läuft elfldr?";
    return -1;
  }
  /* the 10 s to send count from the connection: a loader that took its time to come up (the retry above) leaves them whole (audit 30.11.2026) */
  int rc = send_all(sock, (const char *)data, (size_t)len, ps5tm_mono_ms() + 10000);
  shutdown(sock, SHUT_WR);
  close(sock);
  if(rc != 0) {
    if(why) *why = "Das Senden an den Payload-Lader ist abgebrochen.";
    return -2;
  }
  return 0;
}

/* A step of a payload profile waits for a start, copy or delete under way (up to 30 s) instead of failing with
   "busy", and may start the same file twice in a row (a profile like "a.elf, !1000, a.elf" means it). */
static int start_impl(const char *source, const char *mount, const char *dir, const char *name,
                      ps5tm_payload_result_t *r, int for_profile);

int
ps5tm_payload_start(const char *source, const char *mount, const char *dir,
                    const char *name, ps5tm_payload_result_t *r) {
  return start_impl(source, mount, dir, name, r, 0);
}

int
ps5tm_payload_start_step(const char *name, ps5tm_payload_result_t *r) {
  return start_impl("internal", "", "", name, r, 1);
}

static int
start_impl(const char *source, const char *mount, const char *dir, const char *name,
           ps5tm_payload_result_t *r, int for_profile) {
  memset(r, 0, sizeof(*r));
  char path[PL_PATH_MAX];
  int st = resolve(source, mount, dir, name, path, sizeof(path), r);
  if(st) return st;

  int locked = pthread_mutex_trylock(&g_op_lock) == 0;
  for(int i = 0; !locked && for_profile && i < 300; i++) {
    usleep(100 * 1000);
    locked = pthread_mutex_trylock(&g_op_lock) == 0;
  }
  if(!locked)
    return fail(r, 409, "busy",
                "Es läuft gerade ein anderer Start, ein Kopiervorgang oder ein Löschen.");

  uint64_t size = 0;
  int fd = open_payload(path, &st, &size, r);
  if(fd < 0) { pthread_mutex_unlock(&g_op_lock); return st; }

  /* never a second PS4Mount (15.10.2026): the app's own runs, or a stand-alone one already does */
  if(is_ps4mount(fd, size)) {
    char why[160] = "";
    int mine = ps4m_running();
    if(mine || ps4m_standalone_active(why, sizeof(why))) {
      close(fd);
      pthread_mutex_unlock(&g_op_lock);
      char shown[PL_NAME_MAX];
      PS5TM_WARN("payload_ps4mount_refused", "„%s“ ist PS4Mount, und PS4Mount läuft schon (%s): nicht gestartet.",
                 log_name(name, shown, sizeof(shown)), mine ? "in der App" : "eigenständig");
      return fail(r, 409, "ps4mount_running", mine
                  ? "Die App hat PS4Mount eingebaut, und es läuft gerade (Reiter „PS4 PKG von USB“). Ein zweites PS4Mount würde "
                    "dieselben Spiele noch einmal anmelden und einhängen; diese Datei wird deshalb nicht gestartet. Wer lieber "
                    "das eigenständige nutzt: dort zuerst ausschalten."
                  : "Das eigenständige PS4Mount läuft schon. Es wird nicht ein zweites Mal gestartet.");
    }
  }

  uint64_t now = ps5tm_mono_ms();
  if(!for_profile && g_last_start_ms && now - g_last_start_ms < PL_START_GAP_MS &&
     !strcmp(g_last_start_name, name)) {
    close(fd);
    pthread_mutex_unlock(&g_op_lock);
    return fail(r, 409, "just_started",
                "Dieses Payload wurde gerade eben schon gestartet.");
  }

  char *buf = malloc(PL_CHUNK);
  if(!buf) {
    close(fd);
    pthread_mutex_unlock(&g_op_lock);
    return fail(r, 503, "no_memory", "Zu wenig Speicher.");
  }

  int sock = loader_connect(now + PL_CONNECT_MS);
  /* the send time counts from the connection, as in ps5tm_loader_inject_mem: a loader that took its time to come up (the retry) leaves it whole
     (review 30.11.2026) */
  const uint64_t deadline = ps5tm_mono_ms() + PL_SEND_MS;
  if(sock < 0) {
    free(buf);
    close(fd);
    pthread_mutex_unlock(&g_op_lock);
    char shown[PL_NAME_MAX];
    PS5TM_WARN("payload_loader_down",
               "Der Payload-Lader auf Port %d antwortet nicht — „%s“ wurde nicht gestartet.",
               PS5TM_LOADER_PORT, log_name(name, shown, sizeof(shown)));
    return fail(r, 503, "loader_unavailable",
                "Der Payload-Lader (Port 9021) antwortet nicht. Läuft elfldr?");
  }

  uint64_t sent = 0;
  int bad = 0;
  for(;;) {
    ssize_t n = read(fd, buf, PL_CHUNK);
    if(n == 0) break;
    if(n < 0) { if(errno == EINTR) continue; bad = 1; break; }
    if(send_all(sock, buf, (size_t)n, deadline) != 0) { bad = 2; break; }
    sent += (uint64_t)n;
  }
  free(buf);
  close(fd);
  if(!bad && sent != size) bad = 3;             /* the file changed while it was read */
  if(bad) {
    close(sock);
    pthread_mutex_unlock(&g_op_lock);
    char shown[PL_NAME_MAX];
    PS5TM_WARN("payload_send_failed",
               "„%s“ ließ sich nicht an den Lader senden (Grund %d, %llu von %llu Bytes).",
               log_name(name, shown, sizeof(shown)), bad,
               (unsigned long long)sent, (unsigned long long)size);
    return fail(r, 503, "loader_failed",
                bad == 3 ? "Die Datei hat sich beim Senden verändert."
                         : "Das Senden an den Payload-Lader ist abgebrochen.");
  }

  /* The loader takes the end of the stream as the end of the file. Then it
     starts the program and answers with what the program prints; the first
     words are enough to show a person that it began. */
  shutdown(sock, SHUT_WR);
  unsigned char raw[1024];
  size_t got = 0;
  uint64_t reply_end = ps5tm_mono_ms() + PL_REPLY_MS;
  while(got < sizeof(raw)) {
    if(wait_fd(sock, POLLIN, reply_end) != 1) break;
    ssize_t n = recv(sock, raw + got, sizeof(raw) - got, 0);
    if(n <= 0) break;
    got += (size_t)n;
  }
  close(sock);
  sanitize(r->reply, sizeof(r->reply), raw, got);
  r->bytes = sent;

  g_last_start_ms = ps5tm_mono_ms();
  snprintf(g_last_start_name, sizeof(g_last_start_name), "%s", name);
  pthread_mutex_unlock(&g_op_lock);
  note_start(name);

  char shown[PL_NAME_MAX];
  PS5TM_INFO("payload_started",
             "Payload „%s“ an den Lader gesendet (%llu Bytes, von %s).",
             log_name(name, shown, sizeof(shown)), (unsigned long long)sent,
             strcmp(source, "usb") ? "intern" : "USB");
  return 200;
}


/* ------------------------------------------------------ copy and delete */

/* A USB file into the internal folder. A file of that name there stays unless `replace` is set (05.12.2026: a newer version of a
   payload takes the place of the old one, and the profiles that name it start the new one). The new file is written beside the
   old one and renamed over it, so the old one is whole until the new one is complete. */
int
ps5tm_payload_copy(const char *mount, const char *dir, const char *name, int replace,
                   ps5tm_payload_result_t *r) {
  memset(r, 0, sizeof(*r));
  char src[PL_PATH_MAX];
  int st = resolve("usb", mount, dir, name, src, sizeof(src), r);
  if(st) return st;

  if(pthread_mutex_trylock(&g_op_lock) != 0)
    return fail(r, 409, "busy",
                "Es läuft gerade ein anderer Start, ein Kopiervorgang oder ein Löschen.");

  uint64_t size = 0;
  int in = open_payload(src, &st, &size, r);
  if(in < 0) { pthread_mutex_unlock(&g_op_lock); return st; }

  ps5tm_payloads_init();                        /* the folder may have been deleted since the start */
  char dst[PL_PATH_MAX], tmp[PL_PATH_MAX];
  if(snprintf(dst, sizeof(dst), "%s/%s", PL_DIR, name) >= (int)sizeof(dst) ||
     snprintf(tmp, sizeof(tmp), "%s/.%s.part", PL_DIR, name) >= (int)sizeof(tmp)) {
    close(in);
    pthread_mutex_unlock(&g_op_lock);
    return fail(r, 400, "invalid_name", "Der Dateiname ist zu lang.");
  }

  struct stat est;
  int had = (lstat(dst, &est) == 0);
  if(had && !replace) {
    close(in);
    pthread_mutex_unlock(&g_op_lock);
    return fail(r, 409, "exists",
                "Im internen Speicher liegt schon eine Datei mit diesem Namen.");
  }
  if(had && !S_ISREG(est.st_mode)) {            /* a folder or a link of that name is never replaced */
    close(in);
    pthread_mutex_unlock(&g_op_lock);
    return fail(r, 400, "not_a_file",
                "Unter diesem Namen liegt im internen Speicher keine gewöhnliche Datei.");
  }

  struct statvfs sv;
  if(statvfs(PL_DIR, &sv) == 0) {
    uint64_t freeb = (uint64_t)sv.f_bavail * (sv.f_frsize ? sv.f_frsize : sv.f_bsize);
    if(freeb < size + PL_FREE_MARGIN) {
      close(in);
      pthread_mutex_unlock(&g_op_lock);
      return fail(r, 409, "no_space", "Im internen Speicher ist nicht genug Platz frei.");
    }
  }

  unlink(tmp);                                  /* a leftover of an earlier try */
  int out = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0755);
  if(out < 0) {
    close(in);
    pthread_mutex_unlock(&g_op_lock);
    return fail(r, 503, "write_failed", "Die Zieldatei ließ sich nicht anlegen.");
  }

  char *buf = malloc(PL_CHUNK);
  uint64_t deadline = ps5tm_mono_ms() + PL_COPY_MS;
  uint64_t copied = 0;
  int bad = (buf == NULL);
  while(!bad) {
    ssize_t n = read(in, buf, PL_CHUNK);
    if(n == 0) break;
    if(n < 0) { if(errno == EINTR) continue; bad = 1; break; }
    ssize_t off = 0;
    while(off < n) {
      ssize_t w = write(out, buf + off, (size_t)(n - off));
      if(w > 0) { off += w; continue; }
      if(w < 0 && errno == EINTR) continue;
      bad = 2;
      break;
    }
    copied += (uint64_t)n;
    if(!bad && ps5tm_mono_ms() > deadline) bad = 4;
  }
  free(buf);
  close(in);
  if(!bad && copied != size) bad = 3;           /* the stick lost it, or the file changed */
  if(!bad && fsync(out) != 0) bad = 2;
  if(close(out) != 0 && !bad) bad = 2;
  if(!bad && rename(tmp, dst) != 0) bad = 2;
  if(bad) {
    unlink(tmp);
    pthread_mutex_unlock(&g_op_lock);
    char shown[PL_NAME_MAX];
    PS5TM_WARN("payload_copy_failed",
               "„%s“ ließ sich nicht in den internen Speicher kopieren (Grund %d, %llu von %llu Bytes).",
               log_name(name, shown, sizeof(shown)), bad,
               (unsigned long long)copied, (unsigned long long)size);
    return fail(r, 503, "copy_failed",
                bad == 4 ? "Das Kopieren dauerte zu lange und wurde abgebrochen."
                         : "Das Kopieren ist fehlgeschlagen. Die Datei wurde nicht übernommen.");
  }

  r->bytes = copied;
  r->replaced = had;
  pthread_mutex_unlock(&g_op_lock);
  cache_drop();
  char shown[PL_NAME_MAX];
  if(had)
    PS5TM_INFO("payload_replaced",
               "Payload „%s“ im internen Speicher durch die Fassung vom USB-Speicher ersetzt (%llu Bytes, vorher %llu).",
               log_name(name, shown, sizeof(shown)), (unsigned long long)copied, (unsigned long long)est.st_size);
  else
    PS5TM_INFO("payload_copied",
               "Payload „%s“ in den internen Speicher kopiert (%llu Bytes).",
               log_name(name, shown, sizeof(shown)), (unsigned long long)copied);
  return 200;
}

int
ps5tm_payload_delete(const char *name, ps5tm_payload_result_t *r) {
  memset(r, 0, sizeof(*r));
  char path[PL_PATH_MAX];
  int st = resolve("internal", NULL, NULL, name, path, sizeof(path), r);
  if(st) return st;

  if(pthread_mutex_trylock(&g_op_lock) != 0)
    return fail(r, 409, "busy",
                "Es läuft gerade ein anderer Start, ein Kopiervorgang oder ein Löschen.");

  struct stat sb;
  if(lstat(path, &sb) != 0) {
    pthread_mutex_unlock(&g_op_lock);
    return fail(r, 404, "file_not_found", "Die Datei gibt es nicht (mehr).");
  }
  if(!S_ISREG(sb.st_mode)) {
    pthread_mutex_unlock(&g_op_lock);
    return fail(r, 400, "not_a_file", "Das ist keine gewöhnliche Datei.");
  }
  if(unlink(path) != 0) {
    pthread_mutex_unlock(&g_op_lock);
    return fail(r, 503, "delete_failed", "Die Datei ließ sich nicht löschen.");
  }
  pthread_mutex_unlock(&g_op_lock);
  cache_drop();
  char shown[PL_NAME_MAX];
  PS5TM_INFO("payload_deleted", "Payload „%s“ aus dem internen Speicher gelöscht.",
             log_name(name, shown, sizeof(shown)));
  return 200;
}
