/* PS5 Cooling & System Center - Pro: ZIP and 7z archives for the file manager (archive.h, 21.12.2026). */
#include "archive.h"
#include "arcstream.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "third_party/libdeflate/libdeflate.h"
#include "third_party/lzma/7z.h"
#include "third_party/lzma/7zCrc.h"

#define ARC_MAX_ENTRIES 1000000u
#define ARC_MAX_NAME    4096u                          /* bytes (ZIP) or characters (7z) of one path */
#define ARC_NAME_BUF    (ARC_MAX_NAME * 3 + 4)
#define ARC_MAX_HEAD    (256u << 20)                   /* the list of an archive: no single piece of memory is larger */
#define ARC_HEAD_ALL    (384ull << 20)                 /* ... and all pieces of the lists of all open 7z archives together */
#define OUT_BUF         (256u << 10)

#define BROKEN   "Das Archiv ist beschädigt oder unvollständig."
#define NO_MEM   "Kein Speicher."
#define NO_READ  "Das Archiv ließ sich nicht lesen."
#define TOO_MANY "Das Archiv enthält zu viele Einträge (höchstens eine Million)."
#define NO_PART  "Ein Teil des Archivs fehlt. Alle Teile müssen im selben Ordner liegen."
#define LOCKED   "Das Archiv ist mit einem Kennwort geschützt. Solche Archive entpackt die App nicht."
#define BAD_NAME "Das Archiv enthält Namen mit „..“, die aus dem Zielordner hinausführen. Es wird nicht entpackt."
#define ODD_FMT  "Das Archiv ist mit einem Verfahren gepackt, das die App nicht kennt (%s)."

typedef struct {                                        /* what a ZIP entry needs beyond arc_entry_t */
  uint64_t off, csize;
  uint32_t crc;
  uint16_t method, flags;
} zipent_t;

struct arc {
  arc_io_t     io;
  arc_info_t   info;
  arc_entry_t *e;
  uint32_t     n;
  zipent_t    *z;                                       /* ZIP */
  int          seven;                                   /* 7z: db is in use */
  CSzArEx      db;
};

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)rd16(p) | (uint32_t)rd16(p + 2) << 16; }
static uint64_t rd64(const uint8_t *p) { return (uint64_t)rd32(p) | (uint64_t)rd32(p + 4) << 32; }

static int say(char *err, size_t en, const char *s) { snprintf(err, en, "%s", s); return -1; }

static int
at(const arc_t *a, void *buf, size_t n, uint64_t off) {
  if(off > a->io.size || n > a->io.size - off) return -1;
  return a->io.pread(a->io.ctx, buf, n, off);
}

static int at_ctx(void *ctx, void *buf, size_t n, uint64_t off) { return at(ctx, buf, n, off); }

/* ------------------------------------------------------------------ names */

static size_t
put_utf8(char *o, uint32_t c) {
  if(c < 0x80) { o[0] = (char)c; return 1; }
  if(c < 0x800) { o[0] = (char)(0xC0 | c >> 6); o[1] = (char)(0x80 | (c & 63)); return 2; }
  if(c < 0x10000) { o[0] = (char)(0xE0 | c >> 12); o[1] = (char)(0x80 | (c >> 6 & 63)); o[2] = (char)(0x80 | (c & 63)); return 3; }
  o[0] = (char)(0xF0 | c >> 18);
  o[1] = (char)(0x80 | (c >> 12 & 63));
  o[2] = (char)(0x80 | (c >> 6 & 63));
  o[3] = (char)(0x80 | (c & 63));
  return 4;
}

/* the length of the well-formed UTF-8 character at p, 0 when it is none */
static size_t
utf8_len(const uint8_t *p, size_t n) {
  if(p[0] < 0x80) return 1;
  const size_t k = p[0] >= 0xC2 && p[0] <= 0xDF ? 2 : (p[0] & 0xF0) == 0xE0 ? 3 : p[0] >= 0xF0 && p[0] <= 0xF4 ? 4 : 0;
  if(!k || k > n) return 0;
  for(size_t i = 1; i < k; i++) if((p[i] & 0xC0) != 0x80) return 0;
  if((p[0] == 0xE0 && p[1] < 0xA0) || (p[0] == 0xED && p[1] > 0x9F) || (p[0] == 0xF0 && p[1] < 0x90) || (p[0] == 0xF4 && p[1] > 0x8F)) return 0;
  return k;
}

static int
is_utf8(const uint8_t *p, size_t n) {
  for(size_t i = 0; i < n;) {
    const size_t k = utf8_len(p + i, n - i);
    if(!k) return 0;
    i += k;
  }
  return 1;
}

/* the code page of DOS, used for ZIP names without a mark (the letters of German and French names are the same in 850) */
static const uint16_t cp437[128] = {
  0xC7, 0xFC, 0xE9, 0xE2, 0xE4, 0xE0, 0xE5, 0xE7, 0xEA, 0xEB, 0xE8, 0xEF, 0xEE, 0xEC, 0xC4, 0xC5,
  0xC9, 0xE6, 0xC6, 0xF4, 0xF6, 0xF2, 0xFB, 0xF9, 0xFF, 0xD6, 0xDC, 0xA2, 0xA3, 0xA5, 0x20A7, 0x192,
  0xE1, 0xED, 0xF3, 0xFA, 0xF1, 0xD1, 0xAA, 0xBA, 0xBF, 0x2310, 0xAC, 0xBD, 0xBC, 0xA1, 0xAB, 0xBB,
  0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C, 0x255B, 0x2510,
  0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F, 0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x2567,
  0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256B, 0x256A, 0x2518, 0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580,
  0x3B1, 0xDF, 0x393, 0x3C0, 0x3A3, 0x3C3, 0xB5, 0x3C4, 0x3A6, 0x398, 0x3A9, 0x3B4, 0x221E, 0x3C6, 0x3B5, 0x2229,
  0x2261, 0xB1, 0x2265, 0x2264, 0x2320, 0x2321, 0xF7, 0x2248, 0xB0, 0x2219, 0xB7, 0x221A, 0x207F, 0xB2, 0x25A0, 0xA0,
};

/* The path of an entry in its own copy: "/" and "\" part folders, empty parts and "." go, what a USB stick cannot hold becomes "_". *dir is
   set for a name that ends with a separator. NULL with *bad = 1 for "..", *bad = 0 without memory; "" for a name without anything in it. */
static char *
clean_name(const char *s, size_t n, int *dir, int *bad) {
  char *o = malloc(n + 1);
  *bad = 0;
  if(!o) return NULL;
  size_t w = 0;
  for(size_t i = 0; i < n;) {
    size_t j = i;
    while(j < n && s[j] != '/' && s[j] != '\\') j++;
    const size_t l = j - i;
    if(l == 2 && s[i] == '.' && s[i + 1] == '.') { free(o); *bad = 1; return NULL; }
    if(l && !(l == 1 && s[i] == '.')) {
      if(w) o[w++] = '/';
      for(size_t k = i; k < j; k++) {
        const unsigned char c = (unsigned char)s[k];
        o[w++] = c < 0x20 || c == 0x7F || strchr(":*?\"<>|", c) ? '_' : (char)c;
      }
    }
    if(j < n && j + 1 == n) *dir = 1;
    i = j + 1;
  }
  o[w] = 0;
  return o;
}

/* ------------------------------------------------------------------ the names together: folders are counted, a name that comes twice is marked */

typedef struct { const char *s; uint32_t len; } name_key_t;
typedef struct { name_key_t *t; size_t cap, n; } set_t;

/* one letter in lower case, as far as a stick's file system would take both for the same */
static uint32_t
fold_at(const char *s, uint32_t len, uint32_t *i) {
  const uint8_t *p = (const uint8_t *)s + *i;
  if(p[0] < 0x80) { (*i)++; return p[0] >= 'A' && p[0] <= 'Z' ? p[0] + 32u : p[0]; }
  const size_t ul = utf8_len(p, len - *i);
  if(ul == 3) {                                          /* Vietnamese and the like (Latin Extended Additional), and the wide letters */
    const uint32_t c = (uint32_t)(p[0] & 15) << 12 | (uint32_t)(p[1] & 63) << 6 | (p[2] & 63);
    if((c >= 0x1E00 && c <= 0x1E95) || (c >= 0x1EA0 && c <= 0x1EFF)) { *i += 3; return 0x20000u + (c | 1); }
    if(c >= 0xFF21 && c <= 0xFF3A) { *i += 3; return 0x20000u + c + 32; }
    if(c >= 0xFF41 && c <= 0xFF5A) { *i += 3; return 0x20000u + c; }
  }
  if(ul != 2) { (*i)++; return 0x10000u + p[0]; }       /* byte for byte; no letter of two bytes looks like this */
  *i += 2;
  const uint32_t c = (uint32_t)(p[0] & 31) << 6 | (p[1] & 63);
  if((c >= 0xC0 && c <= 0xDE && c != 0xD7) || (c >= 0x391 && c <= 0x3AB && c != 0x3A2) || (c >= 0x410 && c <= 0x42F)) return c + 32;
  if(c >= 0x400 && c <= 0x40F) return c + 80;
  /* Latin Extended-A and the Cyrillic and Greek letters beside the alphabets above (review 22.12.2026): what Polish, Czech, Hungarian,
     Turkish, Romanian or Ukrainian names are written with. A stick takes Š and š for one name as it does A and a, and where the app did
     not, "Ersetzen" let the second file of an archive overwrite the first. Pairs lie side by side there: the lower letter is returned. */
  if((c >= 0x100 && c <= 0x12F) || (c >= 0x132 && c <= 0x137) || (c >= 0x14A && c <= 0x177) || (c >= 0x1DE && c <= 0x1EF) || (c >= 0x1F8 && c <= 0x21F) ||
     (c >= 0x222 && c <= 0x233) || (c >= 0x460 && c <= 0x481) || (c >= 0x48A && c <= 0x4BF) || (c >= 0x4D0 && c <= 0x52F)) return c | 1;
  if((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E) || (c >= 0x1CD && c <= 0x1DC) || (c >= 0x4C1 && c <= 0x4CE)) return c + (c & 1);
  if(c == 0x178) return 0xFF;                            /* Ÿ */
  if(c == 0x386) return 0x3AC;                           /* Greek with tonos */
  if(c >= 0x388 && c <= 0x38A) return c + 37;
  if(c == 0x38C) return 0x3CC;
  if(c == 0x38E || c == 0x38F) return c + 63;
  if(c >= 0x531 && c <= 0x556) return c + 48;            /* Armenian */
  return c;
}

static uint64_t
key_hash(const char *s, uint32_t len) {
  uint64_t h = 1469598103934665603ull;
  for(uint32_t i = 0; i < len;) h = (h ^ fold_at(s, len, &i)) * 1099511628211ull;
  return h ^ h >> 32;
}

static int
key_same(const char *a, uint32_t al, const char *b, uint32_t bl) {
  uint32_t i = 0, j = 0;
  while(i < al && j < bl) if(fold_at(a, al, &i) != fold_at(b, bl, &j)) return 0;
  return i == al && j == bl;
}

/* 1 when it was there already, 0 when it is new (and put in unless look), -1 without memory */
static int
set_put(set_t *t, const char *s, uint32_t len, int look) {
  if(!look && (t->n + 1) * 2 > t->cap) {
    const size_t nc = t->cap ? t->cap * 2 : 1024;
    name_key_t *nt = calloc(nc, sizeof(*nt));
    if(!nt) return -1;
    for(size_t i = 0; i < t->cap; i++) {
      if(!t->t[i].s) continue;
      size_t h = (size_t)key_hash(t->t[i].s, t->t[i].len) & (nc - 1);
      while(nt[h].s) h = (h + 1) & (nc - 1);
      nt[h] = t->t[i];
    }
    free(t->t);
    t->t = nt;
    t->cap = nc;
  }
  if(!t->cap) return 0;
  size_t h = (size_t)key_hash(s, len) & (t->cap - 1);
  while(t->t[h].s) {
    if(key_same(t->t[h].s, t->t[h].len, s, len)) return 1;
    h = (h + 1) & (t->cap - 1);
  }
  if(!look) { t->t[h].s = s; t->t[h].len = len; t->n++; }
  return 0;
}

/* a folder and those above it, from the deepest up until one is known */
static int
put_dirs(set_t *t, const char *s, uint32_t len) {
  while(len) {
    const int r = set_put(t, s, len, 0);
    if(r) return r < 0 ? -1 : 0;
    while(len && s[len - 1] != '/') len--;
    if(len) len--;
  }
  return 0;
}

static int
sum_up(arc_t *a, char *err, size_t en) {
  set_t dirs = { 0 }, files = { 0 };
  int rc = 0;
  for(uint32_t i = 0; !rc && i < a->n; i++) {
    const arc_entry_t *e = &a->e[i];
    const char *sl = strrchr(e->name, '/');
    if(e->type == 'd') rc = put_dirs(&dirs, e->name, (uint32_t)strlen(e->name));
    else if(sl && e->type == 'f') rc = put_dirs(&dirs, e->name, (uint32_t)(sl - e->name));
  }
  for(uint32_t i = 0; !rc && i < a->n; i++) {
    arc_entry_t *e = &a->e[i];
    if(e->type == 'o') { a->info.others++; continue; }
    if(e->type != 'f') continue;
    const uint32_t l = (uint32_t)strlen(e->name);
    const int r = set_put(&files, e->name, l, 0);
    if(r < 0) { rc = -1; break; }
    e->twin = (uint8_t)((r ? ARC_TWIN_FILE : 0) | (set_put(&dirs, e->name, l, 1) == 1 ? ARC_TWIN_DIR : 0));
    a->info.files++;
    if(a->info.bytes + e->size < a->info.bytes) { rc = -2; break; }
    a->info.bytes += e->size;
    if(e->size > a->info.largest) a->info.largest = e->size;
  }
  a->info.folders = (uint32_t)dirs.n;
  free(dirs.t);
  free(files.t);
  return rc == -1 ? say(err, en, NO_MEM) : rc ? say(err, en, BROKEN) : 0;
}

/* ------------------------------------------------------------------ ZIP */

static const char *
zip_method(uint16_t m) {
  switch(m) {
    case 12: return "BZip2";
    case 20: case 93: return "Zstandard";
    case 95: return "XZ";
    case 98: return "PPMd";
    default: return "unbekannt";
  }
}

static int zip_can(uint16_t m) { return m == 0 || m == 8 || m == 9 || m == 14; }

/* an offset on one of the disks becomes one in the whole; only a real ZIP in parts counts disks */
static int
zip_at(const arc_t *a, uint32_t disk, uint64_t *off) {
  if(!disk) return 0;
  if(disk >= a->io.parts || !a->io.part_start) return -1;
  *off += a->io.part_start[disk];
  return 0;
}

/* One record of the central directory at h, `room` bytes long at most. Its length, or 0 when it is broken. x: a buffer of ARC_NAME_BUF. */
static size_t
zip_record(arc_t *a, const uint8_t *h, size_t room, int split, uint64_t shift, char *u, int *bad) {
  *bad = 0;
  if(room < 46 || rd32(h) != 0x02014b50u) return 0;
  const size_t nl = rd16(h + 28), xl = rd16(h + 30), cl = rd16(h + 32);
  if(room - 46 < nl + xl + cl || nl > ARC_MAX_NAME) return 0;
  zipent_t *z = &a->z[a->n];
  arc_entry_t *e = &a->e[a->n];
  z->flags = rd16(h + 8);
  z->method = rd16(h + 10);
  z->crc = rd32(h + 16);
  z->csize = rd32(h + 20);
  z->off = rd32(h + 42);
  e->size = rd32(h + 24);
  uint32_t dn = rd16(h + 34);
  const uint32_t attr = rd32(h + 38);
  const uint8_t *name = h + 46, *x = name + nl, *xe = x + xl;
  size_t name_n = nl, un = 0;
  int utf = (z->flags & 0x800) != 0;
  while(xe - x >= 4) {
    const uint16_t id = rd16(x);
    const size_t l = rd16(x + 2);
    const uint8_t *q = x + 4, *qe = q + l;
    if((size_t)(xe - q) < l) break;
    if(id == 1) {                                        /* ZIP64: only what did not fit above, in this order */
      if(e->size == 0xFFFFFFFFu && qe - q >= 8) { e->size = rd64(q); q += 8; }
      if(z->csize == 0xFFFFFFFFu && qe - q >= 8) { z->csize = rd64(q); q += 8; }
      if(z->off == 0xFFFFFFFFu && qe - q >= 8) { z->off = rd64(q); q += 8; }
      if(dn == 0xFFFF && qe - q >= 4) dn = rd32(q);
    } else if(id == 0x7075 && l > 5 && l - 5 <= ARC_MAX_NAME && q[0] == 1 && rd32(q + 1) == libdeflate_crc32(0, h + 46, nl)) {
      name = q + 5;                                      /* the same name in UTF-8 */
      name_n = l - 5;
      utf = 1;
    }
    x = qe;
  }
  if(utf || is_utf8(name, name_n)) {
    for(size_t k = 0; k < name_n;) {
      const size_t l = utf8_len(name + k, name_n - k);
      if(!l) { un += put_utf8(u + un, 0xFFFD); k++; continue; }
      memcpy(u + un, name + k, l);
      un += l;
      k += l;
    }
  } else for(size_t k = 0; k < name_n; k++) un += put_utf8(u + un, name[k] < 0x80 ? name[k] : cp437[name[k] - 0x80]);
  int dir = 0;
  const size_t whole = 46 + nl + xl + cl;
  e->name = clean_name(u, un, &dir, bad);
  if(!e->name) { if(!*bad) *bad = -1; return 0; }
  if(!e->name[0]) {                                      /* only "/" or "./" */
    free(e->name);
    memset(e, 0, sizeof(*e));
    return whole;
  }
  const uint32_t mode = h[5] == 3 || h[5] == 19 ? attr >> 16 & 0xF000 : 0;                    /* made on Unix or a Mac */
  e->type = dir || ((attr & 0x10) && !e->size) || mode == 0x4000 ? 'd' : mode && mode != 0x8000 ? 'o' : 'f';
  if(e->type != 'f') e->size = 0;
  a->n++;                                                /* from here arc_close frees the name */
  if(zip_at(a, split ? dn : 0, &z->off) != 0) return 0;
  z->off += shift;
  return whole;
}

static int
zip_open(arc_t *a, char *err, size_t en) {
  const size_t tail = a->io.size < 22 + 65535 ? (size_t)a->io.size : 22 + 65535;
  if(tail < 22) return say(err, en, BROKEN);
  uint8_t *b = malloc(tail);
  if(!b) return say(err, en, NO_MEM);
  if(at(a, b, tail, a->io.size - tail) != 0) { free(b); return say(err, en, NO_READ); }
  size_t p = tail - 22;
  while(!(rd32(b + p) == 0x06054b50u && rd16(b + p + 20) <= tail - p - 22)) {
    if(!p) { free(b); return say(err, en, "Das Ende des Archivs fehlt: Es ist beschädigt oder nicht ganz da."); }
    p--;
  }
  const uint64_t eocd = a->io.size - tail + p;
  uint32_t disk = rd16(b + p + 4), cdisk = rd16(b + p + 6);
  uint64_t n = rd16(b + p + 10), size = rd32(b + p + 12), off = rd32(b + p + 16), end = eocd;
  free(b);
  uint8_t loc[20], rec[56];
  if(eocd >= 20 && at(a, loc, 20, eocd - 20) == 0 && rd32(loc) == 0x07064b50u) {               /* ZIP64 */
    uint64_t pos = rd64(loc + 8);
    if(rd32(loc + 16) > 1 && a->io.parts == 1) return ARC_SPLIT;
    if(zip_at(a, rd32(loc + 4), &pos) != 0 || at(a, rec, sizeof rec, pos) != 0 || rd32(rec) != 0x06064b50u) return say(err, en, BROKEN);
    disk = rd32(rec + 16);
    cdisk = rd32(rec + 20);
    n = rd64(rec + 32);
    size = rd64(rec + 40);
    off = rd64(rec + 48);
    end = pos;
  } else if(off == 0xFFFFFFFFu || size == 0xFFFFFFFFu || disk == 0xFFFF) return say(err, en, BROKEN);
  if(disk && a->io.parts == 1) return ARC_SPLIT;
  if(disk && disk + 1 != a->io.parts) return say(err, en, NO_PART);
  uint64_t shift = 0;
  if(disk) {
    if(zip_at(a, cdisk, &off) != 0) return say(err, en, BROKEN);
  } else if(off <= end && size <= end - off) {           /* something in front of the archive (a self-extractor): everything moves by it */
    shift = end - off - size;
    off += shift;
  }
  if(off > end || size > end - off || n > size / 46) return say(err, en, BROKEN);
  if(n > ARC_MAX_ENTRIES || size > ARC_MAX_HEAD) return say(err, en, TOO_MANY);
  uint8_t *cd = malloc(size ? (size_t)size : 1);
  char *u = malloc(ARC_NAME_BUF);
  a->e = calloc(n ? (size_t)n : 1, sizeof(*a->e));
  a->z = calloc(n ? (size_t)n : 1, sizeof(*a->z));
  int rc = cd && u && a->e && a->z ? 0 : say(err, en, NO_MEM);
  if(!rc && at(a, cd, (size_t)size, off) != 0) rc = say(err, en, NO_READ);
  size_t c = 0;
  for(uint64_t i = 0; !rc && i < n; i++) {
    int bad;
    const size_t l = zip_record(a, cd + c, (size_t)size - c, disk != 0, shift, u, &bad);
    if(!l) rc = say(err, en, bad > 0 ? BAD_NAME : bad < 0 ? NO_MEM : BROKEN);
    c += l;
  }
  free(cd);
  free(u);
  if(rc) return rc;
  int locked = 0;
  const zipent_t *odd = NULL;
  for(uint32_t i = 0; i < a->n; i++) {
    if(a->e[i].type != 'f') continue;
    if(a->z[i].flags & 1) locked = 1;
    else if(!zip_can(a->z[i].method)) odd = &a->z[i];
  }
  if(locked) snprintf(a->info.why, sizeof(a->info.why), "%s", LOCKED);
  else if(odd) snprintf(a->info.why, sizeof(a->info.why), ODD_FMT, zip_method(odd->method));
  a->info.format = "zip";
  return 0;
}

/* ------------------------------------------------------------------ 7z */

typedef struct { ISeekInStream vt; arc_t *a; uint64_t pos; int io; } sz_in_t;

static SRes
sz_read(ISeekInStreamPtr p, void *buf, size_t *n) {
  sz_in_t *s = Z7_CONTAINER_FROM_VTBL(p, sz_in_t, vt);
  const uint64_t left = s->pos < s->a->io.size ? s->a->io.size - s->pos : 0;
  if(*n > left) *n = (size_t)left;
  if(!*n) return SZ_OK;
  if(at(s->a, buf, *n, s->pos) != 0) { s->io = 1; *n = 0; return SZ_ERROR_READ; }
  s->pos += *n;
  return SZ_OK;
}

static SRes
sz_seek(ISeekInStreamPtr p, Int64 *pos, ESzSeek o) {
  sz_in_t *s = Z7_CONTAINER_FROM_VTBL(p, sz_in_t, vt);
  const int64_t b = o == SZ_SEEK_SET ? 0 : o == SZ_SEEK_CUR ? (int64_t)s->pos : (int64_t)s->a->io.size;
  if((*pos < 0 && *pos < -b) || (*pos > 0 && b > INT64_MAX - *pos)) return SZ_ERROR_FAIL;
  s->pos = (uint64_t)(b + *pos);
  *pos = (Int64)s->pos;
  return SZ_OK;
}

/* The memory of a 7z archive's list. No piece is larger than ARC_MAX_HEAD, and all pieces together stay below ARC_HEAD_ALL: the list
   is made of a dozen tables whose lengths the archive itself names, and a file of a few KB could ask for one piece of 256 MB after the
   other until the app had no memory left for anything else (review 22.12.2026). A list that large is "too little memory", as before. */
typedef union { uint64_t n; max_align_t align; } head_t;
static uint64_t g_head_used;                             /* atomic: bytes handed out and not given back yet */

static void *
head_alloc(ISzAllocPtr p, size_t n) {
  (void)p;
  if(!n || n > ARC_MAX_HEAD) return NULL;
  if(__atomic_add_fetch(&g_head_used, n, __ATOMIC_ACQ_REL) > ARC_HEAD_ALL) { __atomic_sub_fetch(&g_head_used, n, __ATOMIC_ACQ_REL); return NULL; }
  head_t *h = malloc(sizeof(*h) + n);
  if(!h) { __atomic_sub_fetch(&g_head_used, n, __ATOMIC_ACQ_REL); return NULL; }
  h->n = n;
  return h + 1;
}

static void
head_free(ISzAllocPtr p, void *a) {
  (void)p;
  if(!a) return;
  head_t *h = (head_t *)a - 1;
  __atomic_sub_fetch(&g_head_used, h->n, __ATOMIC_ACQ_REL);
  free(h);
}

static const ISzAlloc g_head = { head_alloc, head_free };

uint64_t arc_test_head_used(void) { return __atomic_load_n(&g_head_used, __ATOMIC_ACQUIRE); }

static int
sz_known(uint32_t m, unsigned streams) {
  if(m == 0x303011B) return streams == 4;
  return streams == 1 && (m == 0 || m == 0x21 || m == 0x30101 || m == 0x30401 || m == 0x40108 || m == 0x40109 || as_is_filter(m));
}

static int
sz_folder(const arc_t *a, uint32_t i, CSzFolder *f) {
  const CSzAr *d = &a->db.db;
  CSzData sd;
  sd.Data = d->CodersData + d->FoCodersOffsets[i];
  sd.Size = d->FoCodersOffsets[i + 1] - d->FoCodersOffsets[i];
  return SzGetNextFolderItem(f, &sd) == SZ_OK && sd.Size == 0 ? 0 : -1;
}

/* why a block cannot be unpacked, if so */
static void
sz_check(arc_t *a, uint32_t i) {
  CSzFolder f;
  char *why = a->info.why;
  const size_t wn = sizeof(a->info.why);
  if(sz_folder(a, i, &f) != 0) { snprintf(why, wn, ODD_FMT, "unbekannt"); return; }
  for(uint32_t k = 0; k < f.NumCoders; k++) {
    const uint32_t m = f.Coders[k].MethodID;
    if(m == 0x6F10701) { snprintf(why, wn, "%s", LOCKED); return; }
    if(!sz_known(m, f.Coders[k].NumStreams))
      snprintf(why, wn, ODD_FMT, m == 0x4F71101 ? "Zstandard" : m == 0x40202 ? "BZip2" : m == 0x4F71104 ? "LZ4" : m == 0x4F71102 ? "Brotli" : "unbekannt");
  }
}

static int
sz_open(arc_t *a, char *err, size_t en) {
  static int crc_ready;                                  /* the table is always made the same; made twice does no harm */
  if(!__atomic_load_n(&crc_ready, __ATOMIC_ACQUIRE)) { CrcGenerateTable(); __atomic_store_n(&crc_ready, 1, __ATOMIC_RELEASE); }
  sz_in_t in = { { sz_read, sz_seek }, a, 0, 0 };
  CLookToRead2 look;
  memset(&look, 0, sizeof look);
  LookToRead2_CreateVTable(&look, 0);
  look.bufSize = 1u << 18;
  look.buf = malloc(look.bufSize);
  if(!look.buf) return say(err, en, NO_MEM);
  look.realStream = &in.vt;
  LookToRead2_INIT(&look)
  SzArEx_Init(&a->db);
  a->seven = 1;
  const SRes rc = SzArEx_Open(&a->db, &look.vt, &g_head, &g_head);
  free(look.buf);
  if(rc != SZ_OK)
    return say(err, en, in.io ? NO_READ
                      : rc == SZ_ERROR_UNSUPPORTED ? "Die Dateiliste des Archivs ist mit einem Kennwort geschützt oder mit einem Verfahren gepackt, das die App nicht kennt."
                      : rc == SZ_ERROR_MEM ? NO_MEM
                      : rc == SZ_ERROR_INPUT_EOF && a->io.parts > 1 ? NO_PART : BROKEN);
  const CSzArEx *db = &a->db;
  if(db->NumFiles > ARC_MAX_ENTRIES) return say(err, en, TOO_MANY);
  a->e = calloc(db->NumFiles ? db->NumFiles : 1, sizeof(*a->e));
  uint16_t *w = malloc(sizeof(*w) * (ARC_MAX_NAME + 1));
  char *u = malloc(ARC_NAME_BUF);
  int r = a->e && w && u ? 0 : say(err, en, NO_MEM);
  for(uint32_t i = 0; !r && i < db->NumFiles; i++) {
    const size_t l = SzArEx_GetFileNameUtf16(db, i, NULL);
    if(l > ARC_MAX_NAME) { r = say(err, en, BROKEN); break; }
    size_t un = 0;
    if(l) SzArEx_GetFileNameUtf16(db, i, w);
    for(size_t k = 0; k + 1 < l; k++) {
      uint32_t c = w[k];
      if(c >= 0xD800 && c < 0xDC00 && k + 2 < l && w[k + 1] >= 0xDC00 && w[k + 1] < 0xE000) c = 0x10000 + ((c - 0xD800) << 10) + (w[++k] - 0xDC00u);
      else if(c >= 0xD800 && c < 0xE000) c = 0xFFFD;
      un += put_utf8(u + un, c);
    }
    int dir = 0, bad;
    arc_entry_t *e = &a->e[i];
    e->name = clean_name(u, un, &dir, &bad);
    if(!e->name) { r = say(err, en, bad ? BAD_NAME : NO_MEM); break; }
    a->n = i + 1;
    e->size = SzArEx_GetFileSize(db, i);
    const uint32_t attr = SzBitWithVals_Check(&db->Attribs, i) ? db->Attribs.Vals[i] : 0, mode = attr & 0x8000 ? attr >> 16 & 0xF000 : 0;
    e->type = SzArEx_IsDir(db, i) ? 'd' : (attr & 0x400) || (mode && mode != 0x8000 && mode != 0x4000) || !e->name[0] ? 'o' : 'f';
  }
  free(w);
  free(u);
  if(r) return r;
  for(uint32_t i = 0; i < db->db.NumFolders && !a->info.why[0]; i++) sz_check(a, i);
  a->info.format = "7z";
  return 0;
}

/* The stream of coder k of a block with everything below it. used: the coders taken so far (a broken archive may tie them into a ring). */
static as_rd_t *
sz_coder(arc_t *a, uint32_t fi, const CSzFolder *f, uint32_t k, unsigned *used, int *err) {
  const CSzArEx *db = &a->db;
  if(k >= f->NumCoders || *used & 1u << k) { *err = AS_DATA; return NULL; }
  *used |= 1u << k;
  const CSzCoderInfo *c = &f->Coders[k];
  uint32_t first = 0;
  for(uint32_t i = 0; i < k; i++) first += f->Coders[i].NumStreams;
  as_rd_t *in[4] = { NULL, NULL, NULL, NULL };
  if(c->NumStreams < 1 || c->NumStreams > 4) { *err = AS_DATA; return NULL; }
  for(uint32_t s = 0; s < c->NumStreams; s++) {
    const uint32_t idx = first + s;
    for(uint32_t b = 0; b < f->NumBonds && !in[s] && !*err; b++)
      if(f->Bonds[b].InIndex == idx) in[s] = sz_coder(a, fi, f, f->Bonds[b].OutIndex, used, err);
    for(uint32_t p = 0; p < f->NumPackStreams && !in[s] && !*err; p++) {
      if(f->PackStreams[p] != idx) continue;
      const UInt64 *pos = db->db.PackPositions + db->db.FoStartPackStreamIndex[fi] + p;
      in[s] = as_range(at_ctx, a, db->dataPos + pos[0], pos[1] - pos[0], err);
    }
    if(!in[s]) {
      for(uint32_t q = 0; q < s; q++) as_free(in[q]);
      if(!*err) *err = AS_DATA;
      return NULL;
    }
  }
  const uint64_t size = db->db.CoderUnpackSizes[db->db.FoToCoderUnpackSizes[fi] + k];
  const uint8_t *props = db->db.CodersData + db->db.FoCodersOffsets[fi] + c->PropsOffset;
  switch(c->NumStreams == 4 && c->MethodID != 0x303011B ? 0xFFFFFFFFu : c->MethodID) {
    case 0:         return in[0];
    case 0x21:      if(c->PropsSize == 1) return as_lzma2(in[0], props[0], size, err); break;
    case 0x30101:   return as_lzma(in[0], props, c->PropsSize, size, err);
    case 0x30401:   return as_ppmd7(in[0], props, c->PropsSize, size, err);
    case 0x40108:   return as_inflate(in[0], size, err);
    case 0x40109:   return as_inflate64(in[0], size, err);
    case 0x303011B: if(c->NumStreams == 4) return as_bcj2(in, size, err); break;
    default:        if(as_is_filter(c->MethodID)) return as_filter(in[0], c->MethodID, props, c->PropsSize, err); break;
  }
  for(uint32_t q = 0; q < c->NumStreams; q++) as_free(in[q]);
  *err = AS_DATA;
  return NULL;
}

/* ------------------------------------------------------------------ both */

int
arc_open(const arc_io_t *io, arc_t **out, char *err, size_t en) {
  uint8_t h[6] = { 0 };
  *out = NULL;
  arc_t *a = calloc(1, sizeof(*a));
  if(!a) return say(err, en, NO_MEM);
  a->io = *io;
  int rc;
  if(io->size < sizeof h) rc = say(err, en, "Das ist kein ZIP- oder 7z-Archiv.");
  else if(at(a, h, sizeof h, 0) != 0) rc = say(err, en, NO_READ);
  else if(!memcmp(h, k7zSignature, k7zSignatureSize)) rc = sz_open(a, err, en);
  else if(!memcmp(h, "Rar!", 4)) rc = say(err, en, "RAR-Archive entpackt die App nicht. Bitte am PC als ZIP oder 7z packen.");
  else {
    rc = zip_open(a, err, en);
    /* not over a read error or a lack of memory: those say nothing about the file */
    if(rc < 0 && !a->z && h[0] != 'P' && !(err && en && (!strcmp(err, NO_MEM) || !strcmp(err, NO_READ)))) say(err, en, "Das ist kein ZIP- oder 7z-Archiv.");
  }
  if(!rc) rc = sum_up(a, err, en);
  /* a drive that did not answer or a console without memory is not "this is no archive" (review 22.12.2026) */
  if(rc < 0 && err && en && (!strcmp(err, NO_MEM) || !strcmp(err, NO_READ))) rc = ARC_FAULT;
  if(rc) { arc_close(a); return rc; }
  *out = a;
  return 0;
}

void
arc_close(arc_t *a) {
  if(!a) return;
  for(uint32_t i = 0; a->e && i < a->n; i++) free(a->e[i].name);
  free(a->e);
  free(a->z);
  if(a->seven) SzArEx_Free(&a->db, &g_head);
  free(a);
}

const arc_info_t  *arc_info(const arc_t *a) { return &a->info; }
uint32_t           arc_count(const arc_t *a) { return a->n; }
const arc_entry_t *arc_entry(const arc_t *a, uint32_t i) { return &a->e[i]; }

static int
broken(const arc_t *a, uint32_t i, int why, char *err, size_t en) {
  const char *n = a->e[i].name;
  if(why == AS_IO) snprintf(err, en, "Bei „%.200s“: Das Archiv ließ sich nicht lesen.", n);
  else if(why == AS_MEM) snprintf(err, en, "Bei „%.200s“: Der Speicher der Konsole reicht für dieses Archiv nicht.", n);
  else if(why == AS_BIG) snprintf(err, en, "Bei „%.200s“: Das Archiv ist mit einem Wörterbuch über 512 MB gepackt; dafür reicht der Speicher der App nicht.", n);
  else snprintf(err, en, "Das Archiv ist beschädigt: „%.200s“ lässt sich nicht richtig entpacken.", n);
  return -1;
}

/* One file out of the stream r (NULL: an empty file). want 0: read and thrown away. */
static int
one_file(arc_t *a, uint32_t i, as_rd_t *r, int want, int has_crc, uint32_t crc, uint8_t *buf, const arc_sink_t *s, char *err, size_t en) {
  uint64_t left = a->e[i].size;
  uint32_t c = 0;
  int rc = 0;
  while(!rc && left) {
    const size_t ask = left < OUT_BUF ? (size_t)left : OUT_BUF;
    size_t n = ask;
    const int e = r ? r->read(r, buf, &n) : AS_DATA;
    if(e || n != ask) { rc = broken(a, i, e ? e : AS_DATA, err, en); break; }
    left -= n;
    if(!want) { if(s->tick && s->tick(s->ctx)) rc = 1; continue; }
    c = libdeflate_crc32(c, buf, n);
    if(s->data(s->ctx, buf, n)) rc = 1;
  }
  if(!rc && want && has_crc && c != crc) rc = broken(a, i, AS_DATA, err, en);
  if(want && s->end(s->ctx, i, rc == 0) && !rc) rc = 1;
  return rc;
}

static int
zip_extract(arc_t *a, const arc_sink_t *s, uint8_t *buf, char *err, size_t en) {
  int rc = 0;
  for(uint32_t i = 0; !rc && i < a->n; i++) {
    const zipent_t *z = &a->z[i];
    const int w = s->begin(s->ctx, i);
    if(w < 0) return 1;
    if(!w || a->e[i].type != 'f') continue;
    uint8_t h[30] = { 0 }, p[9] = { 0 };
    int e = AS_OK;
    as_rd_t *r = NULL;
    uint64_t pos = z->off, left = z->csize;
    if(pos > a->io.size || a->io.size - pos < sizeof h) e = AS_DATA;
    else if(at(a, h, sizeof h, pos) != 0) e = AS_IO;
    else if(rd32(h) != 0x04034b50u) e = AS_DATA;
    pos += 30ull + rd16(h + 26) + rd16(h + 28);
    if(!e && (pos > a->io.size || left > a->io.size - pos)) e = AS_DATA;
    if(!e && z->method == 14) {                          /* LZMA: a version, the length of the settings, the settings */
      if(left < 9) e = AS_DATA;
      else if(at(a, p, sizeof p, pos) != 0) e = AS_IO;
      else if(rd16(p + 2) != 5) e = AS_DATA;
      pos += 9;
      left -= 9;
    }
    if(!e && (r = as_range(at_ctx, a, pos, left, &e)) != NULL) {
      if(z->method == 8) r = as_inflate(r, a->e[i].size, &e);
      else if(z->method == 9) r = as_inflate64(r, a->e[i].size, &e);
      else if(z->method == 14) r = as_lzma(r, p + 4, 5, a->e[i].size, &e);
    }
    if(e) { rc = broken(a, i, e, err, en); s->end(s->ctx, i, 0); }
    else rc = one_file(a, i, r, 1, 1, z->crc, buf, s, err, en);
    as_free(r);
  }
  return rc;
}

static int
sz_extract(arc_t *a, const arc_sink_t *s, uint8_t *buf, char *err, size_t en) {
  const CSzArEx *db = &a->db;
  as_rd_t *r = NULL;
  uint32_t open = (uint32_t)-1;
  int rc = 0;
  for(uint32_t i = 0; !rc && i < a->n; i++) {
    const uint32_t fo = db->FileToFolder[i];
    const int has = fo != (uint32_t)-1, w = s->begin(s->ctx, i);
    if(w < 0) { rc = 1; break; }
    int e = AS_OK;
    if(has && fo != open) {
      as_free(r);
      r = NULL;
      open = fo;
      CSzFolder f;
      unsigned used = 0;
      if(fo >= db->db.NumFolders || sz_folder(a, fo, &f) != 0) e = AS_DATA;
      else r = sz_coder(a, fo, &f, f.UnpackStream, &used, &e);
    }
    if(e) { rc = broken(a, i, e, err, en); if(w) s->end(s->ctx, i, 0); break; }
    if(!has && !w) continue;
    const int crc = SzBitWithVals_Check(&db->CRCs, i) != 0;
    rc = one_file(a, i, has ? r : NULL, w, crc, crc ? db->CRCs.Vals[i] : 0, buf, s, err, en);
  }
  as_free(r);
  return rc;
}

int
arc_extract(arc_t *a, const arc_sink_t *s, char *err, size_t en) {
  if(a->info.why[0]) return say(err, en, a->info.why);
  uint8_t *buf = malloc(OUT_BUF);
  if(!buf) return say(err, en, NO_MEM);
  const int rc = a->seven ? sz_extract(a, s, buf, err, en) : zip_extract(a, s, buf, err, en);
  free(buf);
  return rc;
}
