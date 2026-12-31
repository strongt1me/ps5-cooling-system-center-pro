/* PS5 Cooling & System Center - Pro: the entry of a save in the console's save database (savedb.h, 19.11.2026).
 *
 * The console lists the saves of a user from <system_data>/savedata_prospero/<user>/db/user/savedata.db (SQLite, rollback journal, user_version 11 on firmware 12.00;
 * table "savedata", one row per save slot). A save image that is put into the user's folder is only complete when it has its row there. The row is written with the
 * embedded SQLite (third_party/sqlite3), never by hand, and only in two ways: the row of the slot is UPDATEd when it exists, INSERTed when it does not. Before anything
 * is written the file is copied (savedb_backup), after it the database is checked (savedb_check) - a database that fails the check is put back from the copy.
 *
 * The database of a user that has no save yet may not exist: it is then made with the schema the console itself uses. */
#ifndef PS5TM_SAVEDB_H
#define PS5TM_SAVEDB_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
  char     title_id[16];
  char     dir_name[100];          /* the slot */
  char     main_title[256];
  char     sub_title[256];
  char     detail[1024];
  char     mtime[40];              /* 2026-11-19T07:34:00.00Z */
  uint64_t account_id;             /* the console's account id of the user (0 when it has none) */
  uint32_t user_id;                /* the local user id (the 8 hex digits of /user/home/<uid>) */
  uint32_t user_param;             /* SAVEDATA_LIST_PARAM of the save's param.sfo */
  uint64_t blocks;                 /* the image in blocks */
  uint64_t free_blocks;
  uint64_t size_kib;               /* the image in KiB */
  uint64_t system_blocks;
  char     game_title_id[16];      /* the title of the game that uses the save, when it is another than title_id; "" when it is the same or not known */
} savedb_row_t;

/* The slot's row: UPDATEd when there is one (only the fields that describe the save and its owner), else INSERTed. *inserted tells which. 0 or -1 (err says why).
   An empty game_title_id leaves what an existing row has, and is title_id in a new one.
   The database is made with the console's schema when the file does not exist; a file with another schema is refused, untouched. */
int savedb_upsert(const char *db_path, const savedb_row_t *row, int *inserted, char *err, size_t err_len);

/* A consistent copy of the database into dest_path (a new file; SQLite's own backup, so a database that is open elsewhere is copied whole). 0 or -1. */
int savedb_backup(const char *db_path, const char *dest_path, char *err, size_t err_len);

/* PRAGMA quick_check: 0 when it says "ok". SAVEDB_BAD when it names a fault or SQLite calls the file damaged; SAVEDB_UNKNOWN when the check could not
   run now (the console holds the database, a read error): then nothing is known, and a database must never be put back from a copy for it. */
#define SAVEDB_BAD     (-1)
#define SAVEDB_UNKNOWN 1
int savedb_check(const char *db_path, char *err, size_t err_len);

/* All rows of a title (every slot of it) are DELETEd, in one transaction: what "Spielstände löschen" does after the title's folders are gone, so that the
   console does not keep a row for a save that is not there (it then says at the title's next start that the data was removed because it was damaged;
   seen 18.12.2026). *removed tells how many. A database that does not exist has nothing to delete: 0, *removed 0. 0 or -1 (err says why). */
int savedb_delete_title(const char *db_path, const char *title_id, int *removed, char *err, size_t err_len);

/* The same for the rows of a title that drop says yes to (by slot); drop NULL is every row. */
int savedb_delete_rows(const char *db_path, const char *title_id, int (*drop)(const char *dir_name, void *ctx), void *ctx, int *removed, char *err,
                       size_t err_len);

/* The rows of a title that db_path has no row for (by slot) are taken over from copy_path (the snapshot in a backup), every column but the id, for the
   slots slot_ok says are on the console. Used after a restore, so that a title that was deleted with its rows is complete again. The database is made
   with the console's schema when it does not exist. *added tells how many. 0 or -1. */
int savedb_add_missing_rows(const char *db_path, const char *copy_path, const char *title_id, int (*slot_ok)(const char *dir_name, void *ctx), void *ctx,
                            int *added, char *err, size_t err_len);

/* The same, and more: a slot that has its row and that renew says yes to gets every column of the snapshot's row (the id stays). For the slots whose image
   a restore has just put back from the backup the snapshot is part of: their row told of the image that was there before. renew NULL: as above. */
int savedb_take_rows(const char *db_path, const char *copy_path, const char *title_id, int (*slot_ok)(const char *dir_name, void *ctx), void *ctx,
                     int (*renew)(const char *dir_name, void *rctx), void *rctx, int *added, int *renewed, char *err, size_t err_len);

/* The database is put back from copy_path (SQLite's own backup into the file, so a reader elsewhere sees the old or the whole copy). 0 or -1. */
int savedb_put_back(const char *db_path, const char *copy_path, char *err, size_t err_len);

/* The rows of a slot (0 or 1 normally): -1 on an error. For tests and for "does this slot exist". */
int savedb_has_slot(const char *db_path, const char *title_id, const char *dir_name, char *err, size_t err_len);

#endif
