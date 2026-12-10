/* PS5 Cooling & System Center - Pro: which AMPR EMU NG Kraken Mount gets from the app. The decisions are here, without any I/O, so a host test can try
 * them (test/krakenampr).
 *
 * Kraken Mount copies /data/krakenmount/ampr/libSceAmpr.sprx into every game's fakelib. It puts the build it brings there itself and records it in
 * /data/krakenmount/ampr.bundled as "<version> <length> <CRC-32, 8 hex digits>" (v0.4.0: "<length> <CRC-32>"). A file that this record does not name
 * was put there by hand and is never replaced (src/main.rs of v0.4.5: installed, install_bundled_ampr, should_update). Before the app starts Kraken
 * Mount it writes its own newest build the same way (wish of the user, 10.12.2026), so Kraken Mount treats it as a copy of its own: it keeps it (newer
 * than the one it brings) and its updater still replaces it with a later release. */
#ifndef PS5TM_KRAKENAMPR_H
#define PS5TM_KRAKENAMPR_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vercmp.h"

#define PS5TM_KRAMPR_KEEP  0     /* a build of the person's own, or one that is not older */
#define PS5TM_KRAMPR_WRITE 1     /* the file and its record */
#define PS5TM_KRAMPR_MARK  2     /* the file is the app's build already: only the record is missing */

/* The record of a file of `len` bytes with `crc`, version "0.5.3" (written "v0.5.3", as Kraken Mount writes it). 0, or -1 when out is too small. */
static inline int
ps5tm_krampr_mark(char *out, size_t n, const char *version, size_t len, uint32_t crc) {
  const int w = snprintf(out, n, "v%s %zu %08x", version, len, (unsigned)crc);
  return w > 0 && (size_t)w < n ? 0 : -1;
}

/* 1 when `mark` names exactly this file; its version goes to ver ("" in the form of v0.4.0, which has none). */
static inline int
ps5tm_krampr_records(const char *mark, size_t len, uint32_t crc, char *ver, size_t vn) {
  char f[4][32];
  const int n = mark ? sscanf(mark, "%31s %31s %31s %31s", f[0], f[1], f[2], f[3]) : 0;
  if(n != 2 && n != 3) return 0;
  char *el, *ec;
  const unsigned long long ml = strtoull(f[n - 2], &el, 10);
  const unsigned long long mc = strtoull(f[n - 1], &ec, 16);
  if(*el || *ec || ml != (unsigned long long)len || mc != (unsigned long long)crc) return 0;
  snprintf(ver, vn, "%s", n == 3 ? f[0] : "");
  return 1;
}

/* exists, len, crc: the file in Kraken Mount's folder; mark: its record (NULL: none); our_*: the newest build of the app. */
static inline int
ps5tm_krampr_decide(int exists, size_t len, uint32_t crc, const char *mark, const char *our_version, size_t our_len, uint32_t our_crc) {
  if(!exists) return PS5TM_KRAMPR_WRITE;
  char ver[32] = "";
  const int recorded = ps5tm_krampr_records(mark, len, crc, ver, sizeof ver);
  if(len == our_len && crc == our_crc) return recorded ? PS5TM_KRAMPR_KEEP : PS5TM_KRAMPR_MARK;
  if(!recorded) return PS5TM_KRAMPR_KEEP;
  return ps5tm_ver_newer(our_version, ver) ? PS5TM_KRAMPR_WRITE : PS5TM_KRAMPR_KEEP;
}

#endif
