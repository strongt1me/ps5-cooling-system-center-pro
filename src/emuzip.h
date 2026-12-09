/* PS5 Cooling & System Center - Pro: unpacking an emulator's archive (emuzip.h, 09.12.2026).
 *
 * The archives of the catalog are ZIP files (some use ZIP64, they are up to 1.5 GB) with a PS5 app folder in them: eboot.bin and
 * sce_sys/param.json, at the top or up to three folders down. The rules are those of the ProsperoStore (src/install/archive.cpp,
 * GPL-3.0-or-later): no links, no "..", no absolute paths, no name twice, only stored or deflated entries, nothing encrypted; the title id in
 * param.json is the one asked for; everything is written 0777 into an empty folder. The archive is read in pieces (miniz's tinfl for deflate,
 * libdeflate for the CRC), so the memory does not grow with the file. Plain POSIX, so that a host test can try it (test/emuzip). */
#ifndef PS5TM_EMUZIP_H
#define PS5TM_EMUZIP_H

#include <stddef.h>
#include <stdint.h>

typedef struct emuzip emuzip_t;

/* Reads the central directory and checks every entry. 0, else -1 with a sentence in err. */
int  emuzip_open(const char *path, emuzip_t **out, char *err, size_t en);
void emuzip_close(emuzip_t *z);

/* Finds the app folder in the archive (eboot.bin + sce_sys/param.json), checks that param.json names title_id and takes its contentVersion
   into content_version (at least 16 bytes, "" when it has none). *total gets the bytes of all files in that folder, *files their number.
   0, else -1 with the reason. */
int  emuzip_find_app(emuzip_t *z, const char *title_id, char *content_version, size_t cvn, uint64_t *total, uint32_t *files, char *err, size_t en);

/* Called while unpacking with the bytes written so far; non-zero stops. */
typedef int (*emuzip_tick_t)(void *ctx, uint64_t done);

/* Writes the app folder found by emuzip_find_app into dest (an existing, empty folder). 0, 1 when tick stopped it, else -1 with the reason. */
int  emuzip_extract(emuzip_t *z, const char *dest, emuzip_tick_t tick, void *ctx, char *err, size_t en);

#endif
