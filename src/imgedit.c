/* Changing files inside a .ffpkg (UFS2) or .ffpfs (plain PFS) image in place — see imgedit.h.
 *
 * A C port of the PC program "PS5 Dump & Image Converter" (the same user's, 05.12.2026): ps5_validator/utils/abbild_journal.py (the
 * undo journal, format 2), ufs2_bearbeiten.py and pfs_bearbeiten.py. The names of the steps follow those files, so that a change on
 * one side can be found on the other. Only what the app needs is here: put a file (new or replaced), make a folder, remove a file. */
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "imgedit.h"
#include "third_party/libdeflate/libdeflate.h"

/* ------------------------------------------------------------------ small helpers */

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t rd64(const uint8_t *p) { return (uint64_t)rd32(p) | (uint64_t)rd32(p + 4) << 32; }
static int32_t  ri32(const uint8_t *p) { return (int32_t)rd32(p); }
static int64_t  ri64(const uint8_t *p) { return (int64_t)rd64(p); }
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t *p, uint32_t v) { for(int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void wr64(uint8_t *p, uint64_t v) { for(int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i)); }

static int
pread_full(int fd, void *buf, size_t n, uint64_t off) {
  uint8_t *p = buf;
  while(n) {
    ssize_t k = pread(fd, p, n, (off_t)off);
    if(k < 0 && errno == EINTR) continue;
    if(k < 0) return errno ? errno : EIO;
    if(k == 0) return EIO;                               /* shorter than it should be */
    p += k; off += (uint64_t)k; n -= (size_t)k;
  }
  return 0;
}

static int
pwrite_full(int fd, const void *buf, size_t n, uint64_t off) {
  const uint8_t *p = buf;
  while(n) {
    ssize_t k = pwrite(fd, p, n, (off_t)off);
    if(k < 0 && errno == EINTR) continue;
    if(k <= 0) return errno ? errno : EIO;
    p += k; off += (uint64_t)k; n -= (size_t)k;
  }
  return 0;
}

static int
write_full(int fd, const void *buf, size_t n) {
  const uint8_t *p = buf;
  while(n) {
    ssize_t k = write(fd, p, n);
    if(k < 0 && errno == EINTR) continue;
    if(k <= 0) return errno ? errno : EIO;
    p += k; n -= (size_t)k;
  }
  return 0;
}

static uint32_t crc32_of(const void *p, size_t n) { return libdeflate_crc32(0, p, n); }

static void
say(char *why, size_t n, const char *fmt, ...) {
  if(!why || !n) return;
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(why, n, fmt, ap);
  va_end(ap);
}

/* the folder of a file forced to the disk (a rename is only safe once that is) */
static void
sync_dir_of(const char *path) {
  char d[1100];
  snprintf(d, sizeof(d), "%s", path);
  char *s = strrchr(d, '/');
  if(!s) return;
  if(s == d) s[1] = 0; else *s = 0;
  int fd = open(d, O_RDONLY);
  if(fd >= 0) { (void)fsync(fd); close(fd); }
}

static int
exists_path(const char *p) {
  struct stat st;
  return lstat(p, &st) == 0;
}

/* A name the editors accept: ASCII, printable, no slash, not "." or "..". */
static int
name_ok(const char *n) {
  size_t l = strlen(n);
  if(!l || l > 255 || !strcmp(n, ".") || !strcmp(n, "..")) return 0;
  for(size_t i = 0; i < l; i++) {
    unsigned char c = (unsigned char)n[i];
    if(c < 0x20 || c > 0x7E || c == '/' || c == '\\') return 0;
  }
  return 1;
}

static int
ascii_casecmp(const char *a, const char *b) {
  for(;; a++, b++) {
    unsigned char x = (unsigned char)*a, y = (unsigned char)*b;
    if(x >= 'A' && x <= 'Z') x = (unsigned char)(x + 32);
    if(y >= 'A' && y <= 'Z') y = (unsigned char)(y + 32);
    if(x != y) return (int)x - (int)y;
    if(!x) return 0;
  }
}

static uint32_t g_rand;
static uint32_t
rand31(void) {
  if(!g_rand) g_rand = (uint32_t)time(NULL) ^ (uint32_t)getpid() ^ (uint32_t)(uintptr_t)&g_rand;
  g_rand ^= g_rand << 13; g_rand ^= g_rand >> 17; g_rand ^= g_rand << 5;
  uint32_t v = g_rand & 0x7FFFFFFFu;
  return v ? v : 1;
}

/* ------------------------------------------------------------------ the undo journal (abbild_journal.py, format 2) */

#define JR_SUFFIX   ".undo"
#define JR_MAGIC1   "PS5CONV-EXFAT-UNDO1\n"
#define JR_MAGIC2   "PS5CONV-DIREKT-UNDO2\n"
#define JR_END      "ENDE-DES-JOURNALS!"
#define JR_LEN_REC  UINT64_MAX
#define JR_UNKNOWN  0xFFFFFFFFu
#define JR_SECTOR   512u
#define JR_MAX_FILE (768ull << 20)

typedef struct {
  uint64_t       off;
  const uint8_t *old;
  uint32_t       len;
  const uint8_t *neu;                  /* the new bytes (NULL: not known) */
  size_t         neu_len;
} jw_t;

/* the parts [from, to) of a place, cut at the sector borders of the FILE */
static uint32_t
jr_parts(uint64_t off, uint32_t len) {
  uint32_t n = 0;
  for(uint32_t from = 0; from < len;) {
    uint64_t to = (off + from) / JR_SECTOR * JR_SECTOR + JR_SECTOR - off;
    if(to > len) to = len;
    from = (uint32_t)to;
    n++;
  }
  return n;
}

static uint32_t
jr_part_end(uint64_t off, uint32_t len, uint32_t from) {
  uint64_t to = (off + from) / JR_SECTOR * JR_SECTOR + JR_SECTOR - off;
  return to > len ? len : (uint32_t)to;
}

/* the CRC of bytes [from, to) of neu[:len] + old[neu_len:] */
static uint32_t
jr_mixed_crc(const jw_t *r, uint32_t from, uint32_t to) {
  if(to <= r->neu_len) return crc32_of(r->neu + from, to - from);
  if(from >= r->neu_len) return crc32_of(r->old + from, to - from);
  uint32_t c = libdeflate_crc32(0, r->neu + from, r->neu_len - from);
  return libdeflate_crc32(c, r->old + r->neu_len, to - r->neu_len);
}

typedef struct {
  uint64_t       off;
  const uint8_t *old;
  uint32_t       len;
  const uint8_t *sums;                 /* 4 bytes each, or NULL */
  uint32_t       nsums;
} jr_t;

/* The records of a complete journal (format 1 or 2); *buf holds them (the caller frees). -1 when it is missing, cut off or wrong;
   -2 when it could not be read (no memory, a read error): then nothing is known about it, and it must stay as it is. *fmt (may be NULL): 1 or 2. */
static int
jr_parse(const char *path, uint8_t **buf, jr_t **recs, size_t *n, int *fmt) {
  *buf = NULL; *recs = NULL; *n = 0;
  if(fmt) *fmt = 0;
  int fd = open(path, O_RDONLY);
  if(fd < 0) return errno == ENOENT ? -1 : -2;
  struct stat st;
  if(fstat(fd, &st) != 0) { close(fd); return -2; }
  if(st.st_size < 0 || (uint64_t)st.st_size > JR_MAX_FILE) { close(fd); return -1; }
  size_t sz = (size_t)st.st_size;
  uint8_t *b = malloc(sz ? sz : 1);
  if(!b || (sz && pread_full(fd, b, sz, 0) != 0)) { free(b); close(fd); return -2; }
  close(fd);
  size_t pos;
  int f2;
  if(sz >= sizeof(JR_MAGIC2) - 1 && !memcmp(b, JR_MAGIC2, sizeof(JR_MAGIC2) - 1)) { f2 = 1; pos = sizeof(JR_MAGIC2) - 1; }
  else if(sz >= sizeof(JR_MAGIC1) - 1 && !memcmp(b, JR_MAGIC1, sizeof(JR_MAGIC1) - 1)) { f2 = 0; pos = sizeof(JR_MAGIC1) - 1; }
  else { free(b); return -1; }
  if(fmt) *fmt = f2 ? 2 : 1;
  if(pos + 8 > sz) { free(b); return -1; }
  uint64_t count = rd64(b + pos);
  pos += 8;
  if(count > sz / 16) { free(b); return -1; }
  jr_t *r = calloc(count ? (size_t)count : 1, sizeof(*r));
  if(!r) { free(b); return -2; }
  for(uint64_t i = 0; i < count; i++) {
    size_t hl = f2 ? 20 : 16;
    if(pos + hl > sz) goto bad;
    r[i].off = rd64(b + pos);
    r[i].len = rd32(b + pos + 8);
    uint32_t crc = rd32(b + pos + 12);
    uint32_t ns = f2 ? rd32(b + pos + 16) : JR_UNKNOWN;
    pos += hl;
    if(r[i].len > sz - pos) goto bad;
    r[i].old = b + pos;
    if(crc32_of(r[i].old, r[i].len) != crc) goto bad;
    pos += r[i].len;
    if(ns != JR_UNKNOWN) {
      if(ns != jr_parts(r[i].off, r[i].len) || (uint64_t)ns * 4 > sz - pos) goto bad;
      r[i].sums = b + pos;
      r[i].nsums = ns;
      pos += (size_t)ns * 4;
    }
  }
  if(pos + sizeof(JR_END) - 1 > sz || memcmp(b + pos, JR_END, sizeof(JR_END) - 1)) goto bad;
  *buf = b; *recs = r; *n = (size_t)count;
  return 0;
bad:
  free(r);
  free(b);
  return -1;
}

/* mode 0: every checked place is, sector by sector, old or new (the run that broke off); 1: every one is new (the run was finished).
   Places without new sums are not checked. Returns 1 when that holds (mode 1: and at least one place was checked), 0 when not,
   -1 when the image could not be read (no memory, a read error): then it says nothing either way. */
static int
jr_matches(int fd, const jr_t *r, size_t n, int mode) {
  size_t checked = 0;
  for(size_t i = 0; i < n; i++) {
    if(!r[i].sums || r[i].off == JR_LEN_REC) continue;
    uint8_t *now = malloc(r[i].len ? r[i].len : 1);
    if(!now) return -1;
    if(r[i].len && pread_full(fd, now, r[i].len, r[i].off) != 0) { free(now); return -1; }
    uint32_t k = 0;
    for(uint32_t from = 0; from < r[i].len; k++) {
      uint32_t to = jr_part_end(r[i].off, r[i].len, from);
      int is_new = crc32_of(now + from, to - from) == rd32(r[i].sums + 4 * k);
      int is_old = !memcmp(now + from, r[i].old + from, to - from);
      if(mode ? !is_new : !(is_new || is_old)) { free(now); return 0; }
      from = to;
    }
    free(now);
    checked++;
  }
  return mode ? checked > 0 : 1;
}

static void
free_name(const char *base, const char *suffix, char *out, size_t n) {
  snprintf(out, n, "%s%s", base, suffix);
  for(int k = 2; exists_path(out) && k < 1000; k++) snprintf(out, n, "%s%s%d", base, suffix, k);
}

enum { JR_NONE = 0, JR_REPLAYED = 1, JR_FOREIGN = 2, JR_INCOMPLETE = 3, JR_DEFECT = -1 };

/* Plays a complete journal back (old bytes, then the old length) and removes it. own: the journal was written by this run just now,
   it is played back without the check that it belongs to the image. Not own and every place already new: the run was written through
   and only the removal of its journal failed; the journal goes, the image stays (JR_NONE). */
static int
jr_replay(const char *image, int own, char *why, size_t wn) {
  char jp[1100], part[1110];
  snprintf(jp, sizeof(jp), "%s" JR_SUFFIX, image);
  snprintf(part, sizeof(part), "%s.neu", jp);
  const char *src = exists_path(jp) ? jp : part;
  if(!exists_path(src)) return JR_NONE;
  uint8_t *buf;
  jr_t *r;
  size_t n;
  int fmt = 0;
  int pr = jr_parse(src, &buf, &r, &n, &fmt);
  if(pr == -2) {
    say(why, wn, "Das Undo-Journal neben dem Abbild ließ sich gerade nicht lesen; es bleibt liegen, das Abbild kann halb geschrieben sein.");
    return JR_DEFECT;
  }
  if(pr == 0) {
    int fd = open(image, O_RDWR);
    if(fd < 0) { int er = errno; free(r); free(buf); say(why, wn, "Das Abbild ließ sich zum Zurückspielen nicht öffnen: %s", strerror(er)); return JR_DEFECT; }
    int foreign = 0;
    if(!own) {
      /* A journal this run did not write is evidence only as far as it can be checked against the image (review 19.12.2026):
         - format 1 has no sums of the new bytes, so nothing ties it to this image, and the app never wrote it: it is not played back;
         - the old bytes were read from the image, so every place lies inside it as it is now (it never shrinks during a change), and the
           length to go back to is not above it. A place outside is another image's journal, or a made-up one.
         Before the comparison with the image, not after it: that one reads every place with sums, a place behind the end of the image is
         a read error to it, and the journal of another image stayed lying as "could not be read" for good (second review of 19.12.2026). */
      struct stat ist;
      if(fstat(fd, &ist) != 0) {
        close(fd); free(r); free(buf);
        say(why, wn, "Das Abbild ließ sich zum Prüfen des Undo-Journals nicht lesen; das Journal bleibt liegen.");
        return JR_DEFECT;
      }
      if(fmt != 2) foreign = 1;
      for(size_t i = 0; !foreign && i < n; i++) {
        if(r[i].off == JR_LEN_REC) { if(r[i].len == 8 && rd64(r[i].old) > (uint64_t)ist.st_size) foreign = 1; continue; }
        if(r[i].off > (uint64_t)ist.st_size || r[i].len > (uint64_t)ist.st_size - r[i].off) foreign = 1;
      }
    }
    if(!own && !foreign) {
      int done = jr_matches(fd, r, n, 1);
      int fits = jr_matches(fd, r, n, 0);
      if(done < 0 || fits < 0) {
        close(fd); free(r); free(buf);
        say(why, wn, "Das Abbild ließ sich zum Prüfen des Undo-Journals nicht lesen; das Journal bleibt liegen.");
        return JR_DEFECT;
      }
      if(done == 1) {
        close(fd); free(r); free(buf);
        unlink(jp);
        unlink(part);
        return JR_NONE;
      }
      foreign = !fits;
    }
    int rc = 0;
    if(!foreign) {
      int64_t len = -1;
      for(size_t i = n; i-- > 0;) {
        if(r[i].off == JR_LEN_REC) { if(r[i].len == 8) len = (int64_t)rd64(r[i].old); continue; }
        if(!rc && r[i].len) rc = pwrite_full(fd, r[i].old, r[i].len, r[i].off);
      }
      if(!rc && len >= 0 && ftruncate(fd, (off_t)len) != 0) rc = errno ? errno : EIO;
      if(!rc && fsync(fd) != 0) rc = errno ? errno : EIO;
    }
    close(fd);
    free(r);
    free(buf);
    if(rc) { say(why, wn, "Das Undo-Journal ließ sich nicht zurückspielen: %s", strerror(rc)); return JR_DEFECT; }
    if(foreign) {
      char to[1130];
      free_name(jp, ".fremd", to, sizeof(to));
      if(rename(src, to) != 0) snprintf(to, sizeof(to), "%s", src);
      if(strcmp(src, jp)) unlink(jp);
      if(strcmp(src, part)) unlink(part);
      say(why, wn, "Ein Undo-Journal neben dem Abbild passt nicht zu ihm; es ist nicht zurückgespielt und liegt jetzt als %s daneben.", strrchr(to, '/') ? strrchr(to, '/') + 1 : to);
      return JR_FOREIGN;
    }
    unlink(jp);
    unlink(part);
    say(why, wn, "Ein abgebrochener Schreibvorgang ist zurückgenommen; das Abbild ist wieder wie vorher.");
    return JR_REPLAYED;
  }
  if(src == jp) {
    /* a .undo is only made complete (renamed after fsync): one that cannot be read is damaged, never deleted */
    char to[1130];
    free_name(jp, ".defekt", to, sizeof(to));
    if(rename(jp, to) == 0) unlink(part);
    say(why, wn, "Das Undo-Journal neben dem Abbild lässt sich nicht lesen (jetzt %s); das Abbild kann halb geschrieben sein.", strrchr(to, '/') ? strrchr(to, '/') + 1 : to);
    return JR_DEFECT;
  }
  unlink(part);
  return JR_INCOMPLETE;
}

/* Writes the journal and forces it to the disk; the end mark comes last and makes it valid. len_before >= 0: the image will grow,
   playing back cuts it to that length again. */
static int
jr_write(const char *image, const jw_t *w, size_t n, int64_t len_before, char *why, size_t wn) {
  char jp[1100], part[1110];
  snprintf(jp, sizeof(jp), "%s" JR_SUFFIX, image);
  snprintf(part, sizeof(part), "%s.neu", jp);
  if(exists_path(jp)) {
    /* an earlier run failed and its journal could not be played back: it is the only way back for the image. Unless that run was
       written through, and only the removal of the journal failed. */
    uint8_t *buf;
    jr_t *r;
    size_t rn;
    int done = 0;
    if(jr_parse(jp, &buf, &r, &rn, NULL) == 0) {
      int fd = open(image, O_RDONLY);
      if(fd >= 0) { done = jr_matches(fd, r, rn, 1); close(fd); }
      free(r);
      free(buf);
    }
    if(done != 1) { say(why, wn, "Neben dem Abbild liegt noch ein unerledigtes Undo-Journal (%s" JR_SUFFIX ")." , strrchr(image, '/') ? strrchr(image, '/') + 1 : image); return EEXIST; }
    unlink(jp);
  }
  int fd = open(part, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if(fd < 0) { int e = errno; say(why, wn, "Das Undo-Journal ließ sich nicht anlegen: %s", strerror(e)); return e; }
  int rc = write_full(fd, JR_MAGIC2, sizeof(JR_MAGIC2) - 1);
  uint8_t h[20];
  wr64(h, (uint64_t)n + (len_before >= 0 ? 1 : 0));
  if(!rc) rc = write_full(fd, h, 8);
  for(size_t i = 0; i < n && !rc; i++) {
    uint32_t ns = w[i].neu ? jr_parts(w[i].off, w[i].len) : JR_UNKNOWN;
    wr64(h, w[i].off);
    wr32(h + 8, w[i].len);
    wr32(h + 12, crc32_of(w[i].old, w[i].len));
    wr32(h + 16, ns);
    rc = write_full(fd, h, 20);
    if(!rc && w[i].len) rc = write_full(fd, w[i].old, w[i].len);
    if(!rc && w[i].neu) {
      uint8_t s[4];
      for(uint32_t from = 0; from < w[i].len && !rc;) {
        uint32_t to = jr_part_end(w[i].off, w[i].len, from);
        wr32(s, jr_mixed_crc(&w[i], from, to));
        rc = write_full(fd, s, 4);
        from = to;
      }
    }
  }
  if(!rc && len_before >= 0) {
    uint8_t l[8];
    wr64(l, (uint64_t)len_before);
    wr64(h, JR_LEN_REC);
    wr32(h + 8, 8);
    wr32(h + 12, crc32_of(l, 8));
    wr32(h + 16, JR_UNKNOWN);
    rc = write_full(fd, h, 20);
    if(!rc) rc = write_full(fd, l, 8);
  }
  if(!rc) rc = write_full(fd, JR_END, sizeof(JR_END) - 1);
  if(!rc && fsync(fd) != 0) rc = errno ? errno : EIO;
  if(close(fd) != 0 && !rc) rc = errno ? errno : EIO;
  if(!rc && rename(part, jp) != 0) rc = errno ? errno : EIO;
  if(rc) { unlink(part); say(why, wn, "Das Undo-Journal ließ sich nicht schreiben: %s", strerror(rc)); return rc; }
  sync_dir_of(jp);
  return 0;
}

static void
jr_remove(const char *image) {
  char jp[1100];
  snprintf(jp, sizeof(jp), "%s" JR_SUFFIX, image);
  for(int i = 0; i < 3; i++) {
    if(unlink(jp) == 0 || errno == ENOENT) return;
    usleep(200000u * (unsigned)(i + 1));
  }
}

/* host tests only: stop the process at a point of the commit, as a power cut would */
#ifdef IMGEDIT_TEST
static void
test_crash(const char *point) {
  const char *c = getenv("IMGEDIT_CRASH");
  if(c && !strcmp(c, point)) _exit(9);
}
#else
#define test_crash(point) ((void)0)
#endif

/* ------------------------------------------------------------------ the editor */

struct ufs_ed;
struct pfs_ed;

struct imged {
  char           path[1024];
  int            fd;
  int            kind;                 /* 1 ufs2, 2 pfs */
  int            broken;               /* a step failed: no commit */
  int            damaged;              /* a commit failed and the journal could not put the image back */
  int            committed;            /* written: the editor's state is that of before, only imged_close is left */
  char           why[400];
  struct ufs_ed *u;
  struct pfs_ed *p;
};

#define FAIL(e, code, ...) do { say((e)->why, sizeof((e)->why), __VA_ARGS__); return (code); } while(0)

/* ================================================================== UFS2 (ufs2_bearbeiten.py) */

#define U_SB_OFF      65536ull
#define U_SB_SIZE     8192u
#define U_MAGIC       0x19540119u
#define U_MAGIC_OFF   0x55C
#define U_CG_MAGIC    0x090255
/* the fixed part of a cylinder group header (struct cg of UFS2 up to cg_space): every field read lies in it; a smaller fs_cgsize in the
   superblock let the check read past the buffer (fuzzer, 08.12.2026) */
#define U_CG_HEAD 0xA8
#define U_INO         256u
#define U_ROOT        2u
#define U_NDADDR      12u
#define U_DIRBLK      512u
#define U_DT_DIR      4
#define U_DT_REG      8
#define U_IFMT        0xF000
#define U_IFDIR       0x4000
#define U_IFREG       0x8000
#define U_PERM        0555
#define U_FLAGS_FOREIGN (0x01 | 0x02 | 0x04 | 0x08 | 0x40 | 0x200)
#define U_JOURNAL_MAX (256ull << 20)

typedef struct { uint32_t cg; uint8_t *cur, *disk; int dirty; } u_cg_t;
typedef struct { uint32_t ino; uint8_t cur[U_INO], disk[U_INO]; } u_ino_t;
typedef struct {
  uint32_t ino;
  uint8_t *raw;
  size_t   size;
  int64_t *blocks;                     /* fragment address per logical block */
  size_t   nblocks;
  uint8_t *changed;                    /* per logical block */
} u_dir_t;
typedef struct { int64_t frag; uint8_t *data; size_t len; } u_blk_t;
typedef struct { int64_t *blocks; size_t n; uint8_t *data; uint64_t size; } u_data_t;

typedef struct ufs_ed {
  uint64_t  end;
  uint8_t   sb[U_SB_SIZE], sb_disk[U_SB_SIZE];
  int32_t   sblkno, cblkno, iblkno, dblkno, bs, fs, fpb, fpg, cgsize, cssize, contig;
  uint32_t  ncg, ipg, nindir, inopb;
  int64_t   csaddr;
  uint8_t  *cs, *cs_disk, *cgtmp;
  u_cg_t   *cgs;   size_t ncgs, capcgs;
  u_ino_t **inos;  size_t ninos, capinos;
  u_dir_t **dirs;  size_t ndirs, capdirs;
  u_blk_t  *plan;  size_t nplan, capplan;
  u_data_t *pdata; size_t npdata, cappdata;
  uint8_t  *recount;                   /* per group: its counters are to be counted again */
  int64_t  *freed; size_t nfreed, capfreed;    /* blocks that became free in this session (used on the disk) */
} ufs_ed_t;

static int
grow(void **arr, size_t *cap, size_t need, size_t elem) {
  if(need <= *cap) return 0;
  size_t nc = *cap ? *cap * 2 : 16;
  while(nc < need) nc *= 2;
  void *n = realloc(*arr, nc * elem);
  if(!n) return ENOMEM;
  *arr = n;
  *cap = nc;
  return 0;
}

static int
u_read(imged_t *e, uint64_t off, void *buf, size_t len) {
  if(off + len > e->u->end || off + len < off) FAIL(e, EIO, "Zugriff hinter dem Ende des Abbilds (Offset %llu, %zu Bytes).", (unsigned long long)off, len);
  int rc = pread_full(e->fd, buf, len, off);
  if(rc) FAIL(e, rc, "Das Abbild ließ sich nicht lesen (Offset %llu): %s", (unsigned long long)off, strerror(rc));
  return 0;
}

static int
u_load(imged_t *e) {
  ufs_ed_t *u = e->u;
  struct stat st;
  if(fstat(e->fd, &st) != 0) FAIL(e, EIO, "Das Abbild ließ sich nicht prüfen.");
  u->end = (uint64_t)st.st_size;
  if(u->end < U_SB_OFF + U_SB_SIZE) FAIL(e, EINVAL, "Kein UFS2-Abbild (zu klein).");
  int rc = u_read(e, U_SB_OFF, u->sb, U_SB_SIZE);
  if(rc) return rc;
  const uint8_t *sb = u->sb;
  if(rd32(sb + U_MAGIC_OFF) != U_MAGIC) FAIL(e, ENOTSUP, "Kein UFS2-Abbild.");
  u->sblkno = ri32(sb + 0x08); u->cblkno = ri32(sb + 0x0C); u->iblkno = ri32(sb + 0x10); u->dblkno = ri32(sb + 0x14);
  u->ncg = rd32(sb + 0x2C);
  u->bs = ri32(sb + 0x30); u->fs = ri32(sb + 0x34); u->fpb = ri32(sb + 0x38);
  u->ipg = rd32(sb + 0xB8); u->fpg = ri32(sb + 0xBC);
  u->cgsize = ri32(sb + 0xA0); u->cssize = ri32(sb + 0x9C);
  u->csaddr = ri64(sb + 0x448);
  u->contig = ri32(sb + 0x524);
  int32_t flags = ri32(sb + 0x520), metackhash = ri32(sb + 0x51C);
  if(u->bs < 4096 || u->bs > 65536 || (u->bs & (u->bs - 1)) || u->fs < 512 || (u->fs & (u->fs - 1)) || u->fpb != u->bs / u->fs ||
     (u->fpb != 1 && u->fpb != 2 && u->fpb != 4 && u->fpb != 8) || u->ncg == 0 || u->ncg > 1000000 || u->ipg == 0 || u->fpg <= 0 ||
     u->iblkno <= 0 || u->dblkno <= u->iblkno || u->cgsize < U_CG_HEAD || u->cgsize > (1 << 20) || u->cssize <= 0 || u->cssize > (64 << 20) ||
     (uint64_t)u->cssize < (uint64_t)u->ncg * 16 || u->csaddr <= 0)
    FAIL(e, EINVAL, "Unplausible Werte im Superblock des UFS2-Abbilds.");
  if((flags & U_FLAGS_FOREIGN) || metackhash) FAIL(e, ENOTSUP, "Nicht unterstützt: Soft Updates, Journal, Prüfsummen oder unsauberes Dateisystem (fs_flags 0x%X).", (unsigned)flags);
  if(sb[0xD1] != 1) FAIL(e, ENOTSUP, "Das Dateisystem im Abbild ist nicht als sauber markiert.");
  if(u->contig < 0 || u->contig > 16) FAIL(e, EINVAL, "Unplausible Cluster-Summengröße %d.", u->contig);
  u->nindir = (uint32_t)u->bs / 8;
  u->inopb = (uint32_t)u->bs / U_INO;
  memcpy(u->sb_disk, u->sb, U_SB_SIZE);
  u->cs = malloc((size_t)u->cssize);
  u->cs_disk = malloc((size_t)u->cssize);
  u->cgtmp = malloc((size_t)u->cgsize);
  u->recount = calloc(u->ncg, 1);
  if(!u->cs || !u->cs_disk || !u->cgtmp || !u->recount) FAIL(e, ENOMEM, "Zu wenig Speicher.");
  rc = u_read(e, (uint64_t)u->csaddr * (uint64_t)u->fs, u->cs, (size_t)u->cssize);
  if(rc) return rc;
  memcpy(u->cs_disk, u->cs, (size_t)u->cssize);
  return 0;
}

static u_cg_t *
u_cg_cached(ufs_ed_t *u, uint32_t cg) {
  for(size_t i = 0; i < u->ncgs; i++) if(u->cgs[i].cg == cg) return &u->cgs[i];
  return NULL;
}

static int
u_cg_check(imged_t *e, uint32_t cg, const uint8_t *h) {
  if(ri32(h + 4) != U_CG_MAGIC || ri32(h + 0x0C) != (int32_t)cg) FAIL(e, EIO, "Zylindergruppe %u beschädigt (Magic oder Nummer).", cg);
  int32_t iused = ri32(h + 0x5C), freeoff = ri32(h + 0x60), csum = ri32(h + 0x68), coff = ri32(h + 0x6C), ncl = ri32(h + 0x70);
  /* cg_ndblk bounds every walk over the free bitmap (counting, allocating): more than fpg would read past the bitmap and hand out
     blocks of the next group (review 08.12.2026) */
  int32_t ndblk = ri32(h + 0x14);
  if(ndblk < 0 || ndblk > e->u->fpg) FAIL(e, EIO, "Zylindergruppe %u beschädigt (Blockzahl %d).", cg, (int)ndblk);
  /* every bitmap and the cluster summary lie behind the fixed header: one over it would change its own offsets while blocks and
     inodes are handed out, and the next count reads anywhere (fuzzer, 08.12.2026 nachmittags; newfs puts the first one at 0xA8) */
  if(iused < U_CG_HEAD || (int64_t)iused + (int64_t)((e->u->ipg + 7) / 8) > e->u->cgsize || freeoff < U_CG_HEAD || (int64_t)freeoff + (e->u->fpg + 7) / 8 > e->u->cgsize ||
     (e->u->contig > 0 && ncl > 0 && (csum < U_CG_HEAD || coff < U_CG_HEAD || (int64_t)csum + 4 * (e->u->contig + 1) > e->u->cgsize || (int64_t)coff + (ncl + 7) / 8 > e->u->cgsize)))
    FAIL(e, EIO, "Zylindergruppe %u beschädigt (Lage der Bitmaps).", cg);
  return 0;
}

/* The header of group cg: cached and changeable. */
static u_cg_t *
u_cg(imged_t *e, uint32_t cg) {
  ufs_ed_t *u = e->u;
  u_cg_t *c = u_cg_cached(u, cg);
  if(c) return c;
  if(cg >= u->ncg) { say(e->why, sizeof(e->why), "Zylindergruppe %u außerhalb des Dateisystems.", cg); return NULL; }
  if(grow((void **)&u->cgs, &u->capcgs, u->ncgs + 1, sizeof(*u->cgs))) { say(e->why, sizeof(e->why), "Zu wenig Speicher."); return NULL; }
  uint8_t *cur = malloc((size_t)u->cgsize), *disk = malloc((size_t)u->cgsize);
  if(!cur || !disk) { free(cur); free(disk); say(e->why, sizeof(e->why), "Zu wenig Speicher."); return NULL; }
  uint64_t off = ((uint64_t)cg * (uint64_t)u->fpg + (uint64_t)u->cblkno) * (uint64_t)u->fs;
  if(u_read(e, off, cur, (size_t)u->cgsize) || u_cg_check(e, cg, cur)) { free(cur); free(disk); return NULL; }
  memcpy(disk, cur, (size_t)u->cgsize);
  c = &u->cgs[u->ncgs++];
  c->cg = cg; c->cur = cur; c->disk = disk; c->dirty = 0;
  return c;
}

/* The header of group cg as it is now, without keeping it: the cached one, else read into cgtmp. */
static const uint8_t *
u_cg_peek(imged_t *e, uint32_t cg, int disk) {
  ufs_ed_t *u = e->u;
  u_cg_t *c = u_cg_cached(u, cg);
  if(c) return disk ? c->disk : c->cur;
  uint64_t off = ((uint64_t)cg * (uint64_t)u->fpg + (uint64_t)u->cblkno) * (uint64_t)u->fs;
  if(u_read(e, off, u->cgtmp, (size_t)u->cgsize) || u_cg_check(e, cg, u->cgtmp)) return NULL;
  return u->cgtmp;
}

/* -1 error, 1 free, 0 used */
static int
u_frag_free(imged_t *e, int64_t frag, int disk) {
  ufs_ed_t *u = e->u;
  uint32_t cg = (uint32_t)(frag / u->fpg), lo = (uint32_t)(frag % u->fpg);
  const uint8_t *h = u_cg_peek(e, cg, disk);
  if(!h) return -1;
  return (h[ri32(h + 0x60) + (lo >> 3)] >> (lo & 7)) & 1;
}

static int
u_frags_set(imged_t *e, int64_t frag, int n, int free_) {
  ufs_ed_t *u = e->u;
  uint32_t cg = (uint32_t)(frag / u->fpg), lo = (uint32_t)(frag % u->fpg);
  u_cg_t *c = u_cg(e, cg);
  if(!c) return EIO;
  uint8_t *bm = c->cur + ri32(c->cur + 0x60);
  for(uint32_t f = lo; f < lo + (uint32_t)n; f++) {
    if(free_) bm[f >> 3] |= (uint8_t)(1u << (f & 7));
    else bm[f >> 3] &= (uint8_t)~(1u << (f & 7));
  }
  u->recount[cg] = 1;
  return 0;
}

static int
u_block_used_on_disk(imged_t *e, int64_t frag) {
  for(int i = 0; i < e->u->fpb; i++) {
    int f = u_frag_free(e, frag + i, 1);
    if(f < 0) return -1;
    if(!f) return 1;
  }
  return 0;
}

static int
popcount8(uint8_t v) { int n = 0; while(v) { n += v & 1; v >>= 1; } return n; }

/* _gruppe_neu_zaehlen: counters, frsum, cluster bitmap and summary of a group out of its bitmap */
static void
u_group_count(ufs_ed_t *u, u_cg_t *c) {
  uint8_t *k = c->cur;
  const int fpb = u->fpb;
  const int32_t usable = ri32(k + 0x14);
  const uint8_t *bm = k + ri32(k + 0x60);
  const unsigned mask = (1u << fpb) - 1;
#define UBIT(f) ((bm[(f) >> 3] >> ((f) & 7)) & 1)
  int32_t blocks = usable / fpb, free_blocks = 0, free_rest = 0, frsum[8] = { 0 };
  for(int32_t blk = 0; blk < blocks; blk++) {
    int32_t f = blk * fpb;
    unsigned v = (bm[f >> 3] >> (f & 7)) & mask;
    if(v == mask) { free_blocks++; continue; }
    free_rest += popcount8((uint8_t)v);
    if(v) {
      int run = 0;
      for(int ff = 0; ff < fpb; ff++) {
        if(UBIT(f + ff)) run++;
        else { if(run > 0 && run < 8) frsum[run]++; run = 0; }
      }
      if(run > 0 && run < 8) frsum[run]++;
    }
  }
  int run = 0;
  for(int32_t f = blocks * fpb; f < usable; f++) {
    if(UBIT(f)) { free_rest++; run++; }
    else { if(run > 0 && run < 8) frsum[run]++; run = 0; }
  }
  if(run > 0 && run < 8) frsum[run]++;
  const int32_t csum_off = ri32(k + 0x68), cl_off = ri32(k + 0x6C), cl_blocks = ri32(k + 0x70);
  if(u->contig > 0 && cl_blocks > 0) {
    uint8_t *cbm = k + cl_off;
    memset(cbm, 0, (size_t)(cl_blocks + 7) / 8);
    for(int32_t blk = 0; blk < cl_blocks; blk++) {
      int32_t f0 = blk * fpb;
      if(f0 + fpb <= usable && ((bm[f0 >> 3] >> (f0 & 7)) & mask) == mask) cbm[blk >> 3] |= (uint8_t)(1u << (blk & 7));
    }
    int32_t sum[17] = { 0 };
    int r = 0;
    for(int32_t blk = 0; blk < cl_blocks; blk++) {
      if((cbm[blk >> 3] >> (blk & 7)) & 1) r++;
      else if(r) { sum[r < u->contig ? r : u->contig]++; r = 0; }
    }
    if(r) sum[r < u->contig ? r : u->contig]++;
    for(int i = 1; i <= u->contig; i++) wr32(k + csum_off + 4 * i, (uint32_t)sum[i]);
  }
#undef UBIT
  const uint8_t *ibm = k + ri32(k + 0x5C);
  int32_t used = 0;
  for(uint32_t i = 0; i < (u->ipg + 7) / 8; i++) {
    uint8_t v = ibm[i];
    if(i == (u->ipg + 7) / 8 - 1 && (u->ipg & 7)) v &= (uint8_t)((1u << (u->ipg & 7)) - 1);
    used += popcount8(v);
  }
  int32_t ndir = ri32(k + 0x18), free_inodes = (int32_t)u->ipg - used;
  wr32(k + 0x18, (uint32_t)ndir); wr32(k + 0x1C, (uint32_t)free_blocks); wr32(k + 0x20, (uint32_t)free_inodes); wr32(k + 0x24, (uint32_t)free_rest);
  for(int i = 0; i < 8; i++) wr32(k + 0x34 + 4 * i, (uint32_t)frsum[i]);
  uint8_t *cs = u->cs + (size_t)c->cg * 16;
  wr32(cs, (uint32_t)ndir); wr32(cs + 4, (uint32_t)free_blocks); wr32(cs + 8, (uint32_t)free_inodes); wr32(cs + 12, (uint32_t)free_rest);
}

static void
u_counters_refresh(ufs_ed_t *u) {
  for(size_t i = 0; i < u->ncgs; i++)
    if(u->recount[u->cgs[i].cg]) { u_group_count(u, &u->cgs[i]); u->recount[u->cgs[i].cg] = 0; }
  int64_t sum[4] = { 0 };
  for(uint32_t cg = 0; cg < u->ncg; cg++)
    for(int i = 0; i < 4; i++) sum[i] += ri32(u->cs + (size_t)cg * 16 + 4 * i);
  for(int i = 0; i < 4; i++) { wr32(u->sb + 0xC0 + 4 * i, (uint32_t)sum[i]); wr64(u->sb + 0x3F0 + 8 * i, (uint64_t)sum[i]); }
}

/* ---- inodes */

static uint64_t
u_ino_off(ufs_ed_t *u, uint32_t ino) {
  uint32_t cg = ino / u->ipg, idx = ino % u->ipg;
  return ((uint64_t)cg * (uint64_t)u->fpg + (uint64_t)u->iblkno) * (uint64_t)u->fs + (uint64_t)idx * U_INO;
}

static uint8_t *
u_ino(imged_t *e, uint32_t ino) {
  ufs_ed_t *u = e->u;
  if((uint64_t)ino >= (uint64_t)u->ncg * u->ipg) { say(e->why, sizeof(e->why), "Inode %u außerhalb des Dateisystems.", ino); return NULL; }
  for(size_t i = 0; i < u->ninos; i++) if(u->inos[i]->ino == ino) return u->inos[i]->cur;
  if(grow((void **)&u->inos, &u->capinos, u->ninos + 1, sizeof(*u->inos))) { say(e->why, sizeof(e->why), "Zu wenig Speicher."); return NULL; }
  u_ino_t *n = calloc(1, sizeof(*n));
  if(!n) { say(e->why, sizeof(e->why), "Zu wenig Speicher."); return NULL; }
  n->ino = ino;
  if(u_read(e, u_ino_off(u, ino), n->disk, U_INO)) { free(n); return NULL; }
  memcpy(n->cur, n->disk, U_INO);
  u->inos[u->ninos++] = n;
  return n->cur;
}

static uint16_t u_mode(const uint8_t *r) { return rd16(r); }
static uint64_t u_size(const uint8_t *r) { return rd64(r + 0x10); }

/* _inode_zuteilen */
static int64_t
u_ino_alloc(imged_t *e, uint32_t pref, int dir) {
  ufs_ed_t *u = e->u;
  for(uint32_t k = 0; k < u->ncg; k++) {
    uint32_t cg = (pref + k) % u->ncg;
    if(!u->recount[cg] && ri32(u->cs + (size_t)cg * 16 + 8) <= 0) continue;
    const uint8_t *h = u_cg_peek(e, cg, 0);
    if(!h) return -1;
    const uint8_t *ibm = h + ri32(h + 0x5C);
    int64_t found = -1;
    for(uint32_t idx = 0; idx < u->ipg; idx++) {
      if(cg == 0 && idx < 3) continue;
      if(!((ibm[idx >> 3] >> (idx & 7)) & 1)) { found = idx; break; }
    }
    if(found < 0) continue;
    u_cg_t *c = u_cg(e, cg);
    if(!c) return -1;
    uint32_t idx = (uint32_t)found;
    uint8_t *kopf = c->cur;
    kopf[ri32(kopf + 0x5C) + (idx >> 3)] |= (uint8_t)(1u << (idx & 7));
    int32_t inited = ri32(kopf + 0x78);
    if((int64_t)idx >= inited) {
      /* UFS2 makes inodes only when they are used: the group knows the first cg_initediblk; behind that the limit moves on and
         the new places are written empty */
      uint32_t nw = (idx / u->inopb + 1) * u->inopb;
      if(nw > u->ipg) nw = u->ipg;
      wr32(kopf + 0x78, nw);
      for(uint32_t fr = (uint32_t)(inited < 0 ? 0 : inited); fr < nw; fr++) {
        uint8_t *r = u_ino(e, cg * u->ipg + fr);
        if(!r) return -1;
        memset(r, 0, U_INO);
        wr32(r + 0x50, rand31());
      }
    }
    if(dir) wr32(kopf + 0x18, (uint32_t)(ri32(kopf + 0x18) + 1));
    u->recount[cg] = 1;
    return (int64_t)cg * u->ipg + idx;
  }
  FAIL(e, -1, "Keine freie Inode mehr im Abbild.");
}

static int
u_ino_free(imged_t *e, uint32_t ino) {
  ufs_ed_t *u = e->u;
  uint8_t *r = u_ino(e, ino);
  if(!r) return EIO;
  uint32_t cg = ino / u->ipg, idx = ino % u->ipg;
  u_cg_t *c = u_cg(e, cg);
  if(!c) return EIO;
  if((u_mode(r) & U_IFMT) == U_IFDIR) wr32(c->cur + 0x18, (uint32_t)(ri32(c->cur + 0x18) - 1));
  c->cur[ri32(c->cur + 0x5C) + (idx >> 3)] &= (uint8_t)~(1u << (idx & 7));
  int32_t gen = ri32(r + 0x50);
  memset(r, 0, U_INO);
  uint32_t ng = (uint32_t)(gen + 1) & 0x7FFFFFFFu;
  wr32(r + 0x50, ng ? ng : 1);
  u->recount[cg] = 1;
  return 0;
}

static uint8_t *
u_new_ino(imged_t *e, uint32_t ino, int dir, int nlink, uint32_t depth) {
  uint8_t *r = u_ino(e, ino);
  if(!r) return NULL;
  uint32_t gen = rd32(r + 0x50);
  if(!gen) gen = rand31();
  memset(r, 0, U_INO);
  int64_t now = (int64_t)time(NULL);
  wr16(r, (uint16_t)((dir ? U_IFDIR : U_IFREG) | U_PERM));
  wr16(r + 2, (uint16_t)nlink);
  wr32(r + 0x0C, (uint32_t)e->u->bs);
  for(int i = 0; i < 4; i++) wr64(r + 0x20 + 8 * i, (uint64_t)now);
  wr32(r + 0x50, gen);
  if(dir) wr32(r + 0xF0, depth);
  return r;
}

static void
u_nlink_add(uint8_t *r, int by) { wr16(r + 2, (uint16_t)((int16_t)rd16(r + 2) + by)); }

/* ---- the plan */

static u_blk_t *
u_plan_find(ufs_ed_t *u, int64_t frag) {
  for(size_t i = 0; i < u->nplan; i++) if(u->plan[i].frag == frag) return &u->plan[i];
  return NULL;
}

static int
u_plan_put(imged_t *e, int64_t frag, const uint8_t *d, size_t len) {
  ufs_ed_t *u = e->u;
  u_blk_t *b = u_plan_find(u, frag);
  uint8_t *copy = malloc(len ? len : 1);
  if(!copy) FAIL(e, ENOMEM, "Zu wenig Speicher.");
  memcpy(copy, d, len);
  if(b) { free(b->data); b->data = copy; b->len = len; return 0; }
  if(grow((void **)&u->plan, &u->capplan, u->nplan + 1, sizeof(*u->plan))) { free(copy); FAIL(e, ENOMEM, "Zu wenig Speicher."); }
  u->plan[u->nplan].frag = frag; u->plan[u->nplan].data = copy; u->plan[u->nplan].len = len;
  u->nplan++;
  return 0;
}

static void
u_plan_drop(ufs_ed_t *u, int64_t frag) {
  for(size_t i = 0; i < u->nplan; i++)
    if(u->plan[i].frag == frag) { free(u->plan[i].data); u->plan[i] = u->plan[--u->nplan]; return; }
}

/* the pointers of a pointer block: the planned one, else the disk's */
static int
u_ptrs(imged_t *e, int64_t frag, int64_t *out) {
  ufs_ed_t *u = e->u;
  u_blk_t *b = u_plan_find(u, frag);
  uint8_t *tmp = NULL;
  const uint8_t *src;
  if(b && b->len >= (size_t)u->bs) src = b->data;
  else {
    tmp = malloc((size_t)u->bs);
    if(!tmp) FAIL(e, ENOMEM, "Zu wenig Speicher.");
    if(u_read(e, (uint64_t)frag * (uint64_t)u->fs, tmp, (size_t)u->bs)) { free(tmp); return EIO; }
    src = tmp;
  }
  for(uint32_t i = 0; i < u->nindir; i++) out[i] = ri64(src + 8 * i);
  free(tmp);
  return 0;
}

/* _bloecke: data blocks per logical block (0 = hole) and the pointer blocks of an inode; the caller frees both */
static int
u_blocks(imged_t *e, const uint8_t *r, int64_t **data, size_t *ndata, int64_t **meta, size_t *nmeta) {
  ufs_ed_t *u = e->u;
  uint64_t size = u_size(r);
  uint64_t count = (size + (uint64_t)u->bs - 1) / (uint64_t)u->bs;
  uint64_t maxb = U_NDADDR + u->nindir + (uint64_t)u->nindir * u->nindir;
  if(count > maxb) FAIL(e, ENOTSUP, "Nicht unterstützt: dreifach indirekte Blöcke.");
  *data = calloc(count ? (size_t)count : 1, sizeof(int64_t));
  *meta = calloc(2 + u->nindir, sizeof(int64_t));
  int64_t *ptr = malloc(sizeof(int64_t) * u->nindir), *ptr2 = malloc(sizeof(int64_t) * u->nindir);
  *ndata = 0; *nmeta = 0;
  if(!*data || !*meta || !ptr || !ptr2) {
    free(ptr); free(ptr2); free(*data); free(*meta); *data = *meta = NULL;
    FAIL(e, ENOMEM, "Zu wenig Speicher.");
  }
  size_t n = 0;
  for(uint32_t i = 0; i < U_NDADDR && n < count; i++) (*data)[n++] = ri64(r + 0x70 + 8 * i);
  int rc = 0;
  int64_t ib0 = ri64(r + 0xD0), ib1 = ri64(r + 0xD8);
  if(n < count) {
    size_t take = (size_t)(count - n) < u->nindir ? (size_t)(count - n) : u->nindir;
    if(ib0) {
      (*meta)[(*nmeta)++] = ib0;
      if((rc = u_ptrs(e, ib0, ptr))) goto out;
      for(size_t i = 0; i < take; i++) (*data)[n++] = ptr[i];
    } else n += take;
  }
  if(n < count) {
    if(ib1) {
      (*meta)[(*nmeta)++] = ib1;
      if((rc = u_ptrs(e, ib1, ptr2))) goto out;
      for(uint32_t z = 0; z < u->nindir && n < count; z++) {
        size_t take = (size_t)(count - n) < u->nindir ? (size_t)(count - n) : u->nindir;
        if(ptr2[z]) {
          (*meta)[(*nmeta)++] = ptr2[z];
          if((rc = u_ptrs(e, ptr2[z], ptr))) goto out;
          for(size_t i = 0; i < take; i++) (*data)[n++] = ptr[i];
        } else n += take;
      }
    } else n = (size_t)count;
  }
  *ndata = (size_t)count;
out:
  free(ptr);
  free(ptr2);
  if(rc) { free(*data); free(*meta); *data = *meta = NULL; }
  return rc;
}

static int
u_frags_in_block(ufs_ed_t *u, uint64_t size, size_t lbn, size_t count) {
  if(count <= U_NDADDR && lbn == count - 1 && u->fpb > 1) {
    uint64_t rest = size - (uint64_t)lbn * (uint64_t)u->bs;
    return (int)((rest + (uint64_t)u->fs - 1) / (uint64_t)u->fs);
  }
  return u->fpb;
}

static int
u_in_list(const int64_t *a, size_t n, int64_t v) {
  for(size_t i = 0; i < n; i++) if(a[i] == v) return 1;
  return 0;
}

/* _inhalt_freigeben */
static int
u_content_free(imged_t *e, uint8_t *r) {
  ufs_ed_t *u = e->u;
  int64_t *data, *meta;
  size_t nd, nm;
  int rc = u_blocks(e, r, &data, &nd, &meta, &nm);
  if(rc) return rc;
  uint64_t size = u_size(r);
  for(size_t pass = 0; pass < 2 && !rc; pass++) {
    const int64_t *list = pass ? meta : data;
    size_t ln = pass ? nm : nd;
    for(size_t i = 0; i < ln && !rc; i++) {
      int64_t f = list[i];
      if(!f) continue;
      rc = u_frags_set(e, f, pass ? u->fpb : u_frags_in_block(u, size, i, nd), 1);
      if(rc) break;
      if(!u_in_list(u->freed, u->nfreed, f)) {
        if(grow((void **)&u->freed, &u->capfreed, u->nfreed + 1, sizeof(*u->freed))) { rc = ENOMEM; break; }
        u->freed[u->nfreed++] = f;
      }
      u_plan_drop(u, f);
      /* a content already planned for these blocks (the same file put twice) is not written any more */
      for(size_t k = 0; k < u->npdata;) {
        if(u_in_list(u->pdata[k].blocks, u->pdata[k].n, f)) {
          free(u->pdata[k].blocks); free(u->pdata[k].data);
          u->pdata[k] = u->pdata[--u->npdata];
        } else k++;
      }
    }
  }
  free(data);
  free(meta);
  return rc;
}

/* _bloecke_zuteilen: count whole free blocks, first those free on the disk too, then those freed in this session */
static int
u_blocks_alloc(imged_t *e, size_t count, uint32_t pref, int64_t *out) {
  ufs_ed_t *u = e->u;
  if(!count) return 0;
  size_t found = 0;
  const unsigned mask = (1u << u->fpb) - 1;
  for(int pass = 0; pass < 2 && found < count; pass++) {
    for(uint32_t k = 0; k < u->ncg && found < count; k++) {
      uint32_t cg = (pref + k) % u->ncg;
      if(!u->recount[cg] && ri32(u->cs + (size_t)cg * 16 + 4) <= 0) continue;
      const uint8_t *h = u_cg_peek(e, cg, 0);
      if(!h) return EIO;
      const int32_t usable = ri32(h + 0x14);
      const uint8_t *bm = h + ri32(h + 0x60);
      const int64_t base = (int64_t)cg * u->fpg;
      for(int32_t blk = 0; blk < usable / u->fpb && found < count; blk++) {
        int32_t f = blk * u->fpb;
        if(((bm[f >> 3] >> (f & 7)) & mask) != mask) continue;
        int64_t a = base + f;
        if(pass == 0 && u_in_list(u->freed, u->nfreed, a)) continue;
        if(u_in_list(out, found, a)) continue;
        out[found++] = a;
      }
    }
  }
  if(found < count) FAIL(e, ENOSPC, "Nicht genug freie Blöcke im Abbild: %zu gebraucht, %zu frei.", count, found);
  for(size_t i = 0; i < count; i++) if(u_frags_set(e, out[i], u->fpb, 0)) return EIO;
  return 0;
}

/* _zuteilen_fuer + _zeiger_eintragen + _inhalt_einplanen: blocks for size bytes, the pointers in the inode, the content planned */
static int
u_content_plan(imged_t *e, uint8_t *r, const uint8_t *d, uint64_t size, uint32_t pref) {
  ufs_ed_t *u = e->u;
  uint64_t count = (size + (uint64_t)u->bs - 1) / (uint64_t)u->bs;
  if(count > U_NDADDR + u->nindir + (uint64_t)u->nindir * u->nindir) FAIL(e, EFBIG, "Datei zu groß für zweifach indirekte Blöcke (%llu Bytes).", (unsigned long long)size);
  uint64_t rest = count > U_NDADDR ? count - U_NDADDR : 0, metan = 0;
  if(rest) { metan++; rest -= rest < u->nindir ? rest : u->nindir; }
  if(rest) metan += 1 + (rest + u->nindir - 1) / u->nindir;
  int64_t *all = calloc((size_t)(count + metan) ? (size_t)(count + metan) : 1, sizeof(int64_t));
  if(!all) FAIL(e, ENOMEM, "Zu wenig Speicher.");
  int rc = u_blocks_alloc(e, (size_t)(count + metan), pref, all);
  if(rc) { free(all); return rc; }
  int64_t *data = all, *meta = all + count;
  size_t mi = 0;
  int64_t ib0 = 0, ib1 = 0;
  uint8_t *blk = calloc(1, (size_t)u->bs);
  if(!blk) { free(all); FAIL(e, ENOMEM, "Zu wenig Speicher."); }
  size_t pos = U_NDADDR, nptr = 0;
  if(count > U_NDADDR) {
    ib0 = meta[mi++];
    memset(blk, 0, (size_t)u->bs);
    for(uint32_t i = 0; i < u->nindir && pos < count; i++) wr64(blk + 8 * i, (uint64_t)data[pos++]);
    rc = u_plan_put(e, ib0, blk, (size_t)u->bs);
    nptr++;
  }
  if(!rc && pos < count) {
    ib1 = meta[mi++];
    uint8_t *second = calloc(1, (size_t)u->bs);
    if(!second) rc = ENOMEM;
    for(uint32_t z = 0; !rc && pos < count; z++) {
      int64_t br = meta[mi++];
      wr64(second + 8 * z, (uint64_t)br);
      memset(blk, 0, (size_t)u->bs);
      for(uint32_t i = 0; i < u->nindir && pos < count; i++) wr64(blk + 8 * i, (uint64_t)data[pos++]);
      rc = u_plan_put(e, br, blk, (size_t)u->bs);
      nptr++;
    }
    if(!rc) { rc = u_plan_put(e, ib1, second, (size_t)u->bs); nptr++; }
    free(second);
  }
  free(blk);
  if(!rc && count && count <= U_NDADDR && u->fpb > 1) {
    int used = u_frags_in_block(u, size, (size_t)count - 1, (size_t)count);
    if(used < u->fpb) rc = u_frags_set(e, data[count - 1] + used, u->fpb - used, 1);   /* the tail fragments back */
  }
  if(rc) { free(all); return rc; }
  wr64(r + 0x10, size);
  for(uint32_t i = 0; i < U_NDADDR; i++) wr64(r + 0x70 + 8 * i, (uint64_t)(i < count ? data[i] : 0));
  wr64(r + 0xD0, (uint64_t)ib0); wr64(r + 0xD8, (uint64_t)ib1); wr64(r + 0xE0, 0);
  uint64_t frags = 0;
  for(size_t i = 0; i < count; i++) frags += (uint64_t)u_frags_in_block(u, size, i, (size_t)count);
  frags += (uint64_t)nptr * (uint64_t)u->fpb;
  wr64(r + 0x18, frags * (uint64_t)(u->fs / 512));
  if(count) {
    if(grow((void **)&u->pdata, &u->cappdata, u->npdata + 1, sizeof(*u->pdata))) { free(all); FAIL(e, ENOMEM, "Zu wenig Speicher."); }
    int64_t *blocks = malloc(sizeof(int64_t) * (size_t)count);
    uint8_t *copy = malloc((size_t)size);
    if(!blocks || !copy) { free(blocks); free(copy); free(all); FAIL(e, ENOMEM, "Zu wenig Speicher."); }
    memcpy(blocks, data, sizeof(int64_t) * (size_t)count);
    memcpy(copy, d, (size_t)size);
    u->pdata[u->npdata].blocks = blocks; u->pdata[u->npdata].n = (size_t)count;
    u->pdata[u->npdata].data = copy; u->pdata[u->npdata].size = size;
    u->npdata++;
  }
  free(all);
  return 0;
}

/* ---- folders */

static size_t u_dirsiz(size_t nl) { return (8 + nl + 1 + 3) & ~(size_t)3; }

static void
u_dir_free(u_dir_t *d) {
  if(!d) return;
  free(d->raw); free(d->blocks); free(d->changed); free(d);
}

static u_dir_t *
u_dir(imged_t *e, uint32_t ino) {
  ufs_ed_t *u = e->u;
  for(size_t i = 0; i < u->ndirs; i++) if(u->dirs[i]->ino == ino) return u->dirs[i];
  uint8_t *r = u_ino(e, ino);
  if(!r) return NULL;
  if((u_mode(r) & U_IFMT) != U_IFDIR) { say(e->why, sizeof(e->why), "Kein Ordner (Inode %u).", ino); return NULL; }
  uint64_t size = u_size(r);
  if(size % U_DIRBLK || size > (256u << 20) || !size) { say(e->why, sizeof(e->why), "Ein Ordner hat eine unbrauchbare Größe (%llu).", (unsigned long long)size); return NULL; }
  int64_t *data, *meta;
  size_t nd, nm;
  if(u_blocks(e, r, &data, &nd, &meta, &nm)) return NULL;
  free(meta);
  u_dir_t *d = calloc(1, sizeof(*d));
  if(d) { d->raw = calloc(1, (size_t)size); d->changed = calloc(nd + 1, 1); }   /* zeroed: a part no block fills reads as a broken entry, not as garbage */
  if(!d || !d->raw || !d->changed) { free(data); u_dir_free(d); say(e->why, sizeof(e->why), "Zu wenig Speicher."); return NULL; }
  d->ino = ino; d->size = (size_t)size; d->blocks = data; d->nblocks = nd;
  for(size_t lbn = 0; lbn < nd; lbn++) {
    if(!data[lbn]) { u_dir_free(d); say(e->why, sizeof(e->why), "Ein Ordner hat ein Loch."); return NULL; }
    size_t take = d->size - lbn * (size_t)u->bs;
    if(take > (size_t)u->bs) take = (size_t)u->bs;
    u_blk_t *pb = u_plan_find(u, data[lbn]);
    if(pb) memcpy(d->raw + lbn * (size_t)u->bs, pb->data, take < pb->len ? take : pb->len);
    else if(u_read(e, (uint64_t)data[lbn] * (uint64_t)u->fs, d->raw + lbn * (size_t)u->bs, take)) { u_dir_free(d); return NULL; }
  }
  /* every entry checked once: a broken chain is refused before anything is changed */
  for(size_t pos = 0; pos + 8 <= d->size;) {
    unsigned reclen = rd16(d->raw + pos + 4);
    /* a used entry needs room for its name, its NUL and the padding (u_dirsiz): a shorter one would let the free room behind it
       come out negative when a name is put in (review 08.12.2026) */
    if(reclen < 8 || reclen % 4 || pos + reclen > d->size || (pos % U_DIRBLK) + reclen > U_DIRBLK || 8u + d->raw[pos + 7] > reclen ||
       (rd32(d->raw + pos) && u_dirsiz(d->raw[pos + 7]) > reclen)) {
      u_dir_free(d);
      say(e->why, sizeof(e->why), "Ein Ordner im Abbild ist beschädigt (Eintragslänge %u bei %zu).", reclen, pos);
      return NULL;
    }
    pos += reclen;
  }
  if(grow((void **)&u->dirs, &u->capdirs, u->ndirs + 1, sizeof(*u->dirs))) { u_dir_free(d); say(e->why, sizeof(e->why), "Zu wenig Speicher."); return NULL; }
  u->dirs[u->ndirs++] = d;
  return d;
}

typedef struct { size_t pos; uint32_t ino; unsigned reclen, type; char name[256]; } u_ent_t;

/* _finde: the entry of that name, exactly so written, else the one that differs only in case. 1 found, 0 not, -1 ambiguous */
static int
u_find(u_dir_t *d, const char *name, u_ent_t *out) {
  int similar = 0;
  for(size_t pos = 0; pos + 8 <= d->size;) {
    uint32_t ino = rd32(d->raw + pos);
    unsigned reclen = rd16(d->raw + pos + 4), nl = d->raw[pos + 7];
    if(ino && nl) {
      char nm[256];
      memcpy(nm, d->raw + pos + 8, nl);
      nm[nl] = 0;
      if(strcmp(nm, ".") && strcmp(nm, "..")) {
        u_ent_t cur = { pos, ino, reclen, d->raw[pos + 6], { 0 } };
        memcpy(cur.name, nm, (size_t)nl + 1);
        if(!strcmp(nm, name)) { *out = cur; return 1; }
        if(!ascii_casecmp(nm, name)) { if(similar++ == 0) *out = cur; }
      }
    }
    pos += reclen;
  }
  return similar > 1 ? -1 : similar;
}

static void
u_mark(ufs_ed_t *u, u_dir_t *d, size_t pos, size_t len) {
  if(!len) len = 1;
  for(size_t lbn = pos / (size_t)u->bs; lbn <= (pos + len - 1) / (size_t)u->bs && lbn < d->nblocks; lbn++) d->changed[lbn] = 1;
}

static void
u_ent_write(ufs_ed_t *u, u_dir_t *d, size_t pos, uint32_t ino, unsigned reclen, unsigned type, const char *name) {
  size_t nl = strlen(name);
  memset(d->raw + pos, 0, reclen);
  wr32(d->raw + pos, ino);
  wr16(d->raw + pos + 4, (uint16_t)reclen);
  d->raw[pos + 6] = (uint8_t)type;
  d->raw[pos + 7] = (uint8_t)nl;
  memcpy(d->raw + pos + 8, name, nl);
  u_mark(u, d, pos, reclen);
}

/* _eintrag_entfernen */
static int
u_ent_remove(imged_t *e, u_dir_t *d, const u_ent_t *en) {
  ufs_ed_t *u = e->u;
  size_t sect = en->pos - en->pos % U_DIRBLK;
  if(en->pos == sect) {
    memset(d->raw + en->pos, 0, en->reclen);
    wr16(d->raw + en->pos + 4, (uint16_t)en->reclen);
    u_mark(u, d, en->pos, en->reclen);
    return 0;
  }
  size_t pos = sect, prev = (size_t)-1;
  while(pos < en->pos) { prev = pos; pos += rd16(d->raw + pos + 4); }
  if(pos != en->pos || prev == (size_t)-1) FAIL(e, EIO, "Ein Ordner im Abbild ist beschädigt (Eintragskette).");
  unsigned prl = rd16(d->raw + prev + 4);
  wr16(d->raw + prev + 4, (uint16_t)(prl + en->reclen));
  memset(d->raw + en->pos, 0, en->reclen);
  u_mark(u, d, prev, prl + en->reclen);
  return 0;
}

/* _eintrag_einfuegen */
static int
u_ent_insert(imged_t *e, u_dir_t *d, const char *name, uint32_t ino, unsigned type) {
  ufs_ed_t *u = e->u;
  size_t need = u_dirsiz(strlen(name));
  for(size_t pos = 0; pos + 8 <= d->size;) {
    uint32_t eino = rd32(d->raw + pos);
    unsigned reclen = rd16(d->raw + pos + 4), nl = d->raw[pos + 7];
    if(!eino && reclen >= need) { u_ent_write(u, d, pos, ino, reclen, type, name); return 0; }
    size_t own = eino ? u_dirsiz(nl) : 0;
    if(eino && reclen >= own && reclen - own >= need) {
      wr16(d->raw + pos + 4, (uint16_t)own);
      u_mark(u, d, pos, own);
      u_ent_write(u, d, pos + own, ino, (unsigned)(reclen - own), type, name);
      return 0;
    }
    pos += reclen;
  }
  /* no room: one whole block more for the folder */
  uint8_t *r = u_ino(e, d->ino);
  if(!r) return EIO;
  uint64_t old = u_size(r);
  if(old % (uint64_t)u->bs) FAIL(e, ENOSPC, "Ein Ordner liegt in Fragmenten und kann hier nicht wachsen.");
  if(d->nblocks + 1 > U_NDADDR + u->nindir) FAIL(e, ENOSPC, "Ein Ordner ist zu groß.");
  int64_t nb;
  int rc = u_blocks_alloc(e, 1, d->ino / u->ipg, &nb);
  if(rc) return rc;
  int64_t ib0 = ri64(r + 0xD0);
  size_t nblk = d->nblocks + 1;
  int64_t *blocks = realloc(d->blocks, sizeof(int64_t) * nblk);
  uint8_t *raw = realloc(d->raw, d->size + (size_t)u->bs), *ch = realloc(d->changed, nblk + 1);
  if(blocks) d->blocks = blocks;
  if(raw) d->raw = raw;
  if(ch) d->changed = ch;
  if(!blocks || !raw || !ch) FAIL(e, ENOMEM, "Zu wenig Speicher.");
  d->blocks[d->nblocks] = nb;
  d->changed[d->nblocks] = 0;
  d->nblocks = nblk;
  memset(d->raw + d->size, 0, (size_t)u->bs);
  for(size_t s = d->size; s < d->size + (size_t)u->bs; s += U_DIRBLK) wr16(d->raw + s + 4, U_DIRBLK);
  size_t at = d->size;
  d->size += (size_t)u->bs;
  int nptr = 0;
  if(nblk > U_NDADDR) {
    if(!ib0 && (rc = u_blocks_alloc(e, 1, d->ino / u->ipg, &ib0))) return rc;
    uint8_t *blk = calloc(1, (size_t)u->bs);
    if(!blk) FAIL(e, ENOMEM, "Zu wenig Speicher.");
    for(size_t i = U_NDADDR; i < nblk; i++) wr64(blk + 8 * (i - U_NDADDR), (uint64_t)d->blocks[i]);
    rc = u_plan_put(e, ib0, blk, (size_t)u->bs);
    free(blk);
    if(rc) return rc;
    nptr = 1;
  }
  wr64(r + 0x10, d->size);
  for(uint32_t i = 0; i < U_NDADDR; i++) wr64(r + 0x70 + 8 * i, (uint64_t)(i < nblk ? d->blocks[i] : 0));
  wr64(r + 0xD0, (uint64_t)ib0); wr64(r + 0xD8, 0); wr64(r + 0xE0, 0);
  uint64_t frags = 0;
  for(size_t i = 0; i < nblk; i++) frags += (uint64_t)u_frags_in_block(u, d->size, i, nblk);
  frags += (uint64_t)nptr * (uint64_t)u->fpb;
  wr64(r + 0x18, frags * (uint64_t)(u->fs / 512));
  u_ent_write(u, d, at, ino, U_DIRBLK, type, name);
  d->changed[nblk - 1] = 1;
  return 0;
}

static int
u_dir_plan(imged_t *e, u_dir_t *d) {
  ufs_ed_t *u = e->u;
  for(size_t lbn = 0; lbn < d->nblocks; lbn++) {
    if(!d->changed[lbn]) continue;
    size_t from = lbn * (size_t)u->bs, len = d->size - from;
    if(len > (size_t)u->bs) len = (size_t)u->bs;
    int rc = u_plan_put(e, d->blocks[lbn], d->raw + from, len);
    if(rc) return rc;
    d->changed[lbn] = 0;
  }
  return 0;
}

/* the folder at rel ("" = the root) */
static u_dir_t *
u_dir_at(imged_t *e, const char *rel) {
  u_dir_t *d = u_dir(e, U_ROOT);
  char part[256];
  const char *p = rel;
  while(d && *p) {
    while(*p == '/') p++;
    if(!*p) break;
    size_t l = strcspn(p, "/");
    if(l >= sizeof(part)) { say(e->why, sizeof(e->why), "Name zu lang."); return NULL; }
    memcpy(part, p, l); part[l] = 0;
    p += l;
    u_ent_t en;
    int f = u_find(d, part, &en);
    if(f < 0) { say(e->why, sizeof(e->why), "Mehrdeutiger Name (unterscheidet sich nur in Groß/Klein): %s", part); return NULL; }
    if(!f || en.type != U_DT_DIR) { say(e->why, sizeof(e->why), "Ordner nicht gefunden: %s", rel); return NULL; }
    d = u_dir(e, en.ino);
  }
  return d;
}

/* split rel into its folder (dir, "" for the root) and name */
static int
split_rel(imged_t *e, const char *rel, char *dir, size_t dn, char *name, size_t nn) {
  while(*rel == '/') rel++;
  size_t l = strlen(rel);
  while(l && rel[l - 1] == '/') l--;
  if(!l) FAIL(e, EINVAL, "Die Wurzel lässt sich nicht ändern.");
  const char *s = NULL;
  for(size_t i = 0; i < l; i++) if(rel[i] == '/') s = rel + i;
  size_t dl = s ? (size_t)(s - rel) : 0, nl = s ? l - dl - 1 : l;
  if(dl >= dn || nl >= nn) FAIL(e, ENAMETOOLONG, "Der Pfad ist zu lang.");
  memcpy(dir, rel, dl); dir[dl] = 0;
  memcpy(name, s ? s + 1 : rel, nl); name[nl] = 0;
  return 0;
}

static int
u_put(imged_t *e, const char *rel, const uint8_t *data, size_t n) {
  ufs_ed_t *u = e->u;
  char dir[1024], name[256];
  int rc = split_rel(e, rel, dir, sizeof(dir), name, sizeof(name));
  if(rc) return rc;
  if(!name_ok(name)) FAIL(e, EINVAL, "Unzulässiger Name: %s", name);
  u_dir_t *d = u_dir_at(e, dir);
  if(!d) return ENOENT;
  u_ent_t en;
  int f = u_find(d, name, &en);
  if(f < 0) FAIL(e, EINVAL, "Mehrdeutiger Name (unterscheidet sich nur in Groß/Klein): %s", name);
  if(f) {
    uint8_t *r = u_ino(e, en.ino);
    if(!r) return EIO;
    if((u_mode(r) & U_IFMT) != U_IFREG) FAIL(e, EISDIR, "Nur eine Datei hat Inhalt zum Ersetzen: %s", rel);
    if((rc = u_content_free(e, r))) return rc;
    if((rc = u_content_plan(e, r, data, n, en.ino / u->ipg))) return rc;
    int64_t now = (int64_t)time(NULL);
    wr64(r + 0x28, (uint64_t)now); wr64(r + 0x30, (uint64_t)now);
    return 0;
  }
  int64_t ino = u_ino_alloc(e, d->ino / u->ipg, 0);
  if(ino < 0) return ENOSPC;
  uint8_t *r = u_new_ino(e, (uint32_t)ino, 0, 1, 0);
  if(!r) return EIO;
  if((rc = u_content_plan(e, r, data, n, (uint32_t)ino / u->ipg))) return rc;
  if((rc = u_ent_insert(e, d, name, (uint32_t)ino, U_DT_REG))) return rc;
  return u_dir_plan(e, d);
}

static int
u_mkdir(imged_t *e, const char *rel) {
  ufs_ed_t *u = e->u;
  char dir[1024], name[256];
  int rc = split_rel(e, rel, dir, sizeof(dir), name, sizeof(name));
  if(rc) return rc;
  if(!name_ok(name)) FAIL(e, EINVAL, "Unzulässiger Name: %s", name);
  u_dir_t *d = u_dir_at(e, dir);
  if(!d) return ENOENT;
  u_ent_t en;
  if(u_find(d, name, &en)) FAIL(e, EEXIST, "Der Name ist schon vergeben: %s", name);
  uint8_t *pr = u_ino(e, d->ino);
  if(!pr) return EIO;
  uint32_t depth = rd32(pr + 0xF0) + 1;
  int64_t ino = u_ino_alloc(e, d->ino / u->ipg, 1);
  if(ino < 0) return ENOSPC;
  int64_t blk;
  if((rc = u_blocks_alloc(e, 1, (uint32_t)ino / u->ipg, &blk))) return rc;
  uint8_t *r = u_new_ino(e, (uint32_t)ino, 1, 2, depth);
  if(!r) return EIO;
  uint8_t *c = calloc(1, (size_t)u->bs);
  if(!c) FAIL(e, ENOMEM, "Zu wenig Speicher.");
  wr32(c, (uint32_t)ino); wr16(c + 4, 12); c[6] = U_DT_DIR; c[7] = 1; c[8] = '.';
  wr32(c + 12, d->ino); wr16(c + 16, U_DIRBLK - 12); c[18] = U_DT_DIR; c[19] = 2; c[20] = '.'; c[21] = '.';
  for(size_t s = U_DIRBLK; s < (size_t)u->bs; s += U_DIRBLK) wr16(c + s + 4, U_DIRBLK);
  rc = u_plan_put(e, blk, c, (size_t)u->bs);
  free(c);
  if(rc) return rc;
  wr64(r + 0x10, (uint64_t)u->bs);
  wr64(r + 0x70, (uint64_t)blk);
  wr64(r + 0x18, (uint64_t)u->fpb * (uint64_t)(u->fs / 512));
  if((rc = u_ent_insert(e, d, name, (uint32_t)ino, U_DT_DIR))) return rc;
  pr = u_ino(e, d->ino);
  if(!pr) return EIO;
  u_nlink_add(pr, 1);
  return u_dir_plan(e, d);
}

static int
u_remove(imged_t *e, const char *rel) {
  char dir[1024], name[256];
  int rc = split_rel(e, rel, dir, sizeof(dir), name, sizeof(name));
  if(rc) return rc;
  u_dir_t *d = u_dir_at(e, dir);
  if(!d) return ENOENT;
  u_ent_t en;
  int f = u_find(d, name, &en);
  if(f < 0) FAIL(e, EINVAL, "Mehrdeutiger Name (unterscheidet sich nur in Groß/Klein): %s", name);
  if(!f) FAIL(e, ENOENT, "Nicht gefunden: %s", rel);
  uint8_t *r = u_ino(e, en.ino);
  if(!r) return EIO;
  if((u_mode(r) & U_IFMT) != U_IFREG) FAIL(e, EISDIR, "Nur Dateien werden hier entfernt: %s", rel);
  if((int16_t)rd16(r + 2) > 1) u_nlink_add(r, -1);        /* a hard link: the content stays for the other name */
  else {
    if((rc = u_content_free(e, r))) return rc;
    if((rc = u_ino_free(e, en.ino))) return rc;
  }
  if((rc = u_ent_remove(e, d, &en))) return rc;
  return u_dir_plan(e, d);
}

static int
u_exists(imged_t *e, const char *rel) {
  char dir[1024], name[256];
  while(*rel == '/') rel++;
  if(!*rel) return 2;
  if(split_rel(e, rel, dir, sizeof(dir), name, sizeof(name))) return 0;
  u_dir_t *d = u_dir_at(e, dir);
  if(!d) return 0;
  u_ent_t en;
  if(u_find(d, name, &en) != 1) return 0;
  return en.type == U_DT_DIR ? 2 : 1;
}

static uint64_t
u_free_bytes(ufs_ed_t *u) {
  u_counters_refresh(u);
  uint64_t f = 0;
  for(uint32_t cg = 0; cg < u->ncg; cg++)
    f += (uint64_t)ri32(u->cs + (size_t)cg * 16 + 4) * (uint64_t)u->bs + (uint64_t)ri32(u->cs + (size_t)cg * 16 + 12) * (uint64_t)u->fs;
  return f;
}

static int cmp_i64(const void *a, const void *b) { int64_t x = *(const int64_t *)a, y = *(const int64_t *)b; return x < y ? -1 : x > y; }

static int
u_commit(imged_t *e) {
  ufs_ed_t *u = e->u;
  u_counters_refresh(u);
  /* the changed places of the administration */
  size_t cap = u->ninos + u->ncgs + 2, ns = 0;
  jw_t *st = calloc(cap, sizeof(*st));
  if(!st) FAIL(e, ENOMEM, "Zu wenig Speicher.");
  for(size_t i = 0; i < u->ninos; i++)
    if(memcmp(u->inos[i]->cur, u->inos[i]->disk, U_INO)) { st[ns].off = u_ino_off(u, u->inos[i]->ino); st[ns].neu = u->inos[i]->cur; st[ns].neu_len = U_INO; ns++; }
  for(size_t i = 0; i < u->ncgs; i++)
    if(memcmp(u->cgs[i].cur, u->cgs[i].disk, (size_t)u->cgsize)) {
      st[ns].off = ((uint64_t)u->cgs[i].cg * (uint64_t)u->fpg + (uint64_t)u->cblkno) * (uint64_t)u->fs;
      st[ns].neu = u->cgs[i].cur; st[ns].neu_len = (size_t)u->cgsize; ns++;
    }
  if(memcmp(u->cs, u->cs_disk, (size_t)u->cssize)) { st[ns].off = (uint64_t)u->csaddr * (uint64_t)u->fs; st[ns].neu = u->cs; st[ns].neu_len = (size_t)u->cssize; ns++; }
  if(memcmp(u->sb, u->sb_disk, U_SB_SIZE)) { st[ns].off = U_SB_OFF; st[ns].neu = u->sb; st[ns].neu_len = U_SB_SIZE; ns++; }
  if(!ns && !u->nplan && !u->npdata) { free(st); return 0; }
  /* blocks used on the disk that get new bytes: their old content goes into the journal */
  size_t nall = u->nplan;
  for(size_t i = 0; i < u->npdata; i++) nall += u->pdata[i].n;
  int64_t *all = malloc(sizeof(int64_t) * (nall ? nall : 1));
  if(!all) { free(st); FAIL(e, ENOMEM, "Zu wenig Speicher."); }
  size_t na = 0;
  for(size_t i = 0; i < u->nplan; i++) all[na++] = u->plan[i].frag;
  for(size_t i = 0; i < u->npdata; i++) for(size_t k = 0; k < u->pdata[i].n; k++) all[na++] = u->pdata[i].blocks[k];
  qsort(all, na, sizeof(*all), cmp_i64);
  size_t nk = 0;
  for(size_t i = 0; i < na; i++) {
    if(nk && all[nk - 1] == all[i]) continue;
    int used = u_block_used_on_disk(e, all[i]);
    if(used < 0) { free(all); free(st); return EIO; }
    if(used) all[nk++] = all[i];
  }
  if((uint64_t)nk * (uint64_t)u->bs > U_JOURNAL_MAX) { free(all); free(st); FAIL(e, ENOSPC, "Der überschriebene Inhalt ist für das Undo-Journal zu groß (%llu MiB).", (unsigned long long)(((uint64_t)nk * (uint64_t)u->bs) >> 20)); }
  jw_t *w = calloc(nk + ns ? nk + ns : 1, sizeof(*w));
  uint8_t **owned = calloc(2 * (nk + ns) + 1, sizeof(uint8_t *));
  size_t nown = 0, nw = 0;
  int rc = (!w || !owned) ? ENOMEM : 0;
  for(size_t i = 0; i < nk && !rc; i++) {
    u_blk_t *pb = u_plan_find(u, all[i]);
    size_t len = pb ? pb->len : (size_t)u->bs;
    uint8_t *old = malloc(len);
    if(!old) { rc = ENOMEM; break; }
    owned[nown++] = old;
    if((rc = u_read(e, (uint64_t)all[i] * (uint64_t)u->fs, old, len))) break;
    w[nw].off = (uint64_t)all[i] * (uint64_t)u->fs; w[nw].old = old; w[nw].len = (uint32_t)len;
    if(pb) { w[nw].neu = pb->data; w[nw].neu_len = pb->len; }
    else {
      for(size_t d = 0; d < u->npdata && !w[nw].neu; d++)
        for(size_t k = 0; k < u->pdata[d].n; k++)
          if(u->pdata[d].blocks[k] == all[i]) {
            uint64_t from = (uint64_t)k * (uint64_t)u->bs, take = u->pdata[d].size - from;
            if(take > (uint64_t)u->bs) take = (uint64_t)u->bs;
            size_t padded = (size_t)((take + (uint64_t)u->fs - 1) / (uint64_t)u->fs * (uint64_t)u->fs);
            uint8_t *nb = calloc(1, padded ? padded : 1);
            if(!nb) { rc = ENOMEM; break; }
            owned[nown++] = nb;
            memcpy(nb, u->pdata[d].data + from, (size_t)take);
            w[nw].neu = nb; w[nw].neu_len = padded;
            break;
          }
    }
    nw++;
  }
  for(size_t i = 0; i < ns && !rc; i++) {
    uint8_t *old = malloc(st[i].neu_len);
    if(!old) { rc = ENOMEM; break; }
    owned[nown++] = old;
    if((rc = u_read(e, st[i].off, old, st[i].neu_len))) break;
    w[nw] = st[i]; w[nw].old = old; w[nw].len = (uint32_t)st[i].neu_len;
    nw++;
  }
  if(!rc) rc = jr_write(e->path, w, nw, -1, e->why, sizeof(e->why));
  if(!rc) {
    test_crash("journal");
    /* contents, blocks, administration */
    for(size_t d = 0; d < u->npdata && !rc; d++)
      for(size_t k = 0; k < u->pdata[d].n && !rc; k++) {
        uint64_t from = (uint64_t)k * (uint64_t)u->bs, take = u->pdata[d].size - from;
        if(take > (uint64_t)u->bs) take = (uint64_t)u->bs;
        size_t padded = (size_t)((take + (uint64_t)u->fs - 1) / (uint64_t)u->fs * (uint64_t)u->fs);
        if(padded == take) rc = pwrite_full(e->fd, u->pdata[d].data + from, (size_t)take, (uint64_t)u->pdata[d].blocks[k] * (uint64_t)u->fs);
        else {
          uint8_t *nb = calloc(1, padded);
          if(!nb) { rc = ENOMEM; break; }
          memcpy(nb, u->pdata[d].data + from, (size_t)take);
          rc = pwrite_full(e->fd, nb, padded, (uint64_t)u->pdata[d].blocks[k] * (uint64_t)u->fs);
          free(nb);
        }
      }
    for(size_t i = 0; i < u->nplan && !rc; i++) rc = pwrite_full(e->fd, u->plan[i].data, u->plan[i].len, (uint64_t)u->plan[i].frag * (uint64_t)u->fs);
    /* the contents reach the disk before the administration that points at them (journaled, below): after a power cut a journal whose
       places are all new then never stands for blocks that were lost */
    if(!rc && fsync(e->fd) != 0) rc = errno ? errno : EIO;
    test_crash("data");
    for(size_t i = 0; i < ns && !rc; i++) { rc = pwrite_full(e->fd, st[i].neu, st[i].neu_len, st[i].off); if(i == ns / 2) test_crash("mid"); }
    test_crash("written");
    if(!rc && fsync(e->fd) != 0) rc = errno ? errno : EIO;
    if(rc) {
      say(e->why, sizeof(e->why), "Schreiben ins Abbild gescheitert: %s", strerror(rc));
      char w2[300] = "Das Undo-Journal fehlt.";
      if(jr_replay(e->path, 1, w2, sizeof(w2)) != JR_REPLAYED) {
        e->damaged = 1;
        say(e->why, sizeof(e->why), "Schreiben ins Abbild gescheitert (%s), und das Zurückspielen auch: %s", strerror(rc), w2);
      }
    } else jr_remove(e->path);
  } else if(rc == ENOMEM) say(e->why, sizeof(e->why), "Zu wenig Speicher.");
  for(size_t i = 0; i < nown; i++) free(owned[i]);
  free(owned);
  free(w);
  free(all);
  free(st);
  return rc;
}

static void
u_free(ufs_ed_t *u) {
  if(!u) return;
  for(size_t i = 0; i < u->ncgs; i++) { free(u->cgs[i].cur); free(u->cgs[i].disk); }
  for(size_t i = 0; i < u->ninos; i++) free(u->inos[i]);
  for(size_t i = 0; i < u->ndirs; i++) u_dir_free(u->dirs[i]);
  for(size_t i = 0; i < u->nplan; i++) free(u->plan[i].data);
  for(size_t i = 0; i < u->npdata; i++) { free(u->pdata[i].blocks); free(u->pdata[i].data); }
  free(u->cgs); free(u->inos); free(u->dirs); free(u->plan); free(u->pdata);
  free(u->cs); free(u->cs_disk); free(u->cgtmp); free(u->recount); free(u->freed);
  free(u);
}

/* ================================================================== PFS (pfs_bearbeiten.py) */

#define P_MAGIC        20130315
#define P_INO          0xA8u
#define P_SIGNED       0x1
#define P_64BIT        0x2
#define P_ENCRYPTED    0x4
#define P_CASEFOLD     0x8
#define P_IDIR         0x4000
#define P_IFILE        0x8000
#define P_RX           (0x001 | 0x004 | 0x008 | 0x020 | 0x040 | 0x100)
#define P_FCOMP        0x1
#define P_FRO          0x10
#define P_FINTERNAL    0x20000
#define P_DT_FILE      2
#define P_DT_DIR       3
#define P_DT_DOT       4
#define P_DT_DOTDOT    5
#define P_DIR_MAX      (256u << 20)

typedef struct p_node {
  char           *name;
  int             dir;
  uint8_t         ino[P_INO];
  struct p_node **kids;
  size_t          nkids, capkids;
  struct p_node  *parent;
  uint8_t        *data;                /* new content (the editor's copy) */
  uint64_t        dlen;
  int             has_new;
  int64_t         new_first;
  uint32_t        new_blocks;
  uint32_t        num;                 /* the inode number at the commit */
  char           *rel;                 /* at the commit */
  char           *lower;               /* at the commit: rel in lower case, the sort key */
} p_node_t;

typedef struct { int64_t a, n; } p_gap_t;

typedef struct pfs_ed {
  uint8_t   head[0x400];
  uint16_t  mode;
  uint32_t  bs;
  int64_t   ninodes, ndblock, iblocks;
  int       ci;
  uint8_t   sr_ino[P_INO], fpt_ino[P_INO], coll_ino[P_INO];
  int       has_coll;
  p_node_t *root;
  int64_t   zone_end, end, end_loaded;
  uint64_t  disk_len;
  p_gap_t  *gaps; size_t ngaps, capgaps;
  int       changed;
} pfs_ed_t;

static void
p_node_free(p_node_t *n) {
  if(!n) return;
  for(size_t i = 0; i < n->nkids; i++) p_node_free(n->kids[i]);
  free(n->kids); free(n->name); free(n->data); free(n->rel); free(n->lower); free(n);
}

static p_node_t *
p_node_new(const char *name, int dir, const uint8_t *ino) {
  p_node_t *n = calloc(1, sizeof(*n));
  if(!n) return NULL;
  n->name = strdup(name);
  if(!n->name) { free(n); return NULL; }
  n->dir = dir;
  if(ino) memcpy(n->ino, ino, P_INO);
  return n;
}

static int
p_kid_add(p_node_t *d, p_node_t *k) {
  if(grow((void **)&d->kids, &d->capkids, d->nkids + 1, sizeof(*d->kids))) return ENOMEM;
  d->kids[d->nkids++] = k;
  k->parent = d;
  return 0;
}

static p_node_t *
p_kid(p_node_t *d, const char *name) {
  for(size_t i = 0; i < d->nkids; i++) if(!ascii_casecmp(d->kids[i]->name, name)) return d->kids[i];
  return NULL;
}

static uint32_t p_blocks(const uint8_t *i) { return rd32(i + 0x60); }
static int32_t  p_first(const uint8_t *i) { return ri32(i + 0x64); }
static int64_t  p_size(const uint8_t *i) { return ri64(i + 0x08); }

static void
p_set_place(uint8_t *i, int64_t first, uint32_t blocks) {
  wr32(i + 0x60, blocks);
  wr32(i + 0x64, (uint32_t)(int32_t)first);
  for(int k = 1; k < 12; k++) wr32(i + 0x64 + 4 * k, 0xFFFFFFFFu);
}

static void
p_set_sizes(uint8_t *i, int64_t stored, int64_t logical) { wr64(i + 0x08, (uint64_t)stored); wr64(i + 0x10, (uint64_t)logical); }

static void
p_time_now(uint8_t *i) {
  int64_t now = (int64_t)time(NULL);
  for(int k = 0; k < 4; k++) wr64(i + 0x18 + 8 * k, (uint64_t)now);
}

static void
p_new_ino(uint8_t *i, uint16_t mode, uint32_t flags) {
  memset(i, 0, P_INO);
  wr16(i, mode); wr16(i + 2, 1); wr32(i + 4, flags);
  p_time_now(i);
}

/* dirent: inode, type, namlen, entsize (namlen + 17 rounded up to 8), the ASCII name */
static size_t p_dirent_size(size_t nl) { size_t s = nl + 17; return s + ((8 - s % 8) % 8); }

static size_t
p_dirent(uint8_t *out, uint32_t ino, int32_t type, const char *name) {
  size_t nl = strlen(name), s = p_dirent_size(nl);
  memset(out, 0, s);
  wr32(out, ino); wr32(out + 4, (uint32_t)type); wr32(out + 8, (uint32_t)nl); wr32(out + 12, (uint32_t)s);
  memcpy(out + 16, name, nl);
  return s;
}

typedef struct { uint32_t ino; int32_t type; char name[256]; } p_ent_t;

/* dirents_lesen: the entries up to the first empty one; -1 when one is wrong */
static int
p_dirents(const uint8_t *b, size_t len, p_ent_t **out, size_t *n) {
  *out = NULL; *n = 0;
  size_t cap = 0;
  for(size_t pos = 0; pos + 16 <= len;) {
    uint32_t ino = rd32(b + pos);
    int32_t type = ri32(b + pos + 4), nl = ri32(b + pos + 8), sz = ri32(b + pos + 12);
    if(!ino && !type && !nl && !sz) break;
    if(sz < 17 || sz % 8 || nl < 0 || nl > sz - 16 || nl > 255 || pos + (size_t)sz > len) { free(*out); *out = NULL; return -1; }
    for(int32_t k = 0; k < nl; k++) if(b[pos + 16 + (size_t)k] > 0x7E || b[pos + 16 + (size_t)k] < 0x20) { free(*out); *out = NULL; return -1; }
    if(grow((void **)out, &cap, *n + 1, sizeof(**out))) { free(*out); *out = NULL; return -1; }
    p_ent_t *e = &(*out)[(*n)++];
    e->ino = ino; e->type = type;
    memcpy(e->name, b + pos + 16, (size_t)nl);
    e->name[nl] = 0;
    pos += (size_t)sz;
  }
  return 0;
}

/* _lage_pruefen: the content lies in one piece from db[0], as an unsigned MkPFS image keeps it */
static int
p_place_ok(imged_t *e, const uint8_t *i, int64_t nr) {
  pfs_ed_t *p = e->p;
  uint32_t blocks = p_blocks(i);
  if(!blocks) { if(p_size(i) == 0) return 0; FAIL(e, ENOTSUP, "Nicht unterstützt: Inode %lld hat Inhalt, aber keine Blöcke (fremdes Layout).", (long long)nr); }
  int32_t first = p_first(i);
  if(first < 0 || (int64_t)first + blocks > p->ndblock) FAIL(e, ENOTSUP, "Nicht unterstützt: Inode %lld liegt außerhalb des Abbilds (fremdes Layout).", (long long)nr);
  if(blocks > 1) for(int k = 1; k < 12; k++) if(ri32(i + 0x64 + 4 * k) != -1) FAIL(e, ENOTSUP, "Nicht unterstützt: Inode %lld ist nicht am Stück gespeichert.", (long long)nr);
  for(int k = 0; k < 5; k++) { int32_t z = ri32(i + 0x94 + 4 * k); if(z != 0 && z != -1) FAIL(e, ENOTSUP, "Nicht unterstützt: Inode %lld hat indirekte Blockzeiger.", (long long)nr); }
  if((int64_t)blocks * (int64_t)p->bs < p_size(i)) FAIL(e, ENOTSUP, "Nicht unterstützt: Inode %lld hat weniger Blöcke als Inhalt.", (long long)nr);
  return 0;
}

static int
p_content(imged_t *e, const uint8_t *i, uint8_t **out, size_t *len) {
  pfs_ed_t *p = e->p;
  *out = NULL; *len = 0;
  int64_t size = p_size(i);
  if(!p_blocks(i) || size <= 0) return 0;
  if(size > (int64_t)P_DIR_MAX) FAIL(e, EIO, "Unplausible Größe eines Ordners im Abbild (%lld Bytes).", (long long)size);
  uint64_t at = (uint64_t)p_first(i) * p->bs;
  if(at + (uint64_t)size > p->disk_len) FAIL(e, EIO, "Ein Inhalt reicht über das Ende des Abbilds hinaus.");
  uint8_t *b = malloc((size_t)size);
  if(!b) FAIL(e, ENOMEM, "Zu wenig Speicher.");
  int rc = pread_full(e->fd, b, (size_t)size, at);
  if(rc) { free(b); FAIL(e, rc, "Das Abbild ließ sich nicht lesen: %s", strerror(rc)); }
  *out = b; *len = (size_t)size;
  return 0;
}

typedef struct { imged_t *e; uint8_t *table; uint8_t *seen; } p_load_t;

static uint8_t *
p_ino_at(pfs_ed_t *p, uint8_t *table, int64_t nr) {
  uint32_t per = p->bs / P_INO;
  return table + (size_t)(nr / per) * p->bs + (size_t)(nr % per) * P_INO;
}

static p_node_t *
p_tree(p_load_t *L, uint32_t nr, const char *name, int depth) {
  imged_t *e = L->e;
  pfs_ed_t *p = e->p;
  uint8_t *ino = p_ino_at(p, L->table, nr);
  if(!(rd16(ino) & P_IDIR)) { say(e->why, sizeof(e->why), "Ordner-Inode %u ist kein Ordner.", nr); return NULL; }
  if(depth > 256) { say(e->why, sizeof(e->why), "Ordner zu tief verschachtelt."); return NULL; }
  p_node_t *k = p_node_new(name, 1, ino);
  if(!k) { say(e->why, sizeof(e->why), "Zu wenig Speicher."); return NULL; }
  uint8_t *blob;
  size_t bl;
  if(p_content(e, ino, &blob, &bl)) { p_node_free(k); return NULL; }
  p_ent_t *ents;
  size_t ne;
  if(p_dirents(blob, bl, &ents, &ne)) { free(blob); p_node_free(k); say(e->why, sizeof(e->why), "Ein Verzeichniseintrag im Abbild ist beschädigt."); return NULL; }
  free(blob);
  for(size_t i = 0; i < ne; i++) {
    if(!strcmp(ents[i].name, ".") || !strcmp(ents[i].name, "..")) continue;
    uint32_t ci = ents[i].ino;
    if((int64_t)ci >= p->ninodes || (L->seen[ci >> 3] >> (ci & 7)) & 1) { say(e->why, sizeof(e->why), "Inode %u mehrfach oder außerhalb der Tabelle (%s).", ci, ents[i].name); goto bad; }
    L->seen[ci >> 3] |= (uint8_t)(1u << (ci & 7));
    p_node_t *c;
    if(ents[i].type == P_DT_DIR) c = p_tree(L, ci, ents[i].name, depth + 1);
    else if(ents[i].type == P_DT_FILE) {
      uint8_t *fi = p_ino_at(p, L->table, ci);
      if(!(rd16(fi) & P_IFILE)) { say(e->why, sizeof(e->why), "Datei-Inode %u ist keine Datei.", ci); goto bad; }
      c = p_node_new(ents[i].name, 0, fi);
      if(!c) say(e->why, sizeof(e->why), "Zu wenig Speicher.");
    } else { say(e->why, sizeof(e->why), "Unbekannter Eintragstyp %d bei %s.", ents[i].type, ents[i].name); goto bad; }
    if(!c) goto bad;
    if(p_kid(k, c->name)) { say(e->why, sizeof(e->why), "Doppelter Name %s.", c->name); p_node_free(c); goto bad; }
    if(p_kid_add(k, c)) { p_node_free(c); say(e->why, sizeof(e->why), "Zu wenig Speicher."); goto bad; }
  }
  free(ents);
  return k;
bad:
  free(ents);
  p_node_free(k);
  return NULL;
}

static int cmp_gap(const void *a, const void *b) { const p_gap_t *x = a, *y = b; return x->a < y->a ? -1 : x->a > y->a; }

static int
p_load(imged_t *e) {
  pfs_ed_t *p = e->p;
  struct stat st;
  if(fstat(e->fd, &st) != 0) FAIL(e, EIO, "Das Abbild ließ sich nicht prüfen.");
  p->disk_len = (uint64_t)st.st_size;
  if(p->disk_len < 0x400) FAIL(e, EINVAL, "Kein PFS-Abbild (zu klein).");
  int rc = pread_full(e->fd, p->head, 0x400, 0);
  if(rc) FAIL(e, rc, "Das Abbild ließ sich nicht lesen: %s", strerror(rc));
  if(ri64(p->head + 8) != P_MAGIC) FAIL(e, ENOTSUP, "Kein PFS-Abbild.");
  p->mode = rd16(p->head + 0x1C);
  p->bs = rd32(p->head + 0x20);
  p->ninodes = ri64(p->head + 0x30); p->ndblock = ri64(p->head + 0x38); p->iblocks = ri64(p->head + 0x40);
  if(p->bs < 4096 || p->bs > (1u << 24) || (p->bs & (p->bs - 1)) || p->ninodes <= 0 || p->iblocks <= 0 || p->ndblock <= 0 || p->ninodes > 50000000)
    FAIL(e, EINVAL, "Unplausible Werte im PFS-Kopf.");
  if(p->mode & (P_SIGNED | P_ENCRYPTED | P_64BIT)) FAIL(e, ENOTSUP, "Nicht unterstützt: signiertes, verschlüsseltes oder 64-Bit-PFS (Modus 0x%X).", p->mode);
  if((uint64_t)p->ndblock > p->disk_len / p->bs) {   /* divided, so a forged block count cannot overflow the product */
    uint64_t want = (uint64_t)p->ndblock > UINT64_MAX / p->bs ? UINT64_MAX : (uint64_t)p->ndblock * p->bs;
    FAIL(e, EIO, "Das Abbild ist abgeschnitten (%llu Bytes statt %llu).", (unsigned long long)p->disk_len, (unsigned long long)want);
  }
  if((uint64_t)p->iblocks >= p->disk_len / p->bs) FAIL(e, EIO, "Die Inode-Tabelle reicht über das Ende des Abbilds hinaus.");
  p->ci = (p->mode & P_CASEFOLD) != 0;
  uint32_t per = p->bs / P_INO;
  if(p->ninodes > p->iblocks * (int64_t)per) FAIL(e, EINVAL, "Die Inode-Zahl passt nicht in die Inode-Tabelle.");
  int64_t last = p->ninodes - 1;
  uint64_t need = (uint64_t)(last / per) * p->bs + (uint64_t)(last % per + 1) * P_INO;
  if(p->bs + need > p->disk_len) FAIL(e, EIO, "Die Inode-Tabelle reicht über das Ende des Abbilds hinaus.");
  uint8_t *table = malloc((size_t)need);
  uint8_t *seen = calloc((size_t)(p->ninodes + 7) / 8, 1);
  if(!table || !seen) { free(table); free(seen); FAIL(e, ENOMEM, "Zu wenig Speicher."); }
  if((rc = pread_full(e->fd, table, (size_t)need, p->bs))) { free(table); free(seen); FAIL(e, rc, "Das Abbild ließ sich nicht lesen: %s", strerror(rc)); }
  for(int64_t i = 0; i < p->ninodes && !rc; i++) rc = p_place_ok(e, p_ino_at(p, table, i), i);
  if(rc) { free(table); free(seen); return rc; }
  /* the superroot, fixed behind the inode table */
  uint8_t *srb = malloc(p->bs);
  if(!srb) { free(table); free(seen); FAIL(e, ENOMEM, "Zu wenig Speicher."); }
  if((rc = pread_full(e->fd, srb, p->bs, (uint64_t)(1 + p->iblocks) * p->bs))) { free(srb); free(table); free(seen); FAIL(e, rc, "Das Abbild ließ sich nicht lesen."); }
  p_ent_t *se;
  size_t sn;
  int64_t fpt = -1, uroot = -1, coll = -1;
  if(p_dirents(srb, p->bs, &se, &sn) == 0) {
    for(size_t i = 0; i < sn; i++) {
      if(!strcmp(se[i].name, "flat_path_table")) fpt = se[i].ino;
      else if(!strcmp(se[i].name, "uroot")) uroot = se[i].ino;
      else if(!strcmp(se[i].name, "collision_resolver")) coll = se[i].ino;
    }
    free(se);
  }
  free(srb);
  if(fpt < 0 || uroot < 0 || fpt >= p->ninodes || uroot >= p->ninodes || coll >= p->ninodes) { free(table); free(seen); FAIL(e, EIO, "Superroot ohne flat_path_table oder uroot."); }
  memcpy(p->sr_ino, p_ino_at(p, table, 0), P_INO);
  memcpy(p->fpt_ino, p_ino_at(p, table, fpt), P_INO);
  if(coll >= 0) { memcpy(p->coll_ino, p_ino_at(p, table, coll), P_INO); p->has_coll = 1; }
  seen[0] |= 1;
  seen[fpt >> 3] |= (uint8_t)(1u << (fpt & 7));
  seen[uroot >> 3] |= (uint8_t)(1u << (uroot & 7));
  if(coll >= 0) seen[coll >> 3] |= (uint8_t)(1u << (coll & 7));
  p_load_t L = { e, table, seen };
  p->root = p_tree(&L, (uint32_t)uroot, "", 0);
  if(!p->root) { free(table); free(seen); return EIO; }
  int64_t nseen = 0;
  for(int64_t i = 0; i < p->ninodes; i++) nseen += (seen[i >> 3] >> (i & 7)) & 1;
  free(seen);
  if(nseen != p->ninodes) { free(table); FAIL(e, EIO, "Das Abbild hat Inodes, die nicht im Baum hängen."); }
  /* the administration zone: everything before the first content of a file; what is used on the disk */
  int64_t zone = p->ndblock;
  p_gap_t *used = malloc(sizeof(*used) * (size_t)(p->ninodes + 1));
  if(!used) { free(table); FAIL(e, ENOMEM, "Zu wenig Speicher."); }
  size_t nu = 0;
  for(int64_t i = 0; i < p->ninodes; i++) {
    const uint8_t *ino = p_ino_at(p, table, i);
    if(p_blocks(ino) > 0 && p_first(ino) >= 0) {
      used[nu].a = p_first(ino); used[nu].n = (int64_t)p_first(ino) + p_blocks(ino); nu++;
      if((rd16(ino) & P_IFILE) && !(rd32(ino + 4) & P_FINTERNAL) && p_first(ino) < zone) zone = p_first(ino);
    }
  }
  free(table);
  p->zone_end = zone > 2 + p->iblocks ? zone : 2 + p->iblocks;
  used[nu].a = 0; used[nu].n = p->zone_end; nu++;
  qsort(used, nu, sizeof(*used), cmp_gap);
  int64_t pos = 0;
  for(size_t i = 0; i < nu; i++) {
    if(used[i].a > pos) {
      if(grow((void **)&p->gaps, &p->capgaps, p->ngaps + 1, sizeof(*p->gaps))) { free(used); FAIL(e, ENOMEM, "Zu wenig Speicher."); }
      p->gaps[p->ngaps].a = pos; p->gaps[p->ngaps].n = used[i].a - pos; p->ngaps++;
    }
    if(used[i].n > pos) pos = used[i].n;
  }
  free(used);
  if(pos < p->ndblock) {
    if(grow((void **)&p->gaps, &p->capgaps, p->ngaps + 1, sizeof(*p->gaps))) FAIL(e, ENOMEM, "Zu wenig Speicher.");
    p->gaps[p->ngaps].a = pos; p->gaps[p->ngaps].n = p->ndblock - pos; p->ngaps++;
  }
  p->end = pos > p->ndblock ? pos : p->ndblock;
  p->end_loaded = p->end;
  /* a PFS around another image (a .ffpfs packed from a .ffpfsc, or a compressed one): its game is inside that image, not here */
  if(p->root->nkids == 1 && !p->root->kids[0]->dir) {
    const uint8_t *fi = p->root->kids[0]->ino;
    if(rd32(fi + 4) & P_FCOMP) FAIL(e, ENOTSUP, "Das Abbild ist komprimiert (eine Hülle um ein inneres Abbild); direkt ändern geht nur unkomprimiert.");
    uint8_t sig[16];
    if(p_blocks(fi) && p_size(fi) >= 16 && pread_full(e->fd, sig, 16, (uint64_t)p_first(fi) * p->bs) == 0 &&
       (!memcmp(sig + 3, "EXFAT   ", 8) || ri64(sig + 8) == P_MAGIC))
      FAIL(e, ENOTSUP, "Das Abbild ist eine Hülle um ein weiteres Abbild; das Spiel liegt in diesem.");
  }
  return 0;
}

/* _bereich: count connected blocks free on the disk: out of a gap, else behind the end */
static int64_t
p_area(pfs_ed_t *p, uint32_t count) {
  for(size_t i = 0; i < p->ngaps; i++)
    if(p->gaps[i].n >= (int64_t)count) {
      int64_t a = p->gaps[i].a;
      if(p->gaps[i].n == (int64_t)count) { memmove(&p->gaps[i], &p->gaps[i + 1], (p->ngaps - i - 1) * sizeof(*p->gaps)); p->ngaps--; }
      else { p->gaps[i].a += count; p->gaps[i].n -= count; }
      return a;
    }
  int64_t a = p->end;
  p->end += count;
  return a;
}

/* _freigeben: an area given out in this session and never written comes back */
static int
p_area_free(pfs_ed_t *p, int64_t a, int64_t n) {
  if(grow((void **)&p->gaps, &p->capgaps, p->ngaps + 1, sizeof(*p->gaps))) return ENOMEM;
  p->gaps[p->ngaps].a = a; p->gaps[p->ngaps].n = n; p->ngaps++;
  qsort(p->gaps, p->ngaps, sizeof(*p->gaps), cmp_gap);
  size_t m = 0;
  for(size_t i = 0; i < p->ngaps; i++) {
    if(m && p->gaps[m - 1].a + p->gaps[m - 1].n >= p->gaps[i].a) {
      int64_t e2 = p->gaps[i].a + p->gaps[i].n;
      if(e2 > p->gaps[m - 1].a + p->gaps[m - 1].n) p->gaps[m - 1].n = e2 - p->gaps[m - 1].a;
    } else p->gaps[m++] = p->gaps[i];
  }
  p->ngaps = m;
  if(m && p->gaps[m - 1].a + p->gaps[m - 1].n == p->end && p->end > p->end_loaded) {
    int64_t s = p->gaps[m - 1].a, limit = s > p->end_loaded ? s : p->end_loaded;
    p->ngaps--;
    if(limit > s) { p->gaps[p->ngaps].a = s; p->gaps[p->ngaps].n = limit - s; p->ngaps++; }
    p->end = limit;
  }
  return 0;
}

static p_node_t *
p_node_at(pfs_ed_t *p, const char *rel) {
  p_node_t *k = p->root;
  char part[256];
  for(const char *s = rel; k && *s;) {
    while(*s == '/') s++;
    if(!*s) break;
    size_t l = strcspn(s, "/");
    if(l >= sizeof(part)) return NULL;
    memcpy(part, s, l); part[l] = 0;
    s += l;
    if(!k->dir) return NULL;
    k = p_kid(k, part);
  }
  return k;
}

static int
p_content_set(imged_t *e, p_node_t *k, const uint8_t *data, size_t n) {
  pfs_ed_t *p = e->p;
  uint32_t blocks = (uint32_t)((n + p->bs - 1) / p->bs);
  if(!blocks) blocks = 1;
  uint8_t *copy = malloc(n ? n : 1);
  if(!copy) FAIL(e, ENOMEM, "Zu wenig Speicher.");
  memcpy(copy, data, n);
  if(k->has_new && p_area_free(p, k->new_first, k->new_blocks)) { free(copy); FAIL(e, ENOMEM, "Zu wenig Speicher."); }
  free(k->data);
  k->data = copy; k->dlen = n;
  k->new_first = p_area(p, blocks); k->new_blocks = blocks; k->has_new = 1;
  wr32(k->ino + 4, rd32(k->ino + 4) & ~(uint32_t)P_FCOMP);       /* the new content is not compressed */
  p_set_sizes(k->ino, (int64_t)n, (int64_t)n);
  return 0;
}

static int
p_put(imged_t *e, const char *rel, const uint8_t *data, size_t n) {
  char dir[1024], name[256];
  int rc = split_rel(e, rel, dir, sizeof(dir), name, sizeof(name));
  if(rc) return rc;
  if(!name_ok(name)) FAIL(e, EINVAL, "Unzulässiger Name: %s", name);
  p_node_t *d = p_node_at(e->p, dir);
  if(!d || !d->dir) FAIL(e, ENOENT, "Ordner nicht gefunden: %s", dir);
  p_node_t *k = p_kid(d, name);
  if(k) {
    if(k->dir) FAIL(e, EISDIR, "Nur eine Datei hat Inhalt zum Ersetzen: %s", rel);
    if((rc = p_content_set(e, k, data, n))) return rc;
    p_time_now(k->ino);
  } else {
    k = p_node_new(name, 0, NULL);
    if(!k) FAIL(e, ENOMEM, "Zu wenig Speicher.");
    p_new_ino(k->ino, P_IFILE | P_RX, P_FRO);
    if((rc = p_content_set(e, k, data, n)) || (rc = p_kid_add(d, k))) { p_node_free(k); return rc ? rc : ENOMEM; }
  }
  e->p->changed = 1;
  return 0;
}

static int
p_mkdir(imged_t *e, const char *rel) {
  char dir[1024], name[256];
  int rc = split_rel(e, rel, dir, sizeof(dir), name, sizeof(name));
  if(rc) return rc;
  if(!name_ok(name)) FAIL(e, EINVAL, "Unzulässiger Name: %s", name);
  p_node_t *d = p_node_at(e->p, dir);
  if(!d || !d->dir) FAIL(e, ENOENT, "Ordner nicht gefunden: %s", dir);
  if(p_kid(d, name)) FAIL(e, EEXIST, "Der Name ist schon vergeben: %s", name);
  p_node_t *k = p_node_new(name, 1, NULL);
  if(!k) FAIL(e, ENOMEM, "Zu wenig Speicher.");
  p_new_ino(k->ino, P_IDIR | P_RX, P_FRO);
  if(p_kid_add(d, k)) { p_node_free(k); FAIL(e, ENOMEM, "Zu wenig Speicher."); }
  e->p->changed = 1;
  return 0;
}

static int
p_remove(imged_t *e, const char *rel) {
  char dir[1024], name[256];
  int rc = split_rel(e, rel, dir, sizeof(dir), name, sizeof(name));
  if(rc) return rc;
  p_node_t *d = p_node_at(e->p, dir);
  p_node_t *k = d && d->dir ? p_kid(d, name) : NULL;
  if(!k) FAIL(e, ENOENT, "Nicht gefunden: %s", rel);
  if(k->dir) FAIL(e, EISDIR, "Nur Dateien werden hier entfernt: %s", rel);
  for(size_t i = 0; i < d->nkids; i++)
    if(d->kids[i] == k) { memmove(&d->kids[i], &d->kids[i + 1], (d->nkids - i - 1) * sizeof(*d->kids)); d->nkids--; break; }
  if(k->has_new && p_area_free(e->p, k->new_first, k->new_blocks)) { p_node_free(k); FAIL(e, ENOMEM, "Zu wenig Speicher."); }
  p_node_free(k);
  e->p->changed = 1;
  /* a PFS knows no empty folders (MkPFS): a folder its last file left goes with it, up to the root */
  while(d != e->p->root && d->dir && !d->nkids && d->parent) {
    p_node_t *up = d->parent;
    for(size_t i = 0; i < up->nkids; i++)
      if(up->kids[i] == d) { memmove(&up->kids[i], &up->kids[i + 1], (up->nkids - i - 1) * sizeof(*up->kids)); up->nkids--; break; }
    p_node_free(d);
    d = up;
  }
  return 0;
}

/* ---- the commit: the whole administration anew, in MkPFS's order */

typedef struct { p_node_t **v; size_t n, cap; } p_list_t;

static int
p_list_add(p_list_t *l, p_node_t *k) {
  if(grow((void **)&l->v, &l->cap, l->n + 1, sizeof(*l->v))) return ENOMEM;
  l->v[l->n++] = k;
  return 0;
}

static char *
lower_dup(const char *s) {
  char *d = strdup(s);
  if(d) for(char *c = d; *c; c++) if(*c >= 'A' && *c <= 'Z') *c = (char)(*c + 32);
  return d;
}

static int
p_collect(p_node_t *k, const char *rel, p_list_t *dirs, p_list_t *files) {
  free(k->rel); free(k->lower);
  k->rel = strdup(rel);
  k->lower = lower_dup(rel);
  if(!k->rel || !k->lower) return ENOMEM;
  if(k->dir) {
    if(p_list_add(dirs, k)) return ENOMEM;
    for(size_t i = 0; i < k->nkids; i++) {
      size_t l = strlen(rel) + strlen(k->kids[i]->name) + 2;
      char *sub = malloc(l);
      if(!sub) return ENOMEM;
      snprintf(sub, l, "%s%s%s", rel, rel[0] ? "/" : "", k->kids[i]->name);
      int rc = p_collect(k->kids[i], sub, dirs, files);
      free(sub);
      if(rc) return rc;
    }
  } else if(p_list_add(files, k)) return ENOMEM;
  return 0;
}

static int
cmp_node_lower(const void *a, const void *b) {
  const p_node_t *x = *(p_node_t *const *)a, *y = *(p_node_t *const *)b;
  return strcmp(x->lower, y->lower);
}

static int
cmp_kid_name(const void *a, const void *b) {
  const p_node_t *x = *(p_node_t *const *)a, *y = *(p_node_t *const *)b;
  int r = ascii_casecmp(x->name, y->name);
  return r;
}

static uint32_t
p_fpt_hash(const char *path, int ci) {
  uint32_t h = 0;
  for(const unsigned char *c = (const unsigned char *)path; *c; c++) {
    unsigned v = *c;
    if(ci && v >= 'a' && v <= 'z') v -= 32;
    h = v + 31u * h;
  }
  return h;
}

typedef struct { uint32_t h; size_t idx; } p_hash_t;
static int cmp_hash(const void *a, const void *b) {
  const p_hash_t *x = a, *y = b;
  if(x->h != y->h) return x->h < y->h ? -1 : 1;
  return x->idx < y->idx ? -1 : x->idx > y->idx;
}

typedef struct { uint64_t off; uint8_t *data; size_t len; } p_st_t;
static int cmp_st(const void *a, const void *b) { const p_st_t *x = a, *y = b; return x->off < y->off ? -1 : x->off > y->off; }

typedef struct { uint8_t *b; size_t n, cap; } p_buf_t;
static int
pb_reserve(p_buf_t *b, size_t more) { return grow((void **)&b->b, &b->cap, b->n + more, 1); }
static int
pb_dirent(p_buf_t *b, uint32_t ino, int32_t type, const char *name) {
  if(pb_reserve(b, p_dirent_size(strlen(name)))) return ENOMEM;
  b->n += p_dirent(b->b + b->n, ino, type, name);
  return 0;
}

static int
p_commit(imged_t *e) {
  pfs_ed_t *p = e->p;
  if(!p->changed) return 0;
  p_list_t dirs = { 0 }, files = { 0 };
  p_hash_t *hs = NULL;
  p_buf_t fpt = { 0 }, coll = { 0 }, *blobs = NULL;
  int64_t (*dplace)[2] = NULL;
  uint8_t *table = NULL;
  p_st_t *st = NULL, *merged = NULL;
  jw_t *w = NULL;
  uint8_t **olds = NULL;
  size_t nst = 0, nm = 0, nw = 0;
  int rc = p_collect(p->root, "", &dirs, &files);
  if(rc) { say(e->why, sizeof(e->why), "Zu wenig Speicher."); goto out; }
  if(!dirs.n) { rc = EINVAL; say(e->why, sizeof(e->why), "Das Abbild hat keinen Wurzelordner."); goto out; }   /* the root is one: never 0, (dirs.n - 1) below */
  qsort(dirs.v, dirs.n, sizeof(*dirs.v), cmp_node_lower);
  if(files.n) qsort(files.v, files.n, sizeof(*files.v), cmp_node_lower);
  for(size_t i = 0; i < dirs.n; i++)
    if(dirs.v[i]->rel[0] && !dirs.v[i]->nkids) { rc = EINVAL; say(e->why, sizeof(e->why), "Ein PFS kennt keine leeren Ordner: %s", dirs.v[i]->rel); goto out; }
  /* paths: the folders (without the root), then the files */
  size_t npaths = (dirs.n - 1) + files.n;
  hs = malloc(sizeof(*hs) * (npaths ? npaths : 1));
  if(!hs) { rc = ENOMEM; goto out; }
  for(size_t i = 0; i < npaths; i++) {
    p_node_t *k = i < dirs.n - 1 ? dirs.v[i + 1] : files.v[i - (dirs.n - 1)];
    size_t l = strlen(k->rel) + 2;
    char *path = malloc(l);
    if(!path) { rc = ENOMEM; goto out; }
    snprintf(path, l, "/%s", k->rel);
    hs[i].h = p_fpt_hash(path, p->ci);
    hs[i].idx = i;
    free(path);
  }
  qsort(hs, npaths, sizeof(*hs), cmp_hash);
  int with_coll = 0;
  for(size_t i = 1; i < npaths; i++) if(hs[i].h == hs[i - 1].h) with_coll = 1;
  /* numbers as MkPFS: superroot 0, FPT 1, [collisions 2], uroot, folders, files */
  uint32_t nr = with_coll ? 3 : 2;
  for(size_t i = 0; i < dirs.n; i++) dirs.v[i]->num = nr++;
  for(size_t i = 0; i < files.n; i++) files.v[i]->num = nr++;
  const uint32_t count = nr, per = p->bs / P_INO;
  const int64_t iblocks = (count + per - 1) / per, sr_block = 1 + iblocks;
  if(sr_block + 1 > p->zone_end) {
    rc = ENOSPC;
    say(e->why, sizeof(e->why), "Die Inode-Tabelle kann nicht wachsen: vor dem ersten Dateiinhalt ist Platz für %lld Inodes, gebraucht werden %u.", (long long)((p->zone_end - 2) * per), count);
    goto out;
  }
  /* the folders' contents */
  blobs = calloc(dirs.n, sizeof(*blobs));
  if(!blobs) { rc = ENOMEM; goto out; }
  for(size_t i = 0; i < dirs.n && !rc; i++) {
    p_node_t *k = dirs.v[i];
    p_node_t **kids = malloc(sizeof(*kids) * (k->nkids ? k->nkids : 1));
    if(!kids) { rc = ENOMEM; break; }
    if(k->nkids) memcpy(kids, k->kids, sizeof(*kids) * k->nkids);
    qsort(kids, k->nkids, sizeof(*kids), cmp_kid_name);
    rc = pb_dirent(&blobs[i], k->num, P_DT_DOT, ".");
    if(!rc) rc = pb_dirent(&blobs[i], k->parent ? k->parent->num : k->num, P_DT_DOTDOT, "..");
    for(size_t c = 0; c < k->nkids && !rc; c++) if(kids[c]->dir) rc = pb_dirent(&blobs[i], kids[c]->num, P_DT_DIR, kids[c]->name);
    for(size_t c = 0; c < k->nkids && !rc; c++) if(!kids[c]->dir) rc = pb_dirent(&blobs[i], kids[c]->num, P_DT_FILE, kids[c]->name);
    free(kids);
  }
  if(rc) { say(e->why, sizeof(e->why), "Zu wenig Speicher."); goto out; }
  /* the flat path table and the collision list (MkPFS make_fpt_and_collision_blob) */
  for(size_t i = 0; i < npaths && !rc;) {
    size_t j = i;
    while(j < npaths && hs[j].h == hs[i].h) j++;
    uint32_t value;
    if(j - i == 1) {
      size_t idx = hs[i].idx;
      p_node_t *k = idx < dirs.n - 1 ? dirs.v[idx + 1] : files.v[idx - (dirs.n - 1)];
      value = k->num | (k->dir ? 0x20000000u : 0);
    } else {
      value = 0x80000000u | (uint32_t)coll.n;
      for(size_t g = i; g < j && !rc; g++) {
        size_t idx = hs[g].idx;
        p_node_t *k = idx < dirs.n - 1 ? dirs.v[idx + 1] : files.v[idx - (dirs.n - 1)];
        size_t l = strlen(k->rel) + 2;
        char *path = malloc(l);
        if(!path) { rc = ENOMEM; break; }
        snprintf(path, l, "/%s", k->rel);
        if(strlen(path) > 255) { free(path); rc = ENAMETOOLONG; break; }
        rc = pb_dirent(&coll, k->num, k->dir ? P_DT_DIR : P_DT_FILE, path);
        free(path);
      }
      if(!rc && !(rc = pb_reserve(&coll, 0x18))) { memset(coll.b + coll.n, 0, 0x18); coll.n += 0x18; }
    }
    if(!rc && !(rc = pb_reserve(&fpt, 8))) { wr32(fpt.b + fpt.n, hs[i].h); wr32(fpt.b + fpt.n + 4, value); fpt.n += 8; }
    i = j;
  }
  if(rc) { say(e->why, sizeof(e->why), rc == ENAMETOOLONG ? "Ein Pfad ist zu lang." : "Zu wenig Speicher."); goto out; }
  /* where the administration goes: in the zone in order, else into free blocks */
  int64_t ptr = sr_block + 1;
#define PLACE(len, A, N) do { int64_t need_ = ((int64_t)(len) + p->bs - 1) / p->bs; if(need_ < 1) need_ = 1; \
    if(ptr + need_ <= p->zone_end) { (A) = ptr; ptr += need_; } else (A) = p_area(p, (uint32_t)need_); (N) = need_; } while(0)
  int64_t fpt_a, fpt_n, coll_a = 0, coll_n = 0;
  PLACE(fpt.n, fpt_a, fpt_n);
  if(with_coll) PLACE(coll.n, coll_a, coll_n);
  else ptr += 1;                                          /* MkPFS keeps one block free behind the path table */
  dplace = calloc(dirs.n, sizeof(*dplace));
  if(!dplace) { rc = ENOMEM; goto out; }
  for(size_t i = 0; i < dirs.n; i++) PLACE(blobs[i].n, dplace[i][0], dplace[i][1]);
#undef PLACE
  /* the inodes anew */
  size_t tlen = (size_t)iblocks * p->bs;
  table = calloc(1, tlen);
  if(!table) { rc = ENOMEM; goto out; }
#define PUT_INO(n, src) memcpy(table + (size_t)((n) / per) * p->bs + (size_t)((n) % per) * P_INO, (src), P_INO)
  uint8_t tmp[P_INO];
  memcpy(tmp, p->sr_ino, P_INO); p_set_place(tmp, sr_block, 1); PUT_INO(0, tmp);
  memcpy(tmp, p->fpt_ino, P_INO); p_set_sizes(tmp, (int64_t)fpt.n, (int64_t)fpt.n); p_set_place(tmp, fpt_a, (uint32_t)fpt_n); PUT_INO(1, tmp);
  if(with_coll) {
    if(p->has_coll) memcpy(tmp, p->coll_ino, P_INO); else p_new_ino(tmp, P_IFILE | P_RX, P_FINTERNAL | P_FRO);
    p_set_sizes(tmp, (int64_t)coll.n, (int64_t)coll.n); p_set_place(tmp, coll_a, (uint32_t)coll_n); PUT_INO(2, tmp);
  }
  for(size_t i = 0; i < dirs.n; i++) {
    p_node_t *k = dirs.v[i];
    uint16_t sub = 0;
    for(size_t c = 0; c < k->nkids; c++) sub = (uint16_t)(sub + (k->kids[c]->dir ? 1 : 0));
    wr16(k->ino + 2, (uint16_t)((k->rel[0] ? 2 : 3) + sub));
    p_set_place(k->ino, dplace[i][0], (uint32_t)dplace[i][1]);
    p_set_sizes(k->ino, dplace[i][1] * p->bs, dplace[i][1] * p->bs);
    PUT_INO(k->num, k->ino);
  }
  for(size_t i = 0; i < files.n; i++) {
    p_node_t *k = files.v[i];
    if(k->has_new) p_set_place(k->ino, k->new_first, k->new_blocks);
    PUT_INO(k->num, k->ino);
  }
#undef PUT_INO
  uint8_t *srb = calloc(1, p->bs);
  if(!srb) { rc = ENOMEM; goto out; }
  size_t sl = p_dirent(srb, 1, P_DT_FILE, "flat_path_table");
  if(with_coll) sl += p_dirent(srb + sl, 2, P_DT_FILE, "collision_resolver");
  p_dirent(srb + sl, p->root->num, P_DT_DIR, "uroot");
  uint8_t head[0x400];
  memcpy(head, p->head, sizeof(head));
  int64_t ndblock = p->ndblock > p->end ? p->ndblock : p->end;
  wr64(head + 0x30, count); wr64(head + 0x38, (uint64_t)ndblock); wr64(head + 0x40, (uint64_t)iblocks);
  wr64(head + 0x58, (uint64_t)tlen); wr64(head + 0x60, (uint64_t)tlen);                 /* build_inode_block_sig_s64: bytes twice, then blocks */
  wr32(head + 0xB0, (uint32_t)iblocks);
  /* the places, merged so that no two cover the same bytes (a later one wins) */
  size_t capst = 4 + dirs.n;
  st = calloc(capst, sizeof(*st));
  if(!st) { free(srb); rc = ENOMEM; goto out; }
#define ADD_ST(OFF, SRC, LEN, PADTO) do { size_t pl_ = (size_t)(PADTO); uint8_t *d_ = calloc(1, pl_ ? pl_ : 1); if(!d_) { rc = ENOMEM; break; } \
    if(LEN) { memcpy(d_, (SRC), (LEN)); } st[nst].off = (OFF); st[nst].data = d_; st[nst].len = pl_; nst++; } while(0)
  do {
    ADD_ST(0, head, sizeof(head), sizeof(head));
    ADD_ST((uint64_t)p->bs, table, tlen, tlen);
    ADD_ST((uint64_t)sr_block * p->bs, srb, p->bs, p->bs);
    ADD_ST((uint64_t)fpt_a * p->bs, fpt.b, fpt.n, (size_t)fpt_n * p->bs);
    if(with_coll) ADD_ST((uint64_t)coll_a * p->bs, coll.b, coll.n, (size_t)coll_n * p->bs);
    for(size_t i = 0; i < dirs.n && !rc; i++) ADD_ST((uint64_t)dplace[i][0] * p->bs, blobs[i].b, blobs[i].n, (size_t)dplace[i][1] * p->bs);
  } while(0);
#undef ADD_ST
  free(srb);
  if(rc) goto out;
  /* stellen_zusammenfassen: the union of the areas, then each place in its order into its area */
  {
    p_st_t *sorted = malloc(sizeof(*sorted) * nst);
    merged = calloc(nst, sizeof(*merged));
    if(!sorted || !merged) { free(sorted); rc = ENOMEM; goto out; }
    memcpy(sorted, st, sizeof(*sorted) * nst);
    qsort(sorted, nst, sizeof(*sorted), cmp_st);
    for(size_t i = 0; i < nst; i++) {
      uint64_t a = sorted[i].off, b = sorted[i].off + sorted[i].len;
      if(nm && a <= merged[nm - 1].off + merged[nm - 1].len) { if(b > merged[nm - 1].off + merged[nm - 1].len) merged[nm - 1].len = (size_t)(b - merged[nm - 1].off); }
      else { merged[nm].off = a; merged[nm].len = (size_t)(b - a); nm++; }
    }
    free(sorted);
    for(size_t i = 0; i < nm && !rc; i++) { merged[i].data = calloc(1, merged[i].len ? merged[i].len : 1); if(!merged[i].data) rc = ENOMEM; }
    for(size_t i = 0; i < nst && !rc; i++) {
      size_t m = nm;
      while(m-- > 0) if(merged[m].off <= st[i].off) break;
      memcpy(merged[m].data + (st[i].off - merged[m].off), st[i].data, st[i].len);
    }
    if(rc) goto out;
  }
  /* the journal: the old bytes of every place that lies inside the file now */
  uint64_t new_len = (uint64_t)ndblock * p->bs;
  w = calloc(nm ? nm : 1, sizeof(*w));
  olds = calloc(nm ? nm : 1, sizeof(*olds));
  if(!w || !olds) { rc = ENOMEM; goto out; }
  for(size_t i = 0; i < nm && !rc; i++) {
    if(merged[i].off >= p->disk_len) continue;
    size_t ol = merged[i].len;
    if(merged[i].off + ol > p->disk_len) ol = (size_t)(p->disk_len - merged[i].off);
    olds[nw] = malloc(ol ? ol : 1);
    if(!olds[nw]) { rc = ENOMEM; break; }
    if((rc = pread_full(e->fd, olds[nw], ol, merged[i].off))) { nw++; say(e->why, sizeof(e->why), "Das Abbild ließ sich nicht lesen: %s", strerror(rc)); goto out; }
    w[nw].off = merged[i].off; w[nw].old = olds[nw]; w[nw].len = (uint32_t)ol; w[nw].neu = merged[i].data; w[nw].neu_len = merged[i].len;
    nw++;
  }
  if(rc) { say(e->why, sizeof(e->why), "Zu wenig Speicher."); goto out; }
  if((rc = jr_write(e->path, w, nw, new_len > p->disk_len ? (int64_t)p->disk_len : -1, e->why, sizeof(e->why)))) goto out;
  test_crash("journal");
  if(new_len > p->disk_len && ftruncate(e->fd, (off_t)new_len) != 0) rc = errno ? errno : EIO;
  for(size_t i = 0; i < files.n && !rc; i++) {
    p_node_t *k = files.v[i];
    if(!k->has_new) continue;
    uint64_t at = (uint64_t)k->new_first * p->bs;
    if(k->dlen) rc = pwrite_full(e->fd, k->data, (size_t)k->dlen, at);
    uint64_t pad = (uint64_t)k->new_blocks * p->bs - k->dlen;
    if(!rc && pad) {
      uint8_t *z = calloc(1, (size_t)pad);
      if(!z) rc = ENOMEM;
      else { rc = pwrite_full(e->fd, z, (size_t)pad, at + k->dlen); free(z); }
    }
  }
  /* What the journal does not hold comes first: the bytes behind the old end of a grown image (whole places or the tail of one), then
     a barrier. Only then the journaled places: a journal whose places are all new must always mean a run that was written through
     (jr_replay drops it then); written last, the places behind the old end could still be missing (audit 08.12.2026 nachmittags). */
  for(size_t i = 0; i < nm && !rc; i++) {
    const uint64_t a = merged[i].off, b = merged[i].off + merged[i].len;
    if(b <= p->disk_len) continue;
    const uint64_t from = a > p->disk_len ? a : p->disk_len;
    rc = pwrite_full(e->fd, merged[i].data + (from - a), (size_t)(b - from), from);
  }
  if(!rc && fsync(e->fd) != 0) rc = errno ? errno : EIO;
  test_crash("data");
  for(size_t i = 0; i < nm && !rc; i++) {
    if(merged[i].off < p->disk_len) {
      size_t l = merged[i].len;
      if(merged[i].off + l > p->disk_len) l = (size_t)(p->disk_len - merged[i].off);
      rc = pwrite_full(e->fd, merged[i].data, l, merged[i].off);
    }
    if(i == nm / 2) test_crash("mid");
  }
  test_crash("written");
  if(!rc && fsync(e->fd) != 0) rc = errno ? errno : EIO;
  if(rc) {
    say(e->why, sizeof(e->why), "Schreiben ins Abbild gescheitert: %s", strerror(rc));
    char w2[300] = "Das Undo-Journal fehlt.";
    if(jr_replay(e->path, 1, w2, sizeof(w2)) != JR_REPLAYED) {
      e->damaged = 1;
      say(e->why, sizeof(e->why), "Schreiben ins Abbild gescheitert (%s), und das Zurückspielen auch: %s", strerror(rc), w2);
    }
  } else {
    jr_remove(e->path);
    p->changed = 0;
  }
out:
  if(rc == ENOMEM) say(e->why, sizeof(e->why), "Zu wenig Speicher.");
  for(size_t i = 0; i < nw; i++) free(olds ? olds[i] : NULL);
  free(olds); free(w);
  for(size_t i = 0; i < nm; i++) free(merged[i].data);
  free(merged);
  for(size_t i = 0; i < nst; i++) free(st[i].data);
  free(st);
  free(table); free(dplace);
  if(blobs) for(size_t i = 0; i < dirs.n; i++) free(blobs[i].b);
  free(blobs); free(fpt.b); free(coll.b); free(hs); free(dirs.v); free(files.v);
  return rc;
}

static uint64_t
p_free_bytes(pfs_ed_t *p) {
  uint64_t f = 0;
  for(size_t i = 0; i < p->ngaps; i++) f += (uint64_t)p->gaps[i].n * p->bs;
  return f;
}

static void
p_free(pfs_ed_t *p) {
  if(!p) return;
  p_node_free(p->root);
  free(p->gaps);
  free(p);
}

/* ================================================================== the public side */

imged_t *
imged_open(const char *path, int *err, char *why, size_t why_len) {
  int dummy;
  if(!err) err = &dummy;
  *err = 0;
  if(why && why_len) why[0] = 0;
  if(!path || strlen(path) >= 1000) { *err = EINVAL; say(why, why_len, "Der Pfad ist zu lang."); return NULL; }
  char jw[300] = "";
  int jr = jr_replay(path, 0, jw, sizeof(jw));
  if(jr == JR_DEFECT) { *err = EIO; say(why, why_len, "%s", jw); return NULL; }
  imged_t *e = calloc(1, sizeof(*e));
  if(!e) { *err = ENOMEM; say(why, why_len, "Zu wenig Speicher."); return NULL; }
  snprintf(e->path, sizeof(e->path), "%s", path);
  e->fd = open(path, O_RDWR);
  if(e->fd < 0) { *err = errno ? errno : EIO; say(why, why_len, "Das Abbild ließ sich nicht zum Schreiben öffnen: %s", strerror(*err)); free(e); return NULL; }
  uint8_t h[16], m[4];
  int rc = 0;
  if(pread_full(e->fd, h, sizeof(h), 0) != 0) { rc = EIO; say(e->why, sizeof(e->why), "Das Abbild ließ sich nicht lesen."); }
  else if(pread_full(e->fd, m, 4, U_SB_OFF + U_MAGIC_OFF) == 0 && rd32(m) == U_MAGIC) {
    e->kind = 1;
    e->u = calloc(1, sizeof(*e->u));
    rc = e->u ? u_load(e) : ENOMEM;
    if(!rc) {
      u_dir_t *root = u_dir(e, U_ROOT);
      if(!root) rc = EIO;
    }
  } else if(ri64(h + 8) == P_MAGIC) {
    e->kind = 2;
    e->p = calloc(1, sizeof(*e->p));
    rc = e->p ? p_load(e) : ENOMEM;
  } else if(!memcmp(h + 3, "EXFAT   ", 8)) {
    rc = ENOTSUP;
    say(e->why, sizeof(e->why), "Ein exFAT-Abbild schreibt die App über ShadowMountPlus.");
  } else {
    rc = ENOTSUP;
    say(e->why, sizeof(e->why), "Unbekanntes Format: weder UFS2 noch PFS.");
  }
  if(rc) {
    *err = rc;
    say(why, why_len, "%s", e->why[0] ? e->why : strerror(rc));
    imged_close(e);
    return NULL;
  }
  if(jr == JR_REPLAYED || jr == JR_FOREIGN) say(why, why_len, "%s", jw);
  return e;
}

const char *imged_kind(const imged_t *e) { return !e ? "" : e->kind == 1 ? "ufs2" : "pfs"; }
const char *imged_why(const imged_t *e) { return e ? e->why : ""; }
int imged_damaged(const imged_t *e) { return e ? e->damaged : 0; }

uint64_t
imged_free_bytes(imged_t *e) {
  if(!e) return 0;
  return e->kind == 1 ? u_free_bytes(e->u) : p_free_bytes(e->p);
}

#define STEP(call) do { if(!e) return EINVAL; if(e->broken) { say(e->why, sizeof(e->why), "Ein früherer Schritt ist gescheitert."); return EINVAL; } \
    if(e->committed) { say(e->why, sizeof(e->why), "Das Abbild ist schon geschrieben; für weitere Änderungen neu öffnen."); return EINVAL; } \
    e->why[0] = 0; int rc_ = (call); if(rc_) e->broken = 1; return rc_; } while(0)

int imged_put(imged_t *e, const char *rel, const void *data, size_t n) {
  STEP(e->kind == 1 ? u_put(e, rel, data, n) : p_put(e, rel, data, n));
}
int imged_mkdir(imged_t *e, const char *rel) { STEP(e->kind == 1 ? u_mkdir(e, rel) : p_mkdir(e, rel)); }
int imged_remove(imged_t *e, const char *rel) { STEP(e->kind == 1 ? u_remove(e, rel) : p_remove(e, rel)); }
static int commit_step(imged_t *e) { STEP(e->kind == 1 ? u_commit(e) : p_commit(e)); }
int
imged_commit(imged_t *e) {
  const int rc = commit_step(e);
  if(!rc) e->committed = 1;        /* the editor does not follow its own commit (lengths, gaps, copies of the disk): no second one */
  return rc;
}

int
imged_exists(imged_t *e, const char *rel) {
  if(!e) return 0;
  if(e->kind == 1) {
    char keep[400];
    memcpy(keep, e->why, sizeof(keep));
    int r = u_exists(e, rel);
    memcpy(e->why, keep, sizeof(keep));
    return r;
  }
  p_node_t *k = p_node_at(e->p, rel);
  return !k ? 0 : k->dir ? 2 : 1;
}

void
imged_close(imged_t *e) {
  if(!e) return;
  if(e->fd >= 0) close(e->fd);
  u_free(e->u);
  p_free(e->p);
  free(e);
}

/* The .undo.neu beside an image, without touching anything: 1 it ends with the end mark (a complete journal whose rename was lost: the image may be
   half written), 0 it does not (the run broke off before it wrote into the image) or there is none, -1 it could not be read. Only the end of the file
   is read: this is asked for every image of a list. */
int
imged_part_state(const char *path) {
  char part[1110];
  uint8_t tail[sizeof(JR_END) - 1];
  struct stat st;
  if(!path || snprintf(part, sizeof(part), "%s" JR_SUFFIX ".neu", path) >= (int)sizeof(part)) return 0;
  const int fd = open(part, O_RDONLY);
  if(fd < 0) return errno == ENOENT ? 0 : -1;
  int rc = -1;
  if(fstat(fd, &st) == 0) {
    if((uint64_t)st.st_size < sizeof(JR_MAGIC2) - 1 + 8 + sizeof(tail)) rc = 0;
    else if(pread_full(fd, tail, sizeof(tail), (uint64_t)st.st_size - sizeof(tail)) == 0) rc = !memcmp(tail, JR_END, sizeof(tail));
  }
  close(fd);
  return rc;
}

int
imged_recover(const char *path, char *why, size_t why_len) {
  if(why && why_len) why[0] = 0;
  int r = jr_replay(path, 0, why, why_len);
  return r == JR_INCOMPLETE ? 0 : r;
}
