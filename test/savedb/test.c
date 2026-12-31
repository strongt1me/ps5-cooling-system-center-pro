/* Host test of src/savedb.c: the entry of a save in the console's save database (update, insert, create, refuse a strange schema, back up, check;
   since 18.12.2026 also delete a title's rows, take missing rows over from a snapshot, put a copy back). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "savedb.h"
#include "sqlite3/sqlite3.h"

static int g_fail, g_n;
#define CHECK(c) do { g_n++; if(!(c)) { g_fail++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while(0)

static char DIR_[300], DB[400];

static void
sql(const char *path, const char *q) {
  sqlite3 *db = NULL;
  if(sqlite3_open(path, &db) == SQLITE_OK) {
    char *msg = NULL;
    if(sqlite3_exec(db, q, NULL, NULL, &msg) != SQLITE_OK) { printf("  test sql error: %s\n", msg); sqlite3_free(msg); }
  }
  sqlite3_close(db);
}

static long long
scalar(const char *path, const char *q) {
  sqlite3 *db = NULL;
  sqlite3_stmt *st = NULL;
  long long v = -1;
  if(sqlite3_open_v2(path, &db, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK && sqlite3_prepare_v2(db, q, -1, &st, NULL) == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW)
    v = sqlite3_column_int64(st, 0);
  if(st) sqlite3_finalize(st);
  sqlite3_close(db);
  return v;
}

static int
text_is(const char *path, const char *q, const char *want) {
  sqlite3 *db = NULL;
  sqlite3_stmt *st = NULL;
  int ok = 0;
  if(sqlite3_open_v2(path, &db, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK && sqlite3_prepare_v2(db, q, -1, &st, NULL) == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW) {
    const char *t = (const char *)sqlite3_column_text(st, 0);
    ok = t && !strcmp(t, want);
  }
  if(st) sqlite3_finalize(st);
  sqlite3_close(db);
  return ok;
}

static const char REAL_SCHEMA[] =
  "CREATE TABLE savedata (id INTEGER PRIMARY KEY AUTOINCREMENT NOT NULL,title_id NOT NULL, dir_name NOT NULL, main_title NOT NULL, sub_title , detail , "
  "tmp_dir_name , is_broken , user_param , blocks , free_blocks , size_kib , mtime NOT NULL, fake_broken , account_id , user_id , faked_owner , "
  "cloud_icon_url , cloud_revision , game_title_id NOT NULL, system_blocks , convert_performance , account_id_in_usb_path );"
  "CREATE INDEX savedata_index on savedata(title_id, dir_name, user_param, size_kib, mtime, game_title_id);"
  "PRAGMA user_version=11;"
  "INSERT INTO savedata VALUES (1,'PPSA01325','sce_sdmemory','Gespeicherte Daten','','','',0,0,48,8,3072,'2026-11-17T16:39:53.00Z',0,0,404100401,0,'',0,'PPSA01325',0,0,'0000000000000000');"
  "INSERT INTO savedata VALUES (6,'PPSA08395','SLOT00','Jade Ross','Fighter','Jade','',0,0,3010,1469,192640,'2026-05-25T20:03:25.00Z',0,0,404100401,0,'',0,'PPSA08395',1505,0,'0000000000000000');";

static savedb_row_t
row(const char *title, const char *dir) {
  savedb_row_t r;
  memset(&r, 0, sizeof(r));
  snprintf(r.title_id, sizeof(r.title_id), "%s", title);
  snprintf(r.dir_name, sizeof(r.dir_name), "%s", dir);
  snprintf(r.main_title, sizeof(r.main_title), "Gespeicherte Daten");
  snprintf(r.mtime, sizeof(r.mtime), "2026-11-19T07:34:00.00Z");
  r.account_id = 0x1122334455667788ull;
  r.user_id = 0x18161531;
  r.user_param = 7;
  r.blocks = 48;
  r.free_blocks = 10;
  r.size_kib = 3072;
  return r;
}

/* the slots "on the console" for savedb_add_missing_rows: a list of names */
static int
slot_in_list(const char *dir_name, void *ctx) {
  for(const char **p = ctx; *p; p++)
    if(!strcmp(*p, dir_name)) return 1;
  return 0;
}

static int
exists_(const char *p) {
  struct stat st;
  return stat(p, &st) == 0;
}

static long long
filesize(const char *p) {
  struct stat st;
  return stat(p, &st) == 0 ? (long long)st.st_size : -1;
}

int
main(int argc, char **argv) {
  snprintf(DIR_, sizeof(DIR_), "%s", argc > 1 ? argv[1] : "/tmp/ps5tm-savedb");
  char cmd[1000];
  snprintf(cmd, sizeof(cmd), "rm -rf '%s' && mkdir -p '%s'", DIR_, DIR_);
  if(system(cmd)) return 2;
  snprintf(DB, sizeof(DB), "%s/savedata.db", DIR_);
  char err[400];
  int ins = -1;

  /* --- update of an existing slot */
  sql(DB, REAL_SCHEMA);
  CHECK(scalar(DB, "select count(*) from savedata") == 2);
  CHECK(savedb_has_slot(DB, "PPSA01325", "sce_sdmemory", err, sizeof(err)) == 1);
  CHECK(savedb_has_slot(DB, "PPSA01325", "nope", err, sizeof(err)) == 0);
  savedb_row_t r = row("PPSA01325", "sce_sdmemory");
  CHECK(savedb_upsert(DB, &r, &ins, err, sizeof(err)) == 0 && ins == 0);
  CHECK(scalar(DB, "select count(*) from savedata") == 2);
  CHECK(scalar(DB, "select user_id from savedata where id=1") == 0x18161531);
  CHECK(scalar(DB, "select account_id from savedata where id=1") == 0x1122334455667788ll);
  CHECK(scalar(DB, "select user_param from savedata where id=1") == 7 && scalar(DB, "select free_blocks from savedata where id=1") == 10);
  CHECK(text_is(DB, "select mtime from savedata where id=1", "2026-11-19T07:34:00.00Z"));
  CHECK(scalar(DB, "select cloud_revision from savedata where id=1") == 0 && text_is(DB, "select game_title_id from savedata where id=1", "PPSA01325"));
  CHECK(scalar(DB, "select blocks from savedata where id=6") == 3010);                              /* the other slot is untouched */

  /* --- insert of a new slot */
  r = row("PPSA06328", "SaveData");
  CHECK(savedb_upsert(DB, &r, &ins, err, sizeof(err)) == 0 && ins == 1);
  CHECK(scalar(DB, "select count(*) from savedata") == 3 && scalar(DB, "select max(id) from savedata") > 6);
  CHECK(text_is(DB, "select game_title_id from savedata where dir_name='SaveData'", "PPSA06328"));
  CHECK(text_is(DB, "select account_id_in_usb_path from savedata where dir_name='SaveData'", "0000000000000000"));
  CHECK(scalar(DB, "select is_broken from savedata where dir_name='SaveData'") == 0);
  CHECK(savedb_check(DB, err, sizeof(err)) == 0);

  /* --- a name with quotes and umlauts goes through as it is (bound, never glued into the statement) */
  r = row("PPSA06328", "Slot'; DROP TABLE savedata;--");
  snprintf(r.main_title, sizeof(r.main_title), "Zürich's \"Spiel\" 日本語");
  CHECK(savedb_upsert(DB, &r, &ins, err, sizeof(err)) == 0 && ins == 1);
  CHECK(scalar(DB, "select count(*) from savedata") == 4);
  CHECK(text_is(DB, "select main_title from savedata where id=(select max(id) from savedata)", "Zürich's \"Spiel\" 日本語"));

  /* --- update twice: no second row */
  r = row("PPSA06328", "SaveData");
  r.blocks = 96;
  CHECK(savedb_upsert(DB, &r, &ins, err, sizeof(err)) == 0 && ins == 0 && scalar(DB, "select count(*) from savedata") == 4);
  CHECK(scalar(DB, "select blocks from savedata where dir_name='SaveData'") == 96);

  /* --- a save that another title's game uses: its id goes into the row; without one a new row takes the save's own title and an existing row keeps what it has */
  {
    char g[500];
    snprintf(g, sizeof(g), "%s/other-title.db", DIR_);
    sql(g, REAL_SCHEMA);
    r = row("PPSA06328", "SaveData");
    snprintf(r.game_title_id, sizeof(r.game_title_id), "PPSA07777");
    CHECK(savedb_upsert(g, &r, &ins, err, sizeof(err)) == 0 && ins == 1);
    CHECK(text_is(g, "select title_id from savedata where dir_name='SaveData'", "PPSA06328") && text_is(g, "select game_title_id from savedata where dir_name='SaveData'", "PPSA07777"));
    r.game_title_id[0] = 0;
    CHECK(savedb_upsert(g, &r, &ins, err, sizeof(err)) == 0 && ins == 0 && text_is(g, "select game_title_id from savedata where dir_name='SaveData'", "PPSA07777"));
    r = row("PPSA01325", "sce_sdmemory");
    snprintf(r.game_title_id, sizeof(r.game_title_id), "PPSA07777");
    CHECK(savedb_upsert(g, &r, &ins, err, sizeof(err)) == 0 && ins == 0 && text_is(g, "select game_title_id from savedata where id=1", "PPSA07777"));
    CHECK(text_is(g, "select game_title_id from savedata where id=6", "PPSA08395") && scalar(g, "select count(*) from savedata") == 3 && savedb_check(g, err, sizeof(err)) == 0);
  }

  /* --- backup */
  char bk[500];
  snprintf(bk, sizeof(bk), "%s/backup.db", DIR_);
  CHECK(savedb_backup(DB, bk, err, sizeof(err)) == 0 && filesize(bk) > 0);
  CHECK(scalar(bk, "select count(*) from savedata") == 4 && savedb_check(bk, err, sizeof(err)) == 0);
  CHECK(savedb_backup(DB, bk, err, sizeof(err)) != 0 && strstr(err, "gibt es schon"));              /* never over an existing copy */
  snprintf(bk, sizeof(bk), "%s/nothing.db", DIR_);
  CHECK(savedb_backup("/nonexistent/savedata.db", bk, err, sizeof(err)) == 0 && filesize(bk) < 0);  /* no database yet: nothing to keep */

  /* --- the database does not exist: made with the console's schema */
  char fresh[500];
  snprintf(fresh, sizeof(fresh), "%s/new/user/savedata.db", DIR_);
  r = row("PPSA09999", "SAVE0");
  CHECK(savedb_upsert(fresh, &r, &ins, err, sizeof(err)) != 0 && strstr(err, "fehlt") && !exists_(fresh));      /* its folder is not there: nothing is made, no tree of folders either */
  {
    char mk[600];
    snprintf(mk, sizeof(mk), "%s/new/user", DIR_);
    char cmd2[700];
    snprintf(cmd2, sizeof(cmd2), "mkdir -p '%s'", mk);
    if(system(cmd2)) {}
  }
  CHECK(savedb_upsert(fresh, &r, &ins, err, sizeof(err)) == 0 && ins == 1);
  CHECK(scalar(fresh, "pragma user_version") == 11 && scalar(fresh, "select count(*) from savedata") == 1);
  CHECK(scalar(fresh, "select count(*) from sqlite_master where name='savedata_index'") == 1);
  CHECK(savedb_check(fresh, err, sizeof(err)) == 0);

  /* --- a database of another shape is refused and left as it is */
  char other[500];
  snprintf(other, sizeof(other), "%s/other.db", DIR_);
  sql(other, "CREATE TABLE savedata (a, b); INSERT INTO savedata VALUES (1,2);");
  long long size_before = filesize(other);
  r = row("PPSA01325", "x");
  CHECK(savedb_upsert(other, &r, &ins, err, sizeof(err)) != 0 && strstr(err, "anderen Aufbau") && filesize(other) == size_before);
  CHECK(scalar(other, "select count(*) from savedata") == 1);
  snprintf(other, sizeof(other), "%s/empty.db", DIR_);
  sql(other, "CREATE TABLE unrelated (a);");
  CHECK(savedb_upsert(other, &r, &ins, err, sizeof(err)) != 0 && strstr(err, "anderen Aufbau"));

  /* --- not a database at all */
  snprintf(other, sizeof(other), "%s/garbage.db", DIR_);
  {
    FILE *f = fopen(other, "wb");
    char junk[5000];
    memset(junk, 0x5a, sizeof(junk));
    fwrite(junk, 1, sizeof(junk), f);
    fclose(f);
  }
  CHECK(savedb_upsert(other, &r, &ins, err, sizeof(err)) != 0);
  CHECK(savedb_check(other, err, sizeof(err)) == SAVEDB_BAD);                                   /* no database: a fault, not "could not check" */
  CHECK(savedb_has_slot(other, "a", "b", err, sizeof(err)) == -1);

  /* --- a database somebody else holds locked: a refusal after the wait, nothing changed */
  {
    sqlite3 *holder = NULL;
    sqlite3_open(DB, &holder);
    sqlite3_exec(holder, "BEGIN EXCLUSIVE", NULL, NULL, NULL);
    r = row("PPSA77777", "LOCKED");
    CHECK(savedb_upsert(DB, &r, &ins, err, sizeof(err)) != 0);
    /* busy is said, not called damage (and not an empty reason); since 19.12.2026 with an answer of its own, so that no caller takes a change back for it */
    CHECK(savedb_check(DB, err, sizeof(err)) == SAVEDB_UNKNOWN && err[0] && strstr(err, "nicht prüfen"));
    sqlite3_exec(holder, "ROLLBACK", NULL, NULL, NULL);
    sqlite3_close(holder);
    CHECK(scalar(DB, "select count(*) from savedata where dir_name='LOCKED'") == 0);
  }

  /* --- delete a title's rows (18.12.2026): every slot of it, nothing of another title, the rest of the row's numbers stay */
  {
    char d1[500], snap[500];
    snprintf(d1, sizeof(d1), "%s/del.db", DIR_);
    snprintf(snap, sizeof(snap), "%s/del-snap.db", DIR_);
    sql(d1, REAL_SCHEMA);
    sql(d1, "INSERT INTO savedata VALUES (28,'PPSA99998','AsterixSave','Asterix','Sub','Det','',0,5,96,1,6144,'2026-12-17T21:00:00.00Z',0,0,404100401,0,'',0,'PPSA99998',0,0,'0000000000000000');"
            "INSERT INTO savedata VALUES (45,'PPSA99998','sce_sdmemory','Gespeicherte Daten','','','',0,0,48,8,3072,'2026-12-17T21:05:00.00Z',0,0,404100401,0,'',0,'PPSA99998',0,0,'0000000000000000');"
            "INSERT INTO savedata VALUES (46,'PPSA99999','sce_sdmemory','Fremd','','','',0,0,48,8,3072,'2026-12-17T21:06:00.00Z',0,0,404100401,0,'',0,'PPSA99999',0,0,'0000000000000000');");
    CHECK(savedb_backup(d1, snap, err, sizeof(err)) == 0);
    int n = -1;
    CHECK(savedb_delete_title(d1, "PPSA99998", &n, err, sizeof(err)) == 0 && n == 2);
    CHECK(scalar(d1, "select count(*) from savedata where title_id='PPSA99998'") == 0);
    CHECK(scalar(d1, "select count(*) from savedata") == 3);                                     /* 1, 6 and 46 stay */
    CHECK(scalar(d1, "select count(*) from savedata where title_id='PPSA99999'") == 1);
    CHECK(savedb_check(d1, err, sizeof(err)) == 0);
    CHECK(savedb_delete_title(d1, "PPSA99998", &n, err, sizeof(err)) == 0 && n == 0);             /* again: nothing more */
    CHECK(savedb_delete_title("/nonexistent/savedata.db", "PPSA99998", &n, err, sizeof(err)) == 0 && n == 0);
    CHECK(savedb_delete_title(other, "PPSA99998", &n, err, sizeof(err)) != 0);                  /* not a database: refused */
    snprintf(other, sizeof(other), "%s/other.db", DIR_);
    CHECK(savedb_delete_title(other, "PPSA99998", &n, err, sizeof(err)) != 0 && strstr(err, "anderen Aufbau"));
    /* a name with quotes is a value, not a statement */
    CHECK(savedb_delete_title(d1, "x' OR '1'='1", &n, err, sizeof(err)) == 0 && n == 0 && scalar(d1, "select count(*) from savedata") == 3);

    /* --- the rows come back from the snapshot: only the slots that are there, every column as it was, a slot with a row stays as it is */
    const char *only_one[] = { "sce_sdmemory", NULL };
    int added = -1;
    CHECK(savedb_add_missing_rows(d1, snap, "PPSA99998", slot_in_list, (void *)only_one, &added, err, sizeof(err)) == 0 && added == 1);
    CHECK(scalar(d1, "select count(*) from savedata where title_id='PPSA99998'") == 1);
    CHECK(text_is(d1, "select dir_name from savedata where title_id='PPSA99998'", "sce_sdmemory"));
    CHECK(text_is(d1, "select mtime from savedata where title_id='PPSA99998'", "2026-12-17T21:05:00.00Z"));
    CHECK(scalar(d1, "select user_id from savedata where title_id='PPSA99998'") == 404100401);
    CHECK(text_is(d1, "select account_id_in_usb_path from savedata where title_id='PPSA99998'", "0000000000000000"));
    CHECK(scalar(d1, "select id from savedata where title_id='PPSA99998'") > 46);                 /* a new id, never the old one */
    const char *both[] = { "sce_sdmemory", "AsterixSave", NULL };
    sql(d1, "UPDATE savedata SET blocks=777 WHERE title_id='PPSA99998' AND dir_name='sce_sdmemory'");
    CHECK(savedb_add_missing_rows(d1, snap, "PPSA99998", slot_in_list, (void *)both, &added, err, sizeof(err)) == 0 && added == 1);
    CHECK(scalar(d1, "select count(*) from savedata where title_id='PPSA99998'") == 2);
    CHECK(scalar(d1, "select blocks from savedata where dir_name='sce_sdmemory' and title_id='PPSA99998'") == 777);   /* not overwritten */
    CHECK(scalar(d1, "select user_param from savedata where dir_name='AsterixSave'") == 5);
    CHECK(savedb_add_missing_rows(d1, snap, "PPSA99998", slot_in_list, (void *)both, &added, err, sizeof(err)) == 0 && added == 0);
    CHECK(savedb_check(d1, err, sizeof(err)) == 0);
    /* no snapshot: nothing, no error; a title the snapshot does not know: nothing */
    CHECK(savedb_add_missing_rows(d1, "/nonexistent/snap.db", "PPSA99998", NULL, NULL, &added, err, sizeof(err)) == 0 && added == 0);
    CHECK(savedb_add_missing_rows(d1, snap, "PPSA12345", NULL, NULL, &added, err, sizeof(err)) == 0 && added == 0);
    /* no slot on the console: the database is not even opened (a missing one is not made) */
    const char *none[] = { NULL };
    char d2[500];
    snprintf(d2, sizeof(d2), "%s/nodb/user/savedata.db", DIR_);
    CHECK(savedb_add_missing_rows(d2, snap, "PPSA99998", slot_in_list, (void *)none, &added, err, sizeof(err)) == 0 && added == 0 && !exists_(d2));
    /* the database is missing and its folder is there: made with the console's schema and the rows */
    {
      char mk[700];
      snprintf(mk, sizeof(mk), "mkdir -p '%s/nodb/user'", DIR_);
      if(system(mk)) {}
    }
    CHECK(savedb_add_missing_rows(d2, snap, "PPSA99998", slot_in_list, (void *)both, &added, err, sizeof(err)) == 0 && added == 2);
    CHECK(scalar(d2, "pragma user_version") == 11 && scalar(d2, "select count(*) from savedata") == 2 && savedb_check(d2, err, sizeof(err)) == 0);
    /* the database is held by somebody else: refused, nothing half-done */
    {
      sqlite3 *holder = NULL;
      sqlite3_open(d1, &holder);
      sqlite3_exec(holder, "BEGIN EXCLUSIVE", NULL, NULL, NULL);
      CHECK(savedb_delete_title(d1, "PPSA99998", &n, err, sizeof(err)) != 0 && n == 0);
      sqlite3_exec(holder, "ROLLBACK", NULL, NULL, NULL);
      sqlite3_close(holder);
      CHECK(scalar(d1, "select count(*) from savedata where title_id='PPSA99998'") == 2);
    }
    /* --- only the slots drop says yes to */
    const char *only_asterix[] = { "AsterixSave", NULL };
    CHECK(savedb_delete_rows(d1, "PPSA99998", slot_in_list, (void *)only_asterix, &n, err, sizeof(err)) == 0 && n == 1);
    CHECK(scalar(d1, "select count(*) from savedata where title_id='PPSA99998'") == 1 && text_is(d1, "select dir_name from savedata where title_id='PPSA99998'", "sce_sdmemory"));
    CHECK(savedb_delete_rows(d1, "PPSA99998", slot_in_list, (void *)none, &n, err, sizeof(err)) == 0 && n == 0);
    CHECK(savedb_add_missing_rows(d1, snap, "PPSA99998", slot_in_list, (void *)both, &added, err, sizeof(err)) == 0 && added == 1);

    /* --- a row that is there becomes the snapshot's when the caller says the slot's image came from that backup (19.12.2026) */
    {
      const char *renew_one[] = { "sce_sdmemory", NULL };
      int renewed = -1;
      sql(d1, "UPDATE savedata SET blocks=777, is_broken=1, mtime='2027-01-01T00:00:00.00Z' WHERE title_id='PPSA99998'");
      const long long id_before = scalar(d1, "select id from savedata where title_id='PPSA99998' and dir_name='sce_sdmemory'");
      CHECK(savedb_take_rows(d1, snap, "PPSA99998", slot_in_list, (void *)both, slot_in_list, (void *)renew_one, &added, &renewed, err, sizeof(err)) == 0 &&
            added == 0 && renewed == 1);
      CHECK(scalar(d1, "select blocks from savedata where title_id='PPSA99998' and dir_name='sce_sdmemory'") == 48);
      CHECK(scalar(d1, "select is_broken from savedata where title_id='PPSA99998' and dir_name='sce_sdmemory'") == 0);
      CHECK(text_is(d1, "select mtime from savedata where title_id='PPSA99998' and dir_name='sce_sdmemory'", "2026-12-17T21:05:00.00Z"));
      CHECK(scalar(d1, "select id from savedata where title_id='PPSA99998' and dir_name='sce_sdmemory'") == id_before);     /* the row keeps its id */
      CHECK(scalar(d1, "select blocks from savedata where dir_name='AsterixSave'") == 777);       /* not asked for: as it was */
      CHECK(scalar(d1, "select is_broken from savedata where dir_name='AsterixSave'") == 1);
      CHECK(scalar(d1, "select blocks from savedata where title_id='PPSA99999'") == 48);          /* another title: never */
      CHECK(scalar(d1, "select count(*) from savedata where title_id='PPSA99998'") == 2 && savedb_check(d1, err, sizeof(err)) == 0);
      /* a slot that is not on the console is not renewed either */
      sql(d1, "UPDATE savedata SET blocks=5 WHERE title_id='PPSA99998' AND dir_name='AsterixSave'");
      const char *renew_other[] = { "AsterixSave", NULL };
      CHECK(savedb_take_rows(d1, snap, "PPSA99998", slot_in_list, (void *)only_one, slot_in_list, (void *)renew_other, &added, &renewed, err, sizeof(err)) == 0 &&
            added == 0 && renewed == 0 && scalar(d1, "select blocks from savedata where dir_name='AsterixSave'") == 5);
    }

    /* --- a database of a later firmware with one column more or less: rows can still be removed (the delete names three columns), but nothing is
       written into a table whose columns the app does not know (19.12.2026: the stricter check refused the delete, and the rows stayed) */
    {
      char d3[500];
      snprintf(d3, sizeof(d3), "%s/newer.db", DIR_);
      sql(d3, "CREATE TABLE savedata (id INTEGER PRIMARY KEY AUTOINCREMENT NOT NULL, title_id NOT NULL, dir_name NOT NULL, main_title NOT NULL, mtime NOT NULL, new_thing);"
              "INSERT INTO savedata VALUES (1,'PPSA99998','A','x','t',1);"
              "INSERT INTO savedata VALUES (2,'PPSA99998','B','x','t',1);"
              "INSERT INTO savedata VALUES (3,'PPSA11111','A','x','t',1);");
      const char *only_a[] = { "A", NULL };
      CHECK(savedb_delete_rows(d3, "PPSA99998", slot_in_list, (void *)only_a, &n, err, sizeof(err)) == 0 && n == 1);
      CHECK(scalar(d3, "select count(*) from savedata") == 2 && scalar(d3, "select count(*) from savedata where title_id='PPSA11111'") == 1);
      CHECK(savedb_add_missing_rows(d3, snap, "PPSA99998", slot_in_list, (void *)both, &added, err, sizeof(err)) != 0 && strstr(err, "anderen Aufbau"));
      CHECK(scalar(d3, "select count(*) from savedata") == 2);
      r = row("PPSA99998", "C");
      CHECK(savedb_upsert(d3, &r, &ins, err, sizeof(err)) != 0 && strstr(err, "anderen Aufbau"));
    }

    /* --- a snapshot somebody prepared: a trigger or a view in it does nothing in the app (trusted_schema off), the rows still come */
    {
      char evil[500], d4[500];
      snprintf(evil, sizeof(evil), "%s/evil-snap.db", DIR_);
      snprintf(d4, sizeof(d4), "%s/d4.db", DIR_);
      CHECK(savedb_backup(snap, evil, err, sizeof(err)) == 0);
      sql(evil, "CREATE TABLE loot (x); CREATE TRIGGER t1 AFTER INSERT ON savedata BEGIN INSERT INTO loot VALUES (1); END;");
      sql(d4, REAL_SCHEMA);
      CHECK(savedb_add_missing_rows(d4, evil, "PPSA99998", slot_in_list, (void *)both, &added, err, sizeof(err)) == 0 && added == 2);
      CHECK(scalar(d4, "select count(*) from sqlite_master where name='loot' or name='t1'") == 0);   /* nothing of the snapshot's schema comes along */
      CHECK(savedb_check(d4, err, sizeof(err)) == 0);
    }

    /* --- put back from a copy: the database is the copy again */
    CHECK(savedb_delete_title(d1, "PPSA99998", &n, err, sizeof(err)) == 0 && n == 2);
    CHECK(savedb_put_back(d1, snap, err, sizeof(err)) == 0);
    CHECK(scalar(d1, "select count(*) from savedata") == 5 && scalar(d1, "select id from savedata where dir_name='AsterixSave'") == 28);
    CHECK(savedb_check(d1, err, sizeof(err)) == 0);
    CHECK(savedb_put_back(d1, "/nonexistent/snap.db", err, sizeof(err)) != 0 && scalar(d1, "select count(*) from savedata") == 5);
  }

  snprintf(cmd, sizeof(cmd), "rm -rf '%s'", DIR_);
  if(system(cmd)) {}
  printf("%d checks, %d failed\n", g_n, g_fail);
  return g_fail ? 1 : 0;
}
