/* PS5 Cooling & System Center - Pro: the entry of a save in the console's save database (savedb.h). */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "savedb.h"
#include "sqlite3/sqlite3.h"

/* The schema as the console itself writes it (firmware 12.00, user_version 11). */
static const char k_schema[] =
  "CREATE TABLE savedata (id INTEGER PRIMARY KEY AUTOINCREMENT NOT NULL,title_id NOT NULL, dir_name NOT NULL, main_title NOT NULL, sub_title , detail , "
  "tmp_dir_name , is_broken , user_param , blocks , free_blocks , size_kib , mtime NOT NULL, fake_broken , account_id , user_id , faked_owner , "
  "cloud_icon_url , cloud_revision , game_title_id NOT NULL, system_blocks , convert_performance , account_id_in_usb_path );"
  "CREATE INDEX savedata_index on savedata(title_id, dir_name, user_param, size_kib, mtime, game_title_id);"
  "PRAGMA user_version=11;";

static void
set_err(char *err, size_t n, const char *what, sqlite3 *db) {
  if(n) snprintf(err, n, "%s: %s", what, db ? sqlite3_errmsg(db) : "kein Speicher");
}

/* The columns a change uses must all be there: an upsert and the taking over of rows need those that describe a save, the removal of a row only the
   three it goes by (rows_only). So a database with fewer columns - another firmware - still loses the row of a save that was deleted (review 19.12.2026). */
static int
schema_ok(sqlite3 *db, int rows_only, char *err, size_t err_len) {
  static const char *const need[] = { "id", "title_id", "dir_name",
                                      "main_title", "sub_title", "detail", "is_broken", "user_param", "blocks", "free_blocks", "size_kib",
                                      "mtime", "account_id", "user_id", "faked_owner", "game_title_id", "system_blocks" };
  const unsigned count = rows_only ? 3 : (unsigned)(sizeof(need) / sizeof(need[0]));
  sqlite3_stmt *st = NULL;
  if(sqlite3_prepare_v2(db, "PRAGMA table_info(savedata)", -1, &st, NULL) != SQLITE_OK) { set_err(err, err_len, "Spielstand-Datenbank", db); return -1; }
  unsigned have = 0, rows = 0;
  while(sqlite3_step(st) == SQLITE_ROW) {
    const char *name = (const char *)sqlite3_column_text(st, 1);
    rows++;
    for(unsigned i = 0; name && i < count; i++)
      if(!strcmp(name, need[i])) have |= 1u << i;
  }
  sqlite3_finalize(st);
  if(!rows || have != (1u << count) - 1) {
    if(err_len) snprintf(err, err_len, "Die Spielstand-Datenbank hat einen anderen Aufbau als erwartet; sie wurde nicht verändert.");
    return -1;
  }
  return 0;
}

/* A database is only ever made in a folder that is there: a path that is wrong must not make a tree of folders on the console. */
static int
parent_exists(const char *file) {
  char tmp[512];
  if(snprintf(tmp, sizeof(tmp), "%s", file) >= (int)sizeof(tmp)) return 0;
  char *slash = strrchr(tmp, '/');
  if(!slash || slash == tmp) return 0;
  *slash = 0;
  struct stat st;
  return stat(tmp, &st) == 0 && S_ISDIR(st.st_mode);
}

int
savedb_upsert(const char *db_path, const savedb_row_t *row, int *inserted, char *err, size_t err_len) {
  if(err_len) err[0] = 0;
  if(inserted) *inserted = 0;
  sqlite3 *db = NULL;
  struct stat st;
  const int exists = stat(db_path, &st) == 0;
  if(!exists && !parent_exists(db_path)) {
    snprintf(err, err_len, "Der Ordner der Spielstand-Datenbank fehlt; es wurde nichts angelegt.");
    return -1;
  }
  int rc = sqlite3_open_v2(db_path, &db, SQLITE_OPEN_READWRITE | (exists ? 0 : SQLITE_OPEN_CREATE), NULL);
  if(rc != SQLITE_OK) { set_err(err, err_len, "Die Spielstand-Datenbank ließ sich nicht öffnen", db); sqlite3_close(db); return -1; }
  sqlite3_busy_timeout(db, 5000);
  if(!exists) {
    char *msg = NULL;
    if(sqlite3_exec(db, k_schema, NULL, NULL, &msg) != SQLITE_OK) {
      snprintf(err, err_len, "Die Spielstand-Datenbank ließ sich nicht anlegen: %s", msg ? msg : "?");
      sqlite3_free(msg);
      sqlite3_close(db);
      unlink(db_path);
      return -1;
    }
  } else if(schema_ok(db, 0, err, err_len) != 0) {
    sqlite3_close(db);
    return -1;
  }

  char *msg = NULL;
  if(sqlite3_exec(db, "BEGIN IMMEDIATE", NULL, NULL, &msg) != SQLITE_OK) {
    snprintf(err, err_len, "Die Spielstand-Datenbank ist gerade gesperrt: %s", msg ? msg : "?");
    sqlite3_free(msg);
    sqlite3_close(db);
    return -1;
  }
  sqlite3_stmt *stmt = NULL;
  rc = sqlite3_prepare_v2(db,
        "UPDATE savedata SET main_title=?1, sub_title=?2, detail=?3, mtime=?4, account_id=?5, user_id=?6, user_param=?7, is_broken=0, faked_owner=0, "
        "blocks=?8, free_blocks=?9, size_kib=?10, system_blocks=?11, game_title_id=coalesce(nullif(?14,''),game_title_id) WHERE title_id=?12 AND dir_name=?13", -1, &stmt,
        NULL);
  if(rc == SQLITE_OK) {
    sqlite3_bind_text(stmt, 1, row->main_title, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, row->sub_title, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 3, row->detail, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 4, row->mtime, -1, SQLITE_STATIC);
    sqlite3_bind_int64(stmt, 5, (sqlite3_int64)row->account_id);
    sqlite3_bind_int64(stmt, 6, (sqlite3_int64)row->user_id);
    sqlite3_bind_int64(stmt, 7, (sqlite3_int64)row->user_param);
    sqlite3_bind_int64(stmt, 8, (sqlite3_int64)row->blocks);
    sqlite3_bind_int64(stmt, 9, (sqlite3_int64)row->free_blocks);
    sqlite3_bind_int64(stmt, 10, (sqlite3_int64)row->size_kib);
    sqlite3_bind_int64(stmt, 11, (sqlite3_int64)row->system_blocks);
    sqlite3_bind_text(stmt, 12, row->title_id, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 13, row->dir_name, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 14, row->game_title_id, -1, SQLITE_STATIC);
    rc = sqlite3_step(stmt);
  }
  const int changed = rc == SQLITE_DONE ? sqlite3_changes(db) : 0;
  if(stmt) sqlite3_finalize(stmt);
  stmt = NULL;
  if(rc != SQLITE_DONE) {
    set_err(err, err_len, "Der Eintrag in der Spielstand-Datenbank ließ sich nicht ändern", db);
    sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
    sqlite3_close(db);
    return -1;
  }
  if(!changed) {
    rc = sqlite3_prepare_v2(db,
          "INSERT INTO savedata (title_id, dir_name, main_title, sub_title, detail, tmp_dir_name, is_broken, user_param, blocks, free_blocks, size_kib, mtime, "
          "fake_broken, account_id, user_id, faked_owner, cloud_icon_url, cloud_revision, game_title_id, system_blocks, convert_performance, account_id_in_usb_path) "
          "VALUES (?1,?2,?3,?4,?5,'',0,?6,?7,?8,?9,?10,0,?11,?12,0,'',0,coalesce(nullif(?14,''),?1),?13,0,'0000000000000000')", -1, &stmt, NULL);
    if(rc == SQLITE_OK) {
      sqlite3_bind_text(stmt, 1, row->title_id, -1, SQLITE_STATIC);
      sqlite3_bind_text(stmt, 2, row->dir_name, -1, SQLITE_STATIC);
      sqlite3_bind_text(stmt, 3, row->main_title, -1, SQLITE_STATIC);
      sqlite3_bind_text(stmt, 4, row->sub_title, -1, SQLITE_STATIC);
      sqlite3_bind_text(stmt, 5, row->detail, -1, SQLITE_STATIC);
      sqlite3_bind_int64(stmt, 6, (sqlite3_int64)row->user_param);
      sqlite3_bind_int64(stmt, 7, (sqlite3_int64)row->blocks);
      sqlite3_bind_int64(stmt, 8, (sqlite3_int64)row->free_blocks);
      sqlite3_bind_int64(stmt, 9, (sqlite3_int64)row->size_kib);
      sqlite3_bind_text(stmt, 10, row->mtime, -1, SQLITE_STATIC);
      sqlite3_bind_int64(stmt, 11, (sqlite3_int64)row->account_id);
      sqlite3_bind_int64(stmt, 12, (sqlite3_int64)row->user_id);
      sqlite3_bind_int64(stmt, 13, (sqlite3_int64)row->system_blocks);
      sqlite3_bind_text(stmt, 14, row->game_title_id, -1, SQLITE_STATIC);
      rc = sqlite3_step(stmt);
    }
    if(stmt) sqlite3_finalize(stmt);
    if(rc != SQLITE_DONE) {
      set_err(err, err_len, "Der Eintrag in der Spielstand-Datenbank ließ sich nicht anlegen", db);
      sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
      sqlite3_close(db);
      return -1;
    }
    if(inserted) *inserted = 1;
  }
  if(sqlite3_exec(db, "COMMIT", NULL, NULL, &msg) != SQLITE_OK) {
    snprintf(err, err_len, "Die Spielstand-Datenbank ließ sich nicht speichern: %s", msg ? msg : "?");
    sqlite3_free(msg);
    sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
    sqlite3_close(db);
    if(inserted) *inserted = 0;
    return -1;
  }
  sqlite3_close(db);
  return 0;
}

int
savedb_backup(const char *db_path, const char *dest_path, char *err, size_t err_len) {
  if(err_len) err[0] = 0;
  struct stat st;
  if(stat(db_path, &st) != 0) return 0;                          /* nothing to keep: the database does not exist yet */
  if(stat(dest_path, &st) == 0) { snprintf(err, err_len, "Die Sicherung der Spielstand-Datenbank gibt es schon."); return -1; }
  sqlite3 *src = NULL, *dst = NULL;
  int rc = sqlite3_open_v2(db_path, &src, SQLITE_OPEN_READONLY, NULL);
  if(rc != SQLITE_OK) { set_err(err, err_len, "Die Spielstand-Datenbank ließ sich nicht öffnen", src); sqlite3_close(src); return -1; }
  sqlite3_busy_timeout(src, 5000);
  rc = sqlite3_open_v2(dest_path, &dst, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL);
  if(rc != SQLITE_OK) { set_err(err, err_len, "Die Sicherung der Spielstand-Datenbank ließ sich nicht anlegen", dst); sqlite3_close(dst); sqlite3_close(src); return -1; }
  sqlite3_backup *b = sqlite3_backup_init(dst, "main", src, "main");
  if(!b) { set_err(err, err_len, "Die Spielstand-Datenbank ließ sich nicht sichern", dst); sqlite3_close(dst); sqlite3_close(src); unlink(dest_path); return -1; }
  rc = sqlite3_backup_step(b, -1);
  sqlite3_backup_finish(b);
  const int ok = rc == SQLITE_DONE;
  if(!ok) set_err(err, err_len, "Die Spielstand-Datenbank ließ sich nicht sichern", dst);
  sqlite3_close(dst);
  sqlite3_close(src);
  if(!ok) unlink(dest_path);
  return ok ? 0 : -1;
}

/* what SQLite calls a file that is no database, or one whose inside is wrong */
static int
is_damage(int rc) {
  rc &= 0xff;
  return rc == SQLITE_CORRUPT || rc == SQLITE_NOTADB;
}

int
savedb_check(const char *db_path, char *err, size_t err_len) {
  if(err_len) err[0] = 0;
  sqlite3 *db = NULL;
  int rc = sqlite3_open_v2(db_path, &db, SQLITE_OPEN_READONLY, NULL);
  if(rc != SQLITE_OK) {
    set_err(err, err_len, "Die Spielstand-Datenbank ließ sich nicht öffnen", db);
    sqlite3_close(db);
    return is_damage(rc) ? SAVEDB_BAD : SAVEDB_UNKNOWN;
  }
  sqlite3_busy_timeout(db, 5000);
  sqlite3_stmt *st = NULL;
  int res = SAVEDB_UNKNOWN;
  if((rc = sqlite3_prepare_v2(db, "PRAGMA quick_check", -1, &st, NULL)) == SQLITE_OK) {
    if((rc = sqlite3_step(st)) == SQLITE_ROW) {
      const char *t = (const char *)sqlite3_column_text(st, 0);
      res = t && !strcmp(t, "ok") ? 0 : SAVEDB_BAD;
      if(res && err_len) snprintf(err, err_len, "Die Prüfung der Spielstand-Datenbank meldet: %.200s", t ? t : "?");
    } else {
      /* busy (the console is writing), an I/O error, no memory: said, and not called damage - whoever puts a copy back for it would take the
         console's own writes away (review 19.12.2026) */
      set_err(err, err_len, "Die Spielstand-Datenbank ließ sich nicht prüfen", db);
      if(is_damage(rc)) res = SAVEDB_BAD;
    }
    sqlite3_finalize(st);
  } else {
    set_err(err, err_len, "Die Spielstand-Datenbank ließ sich nicht prüfen", db);
    if(is_damage(rc)) res = SAVEDB_BAD;
  }
  sqlite3_close(db);
  return res;
}

/* Opens an existing database for writing and checks its columns. NULL when it cannot (err says why). */
static sqlite3 *
open_rw(const char *db_path, int rows_only, char *err, size_t err_len) {
  sqlite3 *db = NULL;
  if(sqlite3_open_v2(db_path, &db, SQLITE_OPEN_READWRITE, NULL) != SQLITE_OK) {
    set_err(err, err_len, "Die Spielstand-Datenbank ließ sich nicht öffnen", db);
    sqlite3_close(db);
    return NULL;
  }
  sqlite3_busy_timeout(db, 5000);
  if(schema_ok(db, rows_only, err, err_len) != 0) { sqlite3_close(db); return NULL; }
  return db;
}

static int
begin(sqlite3 *db, char *err, size_t err_len) {
  char *msg = NULL;
  if(sqlite3_exec(db, "BEGIN IMMEDIATE", NULL, NULL, &msg) == SQLITE_OK) return 0;
  snprintf(err, err_len, "Die Spielstand-Datenbank ist gerade gesperrt: %s", msg ? msg : "?");
  sqlite3_free(msg);
  return -1;
}

static int
commit(sqlite3 *db, char *err, size_t err_len) {
  char *msg = NULL;
  if(sqlite3_exec(db, "COMMIT", NULL, NULL, &msg) == SQLITE_OK) return 0;
  snprintf(err, err_len, "Die Spielstand-Datenbank ließ sich nicht speichern: %s", msg ? msg : "?");
  sqlite3_free(msg);
  sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
  return -1;
}

int
savedb_delete_rows(const char *db_path, const char *title_id, int (*drop)(const char *dir_name, void *ctx), void *ctx, int *removed, char *err,
                   size_t err_len) {
  if(err_len) err[0] = 0;
  if(removed) *removed = 0;
  struct stat st;
  if(stat(db_path, &st) != 0) return 0;                          /* no database, no row */
  sqlite3 *db = open_rw(db_path, 1, err, err_len);
  if(!db) return -1;
  if(begin(db, err, err_len) != 0) { sqlite3_close(db); return -1; }
  sqlite3_stmt *sel = NULL, *del = NULL;
  int rc = SQLITE_OK, n = 0;
  if(sqlite3_prepare_v2(db, "SELECT id, dir_name FROM savedata WHERE title_id=?1", -1, &sel, NULL) != SQLITE_OK ||
     sqlite3_prepare_v2(db, "DELETE FROM savedata WHERE id=?1", -1, &del, NULL) != SQLITE_OK) rc = SQLITE_ERROR;
  if(rc == SQLITE_OK) {
    sqlite3_bind_text(sel, 1, title_id, -1, SQLITE_STATIC);
    while((rc = sqlite3_step(sel)) == SQLITE_ROW) {
      const char *slot = (const char *)sqlite3_column_text(sel, 1);
      if(drop && !drop(slot ? slot : "", ctx)) continue;
      sqlite3_reset(del);
      sqlite3_bind_int64(del, 1, sqlite3_column_int64(sel, 0));
      if(sqlite3_step(del) != SQLITE_DONE) { rc = SQLITE_ERROR; break; }
      n++;
    }
  }
  sqlite3_finalize(sel);
  sqlite3_finalize(del);
  if(rc != SQLITE_DONE) {
    set_err(err, err_len, "Die Einträge in der Spielstand-Datenbank ließen sich nicht entfernen", db);
    sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
    sqlite3_close(db);
    return -1;
  }
  if(commit(db, err, err_len) != 0) { sqlite3_close(db); return -1; }
  sqlite3_close(db);
  if(removed) *removed = n;
  return 0;
}

int
savedb_delete_title(const char *db_path, const char *title_id, int *removed, char *err, size_t err_len) {
  return savedb_delete_rows(db_path, title_id, NULL, NULL, removed, err, err_len);
}

/* every column of a row but its id, in the order of the console's schema */
#define SAVEDB_COLS "title_id, dir_name, main_title, sub_title, detail, tmp_dir_name, is_broken, user_param, blocks, free_blocks, size_kib, mtime, fake_broken, " \
                    "account_id, user_id, faked_owner, cloud_icon_url, cloud_revision, game_title_id, system_blocks, convert_performance, account_id_in_usb_path"
#define SAVEDB_NCOLS 22

int
savedb_add_missing_rows(const char *db_path, const char *copy_path, const char *title_id, int (*slot_ok)(const char *dir_name, void *ctx), void *ctx,
                        int *added, char *err, size_t err_len) {
  return savedb_take_rows(db_path, copy_path, title_id, slot_ok, ctx, NULL, NULL, added, NULL, err, err_len);
}

int
savedb_take_rows(const char *db_path, const char *copy_path, const char *title_id, int (*slot_ok)(const char *dir_name, void *ctx), void *ctx,
                 int (*renew)(const char *dir_name, void *rctx), void *rctx, int *added, int *renewed, char *err, size_t err_len) {
  if(err_len) err[0] = 0;
  if(added) *added = 0;
  if(renewed) *renewed = 0;
  struct stat st;
  if(stat(copy_path, &st) != 0) return 0;                        /* the backup has no snapshot: nothing to take over */
  sqlite3 *src = NULL;
  if(sqlite3_open_v2(copy_path, &src, SQLITE_OPEN_READONLY, NULL) != SQLITE_OK) {
    set_err(err, err_len, "Die Kopie der Spielstand-Datenbank ließ sich nicht öffnen", src);
    sqlite3_close(src);
    return -1;
  }
  (void)sqlite3_db_config(src, SQLITE_DBCONFIG_TRUSTED_SCHEMA, 0, NULL);     /* a file from a drive: its views and triggers run nothing of ours */
  (void)sqlite3_db_config(src, SQLITE_DBCONFIG_DEFENSIVE, 1, NULL);
  sqlite3_stmt *rows = NULL;
  if(sqlite3_prepare_v2(src, "SELECT " SAVEDB_COLS " FROM savedata WHERE title_id=?1 ORDER BY id", -1, &rows, NULL) != SQLITE_OK) {
    set_err(err, err_len, "Die Kopie der Spielstand-Datenbank ließ sich nicht lesen", src);
    sqlite3_close(src);
    return -1;
  }
  sqlite3_bind_text(rows, 1, title_id, -1, SQLITE_STATIC);

  sqlite3 *db = NULL;
  sqlite3_stmt *has = NULL, *ins = NULL, *upd = NULL;
  int rc = 0, n = 0, nr = 0, step, made = 0;                     /* made: the database was created here (it goes again on a failure) */
  while((step = sqlite3_step(rows)) == SQLITE_ROW) {
    const char *slot = (const char *)sqlite3_column_text(rows, 1);
    if(!slot || (slot_ok && !slot_ok(slot, ctx))) continue;
    if(!db) {                                                    /* opened only once there is a row to add */
      const int exists = stat(db_path, &st) == 0;
      if(exists) db = open_rw(db_path, 0, err, err_len);
      else if(!parent_exists(db_path)) snprintf(err, err_len, "Der Ordner der Spielstand-Datenbank fehlt; es wurde nichts angelegt.");
      else if(sqlite3_open_v2(db_path, &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL) != SQLITE_OK ||
              sqlite3_exec(db, k_schema, NULL, NULL, NULL) != SQLITE_OK) {
        set_err(err, err_len, "Die Spielstand-Datenbank ließ sich nicht anlegen", db);
        sqlite3_close(db);
        db = NULL;
        unlink(db_path);
      } else {
        made = 1;
        sqlite3_busy_timeout(db, 5000);
      }
      if(!db) { rc = -1; break; }
      if(begin(db, err, err_len) != 0) { rc = -1; break; }
      if(sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM savedata WHERE title_id=?1 AND dir_name=?2", -1, &has, NULL) != SQLITE_OK ||
         sqlite3_prepare_v2(db, "INSERT INTO savedata (" SAVEDB_COLS ") VALUES (?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14,?15,?16,?17,?18,?19,?20,?21,?22)", -1,
                            &ins, NULL) != SQLITE_OK ||
         sqlite3_prepare_v2(db, "UPDATE savedata SET main_title=?3, sub_title=?4, detail=?5, tmp_dir_name=?6, is_broken=?7, user_param=?8, blocks=?9, free_blocks=?10, "
                                "size_kib=?11, mtime=?12, fake_broken=?13, account_id=?14, user_id=?15, faked_owner=?16, cloud_icon_url=?17, cloud_revision=?18, "
                                "game_title_id=?19, system_blocks=?20, convert_performance=?21, account_id_in_usb_path=?22 WHERE title_id=?1 AND dir_name=?2", -1,
                            &upd, NULL) != SQLITE_OK) {
        set_err(err, err_len, "Die Spielstand-Datenbank ließ sich nicht beschreiben", db);
        rc = -1;
        break;
      }
    }
    sqlite3_reset(has);
    sqlite3_bind_text(has, 1, title_id, -1, SQLITE_STATIC);
    sqlite3_bind_text(has, 2, slot, -1, SQLITE_TRANSIENT);
    if(sqlite3_step(has) != SQLITE_ROW) { set_err(err, err_len, "Die Spielstand-Datenbank ließ sich nicht lesen", db); rc = -1; break; }
    if(sqlite3_column_int(has, 0) > 0) {
      /* the slot has its row. It stays as it is, unless the caller put this slot's image back from the very backup the snapshot belongs to: then
         the row tells of another image (its date, its size, a "damaged" mark the console set), and it is made the snapshot's (19.12.2026) */
      if(!renew || !renew(slot, rctx)) continue;
      sqlite3_reset(upd);
      for(int c = 0; c < SAVEDB_NCOLS; c++) sqlite3_bind_value(upd, c + 1, sqlite3_column_value(rows, c));
      if(sqlite3_step(upd) != SQLITE_DONE) { set_err(err, err_len, "Der Eintrag in der Spielstand-Datenbank ließ sich nicht ändern", db); rc = -1; break; }
      nr++;
      continue;
    }
    sqlite3_reset(ins);
    for(int c = 0; c < SAVEDB_NCOLS; c++) sqlite3_bind_value(ins, c + 1, sqlite3_column_value(rows, c));
    if(sqlite3_step(ins) != SQLITE_DONE) { set_err(err, err_len, "Der Eintrag in der Spielstand-Datenbank ließ sich nicht anlegen", db); rc = -1; break; }
    n++;
  }
  if(rc == 0 && step != SQLITE_DONE && step != SQLITE_ROW) { set_err(err, err_len, "Die Kopie der Spielstand-Datenbank ließ sich nicht lesen", src); rc = -1; }
  sqlite3_finalize(rows);
  sqlite3_finalize(has);
  sqlite3_finalize(ins);
  sqlite3_finalize(upd);
  sqlite3_close(src);
  if(db) {
    if(rc == 0) rc = commit(db, err, err_len);
    else if(!sqlite3_get_autocommit(db)) sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
    sqlite3_close(db);
    if(rc != 0 && made) unlink(db_path);
  }
  if(rc == 0 && added) *added = n;
  if(rc == 0 && renewed) *renewed = nr;
  return rc;
}

int
savedb_put_back(const char *db_path, const char *copy_path, char *err, size_t err_len) {
  if(err_len) err[0] = 0;
  sqlite3 *src = NULL, *dst = NULL;
  if(sqlite3_open_v2(copy_path, &src, SQLITE_OPEN_READONLY, NULL) != SQLITE_OK) {
    set_err(err, err_len, "Die Kopie der Spielstand-Datenbank ließ sich nicht öffnen", src);
    sqlite3_close(src);
    return -1;
  }
  if(sqlite3_open_v2(db_path, &dst, SQLITE_OPEN_READWRITE, NULL) != SQLITE_OK) {
    set_err(err, err_len, "Die Spielstand-Datenbank ließ sich nicht öffnen", dst);
    sqlite3_close(dst);
    sqlite3_close(src);
    return -1;
  }
  sqlite3_busy_timeout(dst, 5000);
  sqlite3_backup *b = sqlite3_backup_init(dst, "main", src, "main");
  int rc = b ? sqlite3_backup_step(b, -1) : SQLITE_ERROR;
  if(b) sqlite3_backup_finish(b);
  if(rc != SQLITE_DONE) set_err(err, err_len, "Die Spielstand-Datenbank ließ sich nicht zurücksetzen", dst);
  sqlite3_close(dst);
  sqlite3_close(src);
  return rc == SQLITE_DONE ? 0 : -1;
}

int
savedb_has_slot(const char *db_path, const char *title_id, const char *dir_name, char *err, size_t err_len) {
  if(err_len) err[0] = 0;
  sqlite3 *db = NULL;
  int rc = sqlite3_open_v2(db_path, &db, SQLITE_OPEN_READONLY, NULL);
  if(rc != SQLITE_OK) { set_err(err, err_len, "Die Spielstand-Datenbank ließ sich nicht öffnen", db); sqlite3_close(db); return -1; }
  sqlite3_busy_timeout(db, 5000);
  sqlite3_stmt *st = NULL;
  int n = -1;
  if(sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM savedata WHERE title_id=?1 AND dir_name=?2", -1, &st, NULL) == SQLITE_OK) {
    sqlite3_bind_text(st, 1, title_id, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 2, dir_name, -1, SQLITE_STATIC);
    if(sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
  } else set_err(err, err_len, "Die Spielstand-Datenbank ließ sich nicht lesen", db);
  sqlite3_close(db);
  return n;
}
