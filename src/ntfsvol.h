/* NTFS drives in the file manager (23.11.2026, the user's wish: "PS5-NTFS-BROWSER" of abcde6543 in the app, reading and writing).
 *
 * The console itself mounts only exFAT and FAT32; a stick formatted as NTFS stays a raw device (/dev/daN). The driver of that project
 * (src/third_party/ntfsb, GPL-3.0-or-later, v1.4.0) reads such a drive directly and can add files and folders and delete them; it never
 * changes or renames a file that is there. This module finds the drives and gives each a name like the console's own drives: ntfs0,
 * ntfs1 ... (the lowest that is free). In the file manager a drive is the path /ntfsN, its folders /ntfsN/...; src/fm_ntfs.inc does the
 * rest there.
 *
 * Looking for drives opens only whole disks (daN) that the console has not mounted, never while a drive is being ejected or settles
 * after it, quiet time included (ps5tm_usbeject_quiet), and each disk once: what is no NTFS is remembered until it is unplugged. A clean drive is writable
 * at once (as in the original); a drive Windows did not close cleanly (dirty, Fast Startup, journal) stays read-only, with the reason.
 * Nothing is written until something is copied, uploaded, made or deleted there. */
#ifndef PS5TM_NTFSVOL_H
#define PS5TM_NTFSVOL_H

#include <stddef.h>
#include <stdint.h>

struct ntfs_vol;
typedef struct ps5tm_ntfsvol ps5tm_ntfsvol_t;

#define PS5TM_NTFS_MAX 8                 /* drives at once */
#define PS5TM_NTFS_IMG 1024              /* the path of an image file */
#define PS5TM_NTFS_WHY 400               /* a read-only reason in bytes (the longest is 221) */

typedef struct {
  char     name[8];                      /* "ntfs0" */
  char     label[64];                    /* the drive's own name (may be empty) */
  char     node[48];                     /* "/dev/da2" */
  uint64_t total_bytes, free_bytes;      /* free_bytes 0 when it could not be read */
  int      free_known;
  int      writable;
  char     why[PS5TM_NTFS_WHY];          /* why it is read-only (empty when writable) */
  char     image[PS5TM_NTFS_IMG];        /* an image file opened by the user: its path (empty for a drive) */
} ps5tm_ntfsinfo_t;

/* 1 when p is an NTFS drive's path ("/ntfs3" or "/ntfs3/..."), whether or not that drive is there. */
int  ps5tm_ntfs_path(const char *p);

/* Looks for drives that came or went; at most every 3 s unless force. Never waits for a look that is under way. */
void ps5tm_ntfs_scan(int force);

/* The drive of path p with a reference (give it back with ps5tm_ntfs_put), and in *rest the path inside it ("/" for its root).
   NULL when that drive is not there (*err says so). */
ps5tm_ntfsvol_t *ps5tm_ntfs_get(const char *p, const char **rest);
void ps5tm_ntfs_put(ps5tm_ntfsvol_t *v);
struct ntfs_vol *ps5tm_ntfs_handle(ps5tm_ntfsvol_t *v);
const char *ps5tm_ntfs_name(const ps5tm_ntfsvol_t *v);
uint64_t ps5tm_ntfs_serial(const ps5tm_ntfsvol_t *v);
/* 1 writable; 0 read-only with the reason in why. While something writes to the drive, the last answer (no wait for the driver). */
int  ps5tm_ntfs_writable(ps5tm_ntfsvol_t *v, char *why, size_t n);
/* Driver work that writes begins (on = 1) or ends (on = 0): the places answer from their last look meanwhile. */
void ps5tm_ntfs_writing(ps5tm_ntfsvol_t *v, int on);
/* A file of the drive is read for a download or a view (on = 1) or no longer (on = 0): no file of the drive is deleted while one is
   read (the driver knows no open files; ps5tm_ntfs_delete_begin). on = 1 answers EBUSY when a delete step did not end in 10 s
   (then nothing is counted), else 0. */
int  ps5tm_ntfs_reading(ps5tm_ntfsvol_t *v, int on);
/* A file of the drive is about to be deleted: EBUSY while one is read, else 0 and no read starts until ps5tm_ntfs_delete_end (a read
   that comes meanwhile waits for it and then looks its file up afresh). */
int  ps5tm_ntfs_delete_begin(ps5tm_ntfsvol_t *v);
void ps5tm_ntfs_delete_end(ps5tm_ntfsvol_t *v);
/* 1 once the app ends (ps5tm_ntfs_shutdown_begin): an upload stops. */
int  ps5tm_ntfs_closing(void);

/* The drives there are now, for the places of the file manager (none while they are left to a Kraken Mount, ps5tm_ntfs_yield). */
unsigned ps5tm_ntfs_list(ps5tm_ntfsinfo_t *out, unsigned max);

/* "Sicher auswerfen": writes out what is pending and lets the drive go, with every other drive of the same disk; it is not taken up
   again until it is plugged in anew.
   0, or an HTTP status with the reason (409 while the file manager uses it, 404 not there, 500 the flush failed). */
int  ps5tm_ntfs_eject(const char *name, char *msg, size_t n);
/* The console has ejected a USB drive it had mounted from `source` ("/dev/da1s1"): its disk now has no mount, and the look for NTFS drives would open it.
   It is left alone like a disk ejected here, until it is unplugged or announces itself anew (04.12.2026). */
void ps5tm_ntfs_console_ejected(const char *source);

/* A Kraken Mount runs that mounts NTFS drives itself (0.6.0 or later, sent by hand: the app's own copy has that switched off; kraken.c, 19.12.2026).
   Two drivers writing one stick can break its file system, so on = 1 hands every drive back that nothing uses now (written out as by "Sicher
   auswerfen") and looks for none until on = 0; a drive in use goes at a later call with on = 1, and no new work gets one meanwhile. Called
   every few seconds while it runs. */
void ps5tm_ntfs_yield(int on);
/* 1 while the drives are left to that Kraken Mount (the file manager says so). */
int  ps5tm_ntfs_yielding(void);
/* A file-manager job keeps its drives to its end (19.12.2026): while the drives are left to that Kraken Mount no new work gets one, but
   ps5tm_ntfs_get still hands the job's thread the drives pinned for it (a copy of two entries off a stick lost the second one, "ist nicht mehr
   da", Slim 19.12.2026). The request that starts the job pins them (a reference each, into set, each drive once; nothing when p is no drive's
   path or the drive is not there), so that a hand-over in the moment before the job's thread runs cannot take them; the job's thread adopts them
   first thing, and ps5tm_ntfs_unpin_all gives them back at its end (the drives then go to the Kraken Mount at once). */
void ps5tm_ntfs_pin(const char *p, ps5tm_ntfsvol_t **set, unsigned *n);
void ps5tm_ntfs_adopt(ps5tm_ntfsvol_t *const *set, unsigned n);
void ps5tm_ntfs_unpin_all(void);

/* "Als NTFS-Abbild öffnen (nur lesen)" (21.12.2026): an image file of an NTFS drive (with a partition table or without) becomes a place like a
   drive, read-only. It is no drive: the look for drives, the ejecting and the hand-over to a Kraken Mount leave it alone. While it is open the app
   holds the file, so a drive it lies on is in use. Opened a second time it answers the name it has. 0 with its name ("ntfs2") in name, or an
   HTTP status with the reason. An image with several NTFS partitions gives its first one. */
int  ps5tm_ntfs_image_open(const char *path, char name[8], char *msg, size_t n);
/* Closes it. 0, 404 no such image, 409 while something reads it. */
int  ps5tm_ntfs_image_close(const char *name, char *msg, size_t n);

/* The app is asked to end: an upload stops. */
void ps5tm_ntfs_shutdown_begin(void);
/* What is written is flushed now, on every drive nobody writes to at this moment. */
void ps5tm_ntfs_sync_idle(void);
/* The app ends: after a short wait for steps under way, what is written is flushed to the drives (again). */
void ps5tm_ntfs_shutdown(void);

/* Host tests: an image file to be looked at like a drive. */
void ps5tm_ntfs_add_source(const char *path);

#endif
