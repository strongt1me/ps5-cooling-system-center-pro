/* PS5 Cooling & System Center - Pro - older copies of the app that the console starts on its own (20.12.2026).
 *
 * Wish of a user in the forum: after the self-update (selfupdate.c) the console still starts the OLD app after the next jailbreak, from the
 * folder of its autoloader. The BD-JB/Poops autoloader reads /mnt/usb?/ps5_autoloader, then /data/ps5_autoloader (one file name per line in
 * autoload.txt, "!<ms>" a pause). Others keep the app in itsPLK's Payload Manager, installed from the app's own source (payload-manager.json of
 * every release). This file finds such copies and replaces them on request:
 *  - a folder copy is an ELF that carries the version mark of the app (main.c, "PS5CC-VERSION:<v>:"), whatever its name. The new file is written
 *    beside it and checked first; then autoload.txt is changed (only when the old version is in the file name, and then only the lines that name
 *    the file), then the old file goes. Every step that touches a removable drive goes through the drive gate (drivegate.c), a short stretch at a
 *    time, so an eject never waits long and never cuts a write.
 *  - the Payload Manager's copy is updated by the Payload Manager itself through its interface (127.0.0.1:8084, since 0.6.5): it downloads the
 *    file from the source and checks it. Its own folders are never read or written: its author asks for that in PAYLOAD_API.md.
 *  - a copy added there by hand ("local": uploaded or taken from a stick) has no source, so that interface refuses it. Since 21.12.2026 (wish of
 *    the user) the app then does what a person would do on the Payload Manager's own page, with the requests of that page (read in its source,
 *    0.6.6): enter the app's source, install the app from it in the place of the old copy. The Payload Manager puts the new copy on the same
 *    place of its autoloader and only then deletes the old one. These requests are not part of its promised interface and may change: every
 *    answer is checked, the result is read back, and anything unexpected ends with a message. Only while its interface is switched on.
 * Nothing else in these folders is touched: not the loader, not another payload, not another line of autoload.txt. A run that was cut off
 * (the app ended, the console went to rest mode) finishes on the next try: a new file already in place is used, this file's own leftovers
 * go (an unfinished ".ps5cc-*.part", a "<name>.ps5cc-old" that stepped aside; that one comes back when its file is missing). */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#include "lhttp.h"
#include "ps5tm.h"
#include "selfcopies.h"
#include "selfupdate.h"
#include "sha256.h"
#include "third_party/cJSON.h"

#define SC_CHUNK    (1 << 20)            /* one stretch inside the drive gate */
#define SC_OVERLAP  64                   /* the mark may lie across two stretches */
#define SC_ELF_MIN  (256ll << 10)
#define SC_ELF_MAX  (96ll << 20)
#define SC_TXT_MAX  (64 << 10)
#define SC_NAMES    64                   /* files looked at in one folder */
#define SC_PM_PORT  8084
#define SC_PM_ID    "ps5-cooling-system-center-pro"   /* the Payload Manager's id of "PS5 Cooling & System Center - Pro" (slug of the name) */
#define SC_PM_REPO  "repo/" SC_PM_ID "@"               /* a copy installed from a source */
#define SC_PM_FILE  "PS5_Cooling_System_Center_v"      /* a copy added by hand is known by the file name of the releases alone: its folder is not read */
#define SC_PM_URL   "https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json"
#define SC_PART     ".ps5cc-"            /* the start of this file's unfinished files in a folder */
#define SC_ASIDE    ".ps5cc-old"         /* the end of a file that stepped aside for its replacement */
#define SC_PART_AGE 600                  /* seconds: an unfinished file younger than this may still be written */

static const char k_mark[] = "PS5CC-VERSION:";

#ifdef PS5TM_SC_TEST_ROOT
/* the test build for the console: only its own test folder, never a real autoloader */
static const char *const k_roots[] = { PS5TM_SC_TEST_ROOT };
#else
static const char *const k_roots[] = {
  "/mnt/usb0/ps5_autoloader", "/mnt/usb1/ps5_autoloader", "/mnt/usb2/ps5_autoloader", "/mnt/usb3/ps5_autoloader",
  "/mnt/usb4/ps5_autoloader", "/mnt/usb5/ps5_autoloader", "/mnt/usb6/ps5_autoloader", "/mnt/usb7/ps5_autoloader",
  "/data/ps5_autoloader",
};
#endif
static const char *const *g_roots = k_roots;
static int g_nroots = (int)(sizeof k_roots / sizeof k_roots[0]);
static int g_writing;                    /* replacements running (atomic): a search leaves their unfinished files alone */

void
ps5tm_sc_set_roots(const char *const *roots, int n) {
  g_roots = roots;
  g_nroots = n;
}

/* ------------------------------------------------------------------ small helpers */

static int
ver_ok(const char *v) {
  int dots = 0, dig = 0;
  if(!*v) return 0;
  for(; *v; v++) {
    if(*v >= '0' && *v <= '9') dig = 1;
    else if(*v == '.' && dig) { dots++; dig = 0; }
    else return 0;
  }
  return dig && dots >= 1 && dots <= 3;
}

static int
ends_with(const char *s, const char *tail) {
  size_t n = strlen(s), t = strlen(tail);
  return n > t && !strcasecmp(s + n - t, tail);
}

/* A stick (exFAT, FAT32) does not tell capitals from small letters: the autoloader finds "App.elf" for a line "app.elf" there. */
static int
nocase_dir(const char *dir) {
  return !strncmp(dir, "/mnt/usb", 8);
}

static void
place_of(const char *dir, char *out, size_t n) {
  if(!strncmp(dir, "/mnt/usb", 8) && dir[8] >= '0' && dir[8] <= '7') snprintf(out, n, "USB-Stick usb%c", dir[8]);
  else if(!strcmp(dir, "/data/ps5_autoloader")) snprintf(out, n, "Daten der Konsole");
  else snprintf(out, n, "Testordner");
}

/* The first "PS5CC-VERSION:<v>:" in buf. */
int
ps5tm_sc_mark_version(const unsigned char *buf, size_t n, char *ver, size_t vn) {
  const size_t ml = sizeof k_mark - 1;
  const unsigned char *p = buf, *end = buf + n;
  while(p + ml < end && (p = memchr(p, 'P', (size_t)(end - p - ml))) != NULL) {
    if(!memcmp(p, k_mark, ml)) {
      const unsigned char *q = p + ml;
      char v[24];
      size_t k = 0;
      while(q < end && k < sizeof v - 1 && ((*q >= '0' && *q <= '9') || *q == '.')) v[k++] = (char)*q++;
      v[k] = 0;
      if(q < end && *q == ':' && ver_ok(v)) { snprintf(ver, vn, "%s", v); return 0; }
    }
    p++;
  }
  return -1;
}

/* The old version in the file name ("PS5_Cooling_System_Center_v2.15.2.elf", "cooling-2.15.2.elf") becomes the new one; a version that only
   begins or ends there ("12.15.2", "2.15.21") is not it. */
int
ps5tm_sc_new_name(const char *name, const char *old_ver, const char *new_ver, char *out, size_t n) {
  const size_t ol = strlen(old_ver);
  if(ol) {
    for(const char *p = strstr(name, old_ver); p; p = strstr(p + 1, old_ver)) {
      const char before = p == name ? 0 : p[-1], after = p[ol];
      if(before && ((before >= '0' && before <= '9') || before == '.')) continue;
      if((after >= '0' && after <= '9') || (after == '.' && p[ol + 1] >= '0' && p[ol + 1] <= '9')) continue;
      int w = snprintf(out, n, "%.*s%s%s", (int)(p - name), name, new_ver, p + ol);
      return w > 0 && (size_t)w < n ? 1 : -1;
    }
  }
  int w = snprintf(out, n, "%s", name);
  return w >= 0 && (size_t)w < n ? 0 : -1;
}

/* One line of autoload.txt: [a, b) is its text without the space around it and without the CR; the first line without a UTF-8 BOM. */
static void
line_text(const char *t, size_t i, size_t e, int first, size_t *a, size_t *b) {
  size_t x = i, y = e;
  if(first && y - x >= 3 && !memcmp(t + x, "\xEF\xBB\xBF", 3)) x += 3;
  while(x < y && (t[x] == ' ' || t[x] == '\t')) x++;
  while(y > x && (t[y - 1] == ' ' || t[y - 1] == '\t' || t[y - 1] == '\r')) y--;
  *a = x;
  *b = y;
}

static int
same_name(const char *t, size_t len, const char *name, size_t nl, int nocase) {
  return len == nl && (nocase ? !strncasecmp(t, name, nl) : !memcmp(t, name, nl));
}

int
ps5tm_sc_autoload_line(const char *t, size_t n, const char *name, int nocase) {
  const size_t nl = strlen(name);
  int line = 0;
  for(size_t i = 0; t && i < n; ) {
    size_t e = i;
    while(e < n && t[e] != '\n') e++;
    line++;
    size_t a, b;
    line_text(t, i, e, line == 1, &a, &b);
    if(same_name(t + a, b - a, name, nl, nocase)) return line;
    i = e + 1;
  }
  return 0;
}

int
ps5tm_sc_autoload_rewrite(const char *t, size_t n, const char *old_name, const char *new_name, int nocase, char **out, size_t *on) {
  const size_t ol = strlen(old_name), nl = strlen(new_name);
  size_t lines = 1;
  for(size_t i = 0; i < n; i++) lines += t[i] == '\n';
  char *o = malloc(n + lines * (nl > ol ? nl - ol : 0) + 1);
  if(!o) return -1;
  size_t w = 0;
  int changed = 0, line = 0;
  for(size_t i = 0; i < n; ) {
    size_t e = i;
    while(e < n && t[e] != '\n') e++;
    line++;
    size_t a, b;
    line_text(t, i, e, line == 1, &a, &b);
    if(same_name(t + a, b - a, old_name, ol, nocase)) {
      memcpy(o + w, t + i, a - i); w += a - i;            /* BOM and space before it */
      memcpy(o + w, new_name, nl); w += nl;
      memcpy(o + w, t + b, e - b); w += e - b;            /* space and CR after it */
      changed++;
    } else {
      memcpy(o + w, t + i, e - i);
      w += e - i;
    }
    if(e < n) o[w++] = '\n';
    i = e + 1;
  }
  o[w] = 0;
  *out = o;
  *on = w;
  return changed;
}

/* ------------------------------------------------------------------ reading a folder through the drive gate */

static int
gated_stat(const char *p, struct stat *st) {
  const int g = ps5tm_drive_enter(p);
  if(g == 0) return -2;
  const int r = stat(p, st);
  ps5tm_drive_leave(g);
  return r;
}

static int
gated_unlink(const char *p) {
  const int g = ps5tm_drive_enter(p);
  if(g == 0) return -2;
  const int r = unlink(p);
  ps5tm_drive_leave(g);
  return r;
}

/* A small file (autoload.txt) read whole; the caller is inside the gate. 0 read (*out, *n), 1 there is none, -1 it could not be read whole
   (or is too big): then nothing may be written back, or the lines of the other payloads would be lost. */
static int
read_small(const char *p, char **out, size_t *n) {
  *out = NULL;
  *n = 0;
  int fd = open(p, O_RDONLY);
  if(fd < 0) return errno == ENOENT ? 1 : -1;
  struct stat st;
  char *b = NULL;
  int rc = -1;
  if(fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size <= SC_TXT_MAX && (b = malloc((size_t)st.st_size + 1))) {
    size_t got = 0;
    while(got < (size_t)st.st_size) {
      ssize_t r = read(fd, b + got, (size_t)st.st_size - got);
      if(r < 0 && errno == EINTR) continue;
      if(r <= 0) break;
      got += (size_t)r;
    }
    if(got == (size_t)st.st_size) { b[got] = 0; *out = b; *n = got; b = NULL; rc = 0; }
  }
  free(b);
  close(fd);
  return rc;
}

/* The version mark of an ELF, read a stretch at a time. 0 found, -1 none (or no ELF), -2 the drive is being ejected, -3 the file could
   not be read (or there was no memory): that is not "no copy of the app", and it is not remembered as one (review 22.12.2026). */
static int
file_mark(const char *path, int64_t size, char *ver, size_t vn) {
  unsigned char *buf = malloc(SC_CHUNK + SC_OVERLAP);
  if(!buf) return -3;
  int64_t off = 0;
  size_t keep = 0;
  int rc = -1;
  while(off < size) {
    const int g = ps5tm_drive_enter(path);
    if(g == 0) { rc = -2; break; }
    int fd = open(path, O_RDONLY);
    ssize_t r = fd >= 0 ? pread(fd, buf + keep, SC_CHUNK, off) : -1;
    const int e = fd < 0 || r < 0 ? errno : 0;
    if(fd >= 0) close(fd);
    ps5tm_drive_leave(g);
    if(r < 0) {
      static int64_t said_s;                                         /* a stick that cannot be read is asked at every search: said now and then */
      const int64_t now = (int64_t)time(NULL);
      if(!__atomic_load_n(&said_s, __ATOMIC_RELAXED) || now - __atomic_load_n(&said_s, __ATOMIC_RELAXED) > 600) {
        __atomic_store_n(&said_s, now, __ATOMIC_RELAXED);
        PS5TM_WARN("copies_unreadable", "Ältere Kopien: %s ließ sich nicht lesen (%s). Ob es eine Kopie der App ist, bleibt offen.", path, strerror(e ? e : EIO));
      }
      rc = -3;
      break;
    }
    if(r == 0) break;
    if(off == 0 && (r < 4 || memcmp(buf, "\x7f" "ELF", 4))) break;
    const size_t have = keep + (size_t)r;
    if(ps5tm_sc_mark_version(buf, have, ver, vn) == 0) { rc = 0; break; }
    keep = have < SC_OVERLAP ? have : SC_OVERLAP;
    memmove(buf, buf + have - keep, keep);
    off += r;
  }
  free(buf);
  return rc;
}

/* What was read once is not read again while the file stays the same (an ELF of 27 MB on a stick). */
static pthread_mutex_t g_cache_mu = PTHREAD_MUTEX_INITIALIZER;
static struct { char path[320]; int64_t size, mtime; char ver[24]; int ok; } g_cache[32];
static unsigned g_cache_next;

static int
cached_mark(const char *path, int64_t size, int64_t mtime, char *ver, size_t vn) {
  pthread_mutex_lock(&g_cache_mu);
  for(int i = 0; i < 32; i++)
    if(g_cache[i].path[0] && !strcmp(g_cache[i].path, path) && g_cache[i].size == size && g_cache[i].mtime == mtime) {
      const int ok = g_cache[i].ok;
      snprintf(ver, vn, "%s", g_cache[i].ver);
      pthread_mutex_unlock(&g_cache_mu);
      return ok ? 0 : -1;
    }
  pthread_mutex_unlock(&g_cache_mu);
  char v[24] = "";
  const int rc = file_mark(path, size, v, sizeof v);
  if(rc == -2) return -2;                                        /* not known: asked again next time */
  if(rc == -3) return -1;                                        /* not read: no copy for this search, and asked again at the next one */
  pthread_mutex_lock(&g_cache_mu);
  const unsigned i = g_cache_next++ % 32;
  snprintf(g_cache[i].path, sizeof g_cache[i].path, "%s", path);
  g_cache[i].size = size;
  g_cache[i].mtime = mtime;
  snprintf(g_cache[i].ver, sizeof g_cache[i].ver, "%s", v);
  g_cache[i].ok = rc == 0;
  pthread_mutex_unlock(&g_cache_mu);
  snprintf(ver, vn, "%s", v);
  return rc;
}

int
ps5tm_sc_is_version(const char *path, const char *ver) {
  struct stat st;
  char v[24] = "";
  if(path[0] != '/' || gated_stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < SC_ELF_MIN || st.st_size > SC_ELF_MAX) return 0;
  return cached_mark(path, (int64_t)st.st_size, (int64_t)st.st_mtime, v, sizeof v) == 0 && !strcmp(v, ver);
}

static int
scan_folder(const char *dir, const char *target, ps5tm_sc_copy_t *out, int max) {
  char (*names)[128] = malloc(SC_NAMES * sizeof *names);
  if(!names) return 0;
  int nn = 0;
  char *txt = NULL;
  size_t tn = 0;
  const int g = ps5tm_drive_enter(dir);
  if(g == 0) { free(names); return 0; }
  DIR *d = opendir(dir);
  if(!d && errno != ENOENT && errno != ENOTDIR)                      /* there, and not to be looked into: its copies are not found, and that is said */
    PS5TM_WARN("copies_folder", "Ältere Kopien: Der Ordner %s ließ sich nicht öffnen (%s).", dir, strerror(errno));
  if(d) {
    struct dirent *e;
    while((e = readdir(d)) != NULL) {
      const char *nm = e->d_name;
      if(!strncmp(nm, SC_PART, sizeof SC_PART - 1) && ends_with(nm, ".part")) {
        char p[512];
        snprintf(p, sizeof p, "%s/%s", dir, nm);                     /* left by a replacement that was cut off: only this file's own */
        struct stat ps;
        if(!__atomic_load_n(&g_writing, __ATOMIC_SEQ_CST) && lstat(p, &ps) == 0 && S_ISREG(ps.st_mode) &&
           (int64_t)time(NULL) - (int64_t)ps.st_mtime >= SC_PART_AGE)
          unlink(p);
        continue;
      }
      if(ends_with(nm, SC_ASIDE) && strlen(nm) > sizeof SC_ASIDE - 1) {
        /* stepped aside for its replacement: the replacement is in place (it goes), or not (it comes back) */
        char p[512], base[512];
        snprintf(p, sizeof p, "%s/%s", dir, nm);
        snprintf(base, sizeof base, "%s/%.*s", dir, (int)(strlen(nm) - (sizeof SC_ASIDE - 1)), nm);
        struct stat bs;
        if(!__atomic_load_n(&g_writing, __ATOMIC_SEQ_CST)) {
          if(lstat(base, &bs) == 0) unlink(p);
          else if(errno == ENOENT) (void)rename(p, base);
        }
        continue;
      }
      if(nm[0] == '.' || strlen(nm) >= sizeof names[0] || !(ends_with(nm, ".elf") || ends_with(nm, ".bin")) || nn >= SC_NAMES) continue;
      memcpy(names[nn++], nm, strlen(nm) + 1);
    }
    closedir(d);
    char p[256];
    snprintf(p, sizeof p, "%s/autoload.txt", dir);
    (void)read_small(p, &txt, &tn);                                 /* only to show the line: unreadable is "not named" here */
  }
  ps5tm_drive_leave(g);
  int n = 0;
  for(int i = 0; i < nn && n < max; i++) {
    char path[320];
    snprintf(path, sizeof path, "%s/%s", dir, names[i]);
    struct stat st;
    if(gated_stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < SC_ELF_MIN || st.st_size > SC_ELF_MAX) continue;
    char ver[24];
    if(cached_mark(path, (int64_t)st.st_size, (int64_t)st.st_mtime, ver, sizeof ver) != 0) continue;
    if(!ps5tm_selfupdate_newer(target, ver)) continue;              /* only an older one */
    ps5tm_sc_copy_t *c = &out[n];
    memset(c, 0, sizeof *c);
    c->kind = PS5TM_SC_AUTOLOADER;
    snprintf(c->id, sizeof c->id, "%s", path);
    place_of(dir, c->place, sizeof c->place);
    snprintf(c->dir, sizeof c->dir, "%s", dir);
    snprintf(c->name, sizeof c->name, "%s", names[i]);
    snprintf(c->version, sizeof c->version, "%s", ver);
    c->line = ps5tm_sc_autoload_line(txt, tn, names[i], nocase_dir(dir));
    int r = ps5tm_sc_new_name(names[i], ver, target, c->new_name, sizeof c->new_name);
    if(r < 0) continue;
    c->rename = r == 1 && strcmp(c->new_name, c->name) != 0;
    c->size = (int64_t)st.st_size;
    c->mtime = (int64_t)st.st_mtime;
    n++;
  }
  free(txt);
  free(names);
  return n;
}

/* ------------------------------------------------------------------ the Payload Manager */

static int
slot_ok(const char *s) {
  if((strncmp(s, "repo/", 5) && strncmp(s, "local/", 6)) || strlen(s) >= 128) return 0;
  for(const char *p = s; *p; p++)
    if(!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' || *p == '_' || *p == '.' || *p == '/' || *p == '@')) return 0;
  return 1;
}

static const char *
jstr(const cJSON *o, const char *k) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
  return cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
}

static void
strip_v(const char *in, char *out, size_t n) {
  snprintf(out, n, "%s", in[0] == 'v' || in[0] == 'V' ? in + 1 : in);
}

static cJSON *
pm_status(int refresh, int timeout_ms, int *http) {
  unsigned char *body = NULL;
  size_t bl = 0;
  *http = ps5tm_lhttp(SC_PM_PORT, "GET", refresh ? "/api/v1/status?id=" SC_PM_ID "&refresh=1" : "/api/v1/status?id=" SC_PM_ID, NULL, NULL, 0,
                      timeout_ms, &body, &bl);
  cJSON *j = *http == 200 && body ? cJSON_Parse((const char *)body) : NULL;
  free(body);
  return j;
}

/* The version in the name of a release file ("PS5_Cooling_System_Center_v2.10.0.elf", also "... (1).elf" of a second download). */
int
ps5tm_sc_pm_file_version(const char *name, char *ver, size_t vn) {
  const size_t pl = sizeof SC_PM_FILE - 1;
  char v[24];
  size_t k = 0;
  if(strncasecmp(name, SC_PM_FILE, pl) || !ends_with(name, ".elf")) return -1;
  const char *p = name + pl;
  while(k < sizeof v - 1 && ((*p >= '0' && *p <= '9') || (*p == '.' && p[1] >= '0' && p[1] <= '9'))) v[k++] = *p++;
  v[k] = 0;
  if((*p != '.' && *p != ' ' && *p != '(') || !ver_ok(v)) return -1;
  snprintf(ver, vn, "%s", v);
  return 0;
}

static cJSON *
pm_get(const char *path) {
  unsigned char *body = NULL;
  size_t bl = 0;
  const int http = ps5tm_lhttp(SC_PM_PORT, "GET", path, NULL, NULL, 0, 8000, &body, &bl);
  cJSON *j = http == 200 && body ? cJSON_Parse((const char *)body) : NULL;
  free(body);
  return j;
}

static cJSON *
pm_post(const char *path, int timeout_ms, int *http) {
  unsigned char *body = NULL;
  size_t bl = 0;
  *http = ps5tm_lhttp_h(SC_PM_PORT, "POST", path, NULL, "X-PLDMGR-Request: 1\r\n", NULL, 0, timeout_ms, &body, &bl);
  cJSON *j = body ? cJSON_Parse((const char *)body) : NULL;
  free(body);
  return j;
}

/* The place (from 1, pauses count) of the first entry of the Payload Manager's autoloader that begins with slot (whole: is slot); 0 none. */
static int
pm_place(const char *list, const char *slot, int whole) {
  const size_t n = strlen(slot);
  int at = 1;
  for(const char *p = list; *p; at++) {
    const size_t l = strcspn(p, ",");
    if((whole ? l == n : l >= n) && !strncmp(p, slot, n)) return at;
    p += l;
    if(*p) p++;
  }
  return 0;
}

/* The Payload Manager's autoloader list; NULL when it did not say. */
static cJSON *
pm_config(const char **list) {
  cJSON *j = pm_get("/get_config");
  const cJSON *l = cJSON_GetObjectItemCaseSensitive(j, "AUTOLOAD_LIST");
  if(!cJSON_IsString(l)) { cJSON_Delete(j); return NULL; }
  *list = l->valuestring;
  return j;
}

static int
pm_has_slot(const cJSON *payloads, const char *slot) {
  const cJSON *s;
  cJSON_ArrayForEach(s, cJSON_GetObjectItemCaseSensitive(payloads, "items"))
    if(!strcmp(jstr(s, "slot"), slot)) return 1;
  return 0;
}

/* The copies of the app added by hand. */
static int
pm_scan_local(const char *target, ps5tm_sc_copy_t *out, int max) {
  cJSON *j = max > 0 ? pm_get("/list_payloads") : NULL;
  cJSON *cfg = NULL;
  const char *list = NULL;
  int n = 0;
  const cJSON *s;
  cJSON_ArrayForEach(s, cJSON_GetObjectItemCaseSensitive(j, "items")) {
    if(n >= max) break;
    const char *slot = jstr(s, "slot"), *name = jstr(s, "filename");
    char ver[24];
    if(strcmp(jstr(s, "kind"), "local") || strncmp(slot, "local/", 6) || !slot_ok(slot)) continue;
    if(ps5tm_sc_pm_file_version(name, ver, sizeof ver) != 0 || !ps5tm_selfupdate_newer(target, ver)) continue;
    if(!cfg && !(cfg = pm_config(&list))) break;       /* an unknown Payload Manager: nothing is offered */
    ps5tm_sc_copy_t *c = &out[n++];
    memset(c, 0, sizeof *c);
    c->kind = PS5TM_SC_PLDMGR;
    snprintf(c->id, sizeof c->id, "pldmgr:%s", slot);
    snprintf(c->place, sizeof c->place, "Payload Manager");
    snprintf(c->slot, sizeof c->slot, "%s", slot);
    snprintf(c->name, sizeof c->name, "%s", name);
    snprintf(c->version, sizeof c->version, "%s", ver);
    c->line = pm_place(list, slot, 1);
  }
  cJSON_Delete(cfg);
  cJSON_Delete(j);
  return n;
}

int
ps5tm_sc_pm_local(const ps5tm_sc_copy_t *c) {
  return c->kind == PS5TM_SC_PLDMGR && !strncmp(c->slot, "local/", 6);
}

static int
pm_scan(const char *target, ps5tm_sc_copy_t *out, int max) {
  int http;
  cJSON *j = pm_status(0, 4000, &http);
  if(!j) return 0;
  int n = 0;
  const cJSON *s;
  cJSON_ArrayForEach(s, cJSON_GetObjectItemCaseSensitive(j, "slots")) {
    if(n >= max) break;
    const char *slot = jstr(s, "slot"), *reason = jstr(s, "reason");
    char ver[24];
    strip_v(jstr(s, "installed_version"), ver, sizeof ver);
    if(strcmp(jstr(s, "kind"), "repo") || !slot_ok(slot) || !ver_ok(ver) || !ps5tm_selfupdate_newer(target, ver)) continue;
    if(strncmp(slot, SC_PM_REPO, sizeof SC_PM_REPO - 1)) continue;   /* the app's own source, even if ?id= were not heeded */
    if(!strcmp(reason, "source_removed") || !strcmp(reason, "not_in_catalog") || !strcmp(reason, "internal_error")) continue;
    ps5tm_sc_copy_t *c = &out[n++];
    memset(c, 0, sizeof *c);
    c->kind = PS5TM_SC_PLDMGR;
    snprintf(c->id, sizeof c->id, "pldmgr:%s", slot);
    snprintf(c->place, sizeof c->place, "Payload Manager");
    snprintf(c->slot, sizeof c->slot, "%s", slot);
    snprintf(c->version, sizeof c->version, "%s", ver);
  }
  cJSON_Delete(j);
  return n + pm_scan_local(target, out + n, max - n);
}

static void
pm_enc(const char *in, char *out, size_t n) {
  static const char hx[] = "0123456789ABCDEF";
  size_t o = 0;
  for(; *in && o + 4 < n; in++) {
    const unsigned char ch = (unsigned char)*in;
    if((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.') out[o++] = (char)ch;
    else { out[o++] = '%'; out[o++] = hx[ch >> 4]; out[o++] = hx[ch & 15]; }
  }
  out[o] = 0;
}

/* The app's source is in the Payload Manager's list, or is entered now (it loads and checks the list for that). */
static int
pm_source(char *why, size_t wn) {
  cJSON *j = pm_get("/sources_list");
  const cJSON *l = cJSON_GetObjectItemCaseSensitive(j, "sources"), *s;
  int have = 0;
  const int known = cJSON_IsArray(l);
  cJSON_ArrayForEach(s, l) have |= !strcmp(jstr(s, "url"), SC_PM_URL);
  cJSON_Delete(j);
  if(!known) { snprintf(why, wn, "Der Payload Manager nennt seine Quellen nicht; bitte dort von Hand ersetzen."); return -1; }
  if(have) return 0;
  char url[400], path[440];
  int http;
  pm_enc(SC_PM_URL, url, sizeof url);
  snprintf(path, sizeof path, "/sources_add?url=%s", url);
  j = pm_post(path, 120000, &http);
  const int ok = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j, "ok"));
  if(!ok) {
    PS5TM_WARN("copies_pm_source", "Payload Manager, Quelle eintragen: HTTP %d, %.120s", http, jstr(j, "message"));
    snprintf(why, wn, "Der Payload Manager nahm die Quelle der App nicht an; bitte dort von Hand ersetzen.");
  }
  cJSON_Delete(j);
  return ok ? 0 : -1;
}

static int pm_update_repo(const ps5tm_sc_copy_t *c, const char *new_ver, char *why, size_t wn);

/* A copy added by hand: the app's source, then the app from it in the place of this copy. Until the Payload Manager has the new file checked
   and stored, the old copy stays as it was. */
static int
pm_replace_local(const ps5tm_sc_copy_t *c, const char *new_ver, char *why, size_t wn) {
  int http;
  cJSON *j = pm_status(0, 8000, &http);                /* its interface switched off: the person wants no other program in there */
  cJSON_Delete(j);
  if(!j) {
    snprintf(why, wn, http > 0 ? "Die Schnittstelle des Payload Managers ist in seinen Einstellungen ausgeschaltet." : "Der Payload Manager antwortet nicht.");
    return -1;
  }
  const char *list = NULL;
  cJSON *cfg = pm_config(&list);
  if(!cfg) { snprintf(why, wn, "Der Payload Manager nennt seinen Autoloader nicht; bitte dort von Hand ersetzen."); return -1; }
  const int place = pm_place(list, c->slot, 1), twice = place && pm_place(list, SC_PM_REPO, 0);
  cJSON_Delete(cfg);
  if(twice) { snprintf(why, wn, "Im Autoloader des Payload Managers stehen zwei Kopien der App; bitte dort eine entfernen."); return -1; }
  if(pm_source(why, wn) != 0) return -1;

  char url[400], slot[400], path[960];
  pm_enc(SC_PM_URL, url, sizeof url);
  pm_enc(c->slot, slot, sizeof slot);
  snprintf(path, sizeof path, "/repository_install?id=" SC_PM_ID "&source_url=%s&mode=replace&replace_slot=%s", url, slot);
  j = pm_post(path, 300000, &http);
  if(!cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j, "ok"))) {
    if(http == LHTTP_NO_ANSWER) snprintf(why, wn, "Der Payload Manager lädt noch; ob es klappte, zeigt er selbst.");
    else if(http < 0) snprintf(why, wn, "Der Payload Manager antwortet nicht.");
    else snprintf(why, wn, "Der Payload Manager konnte die App nicht aus der Quelle installieren; bitte dort von Hand ersetzen.");
    PS5TM_WARN("copies_pm_install", "Payload Manager, App installieren: HTTP %d, %.120s", http, jstr(j, "message"));
    cJSON_Delete(j);
    return -1;
  }
  ps5tm_sc_copy_t now = *c;
  char got[24];
  snprintf(now.slot, sizeof now.slot, "%s", jstr(j, "slot"));
  strip_v(jstr(j, "version"), got, sizeof got);
  cJSON_Delete(j);

  /* read back: the new copy is there, on the old one's place, and the old one is gone */
  cJSON *pl = pm_get("/list_payloads");
  cfg = pm_config(&list);
  const int there = !strncmp(now.slot, SC_PM_REPO, sizeof SC_PM_REPO - 1) && slot_ok(now.slot) && pl && pm_has_slot(pl, now.slot);
  const int gone = pl && !pm_has_slot(pl, c->slot);
  const int placed = cfg && (!place || (pm_place(list, now.slot, 1) == place && !pm_place(list, c->slot, 1)));
  cJSON_Delete(pl);
  cJSON_Delete(cfg);
  if(!there || !placed) { snprintf(why, wn, "Der Payload Manager meldete Erfolg, die neue Kopie steht dort aber nicht an ihrem Platz; bitte dort nachsehen."); return -1; }
  if(!gone) { snprintf(why, wn, "Die neue Kopie ist im Payload Manager, die alte ließ sich dort nicht löschen."); return -1; }
  /* the source was known before: its list may be hours old and still name the version before. Now it is a copy the interface can update. */
  if(!ver_ok(got) || ps5tm_selfupdate_newer(new_ver, got)) return pm_update_repo(&now, new_ver, why, wn);
  return 0;
}

int
ps5tm_sc_pm_update(const ps5tm_sc_copy_t *c, const char *new_ver, char *why, size_t wn) {
  return ps5tm_sc_pm_local(c) && slot_ok(c->slot) ? pm_replace_local(c, new_ver, why, wn) : pm_update_repo(c, new_ver, why, wn);
}

static int
pm_update_repo(const ps5tm_sc_copy_t *c, const char *new_ver, char *why, size_t wn) {
  if(!slot_ok(c->slot)) { snprintf(why, wn, "Der Eintrag im Payload Manager ist unbekannt."); return -1; }
  /* its list of the app's source may be three hours old: fresh first, so it knows the new version (it waits at least two minutes between two) */
  int http;
  cJSON *j = pm_status(1, 120000, &http);
  if(!j) {
    if(http == LHTTP_NO_ANSWER) snprintf(why, wn, "Der Payload Manager antwortet nicht rechtzeitig.");
    else if(http < 0) snprintf(why, wn, "Der Payload Manager antwortet nicht.");
    else snprintf(why, wn, "Der Payload Manager antwortet nicht wie erwartet (%d).", http);
    return -1;
  }
  const cJSON *s;
  char latest[24] = "";
  cJSON_ArrayForEach(s, cJSON_GetObjectItemCaseSensitive(j, "slots"))
    if(!strcmp(jstr(s, "slot"), c->slot)) strip_v(jstr(s, "latest_version"), latest, sizeof latest);
  cJSON_Delete(j);
  if(ver_ok(latest) && ps5tm_selfupdate_newer(new_ver, latest)) {
    snprintf(why, wn, "Die Quelle im Payload Manager nennt erst v%s.", latest);
    return -1;
  }
  char path[200];
  snprintf(path, sizeof path, "/api/v1/update?slot=%s", c->slot);
  unsigned char *body = NULL;
  size_t bl = 0;
  http = ps5tm_lhttp_h(SC_PM_PORT, "POST", path, NULL, "X-PLDMGR-Request: 1\r\n", NULL, 0, 300000, &body, &bl);
  j = body ? cJSON_Parse((const char *)body) : NULL;
  free(body);
  int rc = -1;
  if(http < 0) snprintf(why, wn, http == LHTTP_NO_ANSWER ? "Der Payload Manager lädt noch; ob es klappte, zeigt er selbst." : "Der Payload Manager antwortet nicht.");
  else if(!j) snprintf(why, wn, "Der Payload Manager antwortet nicht wie erwartet (%d).", http);
  else if(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(j, "ok"))) {
    char v[24];
    strip_v(jstr(j, "version"), v, sizeof v);
    if(ver_ok(v) && !ps5tm_selfupdate_newer(new_ver, v)) rc = 0;
    else snprintf(why, wn, "Der Payload Manager fand keine neuere Fassung (v%s).", v);
  } else {
    const char *e = jstr(j, "error");
    if(!strcmp(e, "busy")) snprintf(why, wn, "Der Payload Manager ist gerade mit einer anderen Installation beschäftigt.");
    else if(!strcmp(e, "download_failed")) snprintf(why, wn, "Der Payload Manager konnte die neue Datei nicht laden oder prüfen.");
    else if(!strcmp(e, "api_disabled")) snprintf(why, wn, "Die Schnittstelle des Payload Managers ist in seinen Einstellungen ausgeschaltet.");
    else snprintf(why, wn, "Der Payload Manager lehnte ab (%.60s).", e[0] ? e : "?");
  }
  cJSON_Delete(j);
  return rc;
}

/* ------------------------------------------------------------------ the scan */

int
ps5tm_sc_scan(const char *target, ps5tm_sc_copy_t *out, int max) {
  if(!target || !ver_ok(target)) return 0;
  int n = 0;
  for(int r = 0; r < g_nroots && n < max; r++) n += scan_folder(g_roots[r], target, out + n, max - n);
#if !defined(PS5TM_SC_TEST_ROOT) || defined(PS5TM_SC_TEST_PM)
  if(n < max) n += pm_scan(target, out + n, max - n);   /* a test build leaves the person's Payload Manager alone */
#endif
  return n;
}

/* ------------------------------------------------------------------ replacing a folder copy */

static int
write_all_at(int fd, const unsigned char *p, size_t n, off_t off) {
  while(n) {
    ssize_t w = pwrite(fd, p, n, off);
    if(w < 0 && errno == EINTR) continue;
    if(w <= 0) return -1;
    p += w;
    n -= (size_t)w;
    off += w;
  }
  return 0;
}

/* src -> tmp beside the copy, a stretch at a time; then read back and compared. 0, -1 with why. */
static int
copy_in(const char *src, const char *tmp, char *why, size_t wn) {
  int sfd = open(src, O_RDONLY);
  struct stat st;
  if(sfd < 0 || fstat(sfd, &st) != 0 || st.st_size <= 0) { if(sfd >= 0) close(sfd); snprintf(why, wn, "Die neue App-ELF ließ sich nicht lesen."); return -1; }
  unsigned char *buf = malloc(SC_CHUNK);
  ps5tm_sha256_t *sha = malloc(sizeof *sha);
  int rc = -1;
  if(!buf || !sha) { snprintf(why, wn, "Kein Speicher."); goto out; }
  ps5tm_sha256_init(sha);
  for(off_t off = 0; off < st.st_size; ) {
    const size_t want = (size_t)(st.st_size - off < SC_CHUNK ? st.st_size - off : SC_CHUNK);
    ssize_t r = pread(sfd, buf, want, off);
    if(r != (ssize_t)want) { snprintf(why, wn, "Die neue App-ELF ließ sich nicht lesen."); goto out; }
    ps5tm_sha256_update(sha, buf, want);
    const int g = ps5tm_drive_enter(tmp);
    if(g == 0) { snprintf(why, wn, "Das Laufwerk wird gerade ausgeworfen."); goto out; }
    int fd = open(tmp, O_WRONLY | O_NOFOLLOW | (off == 0 ? O_CREAT | O_TRUNC : 0), 0666);
    const int last = off + (off_t)want >= st.st_size;
    int ok = fd >= 0 && write_all_at(fd, buf, want, off) == 0 && (!last || fsync(fd) == 0);
    if(fd >= 0 && close(fd) != 0) ok = 0;
    ps5tm_drive_leave(g);
    if(!ok) { snprintf(why, wn, "Die neue Datei ließ sich nicht schreiben (voll oder schreibgeschützt?)."); goto out; }
    off += (off_t)want;
  }
  uint8_t want_dg[32], got_dg[32];
  ps5tm_sha256_final(sha, want_dg);
  ps5tm_sha256_init(sha);
  for(off_t off = 0; off < st.st_size; ) {
    const size_t want = (size_t)(st.st_size - off < SC_CHUNK ? st.st_size - off : SC_CHUNK);
    const int g = ps5tm_drive_enter(tmp);
    if(g == 0) { snprintf(why, wn, "Das Laufwerk wird gerade ausgeworfen."); goto out; }
    int fd = open(tmp, O_RDONLY);
    ssize_t r = fd >= 0 ? pread(fd, buf, want, off) : -1;
    if(fd >= 0) close(fd);
    ps5tm_drive_leave(g);
    if(r != (ssize_t)want) { snprintf(why, wn, "Die neue Datei ließ sich nicht zurücklesen."); goto out; }
    ps5tm_sha256_update(sha, buf, want);
    off += (off_t)want;
  }
  ps5tm_sha256_final(sha, got_dg);
  if(memcmp(want_dg, got_dg, 32)) { snprintf(why, wn, "Die geschriebene Datei weicht ab (Prüfsumme)."); goto out; }
  rc = 0;
out:
  free(sha);
  free(buf);
  close(sfd);
  return rc;
}

/* tmp over dst. exFAT on some systems refuses to rename onto a file that exists: then the old one steps aside first. */
static int
gated_replace(const char *tmp, const char *dst) {
  const int g = ps5tm_drive_enter(dst);
  if(g == 0) return -2;
  int r = rename(tmp, dst);
  if(r != 0 && (errno == EEXIST || errno == EPERM || errno == EACCES)) {
    char aside[400];
    snprintf(aside, sizeof aside, "%s" SC_ASIDE, dst);
    if(rename(dst, aside) == 0) {
      r = rename(tmp, dst);
      if(r == 0) unlink(aside);
      else (void)rename(aside, dst);
    }
  }
  ps5tm_drive_leave(g);
  return r;
}

static int
replace_copy(const ps5tm_sc_copy_t *c, const char *src, const char *new_ver, char *why, size_t wn) {
  char old[400], dst[400], tmp[400];
  const char *target = c->rename ? c->new_name : c->name;
  if(c->kind != PS5TM_SC_AUTOLOADER || !c->dir[0] || !c->name[0] || strchr(target, '/') || !target[0] || target[0] == '.') {
    snprintf(why, wn, "Unbekannte Kopie.");
    return -1;
  }
  snprintf(old, sizeof old, "%s/%s", c->dir, c->name);
  snprintf(dst, sizeof dst, "%s/%s", c->dir, target);
  snprintf(tmp, sizeof tmp, "%s/" SC_PART "%s.part", c->dir, target);
  struct stat st;
  int r = gated_stat(old, &st);
  if(r == -2) { snprintf(why, wn, "Das Laufwerk wird gerade ausgeworfen."); return -1; }
  if(r != 0) { snprintf(why, wn, "%s ist nicht mehr da.", c->name); return -1; }
  if((int64_t)st.st_size != c->size || (int64_t)st.st_mtime != c->mtime) { snprintf(why, wn, "%s hat sich seit der Suche geändert.", c->name); return -1; }
  struct stat sst;
  char sv[24] = "";
  if(stat(src, &sst) != 0) { snprintf(why, wn, "Die neue App-ELF fehlt."); return -1; }
  if(file_mark(src, (int64_t)sst.st_size, sv, sizeof sv) != 0 || strcmp(sv, new_ver)) { snprintf(why, wn, "Die neue App-ELF ist nicht v%s.", new_ver); return -1; }
  int have = 0;                                                    /* the new file is in place already: a run cut off after that step */
  if(c->rename) {
    r = gated_stat(dst, &st);
    if(r == -2) { snprintf(why, wn, "Das Laufwerk wird gerade ausgeworfen."); return -1; }
    if(r == 0) {
      char dv[24] = "";
      if(!S_ISREG(st.st_mode) || st.st_size != sst.st_size || cached_mark(dst, (int64_t)st.st_size, (int64_t)st.st_mtime, dv, sizeof dv) != 0 ||
         strcmp(dv, new_ver)) {
        snprintf(why, wn, "Im Ordner liegt schon %s.", target);
        return -1;
      }
      have = 1;
    }
  }
  if(!have) {
    const int g = ps5tm_drive_enter(c->dir);
    if(g == 0) { snprintf(why, wn, "Das Laufwerk wird gerade ausgeworfen."); return -1; }
    struct statvfs vf;
    const int full = statvfs(c->dir, &vf) == 0 && (int64_t)vf.f_bavail * (int64_t)vf.f_frsize < (int64_t)sst.st_size + (1ll << 20);
    ps5tm_drive_leave(g);
    if(full) { snprintf(why, wn, "Auf dem Laufwerk ist zu wenig Platz frei."); return -1; }
    if(copy_in(src, tmp, why, wn) != 0) { (void)gated_unlink(tmp); return -1; }
    if(gated_replace(tmp, dst) != 0) {
      (void)gated_unlink(tmp);
      snprintf(why, wn, "Die neue Datei ließ sich nicht an ihren Platz legen.");
      return -1;
    }
  }
  if(!c->rename) return 0;                                         /* same name: autoload.txt stays as it is */

  /* a new name: autoload.txt names it from now on, then the old file goes. Only when autoload.txt was read whole: else the old file and its
     line stay, and the new file goes again. */
  char txtp[300], ttmp[300];
  snprintf(txtp, sizeof txtp, "%s/autoload.txt", c->dir);
  snprintf(ttmp, sizeof ttmp, "%s/" SC_PART "autoload.txt.part", c->dir);
  int g = ps5tm_drive_enter(txtp);
  if(g == 0) { (void)gated_unlink(dst); snprintf(why, wn, "Das Laufwerk wird gerade ausgeworfen."); return -1; }
  size_t tn = 0;
  char *txt = NULL;
  const int rd = read_small(txtp, &txt, &tn);
  ps5tm_drive_leave(g);
  if(rd < 0) { (void)gated_unlink(dst); snprintf(why, wn, "autoload.txt ließ sich nicht ganz lesen; die alte Datei bleibt."); return -1; }
  if(txt) {
    char *nt = NULL;
    size_t nn = 0;
    const int changed = ps5tm_sc_autoload_rewrite(txt, tn, c->name, target, nocase_dir(c->dir), &nt, &nn);
    free(txt);
    if(changed < 0) { (void)gated_unlink(dst); snprintf(why, wn, "Kein Speicher."); return -1; }
    if(changed > 0) {
      int ok = 0;
      g = ps5tm_drive_enter(txtp);
      if(g != 0) {
        int fd = open(ttmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0666);
        ok = fd >= 0 && write_all_at(fd, (const unsigned char *)nt, nn, 0) == 0 && fsync(fd) == 0;
        if(fd >= 0 && close(fd) != 0) ok = 0;
        if(!ok) unlink(ttmp);
        ps5tm_drive_leave(g);
      }
      free(nt);
      if(!ok || gated_replace(ttmp, txtp) != 0) {
        (void)gated_unlink(ttmp);
        (void)gated_unlink(dst);                                     /* autoload.txt still names the old file, and that one stays */
        snprintf(why, wn, "autoload.txt ließ sich nicht ändern; die alte Datei bleibt.");
        return -1;
      }
    } else {
      free(nt);
    }
  }
  if(gated_unlink(old) != 0) {
    /* The new file is in place and autoload.txt names it: replaced. But the old file lies beside it, and the next search lists it as an
       older copy again - said with the result, not only in the log (review 22.12.2026). why on a 0: a note. */
    const char *base = strrchr(old, '/');
    base = base ? base + 1 : old;
    size_t bl = strlen(base);
    if(bl > 80) for(bl = 80; bl > 0 && ((unsigned char)base[bl] & 0xC0) == 0x80; bl--) ;      /* not in the middle of a character */
    PS5TM_WARN("copies_old_left", "Die alte Kopie %s ließ sich nicht löschen.", old);
    snprintf(why, wn, "die alte Datei %.*s ließ sich nicht löschen", (int)bl, base);
  }
  return 0;
}

int
ps5tm_sc_replace(const ps5tm_sc_copy_t *c, const char *src, const char *new_ver, char *why, size_t wn) {
  __atomic_add_fetch(&g_writing, 1, __ATOMIC_SEQ_CST);
  const int rc = replace_copy(c, src, new_ver, why, wn);
  __atomic_sub_fetch(&g_writing, 1, __ATOMIC_SEQ_CST);
  return rc;
}
