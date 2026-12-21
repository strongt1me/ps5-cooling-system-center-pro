/* PS5 Cooling & System Center - Pro: the decoders behind archive.c (21.12.2026).
 *
 * A chain of streams: each one hands out unpacked bytes on demand and takes its input from the one below it, so an archive of any size goes
 * through buffers of a fixed size (plus the dictionary its packer chose). The decoders are the public-domain ones of 7-Zip
 * (src/third_party/lzma), miniz's tinfl for Deflate and an own small one for Deflate64 (Windows' Explorer packs files over 2 GB with it). */
#ifndef PS5TM_ARCSTREAM_H
#define PS5TM_ARCSTREAM_H

#include <stddef.h>
#include <stdint.h>

enum { AS_OK = 0, AS_IO = -1, AS_DATA = -2, AS_MEM = -3, AS_BIG = -4 };   /* AS_BIG: the packer's dictionary is larger than AS_DICT_MAX */
#define AS_DICT_MAX (512u << 20)

typedef struct as_rd as_rd_t;
struct as_rd {
  /* up to *n bytes into buf; *n says how many. Fewer than asked only when the stream ends. AS_OK or an error. */
  int  (*read)(as_rd_t *r, uint8_t *buf, size_t *n);
  void (*free)(as_rd_t *r);
};

/* bytes of the archive at an offset: 0, or -1 */
typedef int (*as_pread_t)(void *ctx, void *buf, size_t n, uint64_t off);

void as_free(as_rd_t *r);                          /* NULL is allowed */

/* Every one below takes over its input (also when it fails: *err says why, NULL is returned). size: the bytes it unpacks to. */
as_rd_t *as_range(as_pread_t fn, void *ctx, uint64_t off, uint64_t size, int *err);
as_rd_t *as_lzma(as_rd_t *in, const uint8_t *props, size_t pn, uint64_t size, int *err);
as_rd_t *as_lzma2(as_rd_t *in, uint8_t prop, uint64_t size, int *err);
as_rd_t *as_ppmd7(as_rd_t *in, const uint8_t *props, size_t pn, uint64_t size, int *err);
as_rd_t *as_inflate(as_rd_t *in, uint64_t size, int *err);
as_rd_t *as_inflate64(as_rd_t *in, uint64_t size, int *err);
as_rd_t *as_bcj2(as_rd_t *in[4], uint64_t size, int *err);
/* 7-Zip's branch filters and Delta by their method number; AS_DATA for one that is none of them (as_is_filter tells) */
int      as_is_filter(uint32_t method);
as_rd_t *as_filter(as_rd_t *in, uint32_t method, const uint8_t *props, size_t pn, int *err);

#endif
