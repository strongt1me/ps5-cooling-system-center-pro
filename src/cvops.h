/* The ops of a conversion that Dump Forge writes as a package, and three small decisions that hang on them (22.12.2026). Pure functions, so that they can be
 * tested on the PC (test/cvops): the names stand four times in the project (here, tvapp/src/ps5cc/plans.hpp, web/app.js, tools/konsolentest.py), and a row
 * swapped here would make "Unkomprimiert", which is there for the console that does not start a compressed package, a compressed one. */
#ifndef PS5TM_CVOPS_H
#define PS5TM_CVOPS_H

#include <string.h>

/* The format "FPKG (Debug-.pkg)" of a PS5 game: Kraken level fast, balanced, smallest, stored. The PS4 package of a PS4 game ("ps4pkg", 14.12.2026) has the
   same four since Dump Forge 0.7.1 (zlib 1, 6, 9, stored); "ps4pkg" was the stored one before. The level goes to Dump Forge as "kraken_level". */
static const struct { const char *op, *level; int ps4; } k_cvops[] = {
  { "fpkg", "fast", 0 },   { "fpkg-bal", "balanced", 0 },   { "fpkg-min", "smallest", 0 },   { "fpkg-raw", "stored", 0 },
  { "ps4pkg", "fast", 1 }, { "ps4pkg-bal", "balanced", 1 }, { "ps4pkg-min", "smallest", 1 }, { "ps4pkg-raw", "stored", 1 },
};
#define CVOPS_N ((int)(sizeof(k_cvops) / sizeof(k_cvops[0])))

static inline int
cvops_index(const char *op) {
  for(int i = 0; op && i < CVOPS_N; i++)
    if(!strcmp(op, k_cvops[i].op)) return i;
  return -1;
}

static inline int cvops_is_fpkg(const char *op)   { return cvops_index(op) >= 0; }                      /* a package of either kind */
static inline int cvops_is_ps4pkg(const char *op) { const int i = cvops_index(op); return i >= 0 && k_cvops[i].ps4; }
static inline const char *cvops_level(const char *op) { const int i = cvops_index(op); return i >= 0 ? k_cvops[i].level : "fast"; }
static inline int cvops_stored(const char *op)    { return !strcmp(cvops_level(op), "stored"); }        /* nothing in it is compressed */

/* What is laid over a game folder for its image (dump_image.c). A PS4 folder (param.sfo and eboot.bin, no param.json) gets a param.json built from its
   param.sfo, a repaired npbind.dat and a blanked param.sfo. A folder of another title that is no PS5 one and has a param.json beside its param.sfo (some
   dumpers lay one in, a folder written by Dump Forge always has one) gets only the blanked param.sfo. A package is written by Dump Forge from the folder
   as it is (0.7.1 blanks the field itself), and a PS5 title's param.sfo is not read by the console.
   An image with packs is written by Dump Forge from the folder too, so nothing the app lays over it would reach the image: CVOPS_OVERLAY_SFO_CHECK says
   that the param.sfo is only looked at, and a field that would have to be blanked is a reason against the start (review 22.12.2026, second round: the
   overlay was written, the log said "blanked in the image", and the image had the folder's file). */
enum { CVOPS_OVERLAY_NONE = 0, CVOPS_OVERLAY_PS4, CVOPS_OVERLAY_SFO, CVOPS_OVERLAY_SFO_CHECK };

static inline int
cvops_overlay(int ps4_folder, int folder, int has_sfo, const char *op, int packing, const char *title_id) {
  if(cvops_is_ps4pkg(op)) return CVOPS_OVERLAY_NONE;
  if(ps4_folder) return CVOPS_OVERLAY_PS4;
  if(folder && has_sfo && !cvops_is_fpkg(op) && title_id && strncmp(title_id, "PPSA", 4)) return packing ? CVOPS_OVERLAY_SFO_CHECK : CVOPS_OVERLAY_SFO;
  return CVOPS_OVERLAY_NONE;
}

/* A result that would be over 4 GiB when nothing in it is compressed, and a target formatted with FAT32. A compressed FPKG and an image with packs get
   smaller, by how much only Dump Forge knows: a warning. A PS4 package is laid out in the game's full size first and cut afterwards (ps4_pkg_write.rs), also
   a compressed one: an error, as for everything that is stored. */
enum { CVOPS_FAT_WARN = 1, CVOPS_FAT_ERROR = 2 };

static inline int
cvops_fat32(const char *op, int packing) {
  if(cvops_is_ps4pkg(op)) return CVOPS_FAT_ERROR;
  if(cvops_is_fpkg(op)) return cvops_stored(op) ? CVOPS_FAT_ERROR : CVOPS_FAT_WARN;
  return packing ? CVOPS_FAT_WARN : CVOPS_FAT_ERROR;
}

/* The sentence of a Dump Forge that runs and does not answer (its beginning). The start of a conversion refuses with it, and a job ends with it only where
   nothing has been sent to Dump Forge yet (gameconvert.c, dumpforge.c) - so both can be tried again without a second job on the same target. */
#define CVOPS_DF_SILENT "Dump Forge antwortet gerade nicht"

/* The queue's rule for it (convqueue.c): nobody sits there to try again, so the entry is tried again every 30 s, ten times at most - why: the refusal of
   the start or the error of the job, tries: how often this entry was tried again already. 1: once more. */
static inline int
cvops_df_silent_again(const char *why, int tries) {
  return why && strstr(why, CVOPS_DF_SILENT) != NULL && tries >= 0 && tries < 10;
}

/* A PS4 package from a source that is no game (gameconvert.c reads the reason out of its param.sfo): the start refuses it with that reason, as the check
   before it does, instead of loading Dump Forge only to hear the same (28.12.2026). One reason can be lifted, "an update", by the person's word that this
   is the whole game with its update installed (Dump Forge 0.7.3). why: the reason ("" or NULL for a game, and when nothing could be read: Dump Forge then
   decides), update: it is the one of an update, whole: the word was given. 1: refuse. */
static inline int
cvops_ps4pkg_refused(const char *why, int update, int whole) {
  return why && why[0] && !(update && whole);
}

#endif
