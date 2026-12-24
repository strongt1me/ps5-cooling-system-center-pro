/* The AMPR index of a game (11.10.2026): /app0/ampr_emu.index, the list of all files of a game that APR-EMU uses to
 * find them by name, without regard to case.
 *
 * The format and the way it is built are a C port of build_ampr_index.py from drakmor's ampr_emu
 * (https://github.com/drakmor/ampr_emu, tools/build_ampr_index.py, GPL-3.0-or-later, read on 11.10.2026):
 *
 *   header   "AMPRIDX3", version 3, record size 24, count, path blob size, hash table offset, slot size 16, slots
 *            (little endian: 8s I I Q Q Q I I = 48 bytes)
 *   records  sorted by the key of the path: path offset (u32), path length (u32), size (u64), mtime in seconds (s64)
 *   blob     the paths "/app0/...", each with a NUL
 *   padding  up to a multiple of 16
 *   slots    an open-addressed hash table, a power of two >= 2 * count: FNV-1a 64 of the key (0 becomes 1) (u64),
 *            index of the record + 1 (u32), flags (u32, 1 = another path has the same hash)
 *
 * The key of a path is its UTF-8 bytes with "\" as "/" and only ASCII A-Z folded to a-z. Left out: the index itself
 * (and its .tmp and .bak), ampr_commands.bin and apr_emu.log at the top, paths with a tab or a line break. Two paths
 * that differ only in case: the first one (sorted folders, top-down) is kept, as the script does with
 * --allow-case-collisions; the page says how many.
 *
 * Where: a dump folder is written in place. An image is mounted read-write through ShadowMountPlus for the job
 * (the user allowed that use of its interface on 11.10.2026) and released again, unless it was mounted before.
 * A compressed .ffpfsc cannot be written; its index is made when the folder is converted (gameconvert.c asks
 * ps5tm_ampr_build_game before packing). The old index stays as ampr_emu.index.bak. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "imgedit.h"
#include "imgread.h"
#include "indexlimit.h"
#include "ioerr.h"
#include "ps5tm.h"
#include "smphold.h"
#include "third_party/cJSON.h"

#define AI_NAME        "ampr_emu.index"
#define AI_MAX_FILES   1000000u
#define AI_MAX_DEPTH   64
#define AI_PATH        1024

typedef struct {
  char    *path;                       /* "/app0/..." */
  char    *key;                        /* the folded form, for sorting and hashing */
  uint64_t size;
  int64_t  mtime;
  size_t   seq;                        /* visiting order: of two equal keys the first one stays */
  int      upper;                      /* found in the backport folder, which ShadowMountPlus lays over the image */
} ai_row_t;

typedef struct {
  ai_row_t *rows;
  size_t    n, cap;
  size_t    collisions;
  size_t    skipped;
  int       upper;                     /* the walk is in the backport folder now */
  int       err;
  char      why[256];
  const int *cancel;
} ai_walk_t;

/* ------------------------------------------------------------------ building */

static char *
make_key(const char *path) {
  size_t n = strlen(path);
  char *k = malloc(n + 1);
  if(!k) return NULL;
  for(size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)path[i];
    if(c == '\\') c = '/';
    if(c >= 'A' && c <= 'Z') c = (unsigned char)(c + 0x20);
    k[i] = (char)c;
  }
  k[n] = 0;
  return k;
}

static uint64_t
fnv1a64(const char *key) {
  uint64_t h = 1469598103934665603ull;
  for(const unsigned char *p = (const unsigned char *)key; *p; p++) {
    h ^= *p;
    h *= 1099511628211ull;
  }
  return h ? h : 1;
}

static int
cmp_key(const void *a, const void *b) {
  const ai_row_t *x = a, *y = b;
  int r = strcmp(x->key, y->key);                    /* bytes, unsigned, like Python's bytes */
  return r ? r : (x->seq < y->seq ? -1 : x->seq > y->seq);
}

static int
cmp_name(const void *a, const void *b) {
  char *ka = make_key(*(char *const *)a), *kb = make_key(*(char *const *)b);
  int r = (ka && kb) ? strcmp(ka, kb) : strcmp(*(char *const *)a, *(char *const *)b);   /* no memory for the keys: by the names as they are, still an order */
  free(ka);
  free(kb);
  return r;
}

/* The names of one folder, sorted by key (like the script's os.walk with sorted lists). */
static char **
list_sorted(const char *dir, size_t *count) {
  DIR *d = opendir(dir);
  if(!d) return NULL;
  size_t n = 0, cap = 64;
  char **v = malloc(cap * sizeof(*v));
  struct dirent *e;
  while(v && (errno = 0, e = readdir(d)) != NULL) {
    if(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    if(n == cap) {
      char **nv = realloc(v, (cap *= 2) * sizeof(*v));
      if(!nv) { for(size_t i = 0; i < n; i++) free(v[i]); free(v); v = NULL; break; }
      v = nv;
    }
    if(!(v[n] = strdup(e->d_name))) break;
    n++;
  }
  int rerr = errno;
  closedir(d);
  if(!v) { errno = ENOMEM; return NULL; }
  if(rerr) { for(size_t i = 0; i < n; i++) free(v[i]); free(v); errno = rerr; return NULL; }
  qsort(v, n, sizeof(*v), cmp_name);
  *count = n;
  return v;
}

static void free_list(char **v, size_t n) { for(size_t i = 0; i < n; i++) free(v[i]); free(v); }

/* The names APR-EMU's script leaves out at the top of the game: the index itself and the two files APR-EMU writes there. */
static int
top_skipped(const char *name) {
  char *k = make_key(name);
  int skip = k && (!strcmp(k, AI_NAME) || !strcmp(k, AI_NAME ".tmp") || !strcmp(k, AI_NAME ".bak") ||
                   !strcmp(k, "ampr_commands.bin") || !strcmp(k, "apr_emu.log"));
  free(k);
  return skip;
}

/* One file of the index ("/app0/..."); 1 when the walk has to stop (w->err set). */
static int
add_row(ai_walk_t *w, const char *app0, uint64_t size, int64_t mtime) {
  if(strpbrk(app0, "\t\r\n")) { w->skipped++; return 0; }
  if(w->n >= AI_MAX_FILES) { w->err = EFBIG; snprintf(w->why, sizeof(w->why), "Mehr als %u Dateien.", AI_MAX_FILES); return 1; }
  if(w->n == w->cap) {
    size_t nc = w->cap ? w->cap * 2 : 4096;
    ai_row_t *nr = realloc(w->rows, nc * sizeof(*nr));
    if(!nr) { w->err = ENOMEM; return 1; }
    w->rows = nr;
    w->cap = nc;
  }
  ai_row_t *r = &w->rows[w->n];
  r->path = strdup(app0);
  r->key = make_key(app0);
  if(!r->path || !r->key) { free(r->path); free(r->key); w->err = ENOMEM; return 1; }
  r->size = size;
  r->mtime = mtime;
  r->seq = w->n;
  r->upper = w->upper;
  w->n++;
  return 0;
}

static void
walk(ai_walk_t *w, const char *root, const char *rel, int depth) {
  if(w->err) return;
  if(w->cancel && __atomic_load_n(w->cancel, __ATOMIC_ACQUIRE)) { w->err = ECANCELED; return; }
  if(depth > AI_MAX_DEPTH) { w->err = ELOOP; snprintf(w->why, sizeof(w->why), "Zu tief verschachtelt: %.180s", rel); return; }
  char dir[AI_PATH];
  if(snprintf(dir, sizeof(dir), "%s%s", root, rel) >= (int)sizeof(dir)) { w->err = ENAMETOOLONG; return; }
  size_t n = 0;
  char **names = list_sorted(dir, &n);
  if(!names) { w->err = errno ? errno : EIO; snprintf(w->why, sizeof(w->why), "Ordner nicht lesbar: %.180s", rel[0] ? rel : "/"); return; }
  /* files of this folder first, then its folders: the order os.walk visits them in */
  for(int pass = 0; pass < 2 && !w->err; pass++) {
    for(size_t i = 0; i < n && !w->err; i++) {
      char sub[AI_PATH], full[AI_PATH];
      if(snprintf(sub, sizeof(sub), "%s/%s", rel, names[i]) >= (int)sizeof(sub) ||
         snprintf(full, sizeof(full), "%s%s", root, sub) >= (int)sizeof(full)) { w->err = ENAMETOOLONG; break; }
      struct stat ls;
      if(lstat(full, &ls) != 0) {
        /* gone meanwhile is fine; any other error would leave the file out of the index, and APR-EMU would miss it while the
           game runs (review 15.10.2026) */
        if(errno == ENOENT) continue;
        w->err = errno ? errno : EIO;
        snprintf(w->why, sizeof(w->why), "Eintrag nicht lesbar (%.60s): %.150s", ps5tm_io_strerror(w->err), sub);
        break;
      }
      if(pass == 1) {
        if(S_ISDIR(ls.st_mode)) walk(w, root, sub, depth + 1);
        continue;
      }
      if(S_ISDIR(ls.st_mode)) continue;
      struct stat st;
      if(stat(full, &st) != 0) {
        if(errno == ENOENT || S_ISLNK(ls.st_mode)) continue;   /* a link into nothing, as os.walk + os.stat skip it */
        w->err = errno ? errno : EIO;
        snprintf(w->why, sizeof(w->why), "Datei nicht lesbar (%.60s): %.150s", ps5tm_io_strerror(w->err), sub);
        break;
      }
      if(!S_ISREG(st.st_mode)) continue;
      char app0[AI_PATH + 8];
      snprintf(app0, sizeof(app0), "/app0%s", sub);
      /* the index itself and the two files APR-EMU writes at the top */
      if(depth == 0 && top_skipped(names[i])) continue;
      if(add_row(w, app0, (uint64_t)st.st_size, (int64_t)st.st_mtime)) break;
    }
  }
  free_list(names, n);
}

static void
free_rows(ai_walk_t *w) {
  for(size_t i = 0; i < w->n; i++) { free(w->rows[i].path); free(w->rows[i].key); }
  free(w->rows);
  w->rows = NULL;
  w->n = w->cap = 0;
}

static void put32(uint8_t *p, uint32_t v) { for(int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void put64(uint8_t *p, uint64_t v) { for(int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i)); }

static int
write_all(int fd, const void *buf, size_t n) {
  const uint8_t *p = buf;
  while(n) {
    ssize_t k = write(fd, p, n);
    if(k < 0 && errno == EINTR) continue;
    if(k <= 0) return errno ? errno : EIO;
    p += k;
    n -= (size_t)k;
  }
  return 0;
}

/* The rows of a walk as the bytes of an index (*out, the caller frees). The rows are freed. 0, or an errno with why. */
static int
encode_index(ai_walk_t *wp, uint8_t **out, uint64_t *out_len, unsigned *files, unsigned *collisions, char *why, size_t why_len) {
  ai_walk_t w = *wp;
  memset(wp, 0, sizeof(*wp));
  if(w.n == 0) {                       /* drakmor's script refuses an empty tree too (no table without entries) */
    free_rows(&w);
    if(why && why_len) snprintf(why, why_len, "Im Spielordner liegen keine Dateien.");
    return ENOENT;
  }
  qsort(w.rows, w.n, sizeof(*w.rows), cmp_key);
  /* paths that differ only in case: after sorting they are neighbours, the first visited one first (seq) – it stays */
  size_t kept = 0;
  for(size_t i = 0; i < w.n; i++) {
    if(kept && !strcmp(w.rows[kept - 1].key, w.rows[i].key)) {
      if(w.rows[kept - 1].upper == w.rows[i].upper) w.collisions++;   /* a file of the backport folder over one of the image is no collision */
      free(w.rows[i].path);
      free(w.rows[i].key);
      continue;
    }
    w.rows[kept++] = w.rows[i];
  }
  w.n = kept;

  /* the blob and the records */
  uint64_t blob = 0;
  for(size_t i = 0; i < w.n; i++) blob += strlen(w.rows[i].path) + 1;
  uint32_t slots = 2;
  while((uint64_t)slots < (uint64_t)w.n * 2) slots <<= 1;
  uint64_t path_end = 48 + (uint64_t)w.n * 24 + blob;
  uint64_t hash_off = (path_end + 15) & ~(uint64_t)15;
  uint64_t total = hash_off + (uint64_t)slots * 16;
  if(w.n > 0xFFFFFFFEu || blob > 0xFFFFFFFFull || total > 512ull * 1024 * 1024) {
    free_rows(&w);
    if(why && why_len) snprintf(why, why_len, "Das Verzeichnis würde zu groß.");
    return EFBIG;
  }
  uint8_t *img = calloc(1, (size_t)total);
  if(!img) { free_rows(&w); return ENOMEM; }
  memcpy(img, "AMPRIDX3", 8);
  put32(img + 8, 3);
  put32(img + 12, 24);
  put64(img + 16, w.n);
  put64(img + 24, blob);
  put64(img + 32, hash_off);
  put32(img + 40, 16);
  put32(img + 44, slots);
  uint64_t off = 0;
  uint8_t *rec = img + 48, *bp = img + 48 + (uint64_t)w.n * 24;
  for(size_t i = 0; i < w.n; i++) {
    size_t l = strlen(w.rows[i].path);
    put32(rec + i * 24, (uint32_t)off);
    put32(rec + i * 24 + 4, (uint32_t)l);
    put64(rec + i * 24 + 8, w.rows[i].size);
    put64(rec + i * 24 + 16, (uint64_t)w.rows[i].mtime);
    memcpy(bp + off, w.rows[i].path, l + 1);
    off += l + 1;
  }
  /* the hash table, filled in sorted order like the script */
  uint8_t *tab = img + hash_off;
  uint32_t mask = slots - 1;
  for(size_t i = 0; i < w.n; i++) {
    uint64_t h = fnv1a64(w.rows[i].key);
    uint32_t pos = (uint32_t)(h & mask);
    int dup = 0;
    for(;;) {
      uint8_t *s = tab + (uint64_t)pos * 16;
      uint32_t used = (uint32_t)s[8] | (uint32_t)s[9] << 8 | (uint32_t)s[10] << 16 | (uint32_t)s[11] << 24;
      if(!used) break;
      uint64_t sh = 0;
      for(int b = 7; b >= 0; b--) sh = (sh << 8) | s[b];
      if(sh == h) { s[12] |= 1; dup = 1; }
      pos = (pos + 1) & mask;
    }
    uint8_t *s = tab + (uint64_t)pos * 16;
    put64(s, h);
    put32(s + 8, (uint32_t)(i + 1));
    put32(s + 12, dup ? 1 : 0);
  }
  if(files) *files = (unsigned)w.n;
  if(collisions) *collisions = (unsigned)w.collisions;
  free_rows(&w);
  *out = img;
  *out_len = total;
  return 0;
}

/* The index bytes as out_dir/ampr_emu.index: written beside it, on the disk, the old one kept as .bak, then put in place. */
static int
write_index_file(const char *out_dir, const uint8_t *img, uint64_t total, char *why, size_t why_len) {
  char tmp[AI_PATH], dst[AI_PATH], bak[AI_PATH];
  snprintf(tmp, sizeof(tmp), "%s/%s.tmp", out_dir, AI_NAME);
  snprintf(dst, sizeof(dst), "%s/%s", out_dir, AI_NAME);
  snprintf(bak, sizeof(bak), "%s/%s.bak", out_dir, AI_NAME);
  unlink(tmp);                                                     /* a leftover (or a link put there) is removed, never followed */
  int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0777);   /* game files are 0777 (see LZP_FILE_MODE in lz4pack.h) */
  if(fd < 0) {
    int e = errno;
    if(why && why_len) snprintf(why, why_len, "Die Datei ließ sich nicht anlegen: %s", strerror(e));
    return e;
  }
  (void)fchmod(fd, 0777);
  int rc = write_all(fd, img, (size_t)total);
  if(!rc && fsync(fd) != 0) rc = errno ? errno : EIO;
  if(close(fd) != 0 && !rc) rc = errno ? errno : EIO;
  if(rc) {
    unlink(tmp);
    if(why && why_len) snprintf(why, why_len, "Schreiben fehlgeschlagen: %s", strerror(rc));
    return rc;
  }
  struct stat st;
  if(stat(dst, &st) == 0) {
    unlink(bak);
    if(rename(dst, bak) != 0) {
      rc = errno;
      unlink(tmp);
      if(why && why_len) snprintf(why, why_len, "Das alte Verzeichnis ließ sich nicht beiseitelegen: %s", strerror(rc));
      return rc;
    }
  }
  if(rename(tmp, dst) != 0) {
    rc = errno;
    rename(bak, dst);                                          /* the old one back */
    unlink(tmp);
    if(why && why_len) snprintf(why, why_len, "Das Verzeichnis ließ sich nicht einsetzen: %s", strerror(rc));
    return rc;
  }
  return 0;
}

/* Builds the index of what the game sees as /app0 into out/ampr_emu.index. The game is the tree at root; upper (may be NULL) is
   its backport folder, which ShadowMountPlus lays over the game (a mounted image or a folder) as a unionfs layer (sm_filesystem.c
   mount_backport_overlay, 1.7beta12): a file there hides the game's file of the same name, so the upper tree is walked first and wins.
   0, the number of files in *files; else an errno and the reason in why. The old index is kept as ampr_emu.index.bak. */
static int
build_index(const char *root, const char *upper, const char *out_dir, unsigned *files, unsigned *collisions, const int *cancel, char *why, size_t why_len) {
  if(why && why_len) why[0] = 0;
  ai_walk_t w;
  memset(&w, 0, sizeof(w));
  w.cancel = cancel;
  struct stat ust;
  if(upper && stat(upper, &ust) == 0 && S_ISDIR(ust.st_mode)) {
    w.upper = 1;
    walk(&w, upper, "", 0);
    w.upper = 0;
  }
  if(!w.err) walk(&w, root, "", 0);
  if(w.err) {
    if(why && why_len) snprintf(why, why_len, "%s", w.why[0] ? w.why : strerror(w.err));
    int e = w.err;
    free_rows(&w);
    return e;
  }
  uint8_t *img = NULL;
  uint64_t total = 0;
  int rc = encode_index(&w, &img, &total, files, collisions, why, why_len);
  if(rc) return rc;
  rc = write_index_file(out_dir, img, total, why, why_len);
  free(img);
  return rc;
}

/* ------------------------------------------------------------------ the backport folder of a game */

/* The backport folder ShadowMountPlus lays over a game, an image or a folder (amprlib.c probe_backport picks it the same way): the one
   beside it (<folder it lies in>/backports/<TITLE_ID>[ suffix]), else the fallback /data/homebrew/backports/... 1 when one is there;
   else 0 and the folder a new one gets: beside the game, where the APR-EMU file goes too. */
#ifndef AI_BP_FALLBACK                                /* the host test points it at a folder of its own */
#define AI_BP_FALLBACK "/data/homebrew"
#endif
static int
bp_dir_of(const char *image, const char *id, char *out, size_t n) {
  char scan[AI_PATH];
  snprintf(scan, sizeof(scan), "%s", image);
  char *sl = strrchr(scan, '/');
  if(sl && sl != scan) *sl = 0;
  if(ps5tm_backport_dir(scan, id, out, n) || ps5tm_backport_dir(AI_BP_FALLBACK, id, out, n)) return 1;
  snprintf(out, n, "%s/backports/%s", scan, id);
  return 0;
}

/* A folder ShadowMountPlus's unionfs accepts as the upper layer: it wants 0777 (debug.log 01.10.2026: a folder made 0755 was refused
   with "Operation not permitted"), and mkdir's mode is cut by the umask. */
static int
mkdir_777(const char *path) {
  char tmp[AI_PATH];
  snprintf(tmp, sizeof(tmp), "%s", path);
  for(char *p = tmp + 1;; p++) {
    if(*p && *p != '/') continue;
    const char c = *p;
    *p = 0;
    struct stat st;
    if(stat(tmp, &st) != 0) {
      if(mkdir(tmp, 0777) != 0 && errno != EEXIST) return errno ? errno : EIO;
      (void)chmod(tmp, 0777);
    } else if(!S_ISDIR(st.st_mode)) return ENOTDIR;
    if(!c) break;
    *p = c;
  }
  return 0;
}

static int header_count(const uint8_t *h, size_t n, uint64_t *count);

/* Whether the backport folder holds an index (ShadowMountPlus then shows that one to the game, over the image's). */
static int
bp_has_index(const char *bp, uint64_t *count, long *mtime) {
  char p[AI_PATH];
  snprintf(p, sizeof(p), "%s/%s", bp, AI_NAME);
  int fd = open(p, O_RDONLY | O_NONBLOCK);
  if(fd < 0) return 0;
  uint8_t h[48];
  struct stat st;
  int ok = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && pread(fd, h, sizeof(h), 0) == (ssize_t)sizeof(h) && header_count(h, sizeof(h), count) == 0;
  if(ok && mtime) *mtime = (long)st.st_mtime;
  close(fd);
  return ok;
}

/* The backport folder that lies over the game at path (a game folder, or an image that is there or about to be): 1 and the folder in
   out, or 0. */
int
ps5tm_ampr_upper(const char *path, const char *id, char *out, size_t n) {
  if(path && path[0] == '/' && id && id[0] && bp_dir_of(path, id, out, n)) return 1;
  if(n) out[0] = 0;
  return 0;
}

/* The index of a game folder with the files of its backport folder in it. ShadowMountPlus lays that folder over a game folder just as
   over an image, and AMPR EMU NG takes the overlay for read-only (measured at the Slim, FW 12.00, 23.12.2026: access("/app0", W_OK)
   gives EPERM), so a file the index does not name is not there for the game: with a data file only in the backport folder the game
   ended right after its start. The index stays in the game folder, where the packers look for it and the packs belong to it. One in
   the backport folder would hide it: it is set aside as ampr_emu.index.bak there. place: where the game will lie for ShadowMountPlus
   (the image a folder is converted to; nothing in that backport folder is touched), NULL when that is root. */
int
ps5tm_ampr_build_game(const char *root, const char *place, const char *id, unsigned *files, unsigned *collisions, const int *cancel, char *why, size_t why_len) {
  char upper[AI_PATH], old[AI_PATH + 32], bak[AI_PATH + 32];
  const int there = ps5tm_ampr_upper(place ? place : root, id, upper, sizeof(upper));
  int rc = build_index(root, there ? upper : NULL, root, files, collisions, cancel, why, why_len);
  if(rc || !there || place) return rc;
  snprintf(old, sizeof(old), "%s/%s", upper, AI_NAME);
  snprintf(bak, sizeof(bak), "%s/%s.bak", upper, AI_NAME);
  struct stat st;
  if(lstat(old, &st) != 0) return 0;
  (void)unlink(bak);
  if(rename(old, bak) != 0) {
    rc = errno ? errno : EIO;
    if(why && why_len) snprintf(why, why_len, "Im Backport-Ordner liegt ein alter Index, der den neuen verdeckt und sich nicht beiseitelegen ließ: %s", strerror(rc));
    return rc;
  }
  PS5TM_INFO("ampr_index_uncovered", "Der alte AMPR-Index im Backport-Ordner %s ist jetzt %s.bak: Er hätte den neuen im Spielordner verdeckt.", upper, AI_NAME);
  return 0;
}

/* ------------------------------------------------------------------ reading what is there */

/* 0 and the count when the bytes start like an index. */
static int
header_count(const uint8_t *h, size_t n, uint64_t *count) {
  if(n < 48 || memcmp(h, "AMPRIDX3", 8)) return -1;
  uint64_t c = 0;
  for(int b = 7; b >= 0; b--) c = (c << 8) | h[16 + b];
  *count = c;
  return 0;
}

/* ------------------------------------------------------------------ the job */

enum { AI_IDLE, AI_RUNNING, AI_DONE, AI_FAILED };

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
  int      state;
  char     kind[8];                    /* "index" or "emu" (amprlib.c: the APR-EMU or PlayGo file of the game) */
  char     lib[8];                     /* emu: "ampr" or "playgo" */
  char     op[10];                     /* emu: apply, restore, remove */
  char     store[96];                  /* emu apply: the version's file name */
  char     id[16];
  char     name[128];
  char     phase[160];
  char     error[400];
  char     note[800];                  /* emu apply: also what became of the index built after it */
  char     warn[300];                  /* emu apply of ampr-emu-ng: what ShadowMountPlus needs (update_emulators=0) */
  int      warn_level;                 /* 2 something to do, 1 only to know, 0 none */
  char     warn_key[24];               /* the line of ShadowMountPlus's config.ini the warning names (update_emulators / update_enabled) */
  unsigned files, collisions;
  int      idx_after;                  /* emu apply of APR-EMU: the index built after it (1), not built (2), not tried (0) */
  char     idx_why[400];
  uint64_t started_ms, finished_ms;
} g_job;
static int g_cancel;

int
ps5tm_ampr_busy(void) {
  pthread_mutex_lock(&g_lock);
  int b = g_job.state == AI_RUNNING;
  pthread_mutex_unlock(&g_lock);
  return b;
}

static void
phase(const char *p) {
  pthread_mutex_lock(&g_lock);
  snprintf(g_job.phase, sizeof(g_job.phase), "%s", p);
  pthread_mutex_unlock(&g_lock);
}

/* An image whose game lies in packs: "LZ4 entpacken"/"zstd entpacken" exist for a folder only, so the text names the way through the folder
   (console test 01.12.2026: the text of the folder sent the person to a button an image does not have). */
#define AI_WHY_IMG_ZSTD "Gesperrt, solange das Spiel in zstd-Paketen liegt: Die Pakete gehören zu genau diesem Index. Das Abbild zuerst „In einen Ordner entpacken“, dort dann „zstd entpacken“."
#define AI_WHY_IMG_LZ4  "Gesperrt, solange das Spiel in LZ4-Paketen liegt: Die Pakete gehören zu genau diesem Index. Das Abbild zuerst „In einen Ordner entpacken“, dort dann „LZ4 entpacken“."

static void
finish(int state, const char *error) {
  pthread_mutex_lock(&g_lock);
  g_job.state = state;
  snprintf(g_job.error, sizeof(g_job.error), "%s", error ? error : "");
  g_job.finished_ms = ps5tm_mono_ms();
  char name[128], detail[160];
  snprintf(name, sizeof(name), "%s", g_job.name);
  int emu = !strcmp(g_job.kind, "emu");
  if(emu) {
    const char *sp = strstr(g_job.store, ".sprx-");
    const char *lab = sp ? sp + 6 : g_job.store;
    if(!strcmp(g_job.op, "apply")) snprintf(detail, sizeof(detail), "%s eingebaut", lab);
    else if(!strcmp(g_job.op, "restore")) snprintf(detail, sizeof(detail), "Original wiederhergestellt");
    else snprintf(detail, sizeof(detail), "entfernt");
  } else snprintf(detail, sizeof(detail), "%u Dateien", g_job.files);
  uint64_t dur = g_job.finished_ms - g_job.started_ms;
  const char *hist_kind = emu ? (strcmp(g_job.lib, "playgo") ? "ampr_emu" : "playgo") : "ampr_index";   /* read under the lock: a new start may overwrite g_job */
  char id[16];
  snprintf(id, sizeof(id), "%s", g_job.id);
  pthread_mutex_unlock(&g_lock);
  if(state != AI_DONE) {
    if(emu) PS5TM_WARN("ampr_emu_failed", "Datei von %s nicht geändert: %s", id, error ? error : "");
    else PS5TM_WARN("ampr_index_failed", "AMPR-Index von %s nicht gebaut: %s", id, error ? error : "");
  }
  ps5tm_hist_add(hist_kind, name, state == AI_DONE ? detail : NULL, state == AI_DONE ? "done" : "failed", error, 0, dur);
}

static int
is_image_format(const char *f) {
  return !strcmp(f, "exfat") || !strcmp(f, "ffpkg") || !strcmp(f, "ffpfs") || !strcmp(f, "image");
}

typedef struct { char id[16]; int emu; char lib[8]; char op[10]; char store[96]; char prefer[10]; } ai_args_t;

static int
smp_mount(const char *id, const char *route, const char *mode, char *err, size_t n) {
  cJSON *b = cJSON_CreateObject();
  cJSON_AddStringToObject(b, "title_id", id);
  if(mode) cJSON_AddStringToObject(b, "mode", mode);           /* "rw" or "ro" (ShadowMountPlus 1.7beta12 docs/api.md) */
  cJSON *a = ps5tm_smp_call(route, b, 90000, err, n);
  cJSON_Delete(b);
  if(!a) return -1;
  cJSON_Delete(a);
  return 0;
}

/* Mounting right after the image was let go (the job before, a few seconds earlier) is refused by ShadowMountPlus 1.7beta12 with
   "Input/output error" (console test 05.12.2026: APR-EMU file, then the index, of the same .exfat and .ffpkg); a few seconds later it
   works. Three tries 4 s apart were not enough for the index right after an APR-EMU file (console test 05.12.2026 evening, .ffpfs:
   still refused after 8 s): seven tries, 5 s apart (30 s at most, waited only when it is refused). */
static int
smp_mount_tries(const char *id, const char *mode, char *err, size_t n) {
  for(int i = 0;; i++) {
    if(smp_mount(id, "/games/mount", mode, err, n) == 0) return 0;
    if(i == 6) return -1;
    usleep(5000 * 1000);
    ps5tm_smp_forget();
  }
}

/* What is done in the root of a game: the index is built there, or the APR-EMU file is changed there. */
typedef struct {
  const ai_args_t *a;
  unsigned         files, coll;
  char             why[400];
  char             note[800];
  char             bp[AI_PATH];        /* index: the backport folder it goes to ("" = into the game itself) */
  char             upper[AI_PATH];     /* index into an image: its backport folder, whose files the game sees over the image too ("" = none) */
  int              folder;             /* index: root is a game folder, whose backport folder is looked for (an image's is in upper) */
  int              idx_after;          /* emu apply: the index built after it (1), not built (2), not tried (0) */
  char             idx_why[400];       /* ... and why not (2) */
} ai_ctx_t;

static int
root_job(const char *root, void *vctx) {
  ai_ctx_t *c = vctx;
  if(c->a->emu) {
    int pg = !strcmp(c->a->lib, "playgo");
    phase(!strcmp(c->a->op, "apply") ? (pg ? "Die PlayGo-Datei wird eingebaut" : "Die APR-EMU-Datei wird eingebaut")
                                     : (pg ? "Die PlayGo-Datei wird zurückgesetzt" : "Die APR-EMU-Datei wird zurückgesetzt"));
    return ps5tm_amprlib_run(c->a->lib, c->a->op, c->a->id, root, c->a->store, c->note, sizeof(c->note), c->why, sizeof(c->why));
  }
  phase(c->bp[0] ? "Die Dateien des Spiels werden gelesen (der Index kommt in den Backport-Ordner)" : "Die Dateien des Spiels werden gelesen");
  if(c->bp[0]) return build_index(root, c->bp, c->bp, &c->files, &c->coll, &g_cancel, c->why, sizeof(c->why));
  /* an APR-EMU file in the backport folder (and the image itself written): the index names it as the game sees it */
  if(c->upper[0]) return build_index(root, c->upper, root, &c->files, &c->coll, &g_cancel, c->why, sizeof(c->why));
  return ps5tm_ampr_build_game(root, NULL, c->folder ? c->a->id : NULL, &c->files, &c->coll, &g_cancel, c->why, sizeof(c->why));
}

/* The index of an image in its backport folder (05.12.2026, wish of the user: at the Slim the index of a full .exfat failed with "No space left
   on device", a .ffpfsc was refused, and ShadowMountPlus mounts a .ffpkg read-only): ShadowMountPlus lays that folder over the mounted image, so
   the game finds it as /app0/ampr_emu.index. The folder is made when it is not there (0777); one made here and left empty goes again. */
static int
index_into_backport(const char *root, ai_ctx_t *c, const char *bp, int bp_existed) {
  int rc = mkdir_777(bp);
  if(rc) { snprintf(c->why, sizeof(c->why), "Der Backport-Ordner ließ sich nicht anlegen: %s", strerror(rc)); return rc; }
  snprintf(c->bp, sizeof(c->bp), "%s", bp);
  c->why[0] = 0;
  rc = root_job(root, c);
  if(rc && !bp_existed && rmdir(bp) == 0) {
    char up[AI_PATH];
    snprintf(up, sizeof(up), "%s", bp);
    char *sl = strrchr(up, '/');
    if(sl && sl != up) { *sl = 0; (void)rmdir(up); }          /* "backports", when nothing else is in it */
  }
  return rc;
}

/* ------------------------------------------------------------------ straight into a .ffpkg / .ffpfs (imgedit.c, 05.12.2026) */

/* ShadowMountPlus mounts a .ffpkg and a .ffpfs read-only, so until now the APR-EMU file and the index of such a game went into its backport
   folder. Now (wish of the user, after the way of the PC program "PS5 Dump & Image Converter") they are written into the image file itself,
   while nothing has it mounted: imgedit.c plans the change, keeps the old bytes in <image>.undo and writes; an image that was mounted by
   ShadowMountPlus is let go first and mounted again afterwards. What cannot go this way (Kraken Mount holds the image, ShadowMountPlus does not
   let it go, the image is full, an unknown layout) takes the way through ShadowMountPlus as before, which ends in the backport folder. */

typedef struct {
  const char *image;
  const char *upper;                   /* the backport folder whose files the game sees over the image ("" none) */
  int         rc;
  char        why[300];
  int         packs;                   /* 2 zstd, 1 LZ4 */
  uint8_t    *idx, *old;
  uint64_t    idx_len;
  size_t      old_len;
  unsigned    files, coll;
  ai_walk_t   w;
} ai_direct_t;

static int
img_row_cb(const imgr_entry_t *e, void *ctx) {
  ai_walk_t *w = ctx;
  if(w->cancel && __atomic_load_n(w->cancel, __ATOMIC_ACQUIRE)) { w->err = ECANCELED; return 1; }
  if(e->is_dir) {
    /* a folder that cannot be read would leave its files out of the index, and APR-EMU would miss them while the game runs */
    if(e->damaged) { w->err = EIO; snprintf(w->why, sizeof(w->why), "Ein Ordner im Abbild ist nicht lesbar: %.180s", e->path); return 1; }
    return 0;
  }
  if(!strchr(e->path + 1, '/') && top_skipped(e->path + 1)) return 0;
  char app0[IMGR_PATH_MAX + 8];
  snprintf(app0, sizeof(app0), "/app0%s", e->path);
  return add_row(w, app0, e->size, e->mtime);
}

/* the reading half, on a stack of its own (imgread.c) */
static void *
ai_direct_thread(void *arg) {
  ai_direct_t *x = arg;
  x->w.cancel = &g_cancel;
  struct stat ust;
  if(x->upper[0] && stat(x->upper, &ust) == 0 && S_ISDIR(ust.st_mode)) {
    x->w.upper = 1;
    walk(&x->w, x->upper, "", 0);
    x->w.upper = 0;
  }
  if(x->w.err) { x->rc = x->w.err; snprintf(x->why, sizeof(x->why), "%s", x->w.why[0] ? x->w.why : strerror(x->w.err)); return NULL; }
  imgr_t *r = imgr_open(x->image, NULL, 0);
  if(!r) { x->rc = EIO; snprintf(x->why, sizeof(x->why), "Das Abbild lässt sich nicht lesen."); return NULL; }
  uint8_t probe[1];
  if(imgr_pread(r, "/ampr_zstd.index", 0, probe, 1) >= 0) x->packs = 2;
  else if(imgr_pread(r, "/ampr_assets.index", 0, probe, 1) >= 0) x->packs = 1;
  if(!x->packs) {
    /* the index there now: kept as ampr_emu.index.bak, as in a folder */
    if(imgr_pread(r, "/" AI_NAME, 0, probe, 1) >= 0) {
      size_t cap = 1u << 20;
      x->old = malloc(cap);
      for(;;) {
        if(!x->old) break;
        if(x->old_len == cap) {
          if(cap >= (512u << 20)) { free(x->old); x->old = NULL; break; }
          uint8_t *nb = realloc(x->old, cap *= 2);
          if(!nb) { free(x->old); x->old = NULL; break; }
          x->old = nb;
        }
        long got = imgr_pread(r, "/" AI_NAME, x->old_len, x->old + x->old_len, cap - x->old_len);
        if(got < 0) { free(x->old); x->old = NULL; break; }
        if(got == 0) break;
        x->old_len += (size_t)got;
      }
      if(!x->old) x->old_len = 0;                       /* not readable: the new one goes in without a .bak */
    }
    uint64_t skipped = 0;
    int wr = imgr_walk2(r, img_row_cb, &x->w, &skipped);
    if(x->w.err) { x->rc = x->w.err; snprintf(x->why, sizeof(x->why), "%s", x->w.why[0] ? x->w.why : strerror(x->w.err)); }
    else if(wr < 0) { x->rc = EIO; snprintf(x->why, sizeof(x->why), "Die Dateien des Abbilds ließen sich nicht lesen."); }
    else x->rc = encode_index(&x->w, &x->idx, &x->idx_len, &x->files, &x->coll, x->why, sizeof(x->why));
  }
  free_rows(&x->w);
  imgr_close(r);
  return NULL;
}

static int
run_on_stack(void *(*fn)(void *), void *arg, size_t stack) {
  pthread_t th;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setstacksize(&at, stack);
  int rc = pthread_create(&th, &at, fn, arg);
  pthread_attr_destroy(&at);
  if(rc != 0) return -1;
  pthread_join(th, NULL);
  return 0;
}

int
ps5tm_ampr_image_busy(const char *title_id, const char *image, char *why, size_t why_len) {
  if(why && why_len) why[0] = 0;
  if(ps5tm_kraken_image_held(image)) { snprintf(why, why_len, "Kraken Mount hat das Abbild inzwischen eingehängt."); return EBUSY; }
  ps5tm_smp_forget();
  ps5tm_smp_game_t g;
  if(title_id && title_id[0] && ps5tm_smp_find(title_id, &g) == 0 && g.mounted) {
    snprintf(why, why_len, "ShadowMountPlus hat das Abbild inzwischen wieder eingehängt.");
    return EBUSY;
  }
  if(title_id && title_id[0] && ps5tm_procmgr_title_running(title_id) == 1) {
    snprintf(why, why_len, "Das Spiel wurde inzwischen gestartet; das Abbild bleibt unverändert. Bitte das Spiel beenden und noch einmal.");
    return EPERM;
  }
  return 0;
}

/* The index of the image, built from what the image holds and written into it. 0, or an errno with the reason in c->why; *untouched says
   whether the image is as it was. */
static int
index_into_image(const char *image, const char *upper, ai_ctx_t *c, int *untouched) {
  *untouched = 1;
  ai_direct_t *x = calloc(1, sizeof(*x));
  if(!x) { snprintf(c->why, sizeof(c->why), "Kein Speicher."); return ENOMEM; }
  x->image = image;
  x->upper = upper ? upper : "";
  int rc;
  {
    /* a journal of a broken-off run first: what is read below must be the image as it is */
    char jw[300] = "";
    const int jr = imged_recover(image, jw, sizeof(jw));
    if(jr < 0) { *untouched = 0; rc = EIO; snprintf(c->why, sizeof(c->why), "%s", jw[0] ? jw : "Das Undo-Journal neben dem Abbild ist nicht lesbar."); goto out; }
    if(jr > 0) snprintf(c->note, sizeof(c->note), "%s", jw);
  }
  if(run_on_stack(ai_direct_thread, x, 1024 * 1024) != 0) { rc = EAGAIN; snprintf(c->why, sizeof(c->why), "Der Vorgang ließ sich nicht starten."); goto out; }
  if(x->packs) { rc = EPERM; snprintf(c->why, sizeof(c->why), "%s", x->packs == 2 ? AI_WHY_IMG_ZSTD : AI_WHY_IMG_LZ4); goto out; }
  if(x->rc) { rc = x->rc; snprintf(c->why, sizeof(c->why), "%s", x->why); goto out; }
  phase("Der Index wird ins Abbild geschrieben");
  char ew[400] = "";
  int err = 0;
  imged_t *e = imged_open(image, &err, ew, sizeof(ew));
  if(!e) { rc = err ? err : EIO; snprintf(c->why, sizeof(c->why), "%s", ew[0] ? ew : "Das Abbild lässt sich nicht zum Schreiben öffnen."); goto out; }
  if(ew[0]) snprintf(c->note, sizeof(c->note), "%s", ew);           /* a broken-off run of before was put back */
  rc = 0;
  if(x->old) rc = imged_put(e, AI_NAME ".bak", x->old, x->old_len);
  if(!rc) rc = imged_put(e, AI_NAME, x->idx, (size_t)x->idx_len);
  if(!rc) {
    char bw[200];
    const int busy = ps5tm_ampr_image_busy(c->a ? c->a->id : "", image, bw, sizeof(bw));
    if(busy) { snprintf(c->why, sizeof(c->why), "%s", bw); imged_close(e); rc = busy; goto out; }
  }
  if(!rc) rc = imged_commit(e);
  if(rc) {
    *untouched = !imged_damaged(e);
    snprintf(c->why, sizeof(c->why), "%s", imged_why(e)[0] ? imged_why(e) : strerror(rc));
  } else {
    c->files = x->files;
    c->coll = x->coll;
  }
  imged_close(e);
out:
  free(x->idx);
  free(x->old);
  free(x);
  return rc;
}

/* ShadowMountPlus has let the image go: up to 15 s for its list to say so. */
static int
smp_wait_unmounted(const char *id) {
  for(int i = 0; i < 60; i++) {
    ps5tm_smp_forget();
    ps5tm_smp_game_t g;
    if(ps5tm_smp_find(id, &g) == 0 && !g.mounted) return 1;
    usleep(250 * 1000);
  }
  return 0;
}

/* The job straight in the image file. 0 done; -1 not this way (dwhy says why): the caller takes the way through ShadowMountPlus, the image
   is as it was; > 0 an errno with the reason in c->why, and nothing else is to be tried (the game lies in packs, or the image could not be put
   back after a failed write). */
static int
direct_job(const ai_args_t *a, ai_ctx_t *c, const ps5tm_libdel_t *li, const ps5tm_smp_game_t *s0, const char *upper, char *dwhy, size_t dn) {
  dwhy[0] = 0;
  if(ps5tm_kraken_image_held(li->path)) { snprintf(dwhy, dn, "Kraken Mount hat das Abbild eingehängt."); return -1; }
  const int was_mounted = s0->mounted;
  const int was_held = ps5tm_smphold_is_held(a->id);
  char err[300] = "";
  if(was_mounted) {
    phase("ShadowMountPlus gibt das Abbild zum Schreiben frei");
    if(smp_mount(a->id, "/games/unmount", NULL, err, sizeof(err)) != 0 || !smp_wait_unmounted(a->id)) {
      snprintf(dwhy, dn, "ShadowMountPlus hat das Abbild nicht freigegeben (%s).", err[0] ? err : "ohne Angabe");
      ps5tm_smp_forget();
      ps5tm_smp_game_t g;
      if(ps5tm_smp_find(a->id, &g) == 0 && !g.mounted && smp_mount_tries(a->id, NULL, err, sizeof(err)) == 0 && !was_held) ps5tm_smphold_note(a->id, 0);
      return -1;
    }
  }
  int rc, untouched = 1;
  ps5tm_image_write_begin();                 /* the .undo it makes is not a left-over one (imgundo.c) */
  if(a->emu) {
    const int pg = !strcmp(a->lib, "playgo");
    phase(!strcmp(a->op, "apply") ? (pg ? "Die PlayGo-Datei wird ins Abbild geschrieben" : "Die APR-EMU-Datei wird ins Abbild geschrieben")
                                  : (pg ? "Die PlayGo-Datei im Abbild wird zurückgesetzt" : "Die APR-EMU-Datei im Abbild wird zurückgesetzt"));
    rc = ps5tm_amprlib_run_image(a->lib, a->op, a->id, li->path, a->store, c->note, sizeof(c->note), c->why, sizeof(c->why), &untouched);
  } else {
    phase("Die Dateien des Abbilds werden gelesen");
    rc = index_into_image(li->path, upper, c, &untouched);
  }
  ps5tm_image_write_end();
  if(ps5tm_image_undo_there(li->path)) ps5tm_imgsearch_again(li->path);   /* it could not be put back: the search tries again (imgsearch.c) */
  /* ShadowMountPlus may have mounted it on its own meanwhile (its scanner): that view is of before. Let go, then as before the job. */
  ps5tm_smp_forget();
  ps5tm_smp_game_t g;
  if(ps5tm_smp_find(a->id, &g) == 0 && g.mounted) {
    if(smp_mount(a->id, "/games/unmount", NULL, err, sizeof(err)) == 0) (void)smp_wait_unmounted(a->id);
    else PS5TM_WARN("ampr_unmount_failed", "Das Abbild von %s ließ sich nicht wieder freigeben: %s", a->id, err);
  }
  if(rc && !untouched) {
    /* the image may be half written: it is not mounted again (a game would read a broken file system) */
    PS5TM_WARN("ampr_image_damaged", "Das Abbild von %s kann halb geschrieben sein und bleibt ausgehängt: %s", a->id, c->why);
    char t[sizeof(c->note)];
    snprintf(t, sizeof(t), "%s%sDas Abbild bleibt ausgehängt, weil es halb geschrieben sein kann.", c->note, c->note[0] ? " " : "");
    snprintf(c->note, sizeof(c->note), "%s", t);
  } else if(was_mounted) {
    phase("ShadowMountPlus hängt das Abbild wieder ein");
    if(smp_mount_tries(a->id, NULL, err, sizeof(err)) == 0) {
      if(!was_held) ps5tm_smphold_note(a->id, 0);           /* the mount went through ps5tm_smp_call, which wrote it down as the app's */
    } else {
      PS5TM_WARN("ampr_remount_failed", "ShadowMountPlus hängt das Abbild von %s nicht wieder ein: %s", a->id, err);
      char t[sizeof(c->note)];
      snprintf(t, sizeof(t), "%s%sShadowMountPlus hat das Abbild danach nicht wieder eingehängt (%s).", c->note, c->note[0] ? " " : "", err[0] ? err : "ohne Angabe");
      snprintf(c->note, sizeof(c->note), "%s", t);
    }
  }
  ps5tm_smp_forget();
  if(!rc) return 0;
  if(!untouched || rc == EPERM || rc == ECANCELED) return rc;
  snprintf(dwhy, dn, "%s", c->why[0] ? c->why : strerror(rc));
  c->why[0] = 0;
  c->note[0] = 0;
  return -1;
}

/* One step of a job (the APR-EMU/PlayGo file, or the index) on one game: 0, or -1 with the reason in fail. */
static int
ai_run(const ai_args_t *a, ai_ctx_t *c, char *fail, size_t fail_len) {
  ai_ctx_t ctx;
  memset(&ctx, 0, sizeof(ctx));
  ctx.a = a;
  char direct_why[400] = "";                 /* why the job did not go straight into the image (then the way through ShadowMountPlus) */
  ps5tm_libdel_t li;
  if(ps5tm_library_delete_info(a->id, &li) != 0) { snprintf(fail, fail_len, "Das Spiel ist nicht mehr in der Liste."); return -1; }
  int rc;
  char place[10] = "game", pwhy[200] = "";
  if(a->emu && ps5tm_amprlib_place(a->lib, a->id, a->prefer, place, sizeof(place), pwhy, sizeof(pwhy)) != 0) { snprintf(fail, fail_len, "Das Spiel ist nicht mehr in der Liste."); return -1; }
  if(a->emu && !strcmp(place, "backport")) {
    /* a compressed .ffpfsc, an existing backport folder or the person's choice: nothing is mounted, the game stays untouched. Files may be copied out
       of the image, so a change in it that broke off goes back first (imgundo.c, 17.12.2026) */
    if(ps5tm_image_settle(li.path, fail, fail_len) != 0) return -1;
    rc = root_job(NULL, &ctx);
  } else if(!strcmp(li.format, "folder")) {
    ctx.folder = 1;
    rc = root_job(li.path, &ctx);
  } else {
    ps5tm_smp_game_t s;
    if(ps5tm_smp_find(a->id, &s) != 0) { snprintf(fail, fail_len, "ShadowMountPlus kennt das Spiel gerade nicht."); return -1; }
    /* the index: into the backport folder from the start when the image cannot be written (.ffpfsc) or when that folder holds an index already
       (it would hide one in the image); else into the image, and into the backport folder when the image turns out full or read-only */
    char bp[AI_PATH] = "";
    const int bp_existed = !a->emu ? bp_dir_of(li.path, a->id, bp, sizeof(bp)) : 0;
    uint64_t bp_count = 0;
    int to_bp = !a->emu && (!strcmp(li.format, "ffpfsc") || (bp_existed && bp_has_index(bp, &bp_count, NULL)));
    /* the image and its backport folder lie on one drive: the job is a reader of it for an eject (drivegate.c) */
    const int gate = ps5tm_drive_enter(li.path);
    if(gate == 0) { snprintf(fail, fail_len, "Das Laufwerk wird gerade ausgeworfen. Bitte gleich noch einmal."); return -1; }
    if((!strcmp(li.format, "ffpkg") || !strcmp(li.format, "ffpfs")) && !to_bp) {
      const int dr = direct_job(a, &ctx, &li, &s, bp_existed ? bp : NULL, direct_why, sizeof(direct_why));
      if(dr == 0) {
        ps5tm_drive_leave(gate);
        PS5TM_INFO("ampr_direct", "%s von %s direkt ins Abbild geschrieben.", a->emu ? (!strcmp(a->lib, "playgo") ? "PlayGo-Datei" : "APR-EMU-Datei") : "AMPR-Index", a->id);
        *c = ctx;
        return 0;
      }
      if(dr > 0) {
        ps5tm_drive_leave(gate);
        snprintf(fail, fail_len, "%s", ctx.why[0] ? ctx.why : strerror(dr));
        return -1;
      }
      PS5TM_INFO("ampr_direct_fallback", "Direkt ins Abbild von %s geht nicht (%s): der Weg über ShadowMountPlus.", a->id, direct_why);
      ps5tm_smp_forget();
      if(ps5tm_smp_find(a->id, &s) != 0) { ps5tm_drive_leave(gate); snprintf(fail, fail_len, "ShadowMountPlus kennt das Spiel gerade nicht."); return -1; }
    }
    /* not the direct way (it takes a broken-off change back itself): never an index of a half-written image (imgundo.c, 17.12.2026) */
    if(ps5tm_image_settle(li.path, fail, fail_len) != 0) { ps5tm_drive_leave(gate); return -1; }
    int was_mounted = s.mounted;
    const int was_held = ps5tm_smphold_is_held(a->id);       /* the app held it already (button "Einhängen"): it stays held */
    char err[300] = "";
    phase(to_bp ? "ShadowMountPlus hängt das Abbild zum Lesen ein" : "ShadowMountPlus hängt das Abbild zum Schreiben ein");
    int mounted = smp_mount_tries(a->id, to_bp ? "ro" : "rw", err, sizeof(err)) == 0;
    int rw_refused = 0;
    if(!mounted && !to_bp && !a->emu) {
      /* not for writing: read-only, and the index goes to the backport folder (the image stays as it was) */
      PS5TM_INFO("ampr_index_backport_fallback", "ShadowMountPlus hängt das Abbild von %s nicht zum Schreiben ein (%s): der AMPR-Index kommt in den Backport-Ordner %s.",
                 a->id, err[0] ? err : "ohne Angabe", bp);
      phase("ShadowMountPlus hängt das Abbild zum Lesen ein");
      mounted = smp_mount_tries(a->id, "ro", err, sizeof(err)) == 0;
      to_bp = rw_refused = 1;
    }
    if(!mounted) {
      char e[400];
      snprintf(e, sizeof(e), to_bp ? "ShadowMountPlus hat das Abbild nicht eingehängt (%s)." : "ShadowMountPlus hat das Abbild nicht zum Schreiben eingehängt (%s).",
               err[0] ? err : "ohne Angabe");
      ps5tm_drive_leave(gate);
      snprintf(fail, fail_len, "%s", e);
      return -1;
    }
    /* where it is mounted: up to 15 s for the mount point */
    char where[256] = "";
    for(int i = 0; i < 60; i++) {
      ps5tm_smp_forget();
      struct stat st;
      if(ps5tm_smp_find(a->id, &s) == 0 && s.runtime_path[0] == '/' && strcmp(s.runtime_path, s.path) &&
         stat(s.runtime_path, &st) == 0 && S_ISDIR(st.st_mode)) {
        snprintf(where, sizeof(where), "%s", s.runtime_path);
        break;
      }
      usleep(250 * 1000);
    }
    rc = -1;
    /* an image that holds LZ4 or zstd packs: its index belongs to exactly those packs, as in a folder (core audit 01.12.2026: only the
       folder branch refused; rebuilt from the pack files, the game no longer found its files) */
    const int packed = !a->emu && where[0] ? ps5tm_lz4_packed_dir(where) : 0;
    if(!where[0]) snprintf(ctx.why, sizeof(ctx.why), "Das eingehängte Abbild war nicht zu finden.");
    else if(packed) {
      snprintf(ctx.why, sizeof(ctx.why), "%s", packed == 2 ? AI_WHY_IMG_ZSTD : AI_WHY_IMG_LZ4);
    } else if(to_bp) {
      rc = index_into_backport(where, &ctx, bp, bp_existed);
      if(!rc) snprintf(ctx.note, sizeof(ctx.note), "%s",
                       !strcmp(li.format, "ffpfsc") ? "Ein komprimiertes Abbild lässt sich nicht beschreiben, deshalb liegt der Index im Backport-Ordner. ShadowMountPlus legt ihn beim Spielstart über das Abbild."
                       : rw_refused ? "ShadowMountPlus hat das Abbild nicht zum Schreiben eingehängt, deshalb liegt der Index im Backport-Ordner. Es legt ihn beim Spielstart über das Abbild."
                                    : "Im Backport-Ordner lag schon ein Index; er ist erneuert. ShadowMountPlus legt ihn beim Spielstart über das Abbild.");
    } else {
      if(!a->emu && bp_existed) snprintf(ctx.upper, sizeof(ctx.upper), "%s", bp);
      rc = root_job(where, &ctx);
      ctx.upper[0] = 0;
      const int ro = rc == EROFS || rc == EACCES || rc == EPERM;
      if(!a->emu && (rc == ENOSPC || ro)) {
        /* nothing was put in place (the index is written beside it and renamed at the end): it goes to the backport folder, the image stays as it was */
        phase(rc == ENOSPC ? "Das Abbild ist voll: Der Index kommt in den Backport-Ordner" : "Das Abbild ist nur lesbar: Der Index kommt in den Backport-Ordner");
        PS5TM_INFO("ampr_index_backport_fallback", "Das Abbild von %s %s: der AMPR-Index kommt in den Backport-Ordner %s.", a->id,
                   rc == ENOSPC ? "hat keinen freien Platz" : "ist nur zum Lesen eingehängt", bp);
        const int full = rc == ENOSPC;
        rc = index_into_backport(where, &ctx, bp, bp_existed);
        if(!rc) snprintf(ctx.note, sizeof(ctx.note), "%s", full ? "Das Abbild hat keinen freien Platz mehr, deshalb liegt der Index im Backport-Ordner. ShadowMountPlus legt ihn beim Spielstart über das Abbild."
                                                                : "ShadowMountPlus hängt dieses Abbild nur zum Lesen ein, deshalb liegt der Index im Backport-Ordner. Es legt ihn beim Spielstart über das Abbild.");
      } else if(ro && a->emu) {
        snprintf(ctx.why, sizeof(ctx.why), !strcmp(a->lib, "playgo") ? "ShadowMountPlus hat das Abbild nur zum Lesen eingehängt. Die PlayGo-Datei lässt sich so nicht ändern."
                                                                      : "ShadowMountPlus hat das Abbild nur zum Lesen eingehängt. Die APR-EMU-Datei lässt sich so nicht ändern.");
      }
    }
    if(!was_mounted) {
      phase("Das Abbild wird wieder freigegeben");
      if(smp_mount(a->id, "/games/unmount", NULL, err, sizeof(err)) != 0)
        PS5TM_WARN("ampr_unmount_failed", "Das Abbild von %s ließ sich nicht wieder freigeben: %s", a->id, err);
    } else {
      /* It was mounted before the job and stays so: the mount above went through ps5tm_smp_call, which wrote it down as one the app
         holds, and the watcher would unmount a game that was never the app's to unmount. Written off (no unmount). */
      if(!was_held) ps5tm_smphold_note(a->id, 0);
    }
    ps5tm_smp_forget();
    /* The image has no room left (images are made as big as their content) or ShadowMountPlus mounts it read-only (a .ffpkg, console test
       05.12.2026): the file goes to the backport folder instead, next to the image, which leaves the image alone. Not when the person chose
       "in the image" on purpose, and only when nothing was written (ENOSPC at the first step, or a file that did not fit). EPERM stays out:
       amprlib.c answers it for a game in packs, which the backport folder would refuse as well. */
    const int emu_ro = rc == EROFS || rc == EACCES;
    if((rc == ENOSPC || emu_ro) && a->emu && !strcmp(a->op, "apply") && strcmp(a->prefer, "game")) {
      char pl[10] = "", pw[240] = "";
      if(ps5tm_amprlib_place(a->lib, a->id, "backport", pl, sizeof(pl), pw, sizeof(pw)) == 0 && !strcmp(pl, "backport") && !pw[0]) {
        phase(emu_ro ? "Das Abbild ist nur lesbar: Die Datei kommt in den Backport-Ordner" : "Das Abbild ist voll: Die Datei kommt in den Backport-Ordner");
        PS5TM_INFO("ampr_emu_backport_fallback", "Das Abbild von %s %s: %s-Datei kommt in den Backport-Ordner.", a->id,
                   emu_ro ? "ist nur zum Lesen eingehängt" : "hat keinen freien Platz", !strcmp(a->lib, "playgo") ? "PlayGo" : "APR-EMU");
        ctx.why[0] = 0;
        ctx.note[0] = 0;
        rc = root_job(NULL, &ctx);
        if(rc == 0) {
          char t[sizeof(ctx.note)];
          /* amprlib.c's note says already that the file lies in the backport folder */
          snprintf(t, sizeof(t), "%s %s", emu_ro ? "ShadowMountPlus hängt dieses Abbild nur zum Lesen ein." : "Das Abbild hat keinen freien Platz mehr.",
                   ctx.note[0] ? ctx.note : "Die Datei liegt im Backport-Ordner.");
          snprintf(ctx.note, sizeof(ctx.note), "%s", t);
        }
      }
    }
    ps5tm_drive_leave(gate);
  }
  if(rc) {
    snprintf(fail, fail_len, "%s", ctx.why[0] ? ctx.why : (a->emu ? (!strcmp(a->lib, "playgo") ? "Die PlayGo-Datei ließ sich nicht ändern." : "Die APR-EMU-Datei ließ sich nicht ändern.") : "Das Verzeichnis ließ sich nicht bauen."));
    return -1;
  }
  if(direct_why[0]) {
    char t[sizeof(ctx.note)];
    snprintf(t, sizeof(t), "Direkt ins Abbild ging es nicht (%s).%s%s", direct_why, ctx.note[0] ? " " : "", ctx.note);
    snprintf(ctx.note, sizeof(ctx.note), "%s", t);
  }
  *c = ctx;
  return 0;
}

/* After an APR-EMU file went in, the index of the game is built again in the same job (05.12.2026, wish of the user: one step instead of
   two). Always anew: the new file has another size than the one an old index names. A game in packs keeps its index (it belongs to the
   packs), and an index that cannot be built leaves the file in place; the note says so. */
static void
index_after_emu(const ai_args_t *a, ai_ctx_t *ctx) {
  int http = 200;
  cJSON *info = ps5tm_ampr_info(a->id, &http);
  char why[300] = "";
  int can = 0;
  if(info) {
    can = cJSON_IsTrue(cJSON_GetObjectItem(info, "can_build"));
    const cJSON *w = cJSON_GetObjectItem(info, "why");
    if(cJSON_IsString(w)) snprintf(why, sizeof(why), "%s", w->valuestring);
    cJSON_Delete(info);
  }
  char add[500];
  ai_ctx_t ic;
  memset(&ic, 0, sizeof(ic));
  if(!can) {
    snprintf(ctx->idx_why, sizeof(ctx->idx_why), "%s", why[0] ? why : "Für dieses Spiel geht das nicht.");
    ctx->idx_after = 2;
    snprintf(add, sizeof(add), "Der AMPR-Index wurde nicht neu gebaut: %s", ctx->idx_why);
  } else {
    ai_args_t ia;
    memset(&ia, 0, sizeof(ia));
    snprintf(ia.id, sizeof(ia.id), "%s", a->id);
    phase("Der AMPR-Index wird neu gebaut");
    char fail[400] = "";
    if(ai_run(&ia, &ic, fail, sizeof(fail)) == 0) {
      snprintf(add, sizeof(add), "Der AMPR-Index ist neu gebaut (%u Dateien).%s%s", ic.files, ic.note[0] ? " " : "", ic.note);
      PS5TM_INFO("ampr_index_built", "AMPR-Index für %s nach dem Einbau gebaut: %u Dateien.", a->id, ic.files);
      ctx->files = ic.files;
      ctx->coll = ic.coll;
      ctx->idx_after = 1;
    } else {
      snprintf(ctx->idx_why, sizeof(ctx->idx_why), "%s", fail);
      ctx->idx_after = 2;
      snprintf(add, sizeof(add), "Der AMPR-Index ließ sich nicht neu bauen: %s", fail);
      PS5TM_WARN("ampr_index_failed", "AMPR-Index von %s nach dem Einbau nicht gebaut: %s", a->id, fail);
    }
  }
  char t[sizeof(ctx->note)];
  snprintf(t, sizeof(t), "%s%s%s", ctx->note, ctx->note[0] ? " " : "", add);
  snprintf(ctx->note, sizeof(ctx->note), "%s", t);
}

static void *
ai_thread(void *arg) {
  ai_args_t *a = arg;
  ps5tm_powerguard_hold();
  ai_ctx_t ctx;
  memset(&ctx, 0, sizeof(ctx));
  char fail[400] = "";
  if(ai_run(a, &ctx, fail, sizeof(fail)) != 0) { finish(AI_FAILED, fail); goto out; }
  if(a->emu && !strcmp(a->op, "apply") && !strcmp(a->lib, "ampr") && !__atomic_load_n(&g_cancel, __ATOMIC_ACQUIRE)) index_after_emu(a, &ctx);
  pthread_mutex_lock(&g_lock);
  g_job.files = ctx.files;
  g_job.collisions = ctx.coll;
  g_job.idx_after = ctx.idx_after;
  snprintf(g_job.idx_why, sizeof(g_job.idx_why), "%s", ctx.idx_why);
  snprintf(g_job.note, sizeof(g_job.note), "%s", ctx.note);
  if(a->emu && !strcmp(a->op, "apply") && !strcmp(a->lib, "ampr"))
    g_job.warn_level = ps5tm_amprlib_ng_warning(a->store, g_job.warn, sizeof(g_job.warn));
  int ng_warn = g_job.warn_level == 2;
  char warn_key[24];
  snprintf(warn_key, sizeof(warn_key), "%s", ps5tm_amprlib_smp_key());       /* like the warning above, it reads the config.ini */
  if(g_job.warn[0]) snprintf(g_job.warn_key, sizeof(g_job.warn_key), "%s", warn_key);
  pthread_mutex_unlock(&g_lock);
  /* the full-screen app and the console itself see it too, not only the browser window */
  if(ng_warn) ps5tm_notify("AMPR EMU NG eingebaut: In ShadowMountPlus %s=0 setzen, sonst wird die Datei beim Spielstart ersetzt.", warn_key);
  ps5tm_library_forget();
  if(a->emu) PS5TM_INFO("ampr_emu_changed", "%s-Datei von %s geändert (%s%s%s).", !strcmp(a->lib, "playgo") ? "PlayGo" : "APR-EMU", a->id, a->op,
                         a->store[0] ? " " : "", a->store);
  else PS5TM_INFO("ampr_index_built", "AMPR-Index für %s gebaut: %u Dateien%s.", a->id, ctx.files, ctx.coll ? " (Namen, die sich nur in Groß-/Kleinschreibung unterscheiden, einmal genommen)" : "");
  finish(AI_DONE, NULL);
out:
  ps5tm_powerguard_release();
  free(a);
  return NULL;
}

/* The index header inside an image. The reading goes through imgread.c (it needs more stack than a connection thread
 * has), so it runs in a short thread of its own with a bigger stack, like the probe in library.c does. */
typedef struct { char path[256]; uint8_t h[48]; long got; int packs; } ai_img_t;

static void *
ai_img_thread(void *arg) {
  ai_img_t *x = arg;
  x->got = -1;
  imgr_t *r = imgr_open(x->path, NULL, 0);
  if(r) {
    x->got = imgr_pread(r, "/" AI_NAME, 0, x->h, sizeof(x->h));
    uint8_t probe[1];
    /* the packs of the game, numbered as ps5tm_lz4_packed_dir does for a folder: 2 = zstd, 1 = LZ4 */
    if(imgr_pread(r, "/ampr_zstd.index", 0, probe, 1) >= 0) x->packs = 2;
    else if(imgr_pread(r, "/ampr_assets.index", 0, probe, 1) >= 0) x->packs = 1;
    imgr_close(r);
  }
  return NULL;
}

/* 0 and *count when the image holds a valid index. *packs (in every case): 2 when the game in it lies in zstd packs, 1 in LZ4 packs, else 0. */
static int
ai_img_header(const char *path, uint64_t *count, int *packs) {
  ai_img_t *x = calloc(1, sizeof(*x));
  if(!x) return -1;
  snprintf(x->path, sizeof(x->path), "%s", path);
  x->got = -1;
  *packs = 0;
  pthread_t th;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setstacksize(&at, 512 * 1024);
  int rc = -1;
  if(pthread_create(&th, &at, ai_img_thread, x) == 0) {
    pthread_join(th, NULL);
    rc = x->got == (long)sizeof(x->h) && header_count(x->h, sizeof(x->h), count) == 0 ? 0 : -1;
    *packs = x->packs;
  }
  pthread_attr_destroy(&at);
  free(x);
  return rc;
}

/* One result of the index check as a JSON object: the numbers of the pack index and what AMPR EMU NG of version `ng` needs of its index memory. */
static void
index_check_json(cJSON *o, const char *key, const char *kind, const char *ng, uint64_t files, uint64_t chunks, uint64_t volumes, uint64_t ids,
                 const ps5tm_need_t *nd, uint64_t limit) {
  cJSON *c = cJSON_AddObjectToObject(o, key);
  if(!c) return;
  cJSON_AddStringToObject(c, "kind", kind);
  cJSON_AddStringToObject(c, "ng_version", ng);
  cJSON_AddNumberToObject(c, "files", (double)files);
  cJSON_AddNumberToObject(c, "chunks", (double)chunks);
  cJSON_AddNumberToObject(c, "volumes", (double)volumes);          /* LZ4: the packs */
  cJSON_AddNumberToObject(c, "ids", (double)(ids ? ids : files));
  cJSON_AddNumberToObject(c, "need_bytes", (double)nd->need);
  cJSON_AddNumberToObject(c, "room_bytes", (double)nd->room);        /* 0.4.0: index memory left after ampr_emu.index; 0.4.1: the 80 MiB */
  cJSON_AddNumberToObject(c, "headroom_bytes", (double)nd->headroom);
  cJSON_AddNumberToObject(c, "limit_bytes", (double)limit);
  cJSON_AddBoolToObject(c, "paged", nd->paged);
  cJSON_AddBoolToObject(c, "over", nd->over);
  cJSON_AddStringToObject(c, "state", ps5tm_need_state(nd));
}

/* The packs of a game folder against the index memory of AMPR EMU NG (indexlimit.c, 14.11.2026, 0.4.1 on 15.11.2026, 0.5.0 on 20.11.2026, 0.5.2 on 05.12.2026, 0.5.3 on 10.12.2026, 0.5.4 on 17.12.2026): NG serves no packed file when
   the tables of the pack index do not fit the memory it sets aside for them (v0.4.0: Final Fantasy XVI 49 MiB, Demon's Souls 62 MiB; ampr-emu-ng
   issues #67, #61, #53: the game then does not start). The numbers come from the 128-byte header of ampr_zstd.index (or ampr_assets.index, the LZ4 pack;
   NG takes the zstd one when both exist) and from ampr_emu.index, all read anyway. `ids` is the AMPRIDX3 count when the game has one, else 0;
   `ampr_bytes` the size of ampr_emu.index. Adds "index_check" (the newest version the app ships, 0.5.4 since 17.12.2026, 0.5.3 from 10.12.2026, 0.5.2 from 05.12.2026, 0.5.1 from 24.11.2026, 0.5.0 before: the view of all files and the pack tables
   in the 80 MiB of index memory) to o (the second version the app ships, 0.5.3, has the same layout; 0.5.1 changed only the debug pool's cache, 0.5.2 only how many fds it keeps, 0.5.3 and 0.5.4 neither the view nor the memory; nothing when the
   game has no pack. The 0.4.0 formulas are checked with the maintainers of ampr-emu-ng; the 0.4.1 ones are read from its source and hold for 0.5.0 (same
   80 MiB, same 32-byte file rows, dir_of still transient: rt/index_view.rs of v0.5.0) (what is
   estimated is named in indexlimit.c). Both are an estimate in the margins ("state": ok, tight, over). */
static void
pack_check(const char *dir, uint64_t ids, long long ampr_bytes, cJSON *o) {
  uint8_t h[128];
  struct stat st;
  char p[AI_PATH];
  uint64_t abytes = ampr_bytes > 0 ? (uint64_t)ampr_bytes : 0;
  ps5tm_need_t nd41;
  uint64_t files = 0, chunks = 0, volumes = 0;
  const char *kind = NULL;

  snprintf(p, sizeof(p), "%s/ampr_zstd.index", dir);
  int fd = open(p, O_RDONLY | O_NONBLOCK);
  if(fd >= 0) {
    ps5tm_zstd_index_t ix;
    if(fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && pread(fd, h, sizeof(h), 0) == (ssize_t)sizeof(h) && ps5tm_zstd_header(h, sizeof(h), &ix) == 0) {
      ix.ids = ids;
      ix.index_bytes = (uint64_t)st.st_size;
      ix.ampr_bytes = abytes;
      ps5tm_zstd_need_041(&ix, &nd41);
      files = ix.files; chunks = ix.chunks; volumes = ix.volumes;
      kind = "zstd";
    }
    close(fd);
  }
  if(!kind) {
    snprintf(p, sizeof(p), "%s/ampr_assets.index", dir);
    fd = open(p, O_RDONLY | O_NONBLOCK);
    if(fd >= 0) {
      if(fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && pread(fd, h, sizeof(h), 0) == (ssize_t)sizeof(h) &&
         ps5tm_lz4_header(h, sizeof(h), &files, &chunks, &volumes) == 0) {
        ps5tm_lz4_need_041(files, chunks, volumes, ids, &nd41);
        kind = "lz4";
      }
      close(fd);
    }
  }
  if(!kind) return;
  index_check_json(o, "index_check", kind, "0.5.4", files, chunks, volumes, ids, &nd41, PS5TM_NG041_INDEX_MEMORY);
}

/* What the page shows for a game: where its data lies, whether it has an index, and whether one can be built. */
cJSON *
ps5tm_ampr_info(const char *id, int *http) {
  *http = 200;
  ps5tm_libdel_t li;
  if(!id || ps5tm_library_delete_info(id, &li) != 0) { *http = 404; return NULL; }
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "id", id);
  cJSON_AddStringToObject(o, "name", li.name);
  cJSON_AddStringToObject(o, "format", li.format);
  uint8_t h[48];
  uint64_t count = 0;
  int have = 0;
  long mtime = 0;
  long long ampr_bytes = 0;
  const char *why = NULL;
  int can = 0;
  if(!strcmp(li.format, "folder")) {
    char p[AI_PATH];
    snprintf(p, sizeof(p), "%s/%s", li.path, AI_NAME);
    int fd = open(p, O_RDONLY | O_NONBLOCK);
    if(fd >= 0) {
      struct stat st;
      if(fstat(fd, &st) == 0) { mtime = (long)st.st_mtime; ampr_bytes = (long long)st.st_size; }
      if(pread(fd, h, sizeof(h), 0) == (ssize_t)sizeof(h) && header_count(h, sizeof(h), &count) == 0) have = 1;
      close(fd);
    }
    /* the one the game sees: an index in the backport folder hides it until the next build */
    char bp[AI_PATH];
    if(ps5tm_ampr_upper(li.path, id, bp, sizeof(bp))) {
      cJSON_AddStringToObject(o, "backport_dir", bp);
      if(bp_has_index(bp, &count, &mtime)) have = 1;
    }
    pack_check(li.path, have ? count : 0, ampr_bytes, o);
    can = 1;
    const int packed = ps5tm_lz4_packed_dir(li.path);
    if(packed) {
      can = 0;
      why = packed == 2 ? "Gesperrt, solange das Spiel in zstd-Paketen liegt: Die Pakete gehören zu genau diesem Index. Zuerst „zstd entpacken“."
                        : "Gesperrt, solange das Spiel in LZ4-Paketen liegt: Die Pakete gehören zu genau diesem Index. Zuerst „LZ4 entpacken“.";
    }
  } else if(is_image_format(li.format) || !strcmp(li.format, "ffpfsc")) {
    int packs = 0;
    /* the index the game sees: the one in the backport folder when it has one (ShadowMountPlus lays that folder over the image), else the image's */
    char bp[AI_PATH] = "";
    uint64_t img_count = 0;
    const int gate = ps5tm_drive_enter(li.path);          /* -1 not a removable drive, 0 being ejected: nothing is read then */
    const int bp_there = gate != 0 && bp_dir_of(li.path, id, bp, sizeof(bp));
    const int in_bp = bp_there && bp_has_index(bp, &count, &mtime);
    const int in_img = gate != 0 && ai_img_header(li.path, &img_count, &packs) == 0;
    ps5tm_drive_leave(gate);
    if(in_bp) have = 1;
    else if(in_img) { have = 1; count = img_count; }
    const int compressed = !strcmp(li.format, "ffpfsc");
    cJSON_AddStringToObject(o, "index_place", in_bp || compressed ? "backport" : "image");
    if(bp[0] && (bp_there || compressed)) cJSON_AddStringToObject(o, "backport_dir", bp);
    if(gate == 0) why = "Das Laufwerk wird gerade ausgeworfen.";
    /* packs in the image (console test 01.12.2026: the plan said "can be built", and the job refused after mounting the image for writing) */
    else if(packs) why = packs == 2 ? AI_WHY_IMG_ZSTD : AI_WHY_IMG_LZ4;
    else if(!li.smp) why = "Nur für Abbilder, die ShadowMountPlus verwaltet.";
    else if(!ps5tm_smp_available(NULL, 0)) why = "ShadowMountPlus antwortet gerade nicht.";
    else can = 1;
  } else {
    why = !strcmp(li.format, "pkg") ? "Installierte Spiele (PKG) haben keinen Spielordner, in den der Index käme."
        : li.kraken_pkg ? PS5TM_KRAKEN_WHY(li.kraken_pkg)
                                     : "Wo die Spieldaten liegen, ist nicht bekannt.";
  }
  cJSON_AddBoolToObject(o, "has_index", have);
  if(have) cJSON_AddNumberToObject(o, "files", (double)count);
  if(have && mtime) cJSON_AddNumberToObject(o, "mtime", (double)mtime);
  cJSON_AddBoolToObject(o, "can_build", can);
  if(why) cJSON_AddStringToObject(o, "why", why);
  return o;
}

static int
other_job(char *err, size_t n) {
  char w[160];
  if(ps5tm_jobs_busy_except(PS5TM_JOB_AMPR, 0, w, sizeof(w))) {
    snprintf(err, n, "%s. Bitte danach noch einmal.", w);
    return 1;
  }
  return 0;
}

static int ai_start(const char *kind, const char *lib, const char *op, const char *store, const char *id, const char *prefer, char *err, size_t n);

int
ps5tm_ampr_start(const char *id, char *err, size_t n) {
  return ai_start("index", "", "", "", id, "", err, n);
}

/* The APR-EMU or PlayGo file of a game (amprlib.c; lib "ampr" or "playgo"): op "apply" (store = the version's file name),
   "restore" or "remove". */
int
ps5tm_ampr_emu_start(const char *lib, const char *op, const char *store, const char *id, const char *place, char *err, size_t n) {
  if(!lib || !lib[0]) lib = "ampr";
  if(strcmp(lib, "ampr") && strcmp(lib, "playgo")) { snprintf(err, n, "Unbekannte Bibliothek."); return 400; }
  if(place && place[0] && strcmp(place, "game") && strcmp(place, "backport")) { snprintf(err, n, "Unbekannte Ablage."); return 400; }
  return ai_start("emu", lib, op, store, id, place ? place : "", err, n);
}

static int
ai_start(const char *kind, const char *lib, const char *op, const char *store, const char *id, const char *prefer, char *err, size_t n) {
  int emu = !strcmp(kind, "emu");
  char name[128];
  if(emu) {
    if(strcmp(op, "apply") && strcmp(op, "restore") && strcmp(op, "remove")) { snprintf(err, n, "Unbekannter Vorgang."); return 400; }
    if(!strcmp(op, "apply") && (!store || !store[0] || strchr(store, '/') || strlen(store) >= sizeof(((ai_args_t *)0)->store))) {
      snprintf(err, n, "Es fehlt die Version, die eingebaut werden soll.");
      return 400;
    }
    ps5tm_libdel_t li;
    if(!id || ps5tm_library_delete_info(id, &li) != 0) { snprintf(err, n, "Das Spiel ist nicht in der Liste."); return 404; }
    char place[10] = "", why[240] = "";
    /* the chosen place only counts for putting a file in; restoring and removing go where the file is */
    if(ps5tm_amprlib_place(lib, id, strcmp(op, "apply") ? "" : prefer, place, sizeof(place), why, sizeof(why)) != 0) { snprintf(err, n, "Das Spiel ist nicht in der Liste."); return 404; }
    if(!place[0] || why[0]) { snprintf(err, n, "%s", why[0] ? why : "Für dieses Spiel geht das nicht."); return 409; }
    snprintf(name, sizeof(name), "%s", li.name);
  } else {
    int http = 200;
    cJSON *info = ps5tm_ampr_info(id, &http);
    if(!info) { snprintf(err, n, "Das Spiel ist nicht in der Liste."); return 404; }
    int can = cJSON_IsTrue(cJSON_GetObjectItem(info, "can_build"));
    const cJSON *why = cJSON_GetObjectItem(info, "why");
    if(!can) { snprintf(err, n, "%s", cJSON_IsString(why) ? why->valuestring : "Für dieses Spiel geht das nicht."); cJSON_Delete(info); return 409; }
    snprintf(name, sizeof(name), "%s", cJSON_GetObjectItem(info, "name")->valuestring);
    cJSON_Delete(info);
  }
  if(ps5tm_procmgr_title_running(id) == 1) { snprintf(err, n, "Das Spiel läuft gerade. Bitte zuerst beenden."); return 409; }
  pthread_mutex_lock(&g_lock);
  if(g_job.state == AI_RUNNING) { pthread_mutex_unlock(&g_lock); snprintf(err, n, "Es wird gerade schon ein Index gebaut."); return 409; }
  memset(&g_job, 0, sizeof(g_job));
  g_job.state = AI_RUNNING;
  snprintf(g_job.kind, sizeof(g_job.kind), "%s", kind);
  snprintf(g_job.lib, sizeof(g_job.lib), "%s", lib);
  snprintf(g_job.op, sizeof(g_job.op), "%s", op);
  snprintf(g_job.store, sizeof(g_job.store), "%s", store ? store : "");
  snprintf(g_job.id, sizeof(g_job.id), "%s", id);
  snprintf(g_job.name, sizeof(g_job.name), "%s", name);
  snprintf(g_job.phase, sizeof(g_job.phase), "Wird vorbereitet");
  g_job.started_ms = ps5tm_mono_ms();
  __atomic_store_n(&g_cancel, 0, __ATOMIC_RELEASE);
  pthread_mutex_unlock(&g_lock);
  /* claim first, then ask the others (they do the same): of two starts at the same moment one gives way (review 19.10.2026) */
  if(other_job(err, n)) {
    pthread_mutex_lock(&g_lock);
    memset(&g_job, 0, sizeof(g_job));
    pthread_mutex_unlock(&g_lock);
    return 409;
  }
  ai_args_t *a = calloc(1, sizeof(*a));
  if(!a) { finish(AI_FAILED, "Kein Speicher."); snprintf(err, n, "Kein Speicher."); return 500; }
  snprintf(a->id, sizeof(a->id), "%s", id);
  a->emu = emu;
  snprintf(a->lib, sizeof(a->lib), "%s", lib);
  snprintf(a->op, sizeof(a->op), "%s", op);
  snprintf(a->store, sizeof(a->store), "%s", store ? store : "");
  snprintf(a->prefer, sizeof(a->prefer), "%s", !strcmp(op, "apply") && prefer ? prefer : "");
  pthread_t th;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
  pthread_attr_setstacksize(&at, 768 * 1024);
  int rc = pthread_create(&th, &at, ai_thread, a);
  pthread_attr_destroy(&at);
  if(rc != 0) { free(a); finish(AI_FAILED, "Der Vorgang ließ sich nicht starten."); snprintf(err, n, "Der Vorgang ließ sich nicht starten."); return 500; }
  if(emu) PS5TM_INFO("ampr_emu_start", "%s-Datei: %s von %s (%s).", !strcmp(lib, "playgo") ? "PlayGo" : "APR-EMU", op, name, id);
  else PS5TM_INFO("ampr_index_start", "AMPR-Index wird gebaut: %s (%s).", name, id);
  return 200;
}

cJSON *
ps5tm_ampr_status(void) {
  cJSON *o = cJSON_CreateObject();
  pthread_mutex_lock(&g_lock);
  static const char *const names[] = { "idle", "running", "done", "failed" };
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "state", names[g_job.state]);
  cJSON_AddStringToObject(o, "kind", g_job.kind);
  cJSON_AddStringToObject(o, "lib", g_job.lib);
  cJSON_AddStringToObject(o, "op", g_job.op);
  if(g_job.note[0]) cJSON_AddStringToObject(o, "note", g_job.note);
  if(g_job.warn[0]) {
    cJSON_AddStringToObject(o, "warn", g_job.warn);
    cJSON_AddNumberToObject(o, "warn_level", g_job.warn_level);
    cJSON_AddStringToObject(o, "warn_key", g_job.warn_key);
  }
  cJSON_AddBoolToObject(o, "active", g_job.state == AI_RUNNING);
  cJSON_AddStringToObject(o, "id", g_job.id);
  cJSON_AddStringToObject(o, "name", g_job.name);
  cJSON_AddStringToObject(o, "phase", g_job.phase);
  if(g_job.error[0]) cJSON_AddStringToObject(o, "error", g_job.error);
  cJSON_AddNumberToObject(o, "files", g_job.files);
  cJSON_AddNumberToObject(o, "collisions", g_job.collisions);
  if(g_job.idx_after) {
    cJSON_AddStringToObject(o, "index_after", g_job.idx_after == 1 ? "built" : "skipped");
    if(g_job.idx_why[0]) cJSON_AddStringToObject(o, "index_why", g_job.idx_why);
  }
  uint64_t end = g_job.state == AI_RUNNING ? ps5tm_mono_ms() : g_job.finished_ms;
  if(g_job.started_ms) cJSON_AddNumberToObject(o, "elapsed_s", (double)((end - g_job.started_ms) / 1000));
  pthread_mutex_unlock(&g_lock);
  return o;
}
