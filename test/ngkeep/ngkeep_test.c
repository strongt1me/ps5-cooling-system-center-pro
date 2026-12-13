/* Host test of src/ngkeep.h: when "Original danach" may run after the newest AMPR EMU NG failed to go into the image (13.12.2026). */
#include <stdio.h>
#include <string.h>

#include "ngkeep.h"

static int g_fail, g_n;
#define CHECK(c) do { g_n++; if(!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); g_fail++; } } while(0)

#define OLD "aaaa"
#define NEW "bbbb"
#define BAD "cccc"

int
main(void) {
  /* success: the original goes as asked */
  CHECK(ps5tm_ng_keep_orig(0, PS5TM_NGPUT_TAKEN, 0, 1, NEW, OLD, NEW) == 0);
  /* refused at the start: nothing was written, the image is Dump Forge's whole one */
  CHECK(ps5tm_ng_keep_orig(-1, PS5TM_NGPUT_REFUSED, 0, 1, OLD, OLD, NEW) == 0);
  CHECK(ps5tm_ng_keep_orig(-1, PS5TM_NGPUT_REFUSED, 0, 0, "", OLD, NEW) == 0);
  /* taken, failed, rolled back: the old file is whole in the image */
  CHECK(ps5tm_ng_keep_orig(-1, PS5TM_NGPUT_TAKEN, 0, 1, OLD, OLD, NEW) == 0);
  /* taken, reported failed, but the new file is whole (e.g. the answer was lost after the write) */
  CHECK(ps5tm_ng_keep_orig(-1, PS5TM_NGPUT_TAKEN, 0, 1, NEW, OLD, NEW) == 0);
  /* taken, failed, the image holds neither file: half written */
  CHECK(ps5tm_ng_keep_orig(-1, PS5TM_NGPUT_TAKEN, 0, 1, BAD, OLD, NEW) == 1);
  /* taken, failed, the image cannot be read */
  CHECK(ps5tm_ng_keep_orig(-1, PS5TM_NGPUT_TAKEN, 0, 0, "", OLD, NEW) == 1);
  CHECK(ps5tm_ng_keep_orig(-1, PS5TM_NGPUT_TAKEN, 0, 1, "", OLD, NEW) == 1);
  CHECK(ps5tm_ng_keep_orig(-1, PS5TM_NGPUT_TAKEN, 0, 1, NULL, OLD, NEW) == 1);
  /* lost / 15-min limit: may still be written to, even if it reads whole now */
  CHECK(ps5tm_ng_keep_orig(-1, PS5TM_NGPUT_TAKEN, 1, 1, OLD, OLD, NEW) == 1);
  CHECK(ps5tm_ng_keep_orig(-1, PS5TM_NGPUT_TAKEN, 1, 1, NEW, OLD, NEW) == 1);
  /* no answer to the start: the edit may run all the same */
  CHECK(ps5tm_ng_keep_orig(-1, PS5TM_NGPUT_NOANSWER, 1, 1, OLD, OLD, NEW) == 1);
  CHECK(ps5tm_ng_keep_orig(-1, PS5TM_NGPUT_NOANSWER, 0, 1, OLD, OLD, NEW) == 0);
  CHECK(ps5tm_ng_keep_orig(-1, PS5TM_NGPUT_NOANSWER, 0, 1, BAD, OLD, NEW) == 1);
  /* an empty old checksum never counts as a match */
  CHECK(ps5tm_ng_keep_orig(-1, PS5TM_NGPUT_TAKEN, 0, 1, BAD, "", NEW) == 1);
  CHECK(ps5tm_ng_keep_orig(-1, PS5TM_NGPUT_TAKEN, 0, 1, "", "", "") == 1);
  /* any other start answer counts as refused */
  CHECK(ps5tm_ng_keep_orig(-1, -5, 0, 1, BAD, OLD, NEW) == 0);

  printf("%d Prüfungen, %d Fehler\n", g_n, g_fail);
  return g_fail ? 1 : 0;
}
