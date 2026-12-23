/* Host test of src/archive.c: "list" and "sum" of an archive (its parts as further arguments), and "fuzz": the archive with bytes changed,
   cut and doubled at random must end in an answer, never in a crash (AddressSanitizer watches). Driven by run.py. */
#include "archive.h"
#include "third_party/libdeflate/libdeflate.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint8_t *p; uint64_t n; } mem_t;
static int g_broken;                                   /* "broken": only the first 4 KiB can be read, as from a stick that dropped off */
static int
mem_read(void *ctx, void *buf, size_t n, uint64_t off) {
  mem_t *m = ctx;
  if(off > m->n || n > m->n - off) abort();            /* the reader must never ask beyond the size it was told */
  if(g_broken && off + n > 4096) return -1;
  memcpy(buf, m->p + off, n);
  return 0;
}

typedef struct { arc_t *a; uint32_t crc; uint64_t n, total, budget; int quiet, only, open; } out_t;
static int b(void *c, uint32_t i) { out_t *o = c; o->crc = 0; o->n = 0; const int w = arc_entry(o->a, i)->type == 'f' && (o->only < 0 || (int)i == o->only); if(w) o->open++; return w; }
static int d(void *c, const uint8_t *p, size_t n) { out_t *o = c; o->crc = libdeflate_crc32(o->crc, p, n); o->n += n; o->total += n; return o->total > o->budget; }
static int e(void *c, uint32_t i, int good) { out_t *o = c; o->open--; if(!o->quiet) printf("%s %08x %llu %s\n", good ? "ok" : "bad", o->crc, (unsigned long long)o->n, arc_entry(o->a, i)->name); return 0; }
static int t(void *c) { (void)c; return 0; }

static uint32_t rnd(uint32_t *s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return *s; }

int
main(int argc, char **argv) {
  if(argc < 3) return 2;
  const int fuzz = !strcmp(argv[1], "fuzz"), first = fuzz ? 3 : 2;
  mem_t m = { NULL, 0 };
  uint64_t start[64];
  unsigned parts = 0;
  for(int i = first; i < argc && parts < 64; i++) {
    FILE *f = fopen(argv[i], "rb");
    if(!f) return 2;
    fseek(f, 0, SEEK_END);
    const size_t n = (size_t)ftell(f);
    rewind(f);
    m.p = realloc(m.p, m.n + n + 1);
    start[parts++] = m.n;
    if(fread(m.p + m.n, 1, n, f) != n) return 2;
    m.n += n;
    fclose(f);
  }
  char err[400] = "";
  if(fuzz) {
    uint32_t s = 2463534242u;
    unsigned opened = 0, good = 0;
    const int rounds = atoi(argv[2]);
    uint8_t *orig = malloc(m.n);
    memcpy(orig, m.p, m.n);
    const uint64_t n0 = m.n;
    for(int k = 0; k < rounds; k++) {
      uint8_t *p = malloc(n0);                         /* its exact size: a read behind it is seen */
      memcpy(p, orig, n0);
      mem_t x = { p, n0 };
      const unsigned hits = 1 + rnd(&s) % 6;
      for(unsigned h = 0; h < hits; h++) {
        const int where = rnd(&s) % 3;                 /* the head, the tail (the lists are there), anywhere */
        const uint64_t span = n0 < 400 ? n0 : 400;
        const uint64_t q = where == 0 ? rnd(&s) % span : where == 1 ? n0 - 1 - rnd(&s) % span : rnd(&s) % n0;
        p[q] = (rnd(&s) & 3) ? (uint8_t)rnd(&s) : (rnd(&s) & 1) ? 0xFF : 0;
      }
      if(rnd(&s) % 8 == 0) x.n = 1 + rnd(&s) % n0;
      arc_io_t io = { mem_read, &x, x.n, start, parts };
      arc_t *a = NULL;
      if(arc_open(&io, &a, err, sizeof err) == 0) {
        opened++;
        out_t o = { a, 0, 0, 0, 8u << 20, 1, -1, 0 };
        arc_sink_t k2 = { b, d, e, t, &o };
        if(arc_extract(a, &k2, err, sizeof err) == 0) good++;
        if(o.open) { printf("begin without end\n"); return 1; }
        arc_close(a);
      }
      /* opened or not: every piece of the list's memory is given back, else the budget for all lists would run out one day */
      if(arc_test_head_used()) { printf("list memory not given back: %llu\n", (unsigned long long)arc_test_head_used()); return 1; }
      free(p);
    }
    printf("rounds %d opened %u whole %u\n", rounds, opened, good);
    free(orig);
    free(m.p);
    return 0;
  }
  arc_io_t io = { mem_read, &m, m.n, start, parts };
  arc_t *a = NULL;
  g_broken = !strcmp(argv[1], "broken");
  int rc = arc_open(&io, &a, err, sizeof err);
  if(rc) { printf("open %d %s\n", rc, err); free(m.p); return 0; }
  const arc_info_t *in = arc_info(a);
  printf("info %s files %u folders %u others %u bytes %llu largest %llu why %s\n", in->format, in->files, in->folders, in->others,
         (unsigned long long)in->bytes, (unsigned long long)in->largest, in->why);
  if(!strcmp(argv[1], "list")) {
    for(uint32_t i = 0; i < arc_count(a); i++) { const arc_entry_t *x = arc_entry(a, i); printf("%c%s%s %llu %s\n", x->type, x->twin ? "2" : "", x->twin & ARC_TWIN_DIR ? "d" : "", (unsigned long long)x->size, x->name); }
  } else {
    out_t o = { a, 0, 0, 0, ~0ull, 0, !strcmp(argv[1], "last") ? (int)arc_count(a) - 1 : -1, 0 };
    arc_sink_t k = { b, d, e, t, &o };
    rc = arc_extract(a, &k, err, sizeof err);
    printf("extract %d %s\n", rc, rc < 0 ? err : "");
  }
  arc_close(a);
  free(m.p);
  if(arc_test_head_used()) { printf("list memory not given back: %llu\n", (unsigned long long)arc_test_head_used()); return 1; }
  return 0;
}
