/* Host test of src/dump_self.c and src/dump_fself.c: a made-up SELF goes through the whole walk, with a pager that hands out the segments. Every byte of
 * the plain file and of the FSELF that belongs to no segment has to be zero: on the console's own drive it was what older files had left there. */
#include "dump_self.h"
#include "ps5tm.h"
#include "zerofill.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

static int fails, checks;
#define CHECK(c) do { checks++; if(!(c)) { fails++; printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while(0)

/* the console: firmware 12.00, the pager table, the mapping of a segment */
#define VN_OPS 0xFFFFFFFF80001000ull
#define SF_OPS 0xFFFFFFFF80002000ull
static uint64_t slot_vn = VN_OPS;
static uint32_t t_fw(void) { return 0x12000000u; }
static uint64_t t_get(intptr_t a) { static intptr_t vn; if(!vn) vn = a; return a == vn ? slot_vn : SF_OPS; }        /* the vnode entry is read first */
static int32_t  t_set(intptr_t a, uint64_t v) { (void)a; slot_vn = v; return 0; }
static void    *t_map(size_t len, int fd, off_t off);
uint32_t (*ds_test_fw)(void) = t_fw;
uint64_t (*ds_test_get)(intptr_t) = t_get;
int32_t  (*ds_test_set)(intptr_t, uint64_t) = t_set;
void    *(*ds_test_map)(size_t, int, off_t) = t_map;
intptr_t ds_test_base;
void ps5tm_log(const char *l, const char *c, const char *f, ...) { (void)l; (void)c; (void)f; }
int  ps5tm_path_drive_present(const char *p) { (void)p; return 1; }

typedef struct { uint32_t type, flags; uint64_t off, vaddr, paddr, filesz, memsz, align; } ph_t;
#define N_PH 6
static const ph_t k_ph[N_PH] = {
  { 1, 5, 0x4000, 0, 0, 0x5D0C, 0x5D0C, 0x4000 },                       /* code: the room in front of it and behind it */
  { 0x61000010u, 4, 0xC000, 0x8000, 0, 0x2AD0, 0x2AD0, 0x4000 },        /* RELRO */
  { 0x6474E550u, 4, 0x4100, 0x100, 0, 0x40, 0x40, 4 },                  /* lies in the code: not a piece of its own */
  { 0x61000000u, 4, 0x10000, 0, 0, 0x1234, 0, 16 },                     /* DYNLIBDATA */
  { 0x6FFFFF00u, 0, 0x11240, 0, 0, 0x33, 0, 16 },                       /* COMMENT */
  { 0x6FFFFF01u, 0, 0x11280, 0, 0, 0x25, 0, 16 },                       /* VERSION */
};
#define ELF_SIZE 0x112A5
static uint8_t want[ELF_SIZE];                                            /* the plain file as it should be */
static uint8_t piece(unsigned seg, uint64_t at) { return (uint8_t)(seg * 37 + at * 7 + 1) | 1; }        /* never zero */

static void *
t_map(size_t len, int fd, off_t off) {
  (void)fd;
  const unsigned seg = (unsigned)((uint64_t)off >> 32);
  uint8_t *m = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if(m != MAP_FAILED) for(size_t i = 0; i < len; i++) m[i] = piece(seg, i);
  return m;
}

static uint8_t *
slurp(const char *p, size_t *n) {
  FILE *f = fopen(p, "rb");
  if(!f) return NULL;
  uint8_t *b = malloc(1 << 20);
  *n = fread(b, 1, 1 << 20, f);
  fclose(f);
  return b;
}

static uint64_t rd(const uint8_t *p, int n) { uint64_t v = 0; while(n--) v = v << 8 | p[n]; return v; }

static void
gaps(const char *dir) {
  char p[512];
  snprintf(p, sizeof(p), "%s/gaps.bin", dir);
  int fd = open(p, O_RDWR | O_CREAT | O_TRUNC, 0644);
  CHECK(fd >= 0 && ftruncate(fd, 100000) == 0);
  ps5tm_span_t s[] = { { 50000, 90000 }, { 10, 20 }, { 60000, 70000 }, { 15, 30 }, { 99990, 200000 } };        /* out of order, one in another, one over the end */
  CHECK(ps5tm_zero_gaps(fd, s, 5, 100000) == 0);
  size_t n = 0;
  uint8_t *b = slurp(p, &n);
  int bad = n != 100000;
  for(size_t i = 0; i < n; i++) {
    const int kept = (i >= 10 && i < 30) || (i >= 50000 && i < 90000) || i >= 99990;
    if(b[i] != (kept ? OLDBLOCKS_BYTE : 0)) bad++;
  }
  CHECK(bad == 0);
  free(b);
  CHECK(ps5tm_zero_gaps(fd, NULL, 0, 100) == 0 && ps5tm_zero_range(fd, 5, 5) == 0);
  close(fd);
  errno = 0;
  CHECK(ps5tm_zero_range(fd, 0, 1) == -1 && errno == EBADF);
}

int
main(int argc, char **argv) {
  const char *dir = argc > 1 ? argv[1] : ".";
  char p[512], src[512], dst[512];
  gaps(dir);

  uint8_t eh[64] = { 0x7F, 'E', 'L', 'F', 2, 1, 1, 9 };
  eh[0x20] = 64;                                                          /* e_phoff */
  eh[0x34] = 64; eh[0x36] = 56; eh[0x38] = N_PH;
  memcpy(want, eh, 64);
  memcpy(want + 64, k_ph, sizeof(k_ph));
  for(unsigned i = 0; i < N_PH; i++) {
    if(i == 2) continue;
    for(uint64_t k = 0; k < k_ph[i].filesz; k++) want[k_ph[i].off + k] = piece(i, k);
  }

  snprintf(src, sizeof(src), "%s/src", dir);
  snprintf(dst, sizeof(dst), "%s/dst", dir);
  mkdir(src, 0755);
  mkdir(dst, 0755);
  uint8_t sh[0x20] = { 0x4F, 0x15, 0x3D, 0x1D };
  snprintf(p, sizeof(p), "%s/eboot.bin", src);
  FILE *f = fopen(p, "wb");
  fwrite(sh, 1, sizeof(sh), f);
  fwrite(eh, 1, sizeof(eh), f);
  fwrite(k_ph, 1, sizeof(k_ph), f);
  for(int i = 0; i < 5000; i++) fputc(0xEE, f);
  for(uint64_t k = 0; k < k_ph[5].filesz; k++) fputc(piece(5, k), f);      /* the version segment ends the SELF */
  fclose(f);

  dj_self_res_t res;
  memset(&res, 0, sizeof(res));
  CHECK(ps5tm_dump_self_run(src, dst, ".part", 1, 0, NULL, NULL, NULL, &res) == 0);
  CHECK(res.decrypted == 1 && res.fself == 1 && res.failed == 0 && !res.critical);

  size_t n = 0;
  snprintf(p, sizeof(p), "%s/decrypted/eboot.bin", dst);
  uint8_t *b = slurp(p, &n);
  CHECK(b && n == ELF_SIZE);
  CHECK(b && n == ELF_SIZE && memcmp(b, want, ELF_SIZE) == 0);
  free(b);

  /* the FSELF: header, entries, ELF headers, metadata; then only the pieces of the block entries and the version segment may be other than zero */
  snprintf(p, sizeof(p), "%s/eboot.bin", dst);
  b = slurp(p, &n);
  CHECK(b && n > 0x100);
  if(b && n > 0x100) {
    const unsigned ne = (unsigned)rd(b + 0x18, 2);
    const size_t front = rd(b + 0xC, 2) + rd(b + 0xE, 2);
    uint8_t *ok = calloc(1, n);
    memset(ok, 1, front < n ? front : n);
    const size_t heads = 0x20 + (size_t)ne * 0x20 + 64 + sizeof(k_ph);
    for(size_t i = heads; i < ((heads + 15) & ~(size_t)15); i++) ok[i] = 0;  /* the alignment behind the program headers */
    size_t end = front;
    unsigned digests = 0;
    for(unsigned i = 0; i < ne; i++) {
      const uint8_t *e = b + 0x20 + (size_t)i * 0x20;
      const uint64_t props = rd(e, 8), off = rd(e + 8, 8), len = rd(e + 16, 8);
      if(!(props & (1u << 11))) { digests++; continue; }
      const unsigned seg = (unsigned)(props >> 20) & 0xFFFF;
      CHECK(seg < N_PH && off + len <= n && len == k_ph[seg].filesz && memcmp(b + off, want + k_ph[seg].off, len) == 0);
      memset(ok + off, 1, len);
      end = off + len;
    }
    CHECK(ne == 8 && digests == 4);
    CHECK(n == end + k_ph[5].filesz && memcmp(b + end, want + k_ph[5].off, k_ph[5].filesz) == 0);
    memset(ok + end, 1, n - end);
    size_t left = 0;
    for(size_t i = 0; i < n; i++) if(!ok[i] && b[i]) left++;
    CHECK(left == 0);
    free(ok);
  }
  free(b);
  printf("dumpself: %d Prüfungen, %d Fehler\n", checks, fails);
  return fails != 0;
}
