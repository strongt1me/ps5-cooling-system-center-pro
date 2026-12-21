/* PS5 Cooling & System Center - Pro: the decoders behind archive.c (arcstream.h, 21.12.2026). */
#include "arcstream.h"

#include <stdlib.h>
#include <string.h>

#include "third_party/lzma/Bcj2.h"
#include "third_party/lzma/Bra.h"
#include "third_party/lzma/Delta.h"
#include "third_party/lzma/Lzma2Dec.h"
#include "third_party/lzma/LzmaDec.h"
#include "third_party/lzma/Ppmd7.h"
#include "third_party/miniz/miniz_tinfl.h"

#define IN_BUF (256u << 10)

static void *sz_alloc(ISzAllocPtr p, size_t n) { (void)p; return n ? malloc(n) : NULL; }
static void  sz_free(ISzAllocPtr p, void *a) { (void)p; free(a); }
static const ISzAlloc g_alloc = { sz_alloc, sz_free };

void as_free(as_rd_t *r) { if(r) r->free(r); }

/* ------------------------------------------------------------------ the archive itself */

typedef struct { as_rd_t r; as_pread_t fn; void *ctx; uint64_t off, left; } range_t;

static int
range_read(as_rd_t *r, uint8_t *buf, size_t *n) {
  range_t *s = (range_t *)r;
  if(*n > s->left) *n = (size_t)s->left;
  if(!*n) return AS_OK;
  if(s->fn(s->ctx, buf, *n, s->off) != 0) { *n = 0; return AS_IO; }
  s->off += *n;
  s->left -= *n;
  return AS_OK;
}

static void plain_free(as_rd_t *r) { free(r); }

as_rd_t *
as_range(as_pread_t fn, void *ctx, uint64_t off, uint64_t size, int *err) {
  range_t *s = calloc(1, sizeof(*s));
  if(!s) { *err = AS_MEM; return NULL; }
  s->r.read = range_read;
  s->r.free = plain_free;
  s->fn = fn;
  s->ctx = ctx;
  s->off = off;
  s->left = size;
  return &s->r;
}

/* ------------------------------------------------------------------ an input with its buffer, shared by the decoders */

typedef struct { as_rd_t *in; uint8_t *buf; size_t cap, pos, len; int eof, err; } src_t;

static int
src_init(src_t *s, as_rd_t *in, size_t cap) {
  s->in = in;
  s->cap = cap;
  s->buf = malloc(cap);
  return s->buf ? 0 : -1;
}

static void src_free(src_t *s) { as_free(s->in); free(s->buf); s->in = NULL; s->buf = NULL; }

/* an empty buffer is filled; 0 with s->pos == s->len: the input has ended */
static int
src_fill(src_t *s) {
  if(s->pos < s->len || s->eof) return s->err;
  size_t n = s->cap;
  s->pos = s->len = 0;
  s->err = s->in->read(s->in, s->buf, &n);
  if(s->err) { s->eof = 1; return s->err; }
  s->len = n;
  if(n < s->cap) s->eof = 1;
  return 0;
}

static int
src_byte(src_t *s) {
  if(s->pos == s->len && (src_fill(s) != 0 || s->pos == s->len)) return -1;
  return s->buf[s->pos++];
}

/* ------------------------------------------------------------------ LZMA and LZMA2 */

typedef struct { as_rd_t r; src_t s; int two; CLzmaDec d1; CLzma2Dec d2; uint64_t left; } lzma_t;

static int
lzma_read(as_rd_t *r, uint8_t *buf, size_t *n) {
  lzma_t *z = (lzma_t *)r;
  size_t want = *n > z->left ? (size_t)z->left : *n, got = 0;
  *n = 0;
  while(got < want) {
    int e = src_fill(&z->s);
    if(e) return e;
    SizeT dl = want - got, sl = z->s.len - z->s.pos;
    ELzmaStatus st;
    SRes rc = z->two ? Lzma2Dec_DecodeToBuf(&z->d2, buf + got, &dl, z->s.buf + z->s.pos, &sl, LZMA_FINISH_ANY, &st)
                     : LzmaDec_DecodeToBuf(&z->d1, buf + got, &dl, z->s.buf + z->s.pos, &sl, LZMA_FINISH_ANY, &st);
    z->s.pos += sl;
    got += dl;
    if(rc != SZ_OK || (!dl && !sl)) return AS_DATA;     /* no step forward: the stream is cut or broken */
  }
  z->left -= got;
  *n = got;
  return AS_OK;
}

static void
lzma_free(as_rd_t *r) {
  lzma_t *z = (lzma_t *)r;
  if(z->two) { Lzma2Dec_Free(&z->d2, &g_alloc); }
  else { LzmaDec_Free(&z->d1, &g_alloc); }
  src_free(&z->s);
  free(z);
}

static as_rd_t *
lzma_new(as_rd_t *in, int two, uint64_t size, int *err) {
  lzma_t *z = calloc(1, sizeof(*z));
  if(!z || src_init(&z->s, in, IN_BUF) != 0) { free(z); as_free(in); *err = AS_MEM; return NULL; }
  z->r.read = lzma_read;
  z->r.free = lzma_free;
  z->two = two;
  z->left = size;
  if(two) { Lzma2Dec_Construct(&z->d2); }
  else { LzmaDec_Construct(&z->d1); }
  return &z->r;
}

/* The dictionary is made no larger than what comes out: nothing in the stream can point further back than its beginning. */
as_rd_t *
as_lzma(as_rd_t *in, const uint8_t *props, size_t pn, uint64_t size, int *err) {
  if(pn != LZMA_PROPS_SIZE) { as_free(in); *err = AS_DATA; return NULL; }
  uint8_t p[LZMA_PROPS_SIZE];
  memcpy(p, props, sizeof p);
  uint32_t dict = p[1] | (uint32_t)p[2] << 8 | (uint32_t)p[3] << 16 | (uint32_t)p[4] << 24;
  if(dict > size) dict = (uint32_t)size;
  if(dict > AS_DICT_MAX) { as_free(in); *err = AS_BIG; return NULL; }
  for(int i = 0; i < 4; i++) p[1 + i] = (uint8_t)(dict >> (8 * i));
  as_rd_t *r = lzma_new(in, 0, size, err);
  if(!r) return NULL;
  lzma_t *z = (lzma_t *)r;
  SRes rc = LzmaDec_Allocate(&z->d1, p, sizeof p, &g_alloc);
  if(rc != SZ_OK) { *err = rc == SZ_ERROR_MEM ? AS_MEM : AS_DATA; as_free(r); return NULL; }
  LzmaDec_Init(&z->d1);
  return r;
}

as_rd_t *
as_lzma2(as_rd_t *in, uint8_t prop, uint64_t size, int *err) {
  if(prop > 40) { as_free(in); *err = AS_DATA; return NULL; }
  uint8_t p = 0;
  while(p < prop && ((uint64_t)(2 | (p & 1)) << (p / 2 + 11)) < size) p++;
  if(p == 40 || ((uint64_t)(2 | (p & 1)) << (p / 2 + 11)) > AS_DICT_MAX) { as_free(in); *err = AS_BIG; return NULL; }
  as_rd_t *r = lzma_new(in, 1, size, err);
  if(!r) return NULL;
  lzma_t *z = (lzma_t *)r;
  SRes rc = Lzma2Dec_Allocate(&z->d2, p, &g_alloc);
  if(rc != SZ_OK) { *err = rc == SZ_ERROR_MEM ? AS_MEM : AS_DATA; as_free(r); return NULL; }
  Lzma2Dec_Init(&z->d2);
  return r;
}

/* ------------------------------------------------------------------ PPMd */

typedef struct { as_rd_t r; src_t s; IByteIn bi; int over; CPpmd7 p; unsigned order; int begun; uint64_t left; } ppmd_t;

static Byte
ppmd_byte(IByteInPtr p) {
  ppmd_t *z = Z7_CONTAINER_FROM_VTBL(p, ppmd_t, bi);
  const int b = src_byte(&z->s);
  if(b < 0) { z->over = 1; return 0; }
  return (Byte)b;
}

static int
ppmd_read(as_rd_t *r, uint8_t *buf, size_t *n) {
  ppmd_t *z = (ppmd_t *)r;
  size_t want = *n > z->left ? (size_t)z->left : *n;
  *n = 0;
  if(want && !z->begun) {
    z->p.rc.dec.Stream = &z->bi;
    if(!Ppmd7z_RangeDec_Init(&z->p.rc.dec) || z->over) return z->s.err ? z->s.err : AS_DATA;
    Ppmd7_Init(&z->p, z->order);
    z->begun = 1;
  }
  for(size_t i = 0; i < want; i++) {
    const int c = Ppmd7z_DecodeSymbol(&z->p);
    if(c < 0 || z->over) return z->s.err ? z->s.err : AS_DATA;
    buf[i] = (uint8_t)c;
  }
  z->left -= want;
  *n = want;
  return AS_OK;
}

static void
ppmd_free(as_rd_t *r) {
  ppmd_t *z = (ppmd_t *)r;
  Ppmd7_Free(&z->p, &g_alloc);
  src_free(&z->s);
  free(z);
}

as_rd_t *
as_ppmd7(as_rd_t *in, const uint8_t *props, size_t pn, uint64_t size, int *err) {
  if(pn != 5) { as_free(in); *err = AS_DATA; return NULL; }
  const uint32_t mem = props[1] | (uint32_t)props[2] << 8 | (uint32_t)props[3] << 16 | (uint32_t)props[4] << 24;
  if(props[0] < PPMD7_MIN_ORDER || props[0] > PPMD7_MAX_ORDER || mem < PPMD7_MIN_MEM_SIZE) { as_free(in); *err = AS_DATA; return NULL; }
  if(mem > AS_DICT_MAX) { as_free(in); *err = AS_BIG; return NULL; }
  ppmd_t *z = calloc(1, sizeof(*z));
  if(!z || src_init(&z->s, in, IN_BUF) != 0) { free(z); as_free(in); *err = AS_MEM; return NULL; }
  z->r.read = ppmd_read;
  z->r.free = ppmd_free;
  z->bi.Read = ppmd_byte;
  z->order = props[0];
  z->left = size;
  Ppmd7_Construct(&z->p);
  if(!Ppmd7_Alloc(&z->p, mem, &g_alloc)) { as_free(&z->r); *err = AS_MEM; return NULL; }
  return &z->r;
}

/* ------------------------------------------------------------------ Deflate (miniz) */

typedef struct { as_rd_t r; src_t s; tinfl_decompressor d; uint8_t *dict; size_t ofs, have; int done; uint64_t left; } defl_t;

static int
defl_read(as_rd_t *r, uint8_t *buf, size_t *n) {
  defl_t *z = (defl_t *)r;
  size_t want = *n > z->left ? (size_t)z->left : *n, got = 0;
  *n = 0;
  while(got < want) {
    if(z->have) {                                       /* unpacked already: from the window behind ofs */
      size_t k = z->have < want - got ? z->have : want - got;
      memcpy(buf + got, z->dict + z->ofs, k);
      got += k;
      z->have -= k;
      z->ofs = (z->ofs + k) & (TINFL_LZ_DICT_SIZE - 1);
      continue;
    }
    if(z->done) return AS_DATA;                         /* ended before the size the archive gives */
    int e = src_fill(&z->s);
    if(e) return e;
    size_t il = z->s.len - z->s.pos, ol = TINFL_LZ_DICT_SIZE - z->ofs;
    const int more = !z->s.eof;
    tinfl_status st = tinfl_decompress(&z->d, z->s.buf + z->s.pos, &il, z->dict, z->dict + z->ofs, &ol, more ? TINFL_FLAG_HAS_MORE_INPUT : 0);
    z->s.pos += il;
    z->have = ol;
    if(st == TINFL_STATUS_DONE) z->done = 1;
    else if(st < TINFL_STATUS_DONE || (!il && !ol && !more)) return AS_DATA;
  }
  z->left -= got;
  *n = got;
  return AS_OK;
}

static void
defl_free(as_rd_t *r) {
  defl_t *z = (defl_t *)r;
  free(z->dict);
  src_free(&z->s);
  free(z);
}

as_rd_t *
as_inflate(as_rd_t *in, uint64_t size, int *err) {
  defl_t *z = calloc(1, sizeof(*z));
  if(!z || src_init(&z->s, in, IN_BUF) != 0) { free(z); as_free(in); *err = AS_MEM; return NULL; }
  z->r.read = defl_read;
  z->r.free = defl_free;
  z->left = size;
  z->dict = malloc(TINFL_LZ_DICT_SIZE);
  if(!z->dict) { as_free(&z->r); *err = AS_MEM; return NULL; }
  tinfl_init(&z->d);
  return &z->r;
}

/* ------------------------------------------------------------------ Deflate64: a window of 64 KB, length code 285 with 16 more bits, distance codes 30 and 31 */

#define H_FAST 10
typedef struct { uint16_t fast[1 << H_FAST]; uint16_t count[16], sym[288]; } huff_t;   /* fast: symbol << 4 | length, 0: longer than H_FAST */

typedef struct {
  as_rd_t r;
  src_t s;
  uint64_t bits;
  unsigned nb, pad;                                     /* bits in hand; pad: how many of them lie beyond the end of the input */
  int last, type;                                       /* type: -1 between blocks, 0 stored, 1 codes */
  uint32_t stored, mlen, mdist;
  uint32_t pos;                                         /* in the window */
  uint64_t total, left;
  huff_t lit, dist;
  uint8_t win[65536];
} d64_t;

static int
d64_need(d64_t *z, unsigned n) {
  while(z->nb < n) {
    int b = src_byte(&z->s);
    if(b < 0) { if(z->s.err) return z->s.err; b = 0; z->pad += 8; }
    z->bits |= (uint64_t)(unsigned)b << z->nb;
    z->nb += 8;
  }
  return 0;
}

static uint32_t
d64_take(d64_t *z, unsigned n) {
  const uint32_t v = (uint32_t)(z->bits & ((1ull << n) - 1));
  z->bits >>= n;
  z->nb -= n;
  return v;
}

static int
huff_make(huff_t *h, const uint8_t *len, unsigned n) {
  uint16_t offs[16], next[16];
  memset(h, 0, sizeof(*h));
  for(unsigned i = 0; i < n; i++) h->count[len[i]]++;
  h->count[0] = 0;
  int left = 1;
  for(unsigned l = 1; l < 16; l++) { left = left * 2 - h->count[l]; if(left < 0) return -1; }   /* more codes than fit */
  offs[1] = 0;
  next[1] = 0;
  for(unsigned l = 1; l < 15; l++) {
    offs[l + 1] = (uint16_t)(offs[l] + h->count[l]);
    next[l + 1] = (uint16_t)((next[l] + h->count[l]) << 1);
  }
  for(unsigned i = 0; i < n; i++) {
    const unsigned l = len[i];
    if(!l) continue;
    h->sym[offs[l]++] = (uint16_t)i;
    unsigned c = next[l]++, rev = 0;
    if(l > H_FAST) continue;
    for(unsigned k = 0; k < l; k++) rev |= ((c >> k) & 1) << (l - 1 - k);
    for(unsigned k = rev; k < (1u << H_FAST); k += 1u << l) h->fast[k] = (uint16_t)(i << 4 | l);
  }
  return 0;
}

/* a symbol, or -1 (15 bits are in hand) */
static int
huff_get(d64_t *z, const huff_t *h) {
  const unsigned f = h->fast[z->bits & ((1u << H_FAST) - 1)];
  if(f) { (void)d64_take(z, f & 15); return (int)(f >> 4); }
  int code = 0, first = 0, index = 0;
  for(unsigned l = 1; l < 16; l++) {
    code |= (int)((z->bits >> (l - 1)) & 1);
    const int cnt = h->count[l];
    if(code - cnt < first) { (void)d64_take(z, l); return h->sym[index + (code - first)]; }
    index += cnt;
    first = (first + cnt) << 1;
    code <<= 1;
  }
  return -1;
}

static int
d64_block(d64_t *z) {
  static const uint8_t order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
  int e = d64_need(z, 3);
  if(e) return e;
  z->last = (int)d64_take(z, 1);
  const unsigned t = d64_take(z, 2);
  uint8_t len[320];
  if(t == 0) {
    (void)d64_take(z, z->nb & 7);
    if((e = d64_need(z, 32)) != 0) return e;
    const uint32_t a = d64_take(z, 16), b = d64_take(z, 16);
    if((a ^ b) != 0xFFFF) return AS_DATA;
    z->stored = a;
    z->type = 0;
    return 0;
  }
  if(t == 3) return AS_DATA;
  if(t == 1) {
    memset(len, 8, 144);
    memset(len + 144, 9, 112);
    memset(len + 256, 7, 24);
    memset(len + 280, 8, 8);
    memset(len + 288, 5, 32);
    if(huff_make(&z->lit, len, 288) != 0 || huff_make(&z->dist, len + 288, 32) != 0) return AS_DATA;
    z->type = 1;
    return 0;
  }
  if((e = d64_need(z, 14)) != 0) return e;
  const unsigned nl = d64_take(z, 5) + 257, nd = d64_take(z, 5) + 1, nc = d64_take(z, 4) + 4;
  if(nl > 286) return AS_DATA;
  memset(len, 0, sizeof len);
  for(unsigned i = 0; i < nc; i++) {
    if((e = d64_need(z, 3)) != 0) return e;
    len[order[i]] = (uint8_t)d64_take(z, 3);
  }
  if(huff_make(&z->lit, len, 19) != 0) return AS_DATA;
  memset(len, 0, sizeof len);
  for(unsigned i = 0; i < nl + nd;) {
    if((e = d64_need(z, 15 + 7)) != 0) return e;
    const int s = huff_get(z, &z->lit);
    if(s < 0 || s > 18) return AS_DATA;
    if(s < 16) { len[i++] = (uint8_t)s; continue; }
    if(s == 16 && !i) return AS_DATA;
    const uint8_t v = s == 16 ? len[i - 1] : 0;
    unsigned rep = s == 16 ? 3 + d64_take(z, 2) : s == 17 ? 3 + d64_take(z, 3) : 11 + d64_take(z, 7);
    if(i + rep > nl + nd) return AS_DATA;
    while(rep--) len[i++] = v;
  }
  if(!len[256]) return AS_DATA;
  uint8_t dl[32];
  memcpy(dl, len + nl, nd);
  if(huff_make(&z->lit, len, nl) != 0 || huff_make(&z->dist, dl, nd) != 0) return AS_DATA;
  z->type = 1;
  return 0;
}

static int
d64_read(as_rd_t *r, uint8_t *buf, size_t *n) {
  static const uint16_t lb[31] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 3 };
  static const uint8_t  lx[31] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 16 };
  d64_t *z = (d64_t *)r;
  size_t want = *n > z->left ? (size_t)z->left : *n, got = 0;
  int e;
  *n = 0;
  while(got < want) {
    if(z->mlen) {                                       /* a match, begun or not */
      while(z->mlen && got < want) {
        const uint8_t c = z->win[(z->pos - z->mdist) & 0xFFFF];
        z->win[z->pos] = c;
        z->pos = (z->pos + 1) & 0xFFFF;
        buf[got++] = c;
        z->mlen--;
        z->total++;
      }
      continue;
    }
    if(z->pad > z->nb) return AS_DATA;                  /* bits were taken that the input does not have */
    if(z->type < 0) {
      if(z->last) return AS_DATA;
      if((e = d64_block(z)) != 0) return e;
      continue;
    }
    if(z->type == 0) {
      if(!z->stored) { z->type = -1; continue; }
      if((e = d64_need(z, 8)) != 0) return e;
      const uint8_t c = (uint8_t)d64_take(z, 8);
      z->win[z->pos] = c;
      z->pos = (z->pos + 1) & 0xFFFF;
      buf[got++] = c;
      z->stored--;
      z->total++;
      continue;
    }
    if((e = d64_need(z, 15 + 16)) != 0) return e;
    const int s = huff_get(z, &z->lit);
    if(s < 0) return AS_DATA;
    if(s < 256) {
      z->win[z->pos] = (uint8_t)s;
      z->pos = (z->pos + 1) & 0xFFFF;
      buf[got++] = (uint8_t)s;
      z->total++;
      continue;
    }
    if(s == 256) { z->type = -1; continue; }
    if(s > 285) return AS_DATA;
    const uint32_t ml = lb[s - 257] + (lx[s - 257] ? d64_take(z, lx[s - 257]) : 0);
    if((e = d64_need(z, 15 + 14)) != 0) return e;
    const int d = huff_get(z, &z->dist);
    if(d < 0 || d > 31) return AS_DATA;
    const unsigned dx = d < 4 ? 0 : (unsigned)d / 2 - 1;
    const uint32_t db = d < 4 ? (uint32_t)d + 1 : ((2u | ((unsigned)d & 1)) << dx) + 1;
    z->mdist = db + (dx ? d64_take(z, dx) : 0);
    if(z->mdist > z->total) return AS_DATA;
    z->mlen = ml;
  }
  if(z->pad > z->nb) return AS_DATA;
  z->left -= got;
  *n = got;
  return AS_OK;
}

static void
d64_free(as_rd_t *r) {
  d64_t *z = (d64_t *)r;
  src_free(&z->s);
  free(z);
}

as_rd_t *
as_inflate64(as_rd_t *in, uint64_t size, int *err) {
  d64_t *z = calloc(1, sizeof(*z));
  if(!z || src_init(&z->s, in, IN_BUF) != 0) { free(z); as_free(in); *err = AS_MEM; return NULL; }
  z->r.read = d64_read;
  z->r.free = d64_free;
  z->left = size;
  z->type = -1;
  return &z->r;
}

/* ------------------------------------------------------------------ BCJ2: four streams into one */

typedef struct { as_rd_t r; as_rd_t *in[4]; uint8_t *buf[4]; int eof[4]; CBcj2Dec d; uint64_t left; } bcj2_t;
#define B2_BUF (64u << 10)

static int
bcj2_read(as_rd_t *r, uint8_t *buf, size_t *n) {
  bcj2_t *z = (bcj2_t *)r;
  size_t want = *n > z->left ? (size_t)z->left : *n;
  *n = 0;
  z->d.dest = buf;
  z->d.destLim = buf + want;
  while(z->d.dest != z->d.destLim) {
    if(Bcj2Dec_Decode(&z->d) != SZ_OK) return AS_DATA;
    if(z->d.dest == z->d.destLim) break;
    const unsigned s = z->d.state;
    if(s >= 4 || z->d.bufs[s] != z->d.lims[s]) return AS_DATA;
    if(z->eof[s]) return AS_DATA;
    size_t k = B2_BUF;
    int e = z->in[s]->read(z->in[s], z->buf[s], &k);
    if(e) return e;
    if(k < B2_BUF) z->eof[s] = 1;
    if(!k || (BCJ2_IS_32BIT_STREAM(s) && (k & 3))) return AS_DATA;
    z->d.bufs[s] = z->buf[s];
    z->d.lims[s] = z->buf[s] + k;
  }
  z->left -= want;
  *n = want;
  return AS_OK;
}

static void
bcj2_free(as_rd_t *r) {
  bcj2_t *z = (bcj2_t *)r;
  for(int i = 0; i < 4; i++) { as_free(z->in[i]); free(z->buf[i]); }
  free(z);
}

as_rd_t *
as_bcj2(as_rd_t *in[4], uint64_t size, int *err) {
  bcj2_t *z = calloc(1, sizeof(*z));
  if(!z) { for(int i = 0; i < 4; i++) as_free(in[i]); *err = AS_MEM; return NULL; }
  z->r.read = bcj2_read;
  z->r.free = bcj2_free;
  z->left = size;
  int bad = 0;
  for(int i = 0; i < 4; i++) {
    z->in[i] = in[i];
    if(!(z->buf[i] = malloc(B2_BUF))) bad = 1;
    z->d.bufs[i] = z->d.lims[i] = z->buf[i];
  }
  if(bad) { as_free(&z->r); *err = AS_MEM; return NULL; }
  Bcj2Dec_Init(&z->d);
  return &z->r;
}

/* ------------------------------------------------------------------ the branch filters and Delta: changed in place, block by block */

#define F_BUF (64u << 10)
typedef struct {
  as_rd_t r;
  as_rd_t *in;
  uint32_t method, pc, x86;
  unsigned delta;
  uint8_t st[DELTA_STATE_SIZE];
  size_t pos, ready, len;                               /* buf: [pos, ready) is done, [ready, len) waits for what follows it */
  int eof;
  uint8_t *buf;
} filt_t;

int
as_is_filter(uint32_t m) {
  return m == 3 || m == 0xa || m == 0xb || m == 0x3030103 || m == 0x3030205 || m == 0x3030401 || m == 0x3030501 || m == 0x3030701 || m == 0x3030805 ||
         m == 4 || m == 5 || m == 6 || m == 7 || m == 8 || m == 9;
}

static uint8_t *
filt_run(filt_t *z, size_t n) {
  uint8_t *b = z->buf;
  switch(z->method) {
    case 3:                     Delta_Decode(z->st, z->delta, b, n); return b + n;
    case 0x3030103: case 4:     return z7_BranchConvSt_X86_Dec(b, n, z->pc, &z->x86);
    case 0x3030205: case 5:     return z7_BranchConv_PPC_Dec(b, n, z->pc);
    case 0x3030401: case 6:     return z7_BranchConv_IA64_Dec(b, n, z->pc);
    case 0x3030501: case 7:     return z7_BranchConv_ARM_Dec(b, n, z->pc);
    case 0x3030701: case 8:     return z7_BranchConv_ARMT_Dec(b, n, z->pc);
    case 0x3030805: case 9:     return z7_BranchConv_SPARC_Dec(b, n, z->pc);
    case 0xa:                   return z7_BranchConv_ARM64_Dec(b, n, z->pc);
    default:                    return z7_BranchConv_RISCV_Dec(b, n, z->pc);
  }
}

static int
filt_read(as_rd_t *r, uint8_t *buf, size_t *n) {
  filt_t *z = (filt_t *)r;
  size_t want = *n, got = 0;
  *n = 0;
  while(got < want) {
    if(z->pos < z->ready) {
      size_t k = z->ready - z->pos < want - got ? z->ready - z->pos : want - got;
      memcpy(buf + got, z->buf + z->pos, k);
      z->pos += k;
      got += k;
      continue;
    }
    const size_t rest = z->len - z->ready;
    if(z->eof && !rest) break;
    memmove(z->buf, z->buf + z->ready, rest);
    z->pos = 0;
    z->len = rest;
    if(!z->eof) {
      size_t k = F_BUF - rest;
      int e = z->in->read(z->in, z->buf + rest, &k);
      if(e) return e;
      if(k < F_BUF - rest) z->eof = 1;
      z->len += k;
    }
    z->ready = z->len ? (size_t)(filt_run(z, z->len) - z->buf) : 0;
    z->pc += (uint32_t)z->ready;
    if(z->eof) z->ready = z->len;                       /* the last bytes hold no whole instruction: they stay as they are */
    else if(!z->ready) return AS_DATA;
  }
  *n = got;
  return AS_OK;
}

static void
filt_free(as_rd_t *r) {
  filt_t *z = (filt_t *)r;
  as_free(z->in);
  free(z->buf);
  free(z);
}

as_rd_t *
as_filter(as_rd_t *in, uint32_t method, const uint8_t *props, size_t pn, int *err) {
  filt_t *z = calloc(1, sizeof(*z));
  if(!z || !(z->buf = malloc(F_BUF))) { free(z); as_free(in); *err = AS_MEM; return NULL; }
  z->r.read = filt_read;
  z->r.free = filt_free;
  z->in = in;
  z->method = method;
  z->x86 = Z7_BRANCH_CONV_ST_X86_STATE_INIT_VAL;
  int ok = as_is_filter(method);
  if(method == 3) {
    ok = pn == 1;
    if(ok) z->delta = (unsigned)props[0] + 1;
    Delta_Init(z->st);
  } else if(pn == 4) z->pc = props[0] | (uint32_t)props[1] << 8 | (uint32_t)props[2] << 16 | (uint32_t)props[3] << 24;
  else if(pn) ok = 0;
  if(!ok) { as_free(&z->r); *err = AS_DATA; return NULL; }
  return &z->r;
}
