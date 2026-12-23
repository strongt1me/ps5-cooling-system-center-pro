/* SPDX-License-Identifier: GPL-3.0-or-later
 * The PS4 dump as an image for ShadowMountPlus — see dump_image.c. */
#ifndef PS5TM_DUMP_IMAGE_H
#define PS5TM_DUMP_IMAGE_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
  char title_id[12];       /* CUSA12345 */
  char content_id[40];
  char title[128];         /* what the param.sfo calls the game */
  char app_ver[16];
  int  have_patch;
} dimg_info_t;

/* Checks a dump (base folder, optionally the update folder) and reads what the image needs from the param.sfo that will
   be the final one (the update's, else the base's). 0 good; -1 with the reason, in German, in err. Reads two small files. */
int dimg_check(const char *base, const char *patch, dimg_info_t *info, char *err, size_t err_len);

/* Writes the files the image gets beyond the dump into overlay_dir/sce_sys: the param.json ShadowMountPlus reads and, if
   the dump's npbind.dat has a wrong SHA-1 footer, a repaired one. *npbind_repaired is 1 then. If the param.sfo has
   malformed add-on service ids (sfosafe.h), one with those blanked; *sfo_blanked is their number. Replaces what an earlier
   run of this left there; other files in the folder stay. 0 good; else the reason in err: DIMG_ERR_GAME when it lies in the dump's files (missing, damaged,
   a field that cannot be blanked), DIMG_ERR_APP when the app could not write its own files (its folder, a full drive). */
#define DIMG_ERR_GAME (-1)
#define DIMG_ERR_APP  (-2)
int dimg_write_overlay(const char *base, const char *patch, const char *overlay_dir, const dimg_info_t *info,
                       int *npbind_repaired, int *sfo_blanked, char *err, size_t err_len);

/* For a folder that has its own param.json: only the param.sfo with its malformed add-on service ids blanked, and only when there are any
   (*sfo_blanked their number, else 0 and nothing is written). 0 good, also for a file that is damaged as a whole: nothing in it can be blanked, the
   folder has its own param.json and was converted as it is before (dimg_sfo_odd_field says it for the log). DIMG_ERR_GAME with the reason in err: the
   file cannot be read, or one of the fields cannot be blanked; DIMG_ERR_APP: the app could not write its copy. */
int dimg_write_sfo_overlay(const char *base, const char *overlay_dir, int *sfo_blanked, char *err, size_t err_len);

/* 1 and its name in field when an id or version field of the param.sfo that goes into the image has not the form the console's tools write (a title id
   with a line break behind it, a version that is not 99.99): the installer refuses a package with such a file (sfosafe.h). No reason against an image,
   whose file is as the dump has it, but said in the log. 2 (field "") when the file as a whole is damaged. 0 when all are as they should be or the file
   cannot be read. */
int dimg_sfo_odd_field(const char *base, const char *patch, char *field, size_t fn);

/* 1 when the folder's param.sfo has a malformed add-on service id (one that would be blanked for an image, or one that cannot be), 0 when it has none, is
   not there or cannot be read. For the image that Dump Forge writes from the folder as it is (with packs): nothing can be laid over that one. */
int dimg_sfo_addcont_bad(const char *base);

/* Removes the files dimg_write_overlay and dimg_write_sfo_overlay made, and the folders if they are empty by then. */
void dimg_remove_overlay(const char *overlay_dir);


/* ---- the parts, for tests ---- */

/* The param.json for an SFO (malloc'ed, *len bytes, ends with a newline); NULL on a bad SFO. title_id and title are
   what the file says as titleId and titleName. */
char *dimg_param_json(const uint8_t *sfo, size_t sfo_len, const char *title_id, const char *title, size_t *len);

/* 0 the footer is right, 1 it was wrong and is now corrected in data, -1 not an npbind.dat of the known layout. */
int dimg_npbind_fix(uint8_t *data, size_t len);

/* One text value of an SFO; 0 found (stripped of white space at both ends), -1 not there or not text. */
int dimg_sfo_text(const uint8_t *sfo, size_t sfo_len, const char *key, char *out, size_t out_len);
/* Puts val in the place of a text value, when that has the room: 0 done, 1 it says that already, -1 not there or no room. */
int dimg_sfo_set_text(uint8_t *sfo, size_t sfo_len, const char *key, const char *val);
/* The title as the converter picks it (TITLE, else the English one, else any, else the ids). */
void dimg_sfo_title(const uint8_t *sfo, size_t sfo_len, char *out, size_t out_len);

#endif
