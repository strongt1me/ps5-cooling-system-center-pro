/* Changing files inside an image file in place (05.12.2026, wish of the user): a UFS2 image (.ffpkg) or a plain, unsigned PFS
 * image (.ffpfs), without mounting it and without building it anew. ShadowMountPlus mounts both read-only, so until now the
 * APR-EMU file and the AMPR index of such a game could only go into its backport folder.
 *
 * The way is that of the PC program "PS5 Dump & Image Converter" of the same user ("Abbild bearbeiten" -> "Direkt ändern",
 * ps5_validator/utils/ufs2_bearbeiten.py, pfs_bearbeiten.py, abbild_journal.py), ported to C:
 *   - every change is planned in memory first; nothing is written while a step can still fail (name taken, no room);
 *   - before the first byte goes into the image, the old bytes of every place that changes are written to <image>.undo (with a
 *     CRC32 per place and of the new bytes per sector, format 2 of that program, so either side can replay the other's journal)
 *     and forced to the disk; then the image is written and forced to the disk, and the journal goes;
 *   - an image that has a complete journal beside it (the app stopped in the middle) is put back the way it was when it is opened
 *     next time; a journal that belongs to another image or cannot be read is set aside (.undo.fremd, .undo.defekt), never deleted.
 *
 * UFS2: new contents go into free blocks (the image never grows); bitmaps, counters, frsum and cluster summaries of every touched
 * cylinder group are counted again from the bitmap. PFS: new contents go into gaps or behind the end (the image may grow); the
 * whole administration (inode table, superroot, flat path table, collision list, folders) is written anew in the order MkPFS would
 * use for the same tree. Not supported (ENOTSUP): exFAT, signed/encrypted/64-bit PFS, a PFS around another image (.ffpfs made from
 * a .ffpfsc), compressed images, UFS2 with soft updates, journal or checksums.
 *
 * The caller makes sure nothing has the image mounted while it is changed (ShadowMountPlus, Kraken Mount, a running game). */
#ifndef PS5TM_IMGEDIT_H
#define PS5TM_IMGEDIT_H

#include <stddef.h>
#include <stdint.h>

typedef struct imged imged_t;

/* Opens path for changing. A journal left beside it is replayed first. NULL with *err (an errno: ENOTSUP for a format that cannot be
   changed in place, ENOENT, EIO, EINVAL for a damaged image) and the reason in why. */
imged_t    *imged_open(const char *path, int *err, char *why, size_t why_len);
const char *imged_kind(const imged_t *e);           /* "ufs2" or "pfs" */
/* Free bytes the image has for new contents (a PFS grows when that is not enough). */
uint64_t    imged_free_bytes(imged_t *e);

/* Planned, written by imged_commit. rel is the path in the game ("fakelib/libSceAmpr.sprx"), names are found without regard to the
   case of A-Z. The editor keeps its own copy of data. 0, or an errno with the reason in imged_why(). After a failed step the plan
   is no longer whole: close without committing. */
int imged_put(imged_t *e, const char *rel, const void *data, size_t n);   /* a file: its content replaced, or a new file (its folder must be there) */
int imged_mkdir(imged_t *e, const char *rel);                             /* a new, empty folder (PFS: something must go into it before the commit) */
int imged_remove(imged_t *e, const char *rel);                            /* a file (PFS: a folder it leaves empty goes with it) */
/* 1 file, 2 folder, 0 not there (in the planned state). */
int imged_exists(imged_t *e, const char *rel);

/* Journal, contents, administration; 0, or an errno with the reason in imged_why(). On an error in the middle of writing the image is
   put back from the journal at once. */
int         imged_commit(imged_t *e);
const char *imged_why(const imged_t *e);
/* 1 when a commit failed in the middle and the journal could not put the image back either (it may be half written). */
int         imged_damaged(const imged_t *e);
void        imged_close(imged_t *e);

/* A journal beside the image: 0 none (or one of a run that was written through: it is removed), 1 replayed (the image is as before
   the broken-off run), 2 set aside as not belonging to it, -1 unreadable (set aside as .undo.defekt, or left where it is when only
   reading failed; the image may be half written). why says which. */
int imged_recover(const char *path, char *why, size_t why_len);

/* The .undo.neu beside an image, read only: 1 complete (its rename to .undo was lost with the power; the image may be half written), 0 unfinished or
   none, -1 not to be read now. */
int imged_part_state(const char *path);

#endif
