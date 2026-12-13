/* PS5 Cooling & System Center - Pro: may "Original danach" run after the newest AMPR EMU NG failed to go into the image? (ngkeep.h, 13.12.2026)
 *
 * Finding (review 13.12.2026): when the edit that sets the newest AMPR EMU NG into a converted image failed after Dump Forge had taken it, the
 * conversion still counted as done and "Original danach" could delete or move the original - even when the edit had ended without an answer and
 * the image was left half written or half rolled back. The decision is here as a plain function, so that a host test can try every case
 * (test/ngkeep); gameconvert.c (cv_ng_upgrade) supplies the real values. */
#ifndef PS5TM_NGKEEP_H
#define PS5TM_NGKEEP_H

#include <string.h>

/* Answers of ps5tm_dumpforge_job_start_put: the edit was taken, refused before anything was written, or sent without an answer. */
#define PS5TM_NGPUT_TAKEN     0
#define PS5TM_NGPUT_REFUSED  (-1)
#define PS5TM_NGPUT_NOANSWER (-2)

/* 1: the original must stay. rc is the result of the whole step (0 = the new NG is in the image and read back), put the answer to the start,
   force 1 when the edit ended without an answer (none to the start, Dump Forge lost, 15-min limit: it may still write), readable 1 when the
   image could be read after the step, sha_now the SHA-256 of its NG then, sha_have / sha_want those of the old and the new file. Only an image
   that now holds the old or the new file whole counts as intact. */
static inline int
ps5tm_ng_keep_orig(int rc, int put, int force, int readable, const char *sha_now, const char *sha_have, const char *sha_want) {
  if(rc == 0) return 0;                                            /* in and read back */
  if(put != PS5TM_NGPUT_TAKEN && put != PS5TM_NGPUT_NOANSWER) return 0;   /* refused: the image was never touched */
  if(force) return 1;                                              /* may still be written to */
  if(!readable || !sha_now || !sha_now[0]) return 1;               /* nothing to show it is whole */
  return !((sha_have && sha_have[0] && !strcmp(sha_now, sha_have)) || (sha_want && sha_want[0] && !strcmp(sha_now, sha_want)));
}

#endif
