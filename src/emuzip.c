/* PS5 Cooling & System Center - Pro: unpacking an emulator's archive (emuzip.c, 09.12.2026). See emuzip.h. */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MINIZ_NO_ARCHIVE_APIS
#define MINIZ_NO_DEFLATE_APIS
#define MINIZ_NO_ZLIB_APIS
#define MINIZ_NO_TIME
#include "emuzip.h"
#include "third_party/cJSON.h"
#include "third_party/libdeflate/libdeflate.h"
#include "third_party/miniz/miniz_tinfl.h"

#define EZ_MAX_ENTRIES 60000
#define EZ_MAX_NAMES   (8u << 20)           /* all names together */
#define EZ_MAX_NAME    400
#define EZ_MAX_DEPTH   24
#define EZ_MAX_TOTAL   (16ull << 30)        /* unpacked */
#define EZ_IN          (64u << 10)
#define EZ_PARAM_MAX   (256u << 10)
#define EZ_SYNC_FROM   (256u << 10)         /* a file this large is written through at once; the small ones after one sync() at the end */

typedef struct {
  uint32_t name;                            /* offset into names; directory names end in '/' */
  uint32_t crc;
  uint64_t csize, usize, off;               /* off: of the local file header */
  uint16_t method;
  uint8_t  dir;
} ez_entry_t;

struct emuzip {
  int         fd;
  uint64_t    size;
  ez_entry_t *e;
  uint32_t    n;
  char       *names;
  size_t      names_len;
  char        prefix[EZ_MAX_NAME];          /* of the app folder ("" or "a/b/") */
  int         found;
  uint64_t    total;
};

static void
say(char *err, size_t en, const char *s) {
  if(err && en) snprintf(err, en, "%s", s);
}

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)rd16(p) | (uint32_t)rd16(p + 2) << 16; }
static uint64_t rd64(const uint8_t *p) { return (uint64_t)rd32(p) | (uint64_t)rd32(p + 4) << 32; }

static int
read_at(int fd, void *buf, size_t n, uint64_t off) {
  uint8_t *p = buf;
  while(n) {
    ssize_t r = pread(fd, p, n, (off_t)off);
    if(r < 0 && errno == EINTR) continue;
    if(r <= 0) return -1;
    p += r;
    off += (uint64_t)r;
    n -= (size_t)r;
  }
  return 0;
}

/* a name that may be written under a folder: relative, no empty, "." or ".." part, no backslash, no control characters */
static int
name_ok(const char *s, size_t n) {
  if(!n || n >= EZ_MAX_NAME || s[0] == '/') return 0;
  size_t part = 0;
  int depth = 0;
  for(size_t i = 0; i <= n; i++) {
    unsigned char c = i < n ? (unsigned char)s[i] : 0;
    if(i < n && (c < 0x20 || c == '\\' || c == 0x7f)) return 0;
    if(c == '/' || i == n) {
      size_t len = i - part;
      if(!len) { if(i == n && s[n - 1] == '/') break; return 0; }     /* the one empty part allowed: after a folder's last '/' */
      if(len > 255 || (len == 1 && s[part] == '.') || (len == 2 && s[part] == '.' && s[part + 1] == '.')) return 0;
      part = i + 1;
      if(++depth > EZ_MAX_DEPTH) return 0;
    }
  }
  return 1;
}

static int
cmp_names(const void *a, const void *b) {
  return strcmp(*(const char *const *)a, *(const char *const *)b);
}

/* the same file or folder twice: compare without a folder's trailing '/' */
static int
duplicates(const emuzip_t *z) {
  char **v = malloc((z->n ? z->n : 1) * sizeof *v);
  char *copy = malloc(z->names_len ? z->names_len : 1);
  if(!v || !copy) { free(v); free(copy); return -1; }
  memcpy(copy, z->names, z->names_len);
  for(uint32_t i = 0; i < z->n; i++) {
    char *s = copy + z->e[i].name;
    size_t l = strlen(s);
    if(l && s[l - 1] == '/') s[l - 1] = 0;
    v[i] = s;
  }
  qsort(v, z->n, sizeof *v, cmp_names);
  int dup = 0;
  for(uint32_t i = 1; i < z->n && !dup; i++)
    if(!strcmp(v[i - 1], v[i])) dup = 1;
  free(v);
  free(copy);
  return dup;
}

void
emuzip_close(emuzip_t *z) {
  if(!z) return;
  if(z->fd >= 0) close(z->fd);
  free(z->e);
  free(z->names);
  free(z);
}

/* the end record: where the central directory is, how many entries it has */
static int
find_end(emuzip_t *z, uint64_t *cd_off, uint64_t *cd_size, uint64_t *count, uint64_t *shift) {
  size_t tail = z->size < 22 + 65535 ? (size_t)z->size : 22 + 65535;
  if(tail < 22) return -1;
  uint8_t *b = malloc(tail);
  if(!b) return -1;
  if(read_at(z->fd, b, tail, z->size - tail) != 0) { free(b); return -1; }
  size_t at = tail - 22;
  for(;;) {
    if(rd32(b + at) == 0x06054b50u && (size_t)rd16(b + at + 20) == tail - at - 22) break;
    if(!at) { free(b); return -1; }
    at--;
  }
  uint64_t eocd = z->size - tail + at;
  uint64_t n = rd16(b + at + 10), size = rd32(b + at + 12), off = rd32(b + at + 16), end = eocd;
  int z64 = n == 0xFFFF || size == 0xFFFFFFFFu || off == 0xFFFFFFFFu;
  free(b);
  if(eocd >= 20) {                                    /* ZIP64: the locator sits right before the end record */
    uint8_t loc[20];
    if(read_at(z->fd, loc, 20, eocd - 20) == 0 && rd32(loc) == 0x07064b50u) {
      uint64_t pos = rd64(loc + 8);
      uint8_t rec[56];
      if(pos + sizeof rec > eocd || read_at(z->fd, rec, sizeof rec, pos) != 0 || rd32(rec) != 0x06064b50u) return -1;
      n = rd64(rec + 32);
      size = rd64(rec + 40);
      off = rd64(rec + 48);
      end = pos;
    } else if(z64) {
      return -1;
    }
  }
  if(off > end || size > end - off) return -1;
  *shift = end - off - size;                          /* data in front of the archive (a self-extractor): everything moves by this */
  *cd_off = off + *shift;
  *cd_size = size;
  *count = n;
  return 0;
}

int
emuzip_open(const char *path, emuzip_t **out, char *err, size_t en) {
  *out = NULL;
  say(err, en, "Das Archiv ist beschädigt oder kein ZIP.");
  emuzip_t *z = calloc(1, sizeof *z);
  if(!z) { say(err, en, "Zu wenig Arbeitsspeicher."); return -1; }
  z->fd = open(path, O_RDONLY | O_NOFOLLOW);
  struct stat st;
  if(z->fd < 0 || fstat(z->fd, &st) != 0 || !S_ISREG(st.st_mode)) { say(err, en, "Das Archiv ließ sich nicht öffnen."); emuzip_close(z); return -1; }
  z->size = (uint64_t)st.st_size;
  uint64_t cd_off, cd_size, count, shift;
  uint8_t *cd = NULL;
  if(find_end(z, &cd_off, &cd_size, &count, &shift) != 0 || !count || count > EZ_MAX_ENTRIES || cd_size > (64u << 20) || cd_size < 46) goto fail;
  cd = malloc((size_t)cd_size);
  z->e = calloc((size_t)count, sizeof *z->e);
  z->names = malloc(EZ_MAX_NAMES);
  if(!cd || !z->e || !z->names) { say(err, en, "Zu wenig Arbeitsspeicher."); goto fail; }
  if(read_at(z->fd, cd, (size_t)cd_size, cd_off) != 0) goto fail;
  size_t p = 0;
  for(uint64_t i = 0; i < count; i++) {
    if(p + 46 > cd_size || rd32(cd + p) != 0x02014b50u) goto fail;
    const uint8_t *h = cd + p;
    uint16_t made = rd16(h + 4), flags = rd16(h + 8), method = rd16(h + 10);
    uint32_t crc = rd32(h + 16);
    uint64_t csize = rd32(h + 20), usize = rd32(h + 24), off = rd32(h + 42);
    size_t nl = rd16(h + 28), xl = rd16(h + 30), cl = rd16(h + 32);
    uint32_t attr = rd32(h + 38);
    if(p + 46 + nl + xl + cl > cd_size) goto fail;
    const char *name = (const char *)h + 46;
    const uint8_t *x = h + 46 + nl;
    for(size_t q = 0; q + 4 <= xl;) {                   /* the ZIP64 field carries what did not fit, in this order */
      uint16_t id = rd16(x + q), len = rd16(x + q + 2);
      if(q + 4 + len > xl) goto fail;
      if(id == 1) {
        const uint8_t *f = x + q + 4, *fe = f + len;
        if(usize == 0xFFFFFFFFu) { if(f + 8 > fe) goto fail; usize = rd64(f); f += 8; }
        if(csize == 0xFFFFFFFFu) { if(f + 8 > fe) goto fail; csize = rd64(f); f += 8; }
        if(off == 0xFFFFFFFFu) { if(f + 8 > fe) goto fail; off = rd64(f); f += 8; }
      }
      q += 4u + len;
    }
    p += 46 + nl + xl + cl;
    if(flags & 1) { say(err, en, "Das Archiv ist verschlüsselt."); goto fail; }
    if(method != 0 && method != 8) { say(err, en, "Das Archiv nutzt ein Verfahren, das die App nicht kennt."); goto fail; }
    if(!name_ok(name, nl)) { say(err, en, "Das Archiv enthält einen unzulässigen Dateinamen."); goto fail; }
    uint32_t type = (made >> 8) == 3 ? (attr >> 16) & 0170000u : 0;
    int isdir = name[nl - 1] == '/';
    if(type && type != 0100000u && type != 0040000u) { say(err, en, "Das Archiv enthält Verknüpfungen oder Sonderdateien."); goto fail; }
    if(isdir && usize) goto fail;
    if(off + shift >= z->size || csize > z->size) goto fail;
    if(z->names_len + nl + 1 > EZ_MAX_NAMES) goto fail;
    ez_entry_t *e = &z->e[z->n++];
    e->name = (uint32_t)z->names_len;
    memcpy(z->names + z->names_len, name, nl);
    z->names[z->names_len + nl] = 0;
    z->names_len += nl + 1;
    e->crc = crc;
    e->csize = csize;
    e->usize = usize;
    e->off = off + shift;
    e->method = method;
    e->dir = (uint8_t)isdir;
    if(!method && !isdir && csize != usize) goto fail;
  }
  free(cd);
  cd = NULL;
  int dup = duplicates(z);
  if(dup) {
    say(err, en, dup > 0 ? "Das Archiv enthält Dateien doppelt." : "Zu wenig Arbeitsspeicher.");
    emuzip_close(z);
    return -1;
  }
  *out = z;
  if(err && en) err[0] = 0;
  return 0;
fail:
  free(cd);
  emuzip_close(z);
  return -1;
}

/* ---------------------------------------------------------------- reading one entry */

typedef int (*ez_sink_t)(void *ctx, const uint8_t *data, size_t n);     /* 0 go on, else stop with that value */

/* where the data of the entry begins: after its local header, whose name and extra field may differ in length from the directory's */
static int
data_start(emuzip_t *z, const ez_entry_t *e, uint64_t *at) {
  uint8_t h[30];
  if(read_at(z->fd, h, sizeof h, e->off) != 0 || rd32(h) != 0x04034b50u) return -1;
  uint64_t a = e->off + 30 + rd16(h + 26) + rd16(h + 28);
  if(a > z->size || e->csize > z->size - a) return -1;
  *at = a;
  return 0;
}

/* Reads the entry through `sink`, checking the size and the CRC. 0, 1 when the sink stopped it, -1 on a broken entry. */
static int
read_entry(emuzip_t *z, const ez_entry_t *e, ez_sink_t sink, void *ctx) {
  uint64_t pos = 0;
  if(data_start(z, e, &pos) != 0) return -1;
  uint8_t *in = malloc(EZ_IN), *dict = e->method == 8 ? malloc(TINFL_LZ_DICT_SIZE) : NULL;
  tinfl_decompressor *d = e->method == 8 ? tinfl_decompressor_alloc() : NULL;
  int rc = -1;
  if(!in || (e->method == 8 && (!dict || !d))) goto done;
  uint64_t left = e->csize, out = 0;
  uint32_t crc = 0;
  if(e->method == 0) {
    while(left) {
      size_t n = left < EZ_IN ? (size_t)left : EZ_IN;
      if(read_at(z->fd, in, n, pos) != 0) goto done;
      pos += n;
      left -= n;
      out += n;
      crc = libdeflate_crc32(crc, in, n);
      int s = sink(ctx, in, n);
      if(s) { rc = s; goto done; }
    }
  } else {
    tinfl_init(d);
    size_t avail = 0, ofs = 0;
    const uint8_t *next = in;
    for(;;) {
      if(!avail && left) {
        size_t n = left < EZ_IN ? (size_t)left : EZ_IN;
        if(read_at(z->fd, in, n, pos) != 0) goto done;
        pos += n;
        left -= n;
        next = in;
        avail = n;
      }
      size_t in_n = avail, out_n = TINFL_LZ_DICT_SIZE - ofs;
      tinfl_status st = tinfl_decompress(d, next, &in_n, dict, dict + ofs, &out_n, left ? TINFL_FLAG_HAS_MORE_INPUT : 0);
      next += in_n;
      avail -= in_n;
      if(out_n) {
        out += out_n;
        if(out > e->usize) goto done;                   /* more than the archive announced: stop before it fills the drive */
        crc = libdeflate_crc32(crc, dict + ofs, out_n);
        int s = sink(ctx, dict + ofs, out_n);
        if(s) { rc = s; goto done; }
        ofs = (ofs + out_n) & (TINFL_LZ_DICT_SIZE - 1);
      }
      if(st == TINFL_STATUS_DONE) break;
      if(st < TINFL_STATUS_DONE) goto done;
      if(st == TINFL_STATUS_NEEDS_MORE_INPUT && !avail && !left) goto done;
    }
  }
  if(out == e->usize && crc == e->crc) rc = 0;
done:
  free(in);
  free(dict);
  if(d) tinfl_decompressor_free(d);
  return rc;
}

typedef struct { uint8_t *p; size_t n, cap; } ez_mem_t;

static int
sink_mem(void *ctx, const uint8_t *data, size_t n) {
  ez_mem_t *m = ctx;
  if(m->n + n > m->cap) return -1;
  memcpy(m->p + m->n, data, n);
  m->n += n;
  return 0;
}

/* ---------------------------------------------------------------- the app folder */

static const ez_entry_t *
by_name(const emuzip_t *z, const char *name) {
  for(uint32_t i = 0; i < z->n; i++)
    if(!z->e[i].dir && !strcmp(z->names + z->e[i].name, name)) return &z->e[i];
  return NULL;
}

int
emuzip_find_app(emuzip_t *z, const char *title_id, char *content_version, size_t cvn, uint64_t *total, uint32_t *files, char *err, size_t en) {
  if(content_version && cvn) content_version[0] = 0;
  z->found = 0;
  int best = 99, many = 0;
  char prefix[EZ_MAX_NAME] = "";
  static const char tail[] = "sce_sys/param.json";
  const size_t tl = sizeof tail - 1;
  for(uint32_t i = 0; i < z->n; i++) {
    const char *n = z->names + z->e[i].name;
    size_t l = strlen(n);
    if(z->e[i].dir || l < tl || strcmp(n + l - tl, tail)) continue;
    size_t pl = l - tl;
    if(pl && n[pl - 1] != '/') continue;
    int depth = 0;
    for(size_t k = 0; k < pl; k++) depth += n[k] == '/';
    if(depth > 3) continue;
    char eboot[EZ_MAX_NAME + 16];
    snprintf(eboot, sizeof eboot, "%.*seboot.bin", (int)pl, n);
    if(!by_name(z, eboot)) continue;
    if(depth < best) { best = depth; many = 0; snprintf(prefix, sizeof prefix, "%.*s", (int)pl, n); }
    else if(depth == best) many = 1;
  }
  if(best == 99) { say(err, en, "Im Archiv ist kein Programm (eboot.bin und sce_sys/param.json)."); return -1; }
  if(many) { say(err, en, "Im Archiv liegen mehrere Programme."); return -1; }

  char param[EZ_MAX_NAME + 32];
  snprintf(param, sizeof param, "%s%s", prefix, tail);
  const ez_entry_t *pe = by_name(z, param);
  if(!pe || pe->usize > EZ_PARAM_MAX) { say(err, en, "Die param.json im Archiv ist ungültig."); return -1; }
  ez_mem_t m = { malloc((size_t)pe->usize + 1), 0, (size_t)pe->usize };
  if(!m.p) { say(err, en, "Zu wenig Arbeitsspeicher."); return -1; }
  int rc = read_entry(z, pe, sink_mem, &m);
  cJSON *root = rc == 0 ? cJSON_ParseWithLength((const char *)m.p, m.n) : NULL;
  free(m.p);
  const cJSON *tid = root ? cJSON_GetObjectItemCaseSensitive(root, "titleId") : NULL;
  if(!cJSON_IsString(tid)) {
    cJSON_Delete(root);
    say(err, en, "Die param.json im Archiv ist ungültig.");
    return -1;
  }
  if(strcmp(tid->valuestring, title_id)) {
    cJSON_Delete(root);
    say(err, en, "Das Archiv enthält ein anderes Programm als im Katalog steht.");
    return -1;
  }
  const cJSON *cv = cJSON_GetObjectItemCaseSensitive(root, "contentVersion");
  if(cJSON_IsString(cv) && content_version && cvn && strlen(cv->valuestring) < cvn) memcpy(content_version, cv->valuestring, strlen(cv->valuestring) + 1);
  cJSON_Delete(root);

  size_t pl = strlen(prefix);
  uint64_t sum = 0;
  uint32_t cnt = 0;
  for(uint32_t i = 0; i < z->n; i++) {
    const char *n = z->names + z->e[i].name;
    if(strncmp(n, prefix, pl) || !n[pl] || z->e[i].dir) continue;
    if(z->e[i].usize > EZ_MAX_TOTAL - sum) { say(err, en, "Das Archiv ist ausgepackt zu groß."); return -1; }
    sum += z->e[i].usize;
    cnt++;
  }
  snprintf(z->prefix, sizeof z->prefix, "%s", prefix);
  z->found = 1;
  z->total = sum;
  if(total) *total = sum;
  if(files) *files = cnt;
  if(err && en) err[0] = 0;
  return 0;
}

/* ---------------------------------------------------------------- writing it out */

typedef struct {
  int           fd;
  emuzip_tick_t tick;
  void         *ctx;
  uint64_t      done;
  int           werr;
} ez_out_t;

static int
sink_fd(void *ctx, const uint8_t *data, size_t n) {
  ez_out_t *o = ctx;
  size_t off = 0;
  while(off < n) {
    ssize_t w = write(o->fd, data + off, n - off);
    if(w < 0 && errno == EINTR) continue;
    if(w <= 0) { o->werr = w < 0 ? errno : ENOSPC; return -1; }
    off += (size_t)w;
  }
  o->done += n;
  return o->tick && o->tick(o->ctx, o->done) ? 1 : 0;
}

/* the folders above rel (rel itself too when it is one): made where they are missing, never through a link */
static int
make_dirs(const char *dest, const char *rel, int is_dir) {
  char path[1200];
  size_t dl = strlen(dest), rl = strlen(rel);
  if(dl + rl + 2 > sizeof path) { errno = ENAMETOOLONG; return -1; }
  memcpy(path, dest, dl);
  path[dl] = '/';
  memcpy(path + dl + 1, rel, rl + 1);
  size_t end = dl + 1 + rl;
  if(rl && path[end - 1] == '/') path[--end] = 0;
  for(size_t i = dl + 1; i <= end; i++) {
    if(i < end && path[i] != '/') continue;
    if(i == end && !is_dir) break;
    char c = path[i];
    path[i] = 0;
    if(mkdir(path, 0777) == 0) {
      (void)chmod(path, 0777);
    } else if(errno == EEXIST) {
      struct stat st;
      if(lstat(path, &st) != 0 || !S_ISDIR(st.st_mode)) { errno = ENOTDIR; return -1; }
    } else {
      return -1;
    }
    path[i] = c;
  }
  return 0;
}

static const char *
write_error(int e) {
  if(e == ENOSPC) return "Auf dem Laufwerk ist nicht genug Platz.";
  if(e == EFBIG) return "Das Laufwerk nimmt so große Dateien nicht an (FAT32).";
  return "Die Dateien ließen sich nicht schreiben.";
}

/* 0 once what was written under path is on the drive, else the errno */
static int
wait_for(const char *path) {
  const int fd = open(path, O_RDONLY | O_NOFOLLOW);
  if(fd < 0) return errno;
  const int bad = fsync(fd) != 0 ? errno : 0;
  (void)close(fd);
  return bad;
}

int
emuzip_extract(emuzip_t *z, const char *dest, emuzip_tick_t tick, void *ctx, char *err, size_t en) {
  if(!z->found) { say(err, en, "Das Archiv wurde nicht geprüft."); return -1; }
  size_t pl = strlen(z->prefix);
  ez_out_t o = { -1, tick, ctx, 0, 0 };
  for(uint32_t i = 0; i < z->n; i++) {
    const ez_entry_t *e = &z->e[i];
    const char *n = z->names + e->name;
    if(strncmp(n, z->prefix, pl) || !n[pl]) continue;
    const char *rel = n + pl;
    if(tick && tick(ctx, o.done)) return 1;
    if(make_dirs(dest, rel, e->dir) != 0) { say(err, en, write_error(errno)); return -1; }
    if(e->dir) continue;
    char path[1200];
    if((size_t)snprintf(path, sizeof path, "%s/%s", dest, rel) >= sizeof path) { say(err, en, "Ein Dateiname ist zu lang."); return -1; }
    o.fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0777);
    if(o.fd < 0) { say(err, en, write_error(errno)); return -1; }
    (void)fchmod(o.fd, 0777);
    o.werr = 0;
    int rc = read_entry(z, e, sink_fd, &o);
    int sync_bad = rc == 0 && e->usize >= EZ_SYNC_FROM && fsync(o.fd) != 0 ? errno : 0;
    int close_bad = close(o.fd) != 0 ? errno : 0;
    o.fd = -1;
    if(rc == 1) return 1;
    if(rc != 0 || sync_bad || close_bad) {
      say(err, en, o.werr ? write_error(o.werr) : rc != 0 ? "Eine Datei im Archiv ist beschädigt." : write_error(sync_bad ? sync_bad : close_bad));
      return -1;
    }
  }
  /* the small files: sync() hands them to the drive in one go but does not wait on this system, so each is waited for afterwards, and the folder
     it lies in once (a file system that cannot do that for folders is no fault) */
  sync();
  char last[1200] = "";
  for(uint32_t i = 0; i < z->n; i++) {
    const ez_entry_t *e = &z->e[i];
    const char *n = z->names + e->name;
    if(e->dir || strncmp(n, z->prefix, pl) || !n[pl]) continue;
    if(tick && tick(ctx, o.done)) return 1;
    char path[1200];
    if((size_t)snprintf(path, sizeof path, "%s/%s", dest, n + pl) >= sizeof path) { say(err, en, "Ein Dateiname ist zu lang."); return -1; }
    if(e->usize < EZ_SYNC_FROM) {
      const int bad = wait_for(path);
      if(bad) { say(err, en, write_error(bad)); return -1; }
    }
    char *slash = strrchr(path, '/');
    if(slash) *slash = 0;
    if(strcmp(path, last)) {
      (void)wait_for(path);
      snprintf(last, sizeof last, "%s", path);
    }
  }
  if(err && en) err[0] = 0;
  return 0;
}
