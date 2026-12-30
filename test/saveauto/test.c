/* Host test of the automatic backup after a game ends, of "keep only the newest N" and of the saves of ProsperoEden (src/savebackup.c, 07.12.2026).
   The console's folders are redirected into the work folder (see run.sh); the checksums are the real ones of src/checkfile.c. The watcher is not
   started: the test calls ps5tm_saves_auto_tick with times of its own. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "cJSON.h"
#include "ps5tm.h"
#include "savedb.h"
#include "sqlite3/sqlite3.h"

#undef pthread_create

static int g_fail, g_n;
#define CHECK(c) do { g_n++; if(!(c)) { g_fail++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while(0)

static char ROOT[300], HOME_[330], INT_[330], PE[330], PESAVE[500], BK[400];
static const char *UID = "18161531";
static const uint64_t ACC = 0x1122334455667788ull;

/* ------------------------------------------------------------------ what the app expects of the rest of the program */
static volatile int g_game;
static int g_asked;                                                /* how often the running game was asked for */
void ps5tm_saves_auto_test_restart(void);
static char g_game_id[16] = "PPSA04242";
static char g_vol[40] = "/user";
static int g_hist_auto;

int ps5tm_thread_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *x) { return pthread_create(t, a, f, x); }
void ps5tm_log(const char *level, const char *code, const char *fmt, ...) { (void)level; (void)code; (void)fmt; }
uint64_t ps5tm_mono_ms(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000; }
void ps5tm_powerguard_hold(void) {}
static int g_eject_quiet;                               /* a USB drive is being ejected (sa_start waits) */
int ps5tm_usbeject_quiet(void) { return g_eject_quiet; }
int ps5tm_usbeject_settling(const char *path) { (void)path; return 0; }
int ps5tm_drive_enter(const char *path) { (void)path; return -1; }
int ps5tm_path_drive_present(const char *path) { (void)path; return 1; }
void ps5tm_drive_leave(int token) { (void)token; }
void ps5tm_powerguard_release(void) {}
int ps5tm_jobs_busy_except(int self, int flags, char *why, size_t n) { (void)self; (void)flags; (void)why; (void)n; return 0; }
int ps5tm_procmgr_appinfo_ready(void) { return 0; }
int ps5tm_procmgr_game_title(uint32_t id, char *out, size_t n) { (void)id; (void)out; (void)n; return -1; }
void ps5tm_gamestate_get(ps5tm_gamestate_t *o) { g_asked++; memset(o, 0, sizeof(*o)); if(g_game) snprintf(o->title_id, sizeof(o->title_id), "%s", g_game_id); }
struct cJSON *ps5tm_library_json(void) { return NULL; }
void ps5tm_sysinfo_get(ps5tm_sysinfo_t *o) {
  memset(o, 0, sizeof(*o));
  snprintf(o->model, sizeof(o->model), "CFI-TEST");
  snprintf(o->serial_masked, sizeof(o->serial_masked), "••••0001");
  snprintf(o->volumes[0].path, sizeof(o->volumes[0].path), "%s", g_vol);
  snprintf(o->volumes[0].label, sizeof(o->volumes[0].label), "Interner Speicher");
  o->volumes[0].free_bytes = 1ull << 34;
  o->volume_count = 1;
}
int ps5tm_account_list(ps5tm_account_entry_t *out, int max) {
  if(max < 1) return 0;
  memset(&out[0], 0, sizeof(out[0]));
  out[0].slot = 1;
  snprintf(out[0].name, sizeof(out[0].name), "Tester");
  out[0].id = ACC;
  return 1;
}
void ps5tm_hist_add(const char *kind, const char *title, const char *detail, const char *result, const char *error, uint64_t bytes, uint64_t ms) {
  (void)title; (void)detail; (void)result; (void)error; (void)bytes; (void)ms;
  if(!strcmp(kind, "saves_auto")) g_hist_auto++;
}

/* ------------------------------------------------------------------ files */
static void
mkdirs(const char *path) {
  char t[800];
  snprintf(t, sizeof(t), "%s", path);
  for(char *p = t + 1; *p; p++) if(*p == '/') { *p = 0; mkdir(t, 0755); *p = '/'; }
  mkdir(t, 0755);
}

static void
rmtree(const char *path) {
  char cmd[900];
  snprintf(cmd, sizeof(cmd), "rm -rf '%s'", path);
  if(system(cmd)) {}
}

static void
wfile(const char *path, const char *text) {
  char dir[800];
  snprintf(dir, sizeof(dir), "%s", path);
  char *s = strrchr(dir, '/');
  if(s) { *s = 0; mkdirs(dir); }
  FILE *f = fopen(path, "wb");
  if(f) { fputs(text, f); fclose(f); }
}

static int
rfile_is(const char *path, const char *text) {
  char b[256] = {0};
  FILE *f = fopen(path, "rb");
  if(!f) return 0;
  const size_t n = fread(b, 1, sizeof(b) - 1, f);
  fclose(f);
  return n == strlen(text) && !memcmp(b, text, n);
}

static int
exists(const char *p) { struct stat st; return stat(p, &st) == 0; }

/* the backup folders whose name holds `part` */
static unsigned
count_dirs(const char *part) {
  DIR *d = opendir(BK);
  if(!d) return 0;
  unsigned n = 0;
  struct dirent *e;
  while((e = readdir(d)) != NULL) if(e->d_name[0] != '.' && strstr(e->d_name, part)) n++;
  closedir(d);
  return n;
}

static void
wait_job(char *state, size_t sn, char *path, size_t pn) {
  for(int i = 0; i < 4000 && ps5tm_saves_busy(); i++) usleep(5000);
  cJSON *j = ps5tm_saves_job_json();
  const cJSON *s = cJSON_GetObjectItem(j, "state"), *p = cJSON_GetObjectItem(j, "path");
  snprintf(state, sn, "%s", cJSON_IsString(s) ? s->valuestring : "?");
  if(path) snprintf(path, pn, "%s", cJSON_IsString(p) ? p->valuestring : "");
  cJSON_Delete(j);
  usleep(20000);
}

/* the entries of a folder, 0 when it is not there */
static unsigned
count_entries(const char *dir) {
  DIR *d = opendir(dir);
  unsigned n = 0;
  struct dirent *e;
  while(d && (e = readdir(d)) != NULL)
    if(strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) n++;
  if(d) closedir(d);
  return n;
}

/* a text field of the job ("" when there is none) */
static void
job_str(const char *key, char *out, size_t n) {
  cJSON *j = ps5tm_saves_job_json();
  const cJSON *v = cJSON_GetObjectItem(j, key);
  snprintf(out, n, "%s", cJSON_IsString(v) ? v->valuestring : "");
  cJSON_Delete(j);
}

static long long
db_count(const char *db, const char *title) {
  sqlite3 *h = NULL;
  sqlite3_stmt *st = NULL;
  long long v = -1;
  if(sqlite3_open_v2(db, &h, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK &&
     sqlite3_prepare_v2(h, "select count(*) from savedata where title_id=?1", -1, &st, NULL) == SQLITE_OK) {
    sqlite3_bind_text(st, 1, title, -1, SQLITE_STATIC);
    if(sqlite3_step(st) == SQLITE_ROW) v = sqlite3_column_int64(st, 0);
  }
  if(st) sqlite3_finalize(st);
  sqlite3_close(h);
  return v;
}

/* the delete takes the title's rows of the console's save database along, its undo copy keeps a snapshot, and putting that copy back
   brings the rows back for the slots that are there (18.12.2026) */
static void
delete_with_rows(void) {
  char p[900], err[800], state[24], undo[700], note[1200], db[1000];
  const char *T = "PPSA05555";
  char g2[600], g2m[600];
  snprintf(g2, sizeof(g2), "%s/%s/savedata_prospero/%s", HOME_, UID, T);
  snprintf(g2m, sizeof(g2m), "%s/%s/savedata_prospero_meta/user/%s", HOME_, UID, T);
  snprintf(p, sizeof(p), "%s/sdimg_SAVE1", g2); wfile(p, "eins");
  snprintf(p, sizeof(p), "%s/sdimg_SAVE2", g2); wfile(p, "zwei");
  snprintf(p, sizeof(p), "%s/SAVE1/param.sfo", g2m); wfile(p, "sfo1");
  snprintf(p, sizeof(p), "%s/system/savedata_prospero/%s/db/user", ROOT, UID); mkdirs(p);
  snprintf(db, sizeof(db), "%s/savedata.db", p);
  {
    sqlite3 *h = NULL;
    CHECK(sqlite3_open(db, &h) == SQLITE_OK);
    CHECK(sqlite3_exec(h,
      "CREATE TABLE savedata (id INTEGER PRIMARY KEY AUTOINCREMENT NOT NULL,title_id NOT NULL, dir_name NOT NULL, main_title NOT NULL, sub_title , detail , "
      "tmp_dir_name , is_broken , user_param , blocks , free_blocks , size_kib , mtime NOT NULL, fake_broken , account_id , user_id , faked_owner , "
      "cloud_icon_url , cloud_revision , game_title_id NOT NULL, system_blocks , convert_performance , account_id_in_usb_path );"
      "CREATE INDEX savedata_index on savedata(title_id, dir_name, user_param, size_kib, mtime, game_title_id);"
      "PRAGMA user_version=11;"
      "INSERT INTO savedata VALUES (1,'PPSA04242','SLOT0','Gespeicherte Daten','','','',0,0,48,8,3072,'2026-12-17T16:39:53.00Z',0,0,404100401,0,'',0,'PPSA04242',0,0,'0000000000000000');"
      "INSERT INTO savedata VALUES (2,'PPSA05555','SAVE1','Eins','','','',0,0,48,8,3072,'2026-12-17T16:40:00.00Z',0,0,404100401,0,'',0,'PPSA05555',0,0,'0000000000000000');"
      "INSERT INTO savedata VALUES (3,'PPSA05555','SAVE2','Zwei','','','',0,0,48,8,3072,'2026-12-17T16:41:00.00Z',0,0,404100401,0,'',0,'PPSA05555',0,0,'0000000000000000');",
      NULL, NULL, NULL) == SQLITE_OK);
    sqlite3_close(h);
  }

  /* delete with a copy first: folders and rows go, the other title's row stays */
  CHECK(ps5tm_saves_delete_start(UID, T, "/user", 0, err, sizeof(err)) == 200);
  wait_job(state, sizeof(state), NULL, 0);
  CHECK(!strcmp(state, "done"));
  job_str("undo", undo, sizeof(undo));
  job_str("note", note, sizeof(note));
  CHECK(undo[0] && !note[0]);
  CHECK(!exists(g2) && !exists(g2m));
  CHECK(db_count(db, T) == 0 && db_count(db, "PPSA04242") == 1);
  CHECK(savedb_check(db, err, sizeof(err)) == 0);
  snprintf(p, sizeof(p), "%s/system/%s/prospero/db/user/savedata.db", undo, UID);
  CHECK(exists(p) && db_count(p, T) == 2);                                     /* the snapshot of the undo copy has the rows */
  snprintf(p, sizeof(p), "%s/data/savexport/db-backup", ROOT);
  CHECK(count_entries(p) == 0);                                                /* the copy before the change went once all was well */

  /* putting the copy back: files and both rows are back, with their names and times */
  CHECK(ps5tm_saves_restore_start(undo, UID, T, err, sizeof(err)) == 200);
  wait_job(state, sizeof(state), NULL, 0);
  CHECK(!strcmp(state, "done"));
  snprintf(p, sizeof(p), "%s/sdimg_SAVE2", g2);
  CHECK(rfile_is(p, "zwei"));
  CHECK(db_count(db, T) == 2 && db_count(db, "PPSA04242") == 1);
  CHECK(savedb_has_slot(db, T, "SAVE1", err, sizeof(err)) == 1 && savedb_has_slot(db, T, "SAVE2", err, sizeof(err)) == 1);
  CHECK(savedb_check(db, err, sizeof(err)) == 0);
  /* again: the rows are there, nothing doubles */
  CHECK(ps5tm_saves_restore_start(undo, UID, T, err, sizeof(err)) == 200);
  wait_job(state, sizeof(state), NULL, 0);
  CHECK(!strcmp(state, "done") && db_count(db, T) == 2);

  /* a slot that is not on the console after the restore gets no row: SAVE2's image goes before the next copy, its row stays in the snapshot */
  char undo2[700], undo3[700];
  snprintf(p, sizeof(p), "%s/sdimg_SAVE2", g2);
  CHECK(unlink(p) == 0);
  CHECK(ps5tm_saves_delete_start(UID, T, "/user", 0, err, sizeof(err)) == 200);
  wait_job(state, sizeof(state), NULL, 0);
  CHECK(!strcmp(state, "done"));
  job_str("undo", undo2, sizeof(undo2));
  CHECK(undo2[0] && strcmp(undo2, undo) && db_count(db, T) == 0);
  snprintf(p, sizeof(p), "%s/system/%s/prospero/db/user/savedata.db", undo2, UID);
  CHECK(db_count(p, T) == 2);
  CHECK(ps5tm_saves_restore_start(undo2, UID, T, err, sizeof(err)) == 200);
  wait_job(state, sizeof(state), NULL, 0);
  CHECK(!strcmp(state, "done") && db_count(db, T) == 1);
  CHECK(savedb_has_slot(db, T, "SAVE1", err, sizeof(err)) == 1 && savedb_has_slot(db, T, "SAVE2", err, sizeof(err)) == 0);

  /* a restore that removes a slot the backup does not have (step 7b) takes that slot's row out too; the other title's row and SAVE1's stay */
  snprintf(p, sizeof(p), "%s/sdimg_SAVE2", g2); wfile(p, "zwei neu");
  snprintf(p, sizeof(p), "%s/SAVE2.bin", g2); wfile(p, "kopf");
  {
    sqlite3 *h = NULL;
    sqlite3_open(db, &h);
    sqlite3_exec(h, "INSERT INTO savedata (title_id, dir_name, main_title, mtime, game_title_id) VALUES ('PPSA05555','SAVE2','Neu','2026-12-18T10:00:00.00Z','PPSA05555');"
                    "INSERT INTO savedata (title_id, dir_name, main_title, mtime, game_title_id) VALUES ('PPSA05555','SAVE3','Ohne Bild','2026-12-18T10:00:00.00Z','PPSA05555');",
                 NULL, NULL, NULL);
    sqlite3_close(h);
  }
  CHECK(db_count(db, T) == 3);
  CHECK(ps5tm_saves_restore_start(undo2, UID, T, err, sizeof(err)) == 200);
  wait_job(state, sizeof(state), NULL, 0);
  CHECK(!strcmp(state, "done"));
  snprintf(p, sizeof(p), "%s/sdimg_SAVE2", g2);
  CHECK(!exists(p));
  CHECK(savedb_has_slot(db, T, "SAVE2", err, sizeof(err)) == 0 && savedb_has_slot(db, T, "SAVE1", err, sizeof(err)) == 1);
  CHECK(savedb_has_slot(db, T, "SAVE3", err, sizeof(err)) == 1);                /* a row whose image this restore did not remove stays */
  CHECK(db_count(db, "PPSA04242") == 1);
  {
    sqlite3 *h = NULL;
    sqlite3_open(db, &h);
    sqlite3_exec(h, "DELETE FROM savedata WHERE dir_name='SAVE3'", NULL, NULL, NULL);
    sqlite3_close(h);
  }

  /* a snapshot that changed after the backup is not used: the files come back, the rows do not, and the note says so */
  CHECK(ps5tm_saves_delete_start(UID, T, "/user", 0, err, sizeof(err)) == 200);
  wait_job(state, sizeof(state), NULL, 0);
  CHECK(!strcmp(state, "done"));
  job_str("undo", undo3, sizeof(undo3));
  CHECK(undo3[0] && db_count(db, T) == 0);
  snprintf(p, sizeof(p), "%s/system/%s/prospero/db/user/savedata.db", undo3, UID);
  {
    FILE *f = fopen(p, "ab");
    CHECK(f != NULL);
    if(f) { fputc('x', f); fclose(f); }
  }
  CHECK(ps5tm_saves_restore_start(undo3, UID, T, err, sizeof(err)) == 200);
  wait_job(state, sizeof(state), NULL, 0);
  CHECK(!strcmp(state, "done"));
  job_str("note", note, sizeof(note));
  CHECK(strstr(note, "nicht mehr in Ordnung") != NULL);
  snprintf(p, sizeof(p), "%s/sdimg_SAVE1", g2);
  CHECK(rfile_is(p, "eins") && db_count(db, T) == 0);
  /* the first copy still brings them, now for the slots there */
  CHECK(ps5tm_saves_restore_start(undo, UID, T, err, sizeof(err)) == 200);
  wait_job(state, sizeof(state), NULL, 0);
  CHECK(!strcmp(state, "done") && db_count(db, T) == 2);

  /* the database cannot be changed (another shape: since 19.12.2026 only the three columns the delete names count, so one of those is renamed):
     the saves are deleted all the same, the rows stay, the note says it */
  {
    sqlite3 *h = NULL;
    sqlite3_open(db, &h);
    sqlite3_exec(h, "DROP INDEX savedata_index", NULL, NULL, NULL);
    sqlite3_exec(h, "ALTER TABLE savedata RENAME COLUMN dir_name TO dir_name_x", NULL, NULL, NULL);
    sqlite3_close(h);
  }
  CHECK(ps5tm_saves_delete_start(UID, T, NULL, 1, err, sizeof(err)) == 200);
  wait_job(state, sizeof(state), NULL, 0);
  CHECK(!strcmp(state, "done"));
  job_str("note", note, sizeof(note));
  CHECK(strstr(note, "Liste der Konsole blieb stehen") != NULL);
  CHECK(!exists(g2) && db_count(db, T) == 2);
  {
    sqlite3 *h = NULL;
    sqlite3_open(db, &h);
    sqlite3_exec(h, "ALTER TABLE savedata RENAME COLUMN dir_name_x TO dir_name", NULL, NULL, NULL);
    sqlite3_exec(h, "CREATE INDEX savedata_index on savedata(title_id, dir_name, user_param, size_kib, mtime, game_title_id)", NULL, NULL, NULL);
    sqlite3_close(h);
  }
  /* a PS4 title: its rows are in the other database (/system_data/savedata/<user>/db/user/savedata.db); the backup takes it through SQLite's own
     backup, as the PS5 titles' one (review 18.12.2026) */
  {
    const char *T4 = "CUSA05555";
    char g4[600], db4[1000], u4[700];
    snprintf(g4, sizeof(g4), "%s/%s/savedata/%s", HOME_, UID, T4);
    snprintf(p, sizeof(p), "%s/sdimg_GAME0", g4); wfile(p, "ps4 bild");
    snprintf(p, sizeof(p), "%s/GAME0.bin", g4); wfile(p, "ps4 kopf");
    snprintf(p, sizeof(p), "%s/sysave/%s/db/user", ROOT, UID); mkdirs(p);
    snprintf(db4, sizeof(db4), "%s/savedata.db", p);
    sqlite3 *h = NULL;
    CHECK(sqlite3_open(db4, &h) == SQLITE_OK);
    CHECK(sqlite3_exec(h,
      "CREATE TABLE savedata (id INTEGER PRIMARY KEY AUTOINCREMENT NOT NULL,title_id NOT NULL, dir_name NOT NULL, main_title NOT NULL, sub_title , detail , "
      "tmp_dir_name , is_broken , user_param , blocks , free_blocks , size_kib , mtime NOT NULL, fake_broken , account_id , user_id , faked_owner , "
      "cloud_icon_url , cloud_revision , game_title_id NOT NULL, system_blocks , convert_performance , account_id_in_usb_path );"
      "CREATE INDEX savedata_index on savedata(title_id, dir_name, user_param, size_kib, mtime, game_title_id);"
      "PRAGMA user_version=11;"
      "INSERT INTO savedata VALUES (1,'CUSA00775','autoSaveData','Auto','','','',0,0,48,8,3072,'2026-12-17T16:39:53.00Z',0,0,404100401,0,'',0,'CUSA00775',0,0,'0000000000000000');"
      "INSERT INTO savedata VALUES (2,'CUSA05555','GAME0','Spiel','','','',0,0,48,8,3072,'2026-12-17T16:40:00.00Z',0,0,404100401,0,'',0,'CUSA05555',0,0,'0000000000000000');",
      NULL, NULL, NULL) == SQLITE_OK);
    sqlite3_close(h);
    CHECK(ps5tm_saves_delete_start(UID, T4, "/user", 0, err, sizeof(err)) == 200);
    wait_job(state, sizeof(state), NULL, 0);
    CHECK(!strcmp(state, "done"));
    job_str("undo", u4, sizeof(u4));
    CHECK(u4[0] && !exists(g4) && db_count(db4, T4) == 0 && db_count(db4, "CUSA00775") == 1);
    snprintf(p, sizeof(p), "%s/system/%s/db/user/savedata.db", u4, UID);
    CHECK(db_count(p, T4) == 1);
    CHECK(ps5tm_saves_restore_start(u4, UID, T4, err, sizeof(err)) == 200);
    wait_job(state, sizeof(state), NULL, 0);
    CHECK(!strcmp(state, "done"));
    snprintf(p, sizeof(p), "%s/GAME0.bin", g4);
    CHECK(rfile_is(p, "ps4 kopf") && db_count(db4, T4) == 1 && db_count(db4, "CUSA00775") == 1);
    CHECK(savedb_check(db4, err, sizeof(err)) == 0);
    CHECK(db_count(db, T4) == 0);                                                 /* nothing of it in the PS5 titles' database */
  }

  /* without a copy first and with a database in order: the rows go */
  snprintf(p, sizeof(p), "%s/sdimg_SAVE1", g2); wfile(p, "eins");
  CHECK(ps5tm_saves_delete_start(UID, T, NULL, 1, err, sizeof(err)) == 200);
  wait_job(state, sizeof(state), NULL, 0);
  CHECK(!strcmp(state, "done") && db_count(db, T) == 0 && db_count(db, "PPSA04242") == 1);
}

/* what db_rows_change calls between its change and its check (run.sh): the test can take the database away for the check, as the console does */
static sqlite3 *g_holder;
static int g_hold_next;
void
sv_test_after_change(const char *dbp) {
  if(!g_hold_next) return;
  g_hold_next = 0;
  if(sqlite3_open(dbp, &g_holder) == SQLITE_OK) sqlite3_exec(g_holder, "BEGIN EXCLUSIVE", NULL, NULL, NULL);
}

static long long
db_num(const char *db, const char *q) {
  sqlite3 *h = NULL;
  sqlite3_stmt *st = NULL;
  long long v = -1;
  if(sqlite3_open_v2(db, &h, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK && sqlite3_prepare_v2(h, q, -1, &st, NULL) == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW)
    v = sqlite3_column_int64(st, 0);
  if(st) sqlite3_finalize(st);
  sqlite3_close(h);
  return v;
}

static void
db_exec(const char *db, const char *q) {
  sqlite3 *h = NULL;
  sqlite3_open(db, &h);
  if(sqlite3_exec(h, q, NULL, NULL, NULL) != SQLITE_OK) printf("  test sql error: %s\n", sqlite3_errmsg(h));
  sqlite3_close(h);
}

/* What the review of 19.12.2026 changed around the rows of the console's save database: the file manager's delete, a database the console holds,
   a database at fault before the change, a backup without a snapshot, and the rows of saves a restore put back. */
static void
rows_after_review(void) {
  char p[1000], err[800], state[24], note[1400], db[1000], undo[700], bk[700];
  const char *T = "PPSA06666";
  char g[600], gm[600], dbb[700];
  snprintf(g, sizeof(g), "%s/%s/savedata_prospero/%s", HOME_, UID, T);
  snprintf(gm, sizeof(gm), "%s/%s/savedata_prospero_meta/user/%s", HOME_, UID, T);
  snprintf(db, sizeof(db), "%s/system/savedata_prospero/%s/db/user/savedata.db", ROOT, UID);
  snprintf(dbb, sizeof(dbb), "%s/data/savexport/db-backup", ROOT);
  snprintf(p, sizeof(p), "%s/sdimg_A", g); wfile(p, "a");
  snprintf(p, sizeof(p), "%s/sdimg_B", g); wfile(p, "b");
  snprintf(p, sizeof(p), "%s/A/param.sfo", gm); wfile(p, "sfoa");
  db_exec(db, "INSERT INTO savedata (title_id, dir_name, main_title, mtime, game_title_id, blocks) VALUES ('PPSA06666','A','Stand A','2026-12-19T08:00:00.00Z','PPSA06666',10);"
              "INSERT INTO savedata (title_id, dir_name, main_title, mtime, game_title_id, blocks) VALUES ('PPSA06666','B','Stand B','2026-12-19T08:01:00.00Z','PPSA06666',20);");
  const long long others = db_count(db, "PPSA04242");

  /* ---- the file manager deleted one save's image: its row goes, the other save's and the other title's stay */
  snprintf(p, sizeof(p), "%s/sdimg_B", g);
  CHECK(unlink(p) == 0);
  CHECK(ps5tm_saves_rows_follow(p, note, sizeof(note)) == 1 && !note[0]);
  CHECK(savedb_has_slot(db, T, "A", err, sizeof(err)) == 1 && savedb_has_slot(db, T, "B", err, sizeof(err)) == 0 && db_count(db, "PPSA04242") == others);
  CHECK(count_entries(dbb) == 0 && savedb_check(db, err, sizeof(err)) == 0);
  CHECK(ps5tm_saves_rows_follow(p, note, sizeof(note)) == 0);                      /* again: nothing more */
  /* paths that are no save folder of a title: nothing is looked at */
  snprintf(p, sizeof(p), "%s/%s/savedata_prospero", HOME_, UID);
  CHECK(ps5tm_saves_rows_follow(p, note, sizeof(note)) == 0);
  snprintf(p, sizeof(p), "%s/%s/savedata_prospero/%sX/sdimg_A", HOME_, UID, T);
  CHECK(ps5tm_saves_rows_follow(p, note, sizeof(note)) == 0);
  snprintf(p, sizeof(p), "%s/%s/screenshots/%s/sdimg_A", HOME_, UID, T);
  CHECK(ps5tm_saves_rows_follow(p, note, sizeof(note)) == 0);
  CHECK(ps5tm_saves_rows_follow("/mnt/usb0/PPSA06666", note, sizeof(note)) == 0 && ps5tm_saves_rows_follow(NULL, note, sizeof(note)) == 0);
  CHECK(savedb_has_slot(db, T, "A", err, sizeof(err)) == 1);
  /* the game itself runs: nothing is taken out (it may be making a save: the row first, then the image), and that is said */
  db_exec(db, "INSERT INTO savedata (title_id, dir_name, main_title, mtime, game_title_id) VALUES ('PPSA06666','NEU','im Entstehen','2026-12-19T08:02:00.00Z','PPSA06666');");
  snprintf(g_game_id, sizeof(g_game_id), "%s", T);
  g_game = 1;
  snprintf(p, sizeof(p), "%s/sdimg_B", g);
  CHECK(ps5tm_saves_rows_follow(p, note, sizeof(note)) == -1 && strstr(note, "läuft gerade") && strstr(note, "Liste der Konsole blieb stehen"));
  CHECK(savedb_has_slot(db, T, "NEU", err, sizeof(err)) == 1);
  g_game = 0;
  snprintf(g_game_id, sizeof(g_game_id), "PPSA04242");
  /* the folder of a user that cannot be read (here: is not there) says nothing about its saves: the rows stay */
  {
    char db9[1000], d9[900];
    snprintf(d9, sizeof(d9), "%s/system/savedata_prospero/19999999/db/user", ROOT); mkdirs(d9);
    snprintf(db9, sizeof(db9), "%s/savedata.db", d9);
    CHECK(savedb_backup(db, db9, err, sizeof(err)) == 0);
    snprintf(p, sizeof(p), "%s/19999999/savedata_prospero/%s", HOME_, T);
    CHECK(ps5tm_saves_rows_follow(p, note, sizeof(note)) == 0 && db_count(db9, T) == 2);
  }
  /* the whole folder of the title deleted: every row of it goes */
  snprintf(p, sizeof(p), "rm -rf '%s'", g);
  if(system(p)) {}
  CHECK(ps5tm_saves_rows_follow(g, note, sizeof(note)) == 2 && db_count(db, T) == 0 && db_count(db, "PPSA04242") == others);

  /* ---- the console holds the database when the change is to be checked: the committed change stays, nothing is laid over the database, the job
     says nothing of damage, and the copy from before stays for the user (until 19.12.2026: everything put back, and "war danach nicht in Ordnung") */
  snprintf(p, sizeof(p), "%s/sdimg_A", g); wfile(p, "a");
  db_exec(db, "INSERT INTO savedata (title_id, dir_name, main_title, mtime, game_title_id, blocks) VALUES ('PPSA06666','A','Stand A','2026-12-19T08:00:00.00Z','PPSA06666',10);");
  g_hold_next = 1;
  CHECK(ps5tm_saves_delete_start(UID, T, "/user", 0, err, sizeof(err)) == 200);
  wait_job(state, sizeof(state), NULL, 0);
  CHECK(g_holder != NULL);
  if(g_holder) { sqlite3_exec(g_holder, "ROLLBACK", NULL, NULL, NULL); sqlite3_close(g_holder); g_holder = NULL; }
  job_str("note", note, sizeof(note));
  job_str("undo", undo, sizeof(undo));
  CHECK(!strcmp(state, "done") && !strstr(note, "nicht in Ordnung") && !exists(g));
  CHECK(db_count(db, T) == 0 && db_count(db, "PPSA04242") == others && savedb_check(db, err, sizeof(err)) == 0);
  CHECK(count_entries(dbb) == 1);                                                  /* the copy from before the change is kept */
  snprintf(p, sizeof(p), "rm -rf '%s'", dbb);
  if(system(p)) {}

  /* ---- the restore's own copy of the state before ("vor-Zurueckspielen") has the database since 19.12.2026: taking a restore back brings the row of a
     save that restore removed. Before: the image came back without its row, and the job said nothing. */
  CHECK(ps5tm_saves_restore_start(undo, UID, T, err, sizeof(err)) == 200);         /* A is back, with its row */
  wait_job(state, sizeof(state), NULL, 0);
  CHECK(!strcmp(state, "done") && savedb_has_slot(db, T, "A", err, sizeof(err)) == 1);
  snprintf(p, sizeof(p), "%s/sdimg_C", g); wfile(p, "c neu");                      /* a newer save the backup does not know */
  /* the console's own copy of it: never in its list, so never "without an entry" (Slim, 22.12.2026: every save of the kind sce_sdmemory was called that) */
  snprintf(p, sizeof(p), "%s/sdimg_sce_bu_C", g); wfile(p, "c kopie");
  db_exec(db, "INSERT INTO savedata (title_id, dir_name, main_title, mtime, game_title_id, blocks) VALUES ('PPSA06666','C','Stand C','2026-12-19T09:00:00.00Z','PPSA06666',30);");
  CHECK(ps5tm_saves_restore_start(undo, UID, T, err, sizeof(err)) == 200);         /* removes C and its row */
  wait_job(state, sizeof(state), NULL, 0);
  job_str("undo", bk, sizeof(bk));
  CHECK(!strcmp(state, "done") && bk[0] && strstr(bk, "vor-Zurueckspielen") && savedb_has_slot(db, T, "C", err, sizeof(err)) == 0);
  snprintf(p, sizeof(p), "%s/sdimg_C", g);
  CHECK(!exists(p));
  snprintf(p, sizeof(p), "%s/system/%s/prospero/db/user/savedata.db", bk, UID);
  CHECK(exists(p) && db_count(p, T) == 2);                                         /* the copy of the state before carries the database */
  CHECK(ps5tm_saves_restore_start(bk, UID, T, err, sizeof(err)) == 200);           /* taken back: C and its row return */
  wait_job(state, sizeof(state), NULL, 0);
  job_str("note", note, sizeof(note));
  snprintf(p, sizeof(p), "%s/sdimg_C", g);
  CHECK(!strcmp(state, "done") && rfile_is(p, "c neu") && savedb_has_slot(db, T, "C", err, sizeof(err)) == 1 && !strstr(note, "keinen Eintrag"));
  CHECK(db_num(db, "select blocks from savedata where title_id='PPSA06666' and dir_name='C'") == 30);

  /* ---- the row of a save that was put back becomes the backup's: the console had marked it damaged and counted another size */
  db_exec(db, "UPDATE savedata SET is_broken=1, blocks=999 WHERE title_id='PPSA06666' AND dir_name='A'");
  const long long id_a = db_num(db, "select id from savedata where title_id='PPSA06666' and dir_name='A'");
  CHECK(ps5tm_saves_restore_start(bk, UID, T, err, sizeof(err)) == 200);
  wait_job(state, sizeof(state), NULL, 0);
  CHECK(!strcmp(state, "done"));
  CHECK(db_num(db, "select is_broken from savedata where title_id='PPSA06666' and dir_name='A'") == 0);
  CHECK(db_num(db, "select blocks from savedata where title_id='PPSA06666' and dir_name='A'") == 10);
  CHECK(db_num(db, "select id from savedata where title_id='PPSA06666' and dir_name='A'") == id_a && db_count(db, T) == 2);
  CHECK(db_count(db, "PPSA04242") == others && savedb_check(db, err, sizeof(err)) == 0);

  /* ---- a backup without a snapshot of the database (every automatic one until 19.12.2026): the files come back, and the job says that the
     console's list has no entry for them, instead of ending "done" without a word */
  snprintf(p, sizeof(p), "%s/system", bk);
  {
    char old[1200], cmd[2600];
    snprintf(old, sizeof(old), "%s/manifest.json", bk);
    /* the manifest of such a backup lists no database: taken out of this one's with the app's own reader in mind (an entry less in "system") */
    FILE *f = fopen(old, "rb");
    CHECK(f != NULL);
    if(f) {
      static char buf[200000];
      const size_t n = fread(buf, 1, sizeof(buf) - 1, f);
      fclose(f);
      buf[n] = 0;
      cJSON *m = cJSON_Parse(buf);
      CHECK(m != NULL);
      if(m) {
        cJSON_DeleteItemFromObject(m, "system");
        cJSON_AddItemToObject(m, "system", cJSON_CreateArray());
        char *out = cJSON_PrintUnformatted(m);
        f = fopen(old, "wb");
        if(f && out) { fwrite(out, 1, strlen(out), f); fclose(f); }
        free(out);
        cJSON_Delete(m);
      }
    }
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", p);
    if(system(cmd)) {}
  }
  db_exec(db, "DELETE FROM savedata WHERE title_id='PPSA06666' AND dir_name='C'");
  {
    const int rc = ps5tm_saves_restore_start(bk, UID, T, err, sizeof(err));
    if(rc != 200) printf("  restore of a backup without a snapshot: %d %s\n", rc, err);
    CHECK(rc == 200);
    wait_job(state, sizeof(state), NULL, 0);
    job_str("note", note, sizeof(note));
    if(strcmp(state, "done")) { char e[900]; job_str("error", e, sizeof(e)); printf("  state %s: %s\n", state, e); }
    CHECK(!strcmp(state, "done") && strstr(note, "1 zurückgespielte Spielstände haben keinen Eintrag in der Liste der Konsole"));
    snprintf(p, sizeof(p), "%s/sdimg_C", g);
    CHECK(rfile_is(p, "c neu") && savedb_has_slot(db, T, "C", err, sizeof(err)) == 0 && savedb_has_slot(db, T, "A", err, sizeof(err)) == 1);
  }

  /* ---- a database that is at fault before the change is not changed, and the change is not blamed for it */
  {
    char cmd[5200], dbsave[1100];
    snprintf(dbsave, sizeof(dbsave), "%s.gut", db);
    snprintf(cmd, sizeof(cmd), "cp '%s' '%s'", db, dbsave);
    if(system(cmd)) {}
    struct stat st;
    CHECK(stat(db, &st) == 0 && st.st_size >= 3 * 4096);
    const int fd = open(db, O_WRONLY);
    CHECK(fd >= 0);
    if(fd >= 0) {
      char junk[4096];
      memset(junk, 0x5a, sizeof(junk));
      CHECK(pwrite(fd, junk, sizeof(junk), 4096) == (ssize_t)sizeof(junk));          /* the second page: the table's own */
      close(fd);
    }
    CHECK(savedb_check(db, err, sizeof(err)) == SAVEDB_BAD);
    snprintf(cmd, sizeof(cmd), "cp '%s' '%s.kaputt'", db, db);
    if(system(cmd)) {}
    CHECK(ps5tm_saves_delete_start(UID, T, NULL, 1, err, sizeof(err)) == 200);
    wait_job(state, sizeof(state), NULL, 0);
    job_str("note", note, sizeof(note));
    CHECK(!strcmp(state, "done") && !exists(g) && strstr(note, "schon vorher nicht in Ordnung") && !strstr(note, "war danach"));
    snprintf(cmd, sizeof(cmd), "cmp -s '%s' '%s.kaputt'", db, db);
    CHECK(system(cmd) == 0);                                                       /* not a byte of it changed */
    CHECK(count_entries(dbb) == 0);
    snprintf(cmd, sizeof(cmd), "cp '%s' '%s' && rm -f '%s' '%s.kaputt'", dbsave, db, dbsave, db);
    if(system(cmd)) {}
    CHECK(savedb_check(db, err, sizeof(err)) == 0);
    db_exec(db, "DELETE FROM savedata WHERE title_id='PPSA06666'");
  }
}

/* last.result of the automatic backup ("" when there is none) */
static void
auto_last(char *out, size_t n) {
  out[0] = 0;
  cJSON *j = ps5tm_saves_auto_json();
  const cJSON *l = cJSON_GetObjectItem(j, "last"), *r = l ? cJSON_GetObjectItem(l, "result") : NULL;
  if(cJSON_IsString(r)) snprintf(out, n, "%s", r->valuestring);
  cJSON_Delete(j);
}

static int
auto_pending(void) {
  cJSON *j = ps5tm_saves_auto_json();
  const int n = cJSON_GetArraySize(cJSON_GetObjectItem(j, "pending"));
  cJSON_Delete(j);
  return n;
}

static uint64_t g_t = 100000;                                     /* the watcher's clock */

/* a game runs from one look to the next, then ends; after the time to settle the backup starts */
static void
play(const char *id, void (*during)(void)) {
  snprintf(g_game_id, sizeof(g_game_id), "%s", id);
  g_game = 1;
  ps5tm_saves_auto_tick(g_t += 4000);
  if(during) during();
  ps5tm_saves_auto_tick(g_t += 4000);
  g_game = 0;
  ps5tm_saves_auto_tick(g_t += 4000);                             /* ended: waits */
  CHECK(!ps5tm_saves_busy());
  ps5tm_saves_auto_tick(g_t += 25000);                            /* settled */
}

static char G1[600], G1META[600];
static int g_rev;
static void
change_game(void) {
  char p[700], t[64];
  snprintf(p, sizeof(p), "%s/sdimg_SLOT0", G1);
  g_rev++;
  snprintf(t, sizeof(t), "stand %d %.*s", g_rev, g_rev, "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx");
  wfile(p, t);
}
static void
change_pe(void) {
  char p[700];
  snprintf(p, sizeof(p), "%s/0100ABCD00000000/1/save.bin", PESAVE);
  wfile(p, "zweiter Stand, laenger");
}
static void
change_pe3(void) {
  char p[700];
  snprintf(p, sizeof(p), "%s/0100ABCD00000000/1/save.bin", PESAVE);
  wfile(p, "dritter Stand, noch etwas laenger");
}

/* a game starts while a backup reads a save, and that is what makes the read fail */
extern void (*ps5tm_saves_mid_hook)(const char *src);
static void
game_starts_and_spoils(const char *src) {
  ps5tm_saves_mid_hook = NULL;
  g_game = 1;
  if(truncate(src, 1) != 0) perror("truncate");
}

/* a game runs and ends; the app is restarted before the backup could start */
static void
play_restart(const char *id, void (*during)(void)) {
  snprintf(g_game_id, sizeof(g_game_id), "%s", id);
  g_game = 1;
  ps5tm_saves_auto_tick(g_t += 4000);
  if(during) during();
  ps5tm_saves_auto_tick(g_t += 4000);
  g_game = 0;
  ps5tm_saves_auto_tick(g_t += 4000);
  CHECK(auto_pending() == 1);
  ps5tm_saves_auto_test_restart();
  CHECK(auto_pending() == 0);
  ps5tm_saves_auto_tick(g_t += 4000);                             /* read back */
  CHECK(auto_pending() == 1);
  ps5tm_saves_auto_tick(g_t += 5000);                             /* waits for its time to settle again */
  CHECK(!ps5tm_saves_busy());
  ps5tm_saves_auto_tick(g_t += 20000);
}

/* the "backups" of /saves as text */
static char *
backups_text(void) {
  cJSON *j = ps5tm_saves_json();
  char *s = cJSON_PrintUnformatted(cJSON_GetObjectItem(j, "backups"));
  cJSON_Delete(j);
  return s;
}

int
main(int argc, char **argv) {
  umask(022);                                                       /* as a shell has it: the restore of the emulator's folders must not rely on it */
  snprintf(ROOT, sizeof(ROOT), "%s", argc > 1 ? argv[1] : "/tmp/ps5tm-saveauto");
  snprintf(HOME_, sizeof(HOME_), "%s/home", ROOT);
  snprintf(INT_, sizeof(INT_), "%s/int", ROOT);
  snprintf(PE, sizeof(PE), "%s/pe", ROOT);
  snprintf(PESAVE, sizeof(PESAVE), "%s/user/nand/user/save/0000000000000000", PE);
  snprintf(BK, sizeof(BK), "%s/PS5-Sicherung/Spielst\xc3\xa4nde", INT_);   /* "Spielstände"; until 2.15 "Spielstaende" */
  rmtree(ROOT);
  char p[800], err[800], state[24], path[700], res[24];

  /* a user with the saves of one PS5 game (raw files as the console keeps them) */
  snprintf(p, sizeof(p), "%s/%s/username.dat", HOME_, UID);
  wfile(p, "Tester");
  snprintf(G1, sizeof(G1), "%s/%s/savedata_prospero/PPSA04242", HOME_, UID);
  snprintf(G1META, sizeof(G1META), "%s/%s/savedata_prospero_meta/user/PPSA04242", HOME_, UID);
  snprintf(p, sizeof(p), "%s/sdimg_SLOT0", G1); wfile(p, "stand 0");
  snprintf(p, sizeof(p), "%s/SLOT0/param.sfo", G1META); wfile(p, "sfo");
  mkdirs(INT_);
  snprintf(p, sizeof(p), "%s/data", ROOT); mkdirs(p);                 /* the app's own folder: made at its start */

  /* ---- the setting: off by default, bad values refused, kept in its own file */
  {
    cJSON *j = ps5tm_saves_auto_json();
    CHECK(j && cJSON_IsFalse(cJSON_GetObjectItem(j, "enabled")));
    CHECK(j && !strcmp(cJSON_GetObjectItem(j, "target")->valuestring, "/user"));
    CHECK(j && cJSON_GetObjectItem(j, "keep")->valueint == 10);
    cJSON_Delete(j);
    CHECK(ps5tm_saves_auto_set(-1, "/data/x", -1, err, sizeof(err)) == 400);
    CHECK(ps5tm_saves_auto_set(-1, "/mnt/../etc", -1, err, sizeof(err)) == 400);
    CHECK(ps5tm_saves_auto_set(-1, NULL, 101, err, sizeof(err)) == 400);
    CHECK(ps5tm_saves_auto_set(-1, "/mnt/usb0\",\"enabled\":true", -1, err, sizeof(err)) == 400);   /* the file is JSON */
    CHECK(ps5tm_saves_auto_set(-1, "/mnt/usb0\n", -1, err, sizeof(err)) == 400);
  }

  /* ---- off: a game that ends leaves nothing, and the watcher does not even ask which game runs */
  g_asked = 0;
  play("PPSA04242", change_game);
  CHECK(count_dirs("_auto_") == 0);
  CHECK(auto_pending() == 0);
  CHECK(g_asked == 0);

  /* ---- on, while the game already runs: not watched from its start, so it is backed up when it ends even without a change seen */
  snprintf(g_game_id, sizeof(g_game_id), "PPSA04242");
  g_game = 1;
  ps5tm_saves_auto_tick(g_t += 4000);
  CHECK(ps5tm_saves_auto_set(1, "/user", 2, err, sizeof(err)) == 200);
  snprintf(p, sizeof(p), "%s/data/saves-auto.json", ROOT);
  CHECK(exists(p));
  ps5tm_saves_auto_tick(g_t += 4000);
  {
    cJSON *j = ps5tm_saves_auto_json();
    CHECK(j && !strcmp(cJSON_GetObjectItem(j, "watching")->valuestring, "PPSA04242"));
    cJSON_Delete(j);
  }
  g_game = 0;
  ps5tm_saves_auto_tick(g_t += 4000);
  CHECK(auto_pending() == 1);
  ps5tm_saves_auto_tick(g_t += 5000);                              /* not settled yet */
  CHECK(!ps5tm_saves_busy() && count_dirs("_auto_") == 0);
  ps5tm_saves_auto_tick(g_t += 20000);
  wait_job(state, sizeof(state), path, sizeof(path));
  CHECK(!strcmp(state, "done"));
  CHECK(count_dirs("_auto_PPSA04242") == 1);
  auto_last(res, sizeof(res));
  CHECK(!strcmp(res, "done"));
  CHECK(auto_pending() == 0);
  snprintf(p, sizeof(p), "%s/manifest.json", path);
  {
    FILE *f = fopen(p, "rb");
    char b[8192] = {0};
    size_t n = f ? fread(b, 1, sizeof(b) - 1, f) : 0;
    if(f) fclose(f);
    cJSON *m = cJSON_Parse(b);
    const cJSON *k = cJSON_GetObjectItem(m, "kind");
    CHECK(n > 0 && cJSON_IsString(k) && !strcmp(k->valuestring, "auto"));
    cJSON_Delete(m);
    CHECK(strstr(b, "PPSA04242") != NULL);
  }
  snprintf(p, sizeof(p), "%s/pruefsummen.sha256", path);
  CHECK(exists(p));
  CHECK(ps5tm_saves_verify_start(path, err, sizeof(err)) == 200);
  wait_job(state, sizeof(state), NULL, 0);
  CHECK(!strcmp(state, "done"));

  /* ---- played without a change: nothing new */
  play("PPSA04242", NULL);
  wait_job(state, sizeof(state), NULL, 0);
  auto_last(res, sizeof(res));
  CHECK(!strcmp(res, "unchanged"));
  CHECK(count_dirs("_auto_PPSA04242") == 1);

  /* ---- a manual backup is never pruned; with keep 2 the two newest automatic ones stay */
  {
    const char *t1[] = { "18161531/PPSA04242" };
    const char *u1[] = { UID };
    const int rc = ps5tm_saves_backup_start("/user", u1, 1, t1, 1, err, sizeof(err));
    if(rc != 200) printf("backup_start: %d %s\n", rc, err);
    CHECK(rc == 200);
    wait_job(state, sizeof(state), NULL, 0);
    CHECK(!strcmp(state, "done"));
  }
  unsigned all_before = count_dirs("20");
  for(int i = 0; i < 3; i++) {
    sleep(1);                                                     /* their "created" differs: the order is the time */
    play("PPSA04242", change_game);
    wait_job(state, sizeof(state), path, sizeof(path));
    CHECK(!strcmp(state, "done"));
  }
  CHECK(count_dirs("_auto_PPSA04242") == 2);
  CHECK(count_dirs("20") == all_before + 3 - 2);                  /* the manual one is still there */
  {
    char newest[700];
    snprintf(newest, sizeof(newest), "%s", path);
    CHECK(exists(newest));                                        /* the one just made is one of the two */
    snprintf(p, sizeof(p), "%s/d/sdimg_SLOT0", newest);
  }

  /* ---- keep 0: everything stays */
  CHECK(ps5tm_saves_auto_set(-1, NULL, 0, err, sizeof(err)) == 200);
  sleep(1);
  play("PPSA04242", change_game);
  wait_job(state, sizeof(state), NULL, 0);
  CHECK(count_dirs("_auto_PPSA04242") == 3);
  CHECK(ps5tm_saves_auto_set(-1, NULL, 1, err, sizeof(err)) == 200);

  /* ---- the target is not there: nothing written, the result says so, a line in the history */
  CHECK(ps5tm_saves_auto_set(-1, "/mnt/usb7", -1, err, sizeof(err)) == 200);
  g_hist_auto = 0;
  play("PPSA04242", change_game);
  wait_job(state, sizeof(state), NULL, 0);
  auto_last(res, sizeof(res));
  CHECK(!strcmp(res, "failed"));
  CHECK(g_hist_auto == 1);
  CHECK(count_dirs("_auto_PPSA04242") == 3);
  CHECK(ps5tm_saves_auto_set(-1, "/user", -1, err, sizeof(err)) == 200);

  /* ---- a USB drive is being ejected (08.12.2026): only a backup to a USB drive waits, one to the internal SSD runs */
  g_eject_quiet = 1;
  sleep(1);
  play("PPSA04242", change_game);
  wait_job(state, sizeof(state), NULL, 0);
  auto_last(res, sizeof(res));
  CHECK(!strcmp(res, "done"));
  g_eject_quiet = 0;

  /* ---- an app is never watched (its saves would be the app's, e.g. a video app's settings) */
  snprintf(p, sizeof(p), "%s/appmeta/PPSA01650/param.json", ROOT); wfile(p, "{\"applicationCategoryType\":65536}");
  snprintf(p, sizeof(p), "%s/%s/savedata_prospero/PPSA01650/sdimg_SET", HOME_, UID); wfile(p, "app");
  play("PPSA01650", NULL);
  CHECK(auto_pending() == 0);

  /* ---- ProsperoEden: not there, no user of its own */
  {
    cJSON *j = ps5tm_saves_json();
    char *s = cJSON_PrintUnformatted(j);
    CHECK(s && !strstr(s, "\"uid\":\"00000000\""));
    free(s);
    cJSON_Delete(j);
  }
  /* there: its saves are plain files several folders deep */
  snprintf(p, sizeof(p), "%s/0100ABCD00000000/1/save.bin", PESAVE); wfile(p, "erster Stand");
  snprintf(p, sizeof(p), "%s/0100ABCD00000000/1/sub/extra.dat", PESAVE); wfile(p, "extra");
  snprintf(p, sizeof(p), "%s/0100EEEE00000000/1/x.sav", PESAVE); wfile(p, "zweites Spiel");
  {
    cJSON *j = ps5tm_saves_json();
    char *s = cJSON_PrintUnformatted(j);
    CHECK(s && strstr(s, "\"uid\":\"00000000\""));
    CHECK(s && strstr(s, "\"id\":\"PPSA99008\""));
    CHECK(s && strstr(s, "\"emulator\":true"));
    CHECK(s && strstr(s, "\"auto\":{"));
    free(s);
    /* the newest change comes from the files folders deep (none lie at the top: 0 there was the fault of 08.12.2026) */
    double pe_mtime = 0;
    cJSON *u;
    cJSON_ArrayForEach(u, cJSON_GetObjectItem(j, "users")) {
      cJSON *uid = cJSON_GetObjectItem(u, "uid"), *t0 = cJSON_GetArrayItem(cJSON_GetObjectItem(u, "titles"), 0);
      if(cJSON_IsString(uid) && !strcmp(uid->valuestring, "00000000") && t0) pe_mtime = cJSON_GetNumberValue(cJSON_GetObjectItem(t0, "mtime"));
    }
    CHECK(pe_mtime > 1000000000.0);
    cJSON_Delete(j);
  }
  /* delete, read-out and put-in are not for the emulator */
  CHECK(ps5tm_saves_delete_start("00000000", "PPSA99008", "/user", 0, err, sizeof(err)) == 403);
  CHECK(ps5tm_saves_export_start("00000000", "PPSA99008", NULL, NULL, err, sizeof(err)) == 403);
  CHECK(ps5tm_saves_import_start("x.zip", NULL, "00000000", NULL, 0, err, sizeof(err)) == 403);

  /* the mirror's title ends with a change: an automatic backup of the emulator's saves */
  play("PPSA99016", change_pe);
  wait_job(state, sizeof(state), path, sizeof(path));
  CHECK(!strcmp(state, "done"));
  CHECK(count_dirs("_auto_PPSA99016") == 1);
  snprintf(p, sizeof(p), "%s/manifest.json", path);
  {
    FILE *f = fopen(p, "rb");
    char b[8192] = {0};
    size_t n = f ? fread(b, 1, sizeof(b) - 1, f) : 0;
    if(f) fclose(f);
    CHECK(n > 0 && strstr(b, "PPSA99008") && strstr(b, "ProsperoEden"));
    CHECK(!strstr(b, "PPSA04242"));
  }
  char pe_bk[700];
  snprintf(pe_bk, sizeof(pe_bk), "%s", path);

  /* later the saves change, a file is added, a game's folder goes: putting the backup back gives the state of the backup */
  snprintf(p, sizeof(p), "%s/0100ABCD00000000/1/save.bin", PESAVE); wfile(p, "kaputt");
  snprintf(p, sizeof(p), "%s/0100ABCD00000000/1/neu.tmp", PESAVE); wfile(p, "neu");
  snprintf(p, sizeof(p), "%s/0100EEEE00000000", PESAVE); rmtree(p);
  g_game = 1;
  CHECK(ps5tm_saves_restore_start(pe_bk, "00000000", "PPSA99008", err, sizeof(err)) == 409);   /* a game runs */
  g_game = 0;
  CHECK(ps5tm_saves_restore_start(pe_bk, "00000000", "PPSA99008", err, sizeof(err)) == 200);
  wait_job(state, sizeof(state), NULL, 0);
  CHECK(!strcmp(state, "done"));
  snprintf(p, sizeof(p), "%s/0100ABCD00000000/1/save.bin", PESAVE);
  CHECK(rfile_is(p, "zweiter Stand, laenger"));
  snprintf(p, sizeof(p), "%s/0100ABCD00000000/1/sub/extra.dat", PESAVE);
  CHECK(rfile_is(p, "extra"));
  snprintf(p, sizeof(p), "%s/0100EEEE00000000/1/x.sav", PESAVE);
  CHECK(rfile_is(p, "zweites Spiel"));
  {
    /* a copy of the state before was made first */
    cJSON *j = ps5tm_saves_json();
    int undo = 0;
    const cJSON *b;
    cJSON_ArrayForEach(b, cJSON_GetObjectItem(j, "backups")) {
      const cJSON *k = cJSON_GetObjectItem(b, "kind");
      if(cJSON_IsString(k) && !strcmp(k->valuestring, "undo")) undo++;
    }
    CHECK(undo == 1);
    cJSON_Delete(j);
  }
  /* the PS5 game's saves were not touched */
  snprintf(p, sizeof(p), "%s/SLOT0/param.sfo", G1META);
  CHECK(rfile_is(p, "sfo"));

  /* the game's folders the restore made again: open for the emulator and with the owner of its folder, though the umask is 022 */
  {
    struct stat base, g, s1;
    snprintf(p, sizeof(p), "%s/0100EEEE00000000", PESAVE);
    CHECK(stat(PE, &base) == 0 && stat(p, &g) == 0);
    CHECK((g.st_mode & 0777) == 0777 && g.st_uid == base.st_uid && g.st_gid == base.st_gid);
    snprintf(p, sizeof(p), "%s/0100EEEE00000000/1", PESAVE);
    CHECK(stat(p, &s1) == 0 && (s1.st_mode & 0777) == 0777);
  }

  /* a path outside the emulator's folder is not taken from a backup: the user 00000000 only has PPSA99008 */
  CHECK(ps5tm_saves_restore_start(pe_bk, "00000000", "PPSA04242", err, sizeof(err)) != 200);

  /* ---- the folder of the old name (until 2.15: PS5-Sicherung/Spielstaende): its backups are listed and put back, and after a restore from it
     they move to the new folder; one whose name the new folder has already stays, and with it the old folder */
  {
    char old[500], moved[800], same[800], same2[800];
    const char *nm = strrchr(pe_bk, '/');
    snprintf(old, sizeof(old), "%s/PS5-Sicherung/Spielstaende", INT_);
    snprintf(moved, sizeof(moved), "%s%s", old, nm);
    snprintf(same, sizeof(same), "%s/zz-beide", old);
    snprintf(same2, sizeof(same2), "%s/zz-beide", BK);
    mkdirs(same); mkdirs(same2);
    CHECK(rename(pe_bk, moved) == 0);
    char *s = backups_text();
    CHECK(s && strstr(s, moved));
    free(s);
    CHECK(ps5tm_saves_restore_start(moved, "00000000", "PPSA99008", err, sizeof(err)) == 200);
    wait_job(state, sizeof(state), NULL, 0);
    CHECK(!strcmp(state, "done"));
    CHECK(exists(pe_bk) && !exists(moved));
    CHECK(exists(same) && exists(same2));                          /* both stay where they were */
    rmtree(same); rmtree(same2);
    /* no folder of the new name on the drive: the old one is renamed as a whole */
    char newname[500];
    snprintf(newname, sizeof(newname), "%s", BK);
    rmtree(old);
    CHECK(rename(newname, old) == 0);
    snprintf(moved, sizeof(moved), "%s%s", old, nm);
    sleep(1);                                                      /* the copy of the state before is named by the second */
    CHECK(ps5tm_saves_restore_start(moved, "00000000", "PPSA99008", err, sizeof(err)) == 200);
    wait_job(state, sizeof(state), NULL, 0);
    CHECK(!strcmp(state, "done"));
    CHECK(exists(pe_bk) && !exists(old));
    if(exists(old)) {                                              /* what stayed, said */
      DIR *d = opendir(old);
      struct dirent *e;
      while(d && (e = readdir(d)) != NULL) if(e->d_name[0] != '.') printf("  im alten Ordner geblieben: %s\n", e->d_name);
      if(d) closedir(d);
    }
  }

  /* the emulator as PPSA99008 and as its mirror PPSA99016 is one series for "keep": with keep 1 the mirror's backup goes */
  CHECK(count_dirs("_auto_PPSA99016") == 1);
  sleep(1);
  play("PPSA99008", change_pe3);
  wait_job(state, sizeof(state), NULL, 0);
  CHECK(!strcmp(state, "done"));
  CHECK(count_dirs("_auto_PPSA99008") == 1);
  CHECK(count_dirs("_auto_PPSA99016") == 0);

  /* ---- the app restarts in the seconds after a game ended: the waiting backup is not lost (the queue is in a file) */
  snprintf(p, sizeof(p), "%s/data/saves-auto-pending.json", ROOT);
  CHECK(!exists(p));
  sleep(1);
  play_restart("PPSA04242", change_game);
  wait_job(state, sizeof(state), NULL, 0);
  CHECK(!strcmp(state, "done"));
  auto_last(res, sizeof(res));
  CHECK(!strcmp(res, "done"));
  CHECK(count_dirs("_auto_PPSA04242") == 1);                       /* keep 1 */
  CHECK(!exists(p));
  /* the state of the game's start came back too: without a change there is nothing to back up */
  play_restart("PPSA04242", NULL);
  wait_job(state, sizeof(state), NULL, 0);
  auto_last(res, sizeof(res));
  CHECK(!strcmp(res, "unchanged"));
  CHECK(!exists(p));

  /* ---- the list of backups: the same on a second look (from the kept summaries), as many as there are folders */
  {
    char *a1 = backups_text(), *a2 = backups_text();
    CHECK(a1 && a2 && !strcmp(a1, a2));
    cJSON *b = cJSON_Parse(a1);
    CHECK(b && (unsigned)cJSON_GetArraySize(b) == count_dirs("20"));
    CHECK(a1 && !strstr(a1, "\"sha\""));                         /* no file lists */
    cJSON_Delete(b);
    free(a1);
    free(a2);
  }

  /* ---- "all" with sixteen users on the console: the emulator's saves come along all the same */
  for(int i = 1; i < 16; i++) {
    snprintf(p, sizeof(p), "%s/%08x/username.dat", HOME_, 0x30000000u + (unsigned)i);
    wfile(p, "Weiterer");
  }
  CHECK(ps5tm_saves_backup_start("/user", NULL, 0, NULL, 0, err, sizeof(err)) == 200);
  wait_job(state, sizeof(state), path, sizeof(path));
  CHECK(!strcmp(state, "done"));
  snprintf(p, sizeof(p), "%s/manifest.json", path);
  {
    FILE *f = fopen(p, "rb");
    char *b = calloc(1, 1 << 20);
    size_t n = f && b ? fread(b, 1, (1 << 20) - 1, f) : 0;
    if(f) fclose(f);
    CHECK(n > 0 && strstr(b, "\"PPSA99008\"") && strstr(b, "\"PPSA04242\""));
    free(b);
  }

  /* ---- several titles of one backup in one job (22.12.2026): both come back, the job says which one of how many; wrong lists start nothing */
  {
    char job_part[700];
    const char *both[] = { "18161531/PPSA04242", "00000000/PPSA99008" };
    const char *dup[] = { "18161531/PPSA04242", "18161531/PPSA04242" };
    const char *bad[] = { "18161531-PPSA04242" };
    const char *missing[] = { "18161531/PPSA04242", "18161531/PPSA00001" };
    CHECK(ps5tm_saves_restore_many_start(path, dup, 2, err, sizeof(err)) == 400);
    CHECK(ps5tm_saves_restore_many_start(path, bad, 1, err, sizeof(err)) == 400);
    CHECK(ps5tm_saves_restore_many_start(path, both, 0, err, sizeof(err)) == 400);
    CHECK(ps5tm_saves_restore_many_start(path, missing, 2, err, sizeof(err)) == 404 && !ps5tm_saves_busy());
    snprintf(p, sizeof(p), "%s/sdimg_SLOT0", G1);
    char before[64] = "";
    {
      FILE *f = fopen(p, "rb");
      size_t n = f ? fread(before, 1, sizeof(before) - 1, f) : 0;
      if(f) fclose(f);
      before[n] = 0;
    }
    wfile(p, "geaendert");
    snprintf(job_part, sizeof(job_part), "%s/0100ABCD00000000/1/save.bin", PESAVE);
    wfile(job_part, "geaendert");
    CHECK(ps5tm_saves_restore_many_start(path, both, 2, err, sizeof(err)) == 200);
    wait_job(state, sizeof(state), NULL, 0);
    CHECK(!strcmp(state, "done"));
    CHECK(rfile_is(p, before) && !rfile_is(job_part, "geaendert"));
    cJSON *j = ps5tm_saves_job_json();
    CHECK(j && cJSON_GetObjectItem(j, "part")->valueint == 2 && cJSON_GetObjectItem(j, "parts")->valueint == 2);
    CHECK(j && !strcmp(cJSON_GetObjectItem(j, "kind")->valuestring, "restore"));
    cJSON_Delete(j);
    CHECK(count_dirs("vor-Zurueckspielen_PPSA04242") >= 1 && count_dirs("vor-Zurueckspielen_PPSA99008") >= 1);   /* each its own copy before */
    /* a finished series names no single copy of a state before (each game has its own), and the title that ran last */
    {
      char u[400], pt[32];
      job_str("undo", u, sizeof(u));
      job_str("part_title", pt, sizeof(pt));
      CHECK(!u[0] && !strcmp(pt, "PPSA99008"));
    }

    /* the second title fails (its file in the backup is no longer what it was): the error names that game and says that one is done; the
       copy of the first game's state before is not shown as this one's */
    {
      const char *rev[] = { "00000000/PPSA99008", "18161531/PPSA04242" };
      char bf[900], e[900], u[400], pt[32];
      snprintf(bf, sizeof(bf), "%s/home/18161531/savedata_prospero/PPSA04242/sdimg_SLOT0", path);
      CHECK(exists(bf));
      wfile(bf, "kaputt");
      sleep(1);                                                    /* the copy of the state before is named by the second */
      CHECK(ps5tm_saves_restore_many_start(path, rev, 2, err, sizeof(err)) == 200);
      wait_job(state, sizeof(state), NULL, 0);
      job_str("error", e, sizeof(e));
      job_str("undo", u, sizeof(u));
      job_str("part_title", pt, sizeof(pt));
      CHECK(!strcmp(state, "failed"));
      CHECK(!strncmp(e, "[PPSA04242] ", 12) && strstr(e, " \xc2\xb7 Fertig sind 1 von 2 Spielen; die Spiele danach sind unver\xc3\xa4" "ndert."));
      CHECK(!u[0] && !strcmp(pt, "PPSA04242"));
      if(strcmp(state, "failed") || strncmp(e, "[PPSA04242] ", 12)) printf("  state %s: %s\n", state, e);
      wfile(bf, before);                                           /* the backup as it was */
    }

    /* a series from the folder of the old name: the folder moves when the series ends, not after its first game (the second then found no
       backup); a game without a state on the console is said once, without its own sentence */
    {
      char old[500], from[900], note[1400];
      const char *nm = strrchr(path, '/');
      snprintf(old, sizeof(old), "%s/PS5-Sicherung/Spielstaende", INT_);
      snprintf(from, sizeof(from), "%s%s", old, nm);
      CHECK(!exists(old) && rename(BK, old) == 0);
      rmtree(G1);
      rmtree(G1META);
      sleep(1);
      CHECK(ps5tm_saves_restore_many_start(from, both, 2, err, sizeof(err)) == 200);
      /* The job counts as ended only when the series has said its last word and moved the folder: looked at in the very moment it is
         no longer busy, without the pause of wait_job. Before, the job was "not busy" first, and one that started right then had the
         folder renamed under it and its state written over (review 22.12.2026). */
      for(int i = 0; i < 20000 && ps5tm_saves_busy(); i++) usleep(1000);
      job_str("note", note, sizeof(note));
      CHECK(!ps5tm_saves_busy() && !exists(old) && exists(path));
      {
        /* the job names the backup by the name its folder has now (the history line is written from it) */
        char at[900];
        job_str("path", at, sizeof(at));
        CHECK(!strcmp(at, path));
        if(strcmp(at, path)) printf("  path: %s\n", at);
      }
      CHECK(strstr(note, "Bei 1 der Spiele gab es auf der Konsole keinen Stand"));
      wait_job(state, sizeof(state), NULL, 0);
      job_str("note", note, sizeof(note));
      CHECK(!strcmp(state, "done"));
      if(strcmp(state, "done")) { char e[900]; job_str("error", e, sizeof(e)); printf("  state %s: %s\n", state, e); }
      CHECK(exists(path) && !exists(old));
      CHECK(rfile_is(p, before));
      CHECK(strstr(note, "Bei 1 der Spiele gab es auf der Konsole keinen Stand"));
      CHECK(!strstr(note, "f\xc3\xbcr diesen Titel keinen Stand"));
      if(!strstr(note, "Bei 1 der Spiele")) printf("  note: %s\n", note);
    }
  }

  delete_with_rows();
  rows_after_review();

  /* ---- a game that starts during the backup makes the copy fail: the backup comes back after that game, it is not given up (review 30.12.2026) */
  {
    const unsigned before = count_dirs("_auto_PPSA04242");
    ps5tm_saves_mid_hook = game_starts_and_spoils;
    play("PPSA04242", change_game);
    wait_job(state, sizeof(state), NULL, 0);
    CHECK(ps5tm_saves_mid_hook == NULL && strcmp(state, "done"));
    CHECK(auto_pending() == 1);
    CHECK(count_dirs("_auto_PPSA04242") == before);
    change_game();
    g_game = 0;
    ps5tm_saves_auto_tick(g_t += 4000);
    if(g_t < ps5tm_mono_ms()) g_t = ps5tm_mono_ms();              /* put back by the job itself: with the real clock */
    ps5tm_saves_auto_tick(g_t += 120000);
    wait_job(state, sizeof(state), NULL, 0);
    CHECK(!strcmp(state, "done") && auto_pending() == 0);
    if(strcmp(state, "done")) { char e[900]; job_str("error", e, sizeof(e)); printf("  state %s: %s, pending %d\n", state, e, auto_pending()); }
    auto_last(res, sizeof(res));
    CHECK(!strcmp(res, "done"));
  }

  /* ---- the list holds the newest 100 of each kind: 130 states from before a change do not push a backup made by hand out (review 30.12.2026) */
  {
    char d[900], m[1000];
    for(int i = 0; i < 131; i++) {
      if(i < 130) snprintf(d, sizeof(d), "%s/20270101T0%d%02d00Z_vor-Zurueckspielen_PPSA04242", BK, i / 60, i % 60);
      else snprintf(d, sizeof(d), "%s/20260101T000000Z_vonHand", BK);
      mkdirs(d);
      snprintf(m, sizeof(m), "%s/manifest.json", d);
      wfile(m, i < 130 ? "{\"format\":1,\"kind\":\"undo\",\"created\":1700000000,\"console\":\"x\",\"bytes\":1,\"files\":1,\"users\":[],\"titles\":[]}"
                       : "{\"format\":1,\"kind\":\"backup\",\"created\":1600000000,\"console\":\"x\",\"bytes\":1,\"files\":1,\"users\":[],\"titles\":[]}");
    }
    cJSON *j = ps5tm_saves_json();
    int undo = 0, hand = 0;
    const cJSON *b;
    cJSON_ArrayForEach(b, cJSON_GetObjectItem(j, "backups")) {
      const char *nm = cJSON_GetObjectItem(b, "name")->valuestring;
      if(strstr(nm, "_vor-")) undo++;
      if(strstr(nm, "_vonHand")) hand++;
    }
    CHECK(undo == 100);
    CHECK(hand == 1);
    cJSON_Delete(j);
  }

  /* ---- off again: no watching */
  CHECK(ps5tm_saves_auto_set(0, NULL, -1, err, sizeof(err)) == 200);
  play("PPSA04242", change_game);
  CHECK(auto_pending() == 0);
  CHECK(!ps5tm_saves_busy());

  rmtree(ROOT);
  printf("%d checks, %d failed\n", g_n, g_fail);
  return g_fail ? 1 : 0;
}
