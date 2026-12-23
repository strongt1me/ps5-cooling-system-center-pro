/* Host test (22.12.2026): src/cvops.h - the table of package ops, which folder gets what laid over it for its image, and what FAT32 means for a result. */
#include <stdio.h>
#include <string.h>

#include "cvops.h"

static int g_bad, g_good;
#define CHECK(c, what) do { if(c) g_good++; else { g_bad++; printf("FAIL %s (line %d)\n", what, __LINE__); } } while(0)

int
main(void) {
  static const struct { const char *op, *level; int ps4, stored; } want[] = {
    { "fpkg", "fast", 0, 0 },   { "fpkg-bal", "balanced", 0, 0 },   { "fpkg-min", "smallest", 0, 0 },   { "fpkg-raw", "stored", 0, 1 },
    { "ps4pkg", "fast", 1, 0 }, { "ps4pkg-bal", "balanced", 1, 0 }, { "ps4pkg-min", "smallest", 1, 0 }, { "ps4pkg-raw", "stored", 1, 1 },
  };
  CHECK(CVOPS_N == 8, "eight package ops");
  for(int i = 0; i < 8; i++) {
    const char *op = want[i].op;
    CHECK(cvops_is_fpkg(op), op);
    CHECK(cvops_is_ps4pkg(op) == want[i].ps4, op);
    CHECK(!strcmp(cvops_level(op), want[i].level), op);
    CHECK(cvops_stored(op) == want[i].stored, op);
    CHECK(strlen(op) < 12, "an op fits char op[12] (api.c, convqueue.c, gameconvert.c)");
  }
  static const char *no[] = { "ps4pkg-", "ps4pkg-fast", "PS4PKG", "", "fpkg-", "exfat", "ffpkg", "ffpfsc", "pkg" };
  for(unsigned i = 0; i < sizeof(no) / sizeof(no[0]); i++) CHECK(!cvops_is_fpkg(no[i]) && !cvops_is_ps4pkg(no[i]) && !cvops_stored(no[i]), "no package op");
  CHECK(!cvops_is_fpkg(NULL) && !cvops_is_ps4pkg(NULL), "no op at all");

  /* what is laid over a folder: (PS4 folder without a param.json, a folder, it has a param.sfo, op, title id) */
  CHECK(cvops_overlay(1, 1, 1, "exfat", 0, "CUSA12345") == CVOPS_OVERLAY_PS4, "a PS4 folder becomes an image: param.json, npbind.dat, param.sfo");
  CHECK(cvops_overlay(1, 1, 1, "ffpkg", 0, "CUSA12345") == CVOPS_OVERLAY_PS4, "... as an .ffpkg too");
  CHECK(cvops_overlay(1, 1, 1, "ps4pkg", 0, "CUSA12345") == CVOPS_OVERLAY_NONE, "a PS4 package is written from the folder as it is");
  CHECK(cvops_overlay(1, 1, 1, "ps4pkg-raw", 0, "CUSA12345") == CVOPS_OVERLAY_NONE, "... at every level");
  CHECK(cvops_overlay(0, 1, 1, "exfat", 0, "CUSA12345") == CVOPS_OVERLAY_SFO, "a PS4 title with a param.json of its own: only the param.sfo");
  CHECK(cvops_overlay(0, 1, 1, "ffpkg", 0, "CUSA12345") == CVOPS_OVERLAY_SFO && cvops_overlay(0, 1, 1, "ffpfsc", 0, "CUSA12345") == CVOPS_OVERLAY_SFO, "... in every image format");
  CHECK(cvops_overlay(0, 1, 1, "ps4pkg-min", 0, "CUSA12345") == CVOPS_OVERLAY_NONE, "... and none for its PS4 package");
  CHECK(cvops_overlay(0, 1, 0, "exfat", 0, "CUSA12345") == CVOPS_OVERLAY_NONE, "no param.sfo: nothing to lay over");
  CHECK(cvops_overlay(0, 0, 1, "exfat", 0, "CUSA12345") == CVOPS_OVERLAY_NONE, "an image as the source: nothing is laid over a file");
  CHECK(cvops_overlay(0, 1, 1, "exfat", 0, "PCAS12345") == CVOPS_OVERLAY_SFO, "a PS4 title need not be CUSA");
  CHECK(cvops_overlay(0, 1, 1, "exfat", 0, "PPSA12345") == CVOPS_OVERLAY_NONE, "a PS5 game's stray param.sfo is not read by the console and not touched");
  CHECK(cvops_overlay(0, 1, 1, "fpkg", 0, "PPSA12345") == CVOPS_OVERLAY_NONE && cvops_overlay(0, 1, 1, "fpkg-raw", 0, "CUSA12345") == CVOPS_OVERLAY_NONE, "no overlay for a package");
  CHECK(cvops_overlay(0, 1, 1, "exfat", 0, NULL) == CVOPS_OVERLAY_NONE, "no title id: nothing");
  /* an image with packs is written by Dump Forge from the folder as it is: the param.sfo is only looked at (second round, 22.12.2026) */
  CHECK(cvops_overlay(0, 1, 1, "exfat", 1, "PCAS12345") == CVOPS_OVERLAY_SFO_CHECK && cvops_overlay(0, 1, 1, "ffpkg", 1, "PLJM12345") == CVOPS_OVERLAY_SFO_CHECK,
        "with packs nothing can be laid over: the param.sfo is checked instead");
  CHECK(cvops_overlay(0, 1, 1, "exfat", 1, "PPSA12345") == CVOPS_OVERLAY_NONE, "... a PS5 game with packs: nothing, as without");
  CHECK(cvops_overlay(0, 1, 0, "exfat", 1, "PCAS12345") == CVOPS_OVERLAY_NONE, "... no param.sfo: nothing to check");
  CHECK(cvops_overlay(1, 1, 1, "exfat", 1, "CUSA12345") == CVOPS_OVERLAY_PS4, "(a PS4 folder is refused with packs before this is asked; the answer stays the PS4 one)");
  CHECK(cvops_overlay(0, 1, 1, "ps4pkg", 1, "CUSA12345") == CVOPS_OVERLAY_NONE && cvops_overlay(0, 1, 1, "fpkg", 1, "PCAS12345") == CVOPS_OVERLAY_NONE, "... and a package never has one");

  /* FAT32 and a result that would be over 4 GiB: (op, packing) */
  static const char *p4[] = { "ps4pkg", "ps4pkg-bal", "ps4pkg-min", "ps4pkg-raw" };
  for(int i = 0; i < 4; i++) CHECK(cvops_fat32(p4[i], 0) == CVOPS_FAT_ERROR, "a PS4 package is laid out in full size first: an error at every level");
  CHECK(cvops_fat32("fpkg", 0) == CVOPS_FAT_WARN && cvops_fat32("fpkg-bal", 0) == CVOPS_FAT_WARN && cvops_fat32("fpkg-min", 0) == CVOPS_FAT_WARN, "a compressed FPKG gets smaller: a warning");
  CHECK(cvops_fat32("fpkg-raw", 0) == CVOPS_FAT_ERROR, "a stored FPKG: an error");
  CHECK(cvops_fat32("exfat", 1) == CVOPS_FAT_WARN && cvops_fat32("ffpkg", 1) == CVOPS_FAT_WARN, "an image with packs gets smaller: a warning");
  CHECK(cvops_fat32("exfat", 0) == CVOPS_FAT_ERROR && cvops_fat32("ffpkg", 0) == CVOPS_FAT_ERROR && cvops_fat32("ffpfsc", 0) == CVOPS_FAT_ERROR, "an image as large as the game: an error");

  printf("cvops: %d ok, %d failed\n", g_good, g_bad);
  return g_bad ? 1 : 0;
}
