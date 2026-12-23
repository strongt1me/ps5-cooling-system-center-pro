/* PS5 Cooling & System Center - Pro: ZIP and 7z archives for the file manager (21.12.2026).
 *
 * Reads the list of an archive and hands out its files one after the other, in pieces: nothing is unpacked into memory as a whole, also not a
 * solid 7z block. The caller reads the archive (one file, or its parts put together) and writes what comes out; this file knows no paths of
 * the console, so a host test can try it alone (test/archive).
 *
 * Names: always relative, with "/", without "." and without characters a USB stick cannot hold (they become "_"). An archive with ".." in a
 * name is refused as a whole. Links and devices are listed as 'o' and never written. */
#ifndef PS5TM_ARCHIVE_H
#define PS5TM_ARCHIVE_H

#include <stddef.h>
#include <stdint.h>

typedef struct arc arc_t;

typedef struct {
  int           (*pread)(void *ctx, void *buf, size_t n, uint64_t off);   /* n bytes of all parts taken as one file: 0, or -1 */
  void           *ctx;
  uint64_t        size;
  const uint64_t *part_start;                         /* where each part begins (parts entries); parts 1 may leave it NULL */
  unsigned        parts;
} arc_io_t;

typedef struct {
  char    *name;                                      /* UTF-8 */
  uint64_t size;
  char     type;                                      /* 'f' file, 'd' folder, 'o' a link or device (left out) */
  uint8_t  twin;                                      /* ARC_TWIN_*; 0 for a name of its own (upper and lower case are the same) */
} arc_entry_t;

typedef struct {
  const char *format;                                 /* "zip" or "7z" */
  uint32_t    files, folders, others;                 /* folders: also those that only appear in the path of a file */
  uint64_t    bytes, largest;                         /* unpacked: all files, and the largest one */
  char        why[200];                               /* why it cannot be unpacked; "" when it can */
} arc_info_t;

#define ARC_TWIN_FILE 1                               /* an earlier file of the archive has this name */
#define ARC_TWIN_DIR  2                               /* a folder of the archive has this name, before or after this file */

#define ARC_SPLIT 1                                   /* arc_open: the last part of a ZIP in parts (.z01 ...): give all of them */
#define ARC_FAULT (-2)                                /* arc_open: not the archive's fault - it could not be read, or there was no memory */

/* 0, ARC_SPLIT, or below 0 with a sentence in err (ARC_FAULT, else -1: this is no archive the app can open). What cannot be unpacked (a password, an unknown method) still opens: its list can be seen.
   io's part_start must stay until arc_close. */
int                arc_open(const arc_io_t *io, arc_t **out, char *err, size_t en);
void               arc_close(arc_t *a);
const arc_info_t  *arc_info(const arc_t *a);
uint32_t           arc_count(const arc_t *a);
const arc_entry_t *arc_entry(const arc_t *a, uint32_t i);

typedef struct {
  int (*begin)(void *ctx, uint32_t i);                /* 1: write it (files only), 0: pass over it, below 0: stop */
  int (*data)(void *ctx, const uint8_t *p, size_t n); /* 0, else stop */
  int (*end)(void *ctx, uint32_t i, int good);        /* after every begin that said 1; good 0: broken or stopped, throw it away. 0, else stop */
  int (*tick)(void *ctx);                             /* while something is only passed over: 0, else stop */
  void *ctx;
} arc_sink_t;

/* Every entry in the archive's order. 0, 1 when the sink stopped it, or -1 with a sentence in err (the archive is broken there). */
int arc_extract(arc_t *a, const arc_sink_t *s, char *err, size_t en);

/* for the host test: the memory the lists of all open 7z archives hold at this moment; 0 when none is open */
uint64_t arc_test_head_used(void);

#endif
