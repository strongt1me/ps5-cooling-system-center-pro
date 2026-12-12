/* Host test of src/emustore.c: an update must never lose what the person keeps inside the emulator's folder (games, saves, settings),
 * whatever fails or wherever the process dies. Also what a download keeps of an earlier try. The console and the network are stubbed.
 * Each run that may die is a child process; the parent looks at the folders afterwards. */
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "emustore.c"

/* the drive of a case is a folder with a short name below the scratch folder (a place's base holds 40 characters, as on the console) */
static char        g_drive[32], g_zip[256], g_detail[1024];
static int         g_status = 200;          /* what the stubbed server answers */
static uint64_t    g_mono = 100000;
static const char *g_fault = "";            /* die1..die3: the process dies there; fail1, fail2, failmerge: that rename fails */

/* ------------------------------------------------------------------ stubs */
uint64_t ps5tm_now_ms(void) { return 1000; }
uint64_t ps5tm_mono_ms(void) { return g_mono; }
int  ps5tm_thread_create(pthread_t *t, const pthread_attr_t *a, void *(*fn)(void *), void *arg) { return (pthread_create)(t, a, fn, arg); }
void ps5tm_log(const char *l, const char *c, const char *f, ...) {}
void ps5tm_notify(const char *f, ...) {}
void ps5tm_hist_add(const char *k, const char *t, const char *d, const char *r, const char *e, uint64_t b, uint64_t ms) {}
unsigned ps5tm_pkg_drives(ps5tm_pkgdrive_t *o, unsigned max) {
  memset(o, 0, sizeof *o);
  snprintf(o->base, sizeof o->base, "%s", g_drive);
  snprintf(o->mount, sizeof o->mount, "/user");
  o->internal = 1;
  o->free_bytes = 1ull << 40;
  return 1;
}
int  ps5tm_usbeject_settling(const char *p) { return 0; }
int  ps5tm_usbeject_active(void) { return 0; }
int  ps5tm_drive_enter(const char *p) { return -1; }
void ps5tm_drive_leave(int t) {}
void ps5tm_powerguard_hold(void) {}
void ps5tm_powerguard_release(void) {}
int  ps5tm_gamedelete_busy(void) { return 0; }
int  ps5tm_smp_find(const char *t, ps5tm_smp_game_t *o) { return -1; }
void ps5tm_smp_forget(void) {}
int  ps5tm_smp_available(char *v, size_t n) { return 0; }
cJSON *ps5tm_smp_call(const char *r, const cJSON *b, int t, char *e, size_t n) { return NULL; }
void ps5tm_library_forget_at(const char *where) { (void)where; }
int  ps5tm_library_installed_ids(char (*ids)[12], int max) { return 0; }
int  ps5tm_library_launch_info(const char *t, char *n, size_t nl, char *l, size_t ll) { return -1; }
int  ps5tm_procmgr_appinfo_ready(void) { return 0; }
int  ps5tm_procmgr_game_title(uint32_t w, char *o, size_t n) { return -1; }
void ps5tm_gamestate_get(ps5tm_gamestate_t *o) { memset(o, 0, sizeof *o); }
int  ps5tm_jobs_busy_except(int s, int f, char *w, size_t n) { return 0; }
cJSON *ps5tm_gamedelete_status(void) { return cJSON_CreateObject(); }
cJSON *ps5tm_gamedelete_plan(const char *k, const char *i, int *h) { *h = 404; return NULL; }
int  ps5tm_gamedelete_start(const char *k, const char *i, const char *t, char *e, size_t n) { return 500; }

int upd_http_fetch(const upd_req_t *req, size_t max, char **out, size_t *len, upd_res_t *res) {
  memset(res, 0, sizeof *res);
  *out = strdup(g_detail);
  *len = strlen(g_detail);
  res->status = 200;
  return 0;
}

/* as the real one: the head first, a status of 400 and above ends without a body */
int upd_http(const upd_req_t *req, upd_res_t *res) {
  memset(res, 0, sizeof *res);
  res->status = g_status;
  res->range_start = -1;
  if(req->on_head(req->ctx, res)) return -1;
  if(res->status >= 400) return 0;
  FILE *f = fopen(g_zip, "rb");
  char b[4096];
  size_t n;
  while((n = fread(b, 1, sizeof b, f)) > 0)
    if(req->on_body(req->ctx, b, n)) { fclose(f); return -1; }
  fclose(f);
  return 0;
}

int __real_rename(const char *a, const char *b);
int __wrap_rename(const char *a, const char *b);
int
__wrap_rename(const char *a, const char *b) {
  const int first = strstr(a, "/homebrew/PPSA99999") && strstr(b, "/.previous/PPSA99999") && !strstr(a, "param.json") && !strstr(b, "/homebrew/");
  const int second = strstr(a, "/.staging/PPSA99999.new") && strstr(b, "/homebrew/PPSA99999");
  const int merge = strstr(a, "/.previous/PPSA99999/") && strstr(b, "/homebrew/PPSA99999/");
  if((!strcmp(g_fault, "die1") && first) || (!strcmp(g_fault, "die2") && second) || (!strcmp(g_fault, "die3") && merge)) _exit(7);
  if((!strcmp(g_fault, "fail1") && first) || (!strcmp(g_fault, "fail2") && second) || (!strcmp(g_fault, "failmerge") && merge)) { errno = EIO; return -1; }
  return __real_rename(a, b);
}

/* ------------------------------------------------------------------ helpers */
static int fails, checks;
#define CHECK(x) do { checks++; if(!(x)) { fails++; printf("FAIL %s:%d (%s): %s\n", __FILE__, __LINE__, g_case, #x); } } while(0)
static const char *g_case = "";

static const char *
at(const char *rel) {
  static char buf[8][600];
  static int i;
  i = (i + 1) % 8;
  snprintf(buf[i], sizeof buf[i], "%s/%s", g_drive, rel);
  return buf[i];
}

static void
put(const char *path, const char *text) {
  FILE *f = fopen(path, "wb");
  if(!f) { printf("cannot write %s\n", path); exit(2); }
  fputs(text, f);
  fclose(f);
}

static int
there(const char *rel) {
  struct stat st;
  return lstat(at(rel), &st) == 0;
}

static int
holds(const char *rel, const char *want) {
  size_t n = 0;
  char *t = read_file(at(rel), 4096, &n);
  int r = t && !strncmp(t, want, strlen(want));
  free(t);
  return r;
}

/* an installed old version with the person's files in it */
static void
install_old(const char *name) {
  g_case = name;
  snprintf(g_drive, sizeof g_drive, "%s", name);
  static const char *const dirs[] = { "", "homebrew", "homebrew/PPSA99999", "homebrew/PPSA99999/sce_sys", "homebrew/PPSA99999/roms",
                                      "homebrew/PPSA99999/saves", "homebrew/PPSA99999/saves/a" };
  for(size_t i = 0; i < sizeof dirs / sizeof dirs[0]; i++) mkdir(at(dirs[i]), 0777);
  put(at("homebrew/PPSA99999/eboot.bin"), "OLD");
  put(at("homebrew/PPSA99999/sce_sys/param.json"), "{\"titleId\":\"PPSA99999\",\"contentVersion\":\"01.000.000\"}");
  put(at("homebrew/PPSA99999/roms/game.bin"), "the person's game");
  put(at("homebrew/PPSA99999/saves/a/slot1"), "save");
}

/* one press of "Download"/"Update", as the app runs it; 1 the process died on the way */
static int
update(const char *fault) {
  pid_t pid = fork();
  if(pid == 0) {
    g_fault = fault;
    load_args_t *a = calloc(1, sizeof *a);
    snprintf(a->e.id, sizeof a->e.id, "PPSA99999");
    snprintf(a->e.title_id, sizeof a->e.title_id, "PPSA99999");
    snprintf(a->e.name, sizeof a->e.name, "TestEmu");
    snprintf(a->e.version, sizeof a->e.version, "2.0");
    snprintf(a->place.base, sizeof a->place.base, "%s", g_drive);
    snprintf(a->place.name, sizeof a->place.name, "Interne SSD");
    a->place.internal = 1;
    snprintf(a->target, sizeof a->target, "%s/homebrew/PPSA99999", g_drive);
    a->gate = -1;
    g_job.running = 1;
    snprintf(g_job.id, sizeof g_job.id, "PPSA99999");
    load_run(a);
    fflush(stdout);
    _exit(0);
  }
  int st = 0;
  waitpid(pid, &st, 0);
  if(!WIFEXITED(st) || (WEXITSTATUS(st) != 0 && WEXITSTATUS(st) != 7)) { printf("FAIL (%s): the run ended badly (%d)\n", g_case, st); fails++; }
  return WIFEXITED(st) && WEXITSTATUS(st) == 7;
}

/* the page is opened (or a download is asked for): leftovers are dealt with */
static void
open_page(void) {
  cJSON_Delete(ps5tm_emustore_json(0));
}

#define EMU   "PS5-Cooling-Center/emulators"
#define PREV  EMU "/.previous/PPSA99999"
#define NOTE  EMU "/.previous/PPSA99999.merge"

static void
check_files_in_place(void) {
  CHECK(holds("homebrew/PPSA99999/roms/game.bin", "the person's game"));
  CHECK(holds("homebrew/PPSA99999/saves/a/slot1", "save"));
}

static void
check_updated(void) {
  CHECK(holds("homebrew/PPSA99999/eboot.bin", "NEW"));
  CHECK(there("homebrew/PPSA99999/sce_sys/param.json"));
  check_files_in_place();
  CHECK(!there(NOTE));
  CHECK(!there(PREV "/sce_sys/param.json"));        /* the old copy does not look like a game */
}

/* ------------------------------------------------------------------ the exchange */
static void
test_exchange(void) {
  char name[64];
  install_old("plain");
  update("");
  check_updated();

  static const char *const dies[] = { "die1", "die2", "die3" };
  for(int i = 0; i < 3; i++) {
    snprintf(name, sizeof name, "%s-page", dies[i]);
    install_old(name);
    CHECK(update(dies[i]) == 1);
    open_page();
    check_files_in_place();
    CHECK(there("homebrew/PPSA99999/sce_sys/param.json"));
    CHECK(!there(NOTE));
    update("");
    check_updated();

    snprintf(name, sizeof name, "%s-again", dies[i]);
    install_old(name);
    CHECK(update(dies[i]) == 1);
    update("");
    check_updated();
  }

  static const char *const faults[] = { "fail1", "fail2" };
  for(int i = 0; i < 2; i++) {
    install_old(faults[i]);
    update(faults[i]);
    CHECK(holds("homebrew/PPSA99999/eboot.bin", "OLD"));
    CHECK(there("homebrew/PPSA99999/sce_sys/param.json"));
    check_files_in_place();
    CHECK(!there(NOTE));
    update("");
    check_updated();
  }

  /* the files cannot be moved: they stay in the old version, which is not deleted while the note says so */
  install_old("failmerge");
  update("failmerge");
  CHECK(holds("homebrew/PPSA99999/eboot.bin", "NEW"));
  CHECK(holds(PREV "/roms/game.bin", "the person's game"));
  CHECK(there(NOTE));
  update("failmerge");
  CHECK(holds(PREV "/roms/game.bin", "the person's game"));
  CHECK(there(NOTE));
  update("");
  check_updated();

  /* an old version that cannot be emptied: the update fails, the installed one stays as it is (not for root, which may write anywhere) */
  if(geteuid() != 0) {
    install_old("locked");
    static const char *const dirs[] = { "PS5-Cooling-Center", EMU, EMU "/.previous", PREV, PREV "/locked" };
    for(size_t i = 0; i < sizeof dirs / sizeof dirs[0]; i++) mkdir(at(dirs[i]), 0777);
    put(at(PREV "/locked/f"), "x");
    chmod(at(PREV "/locked"), 0500);
    update("");
    CHECK(holds("homebrew/PPSA99999/eboot.bin", "OLD"));
    check_files_in_place();
    chmod(at(PREV "/locked"), 0700);
  }

  /* a file the person deleted after an update does not come back with the next one */
  install_old("deleted");
  update("");
  unlink(at("homebrew/PPSA99999/roms/game.bin"));
  update("");
  CHECK(!there("homebrew/PPSA99999/roms/game.bin"));
}

/* ------------------------------------------------------------------ the page */
/* the "left" text of the one catalog entry, as the page gets it */
static const char *
left_shown(void) {
  static char buf[400];
  cJSON *o = ps5tm_emustore_json(0);
  const cJSON *a = cJSON_GetArrayItem(cJSON_GetObjectItem(o, "apps"), 0);
  const cJSON *l = cJSON_GetObjectItem(a, "left");
  snprintf(buf, sizeof buf, "%s", cJSON_IsString(l) ? l->valuestring : "(no field)");
  cJSON_Delete(o);
  return buf;
}

static void
test_page(void) {
  g_entries = calloc(1, sizeof *g_entries);
  g_n = 1;
  snprintf(g_entries->id, sizeof g_entries->id, "PPSA99999");
  snprintf(g_entries->title_id, sizeof g_entries->title_id, "PPSA99999");
  snprintf(g_entries->name, sizeof g_entries->name, "TestEmu");

  /* files that could not be taken over are named until a later try took them (at most one try a minute) */
  install_old("leftnote");
  update("failmerge");
  g_fault = "failmerge";
  CHECK(strstr(left_shown(), "/.previous/PPSA99999") != NULL);
  g_fault = "";
  CHECK(strstr(left_shown(), "/.previous/PPSA99999") != NULL);            /* the minute is not over */
  g_mono += 61000;
  CHECK(!strcmp(left_shown(), ""));
  check_updated();

  /* a folder of this name with another program in it is left alone */
  static const char k_other[] = "{\"titleId\":\"PPSA00000\"}";
  install_old("other");
  put(at("homebrew/PPSA99999/sce_sys/param.json"), k_other);
  em_place_t p[16];
  const int np = list_places(p, 16);
  char dir[320] = "", cv[24] = "";
  cJSON *inst = cJSON_CreateObject();
  CHECK(folder_of(p, np, inst, "PPSA99999", dir, sizeof dir, cv, sizeof cv) != 0);
  cJSON_Delete(inst);
  char msg[400] = "";
  CHECK(action_load(g_entries, msg, sizeof msg) == 409);
  CHECK(strstr(msg, "anderes Programm") != NULL);
  update("");                                                            /* put there while the download ran */
  CHECK(holds("homebrew/PPSA99999/eboot.bin", "OLD"));
  CHECK(holds("homebrew/PPSA99999/sce_sys/param.json", k_other));
  CHECK(!there(PREV));
  check_files_in_place();
}

/* ------------------------------------------------------------------ what a download keeps */
static void
test_download(void) {
  static const char *const dirs[] = { "PS5-Cooling-Center", EMU, EMU "/.staging" };
  char note[96];
  size_t zn = 0;
  char *zip = read_file(g_zip, 1 << 20, &zn);
  cJSON *d = cJSON_Parse(g_detail);
  snprintf(note, sizeof note, "%s %zu", cJSON_GetObjectItem(d, "sha256")->valuestring, zn);
  cJSON_Delete(d);

  /* a passing server error keeps the part */
  install_old("http503");
  for(size_t i = 0; i < 3; i++) mkdir(at(dirs[i]), 0777);
  FILE *f = fopen(at(EMU "/.staging/PPSA99999.zip.part"), "wb");
  fwrite(zip, 1, zn / 2, f);
  fclose(f);
  put(at(EMU "/.staging/PPSA99999.zip.id"), note);
  g_status = 503;
  update("");
  struct stat st;
  CHECK(stat(at(EMU "/.staging/PPSA99999.zip.part"), &st) == 0 && (size_t)st.st_size == zn / 2);
  CHECK(holds("homebrew/PPSA99999/eboot.bin", "OLD"));
  g_status = 200;
  update("");
  check_updated();

  /* an archive that lies there with the right size but other contents is not unpacked: it is fetched again */
  install_old("wrongzip");
  for(size_t i = 0; i < 3; i++) mkdir(at(dirs[i]), 0777);
  f = fopen(at(EMU "/.staging/PPSA99999.zip"), "wb");
  for(size_t i = 0; i < zn; i++) fputc(0, f);
  fclose(f);
  put(at(EMU "/.staging/PPSA99999.zip.id"), note);
  update("");
  check_updated();
  free(zip);
}

int
main(int argc, char **argv) {
  if(argc < 2) return 2;
  setvbuf(stdout, NULL, _IONBF, 0);
  if(chdir(argv[1]) != 0) return 2;
  snprintf(g_zip, sizeof g_zip, "new.zip");
  mkdir(PS5TM_DATA_DIR, 0777);

  /* the catalog says what the archive is */
  size_t zn = 0;
  char *zip = read_file(g_zip, 1 << 20, &zn);
  if(!zip) return 2;
  uint8_t dg[32];
  char hex[65];
  ps5tm_sha256_t s;
  ps5tm_sha256_init(&s);
  ps5tm_sha256_update(&s, zip, zn);
  ps5tm_sha256_final(&s, dg);
  ps5tm_sha256_hex(dg, hex);
  free(zip);
  snprintf(g_detail, sizeof g_detail, "{\"titleid\":\"PPSA99999\",\"status\":\"available\",\"format\":\"zip\","
           "\"artifact_url\":\"https://github.com/x/y/releases/download/v/a.zip\",\"sha256\":\"%s\",\"size\":%zu}", hex, zn);
  ps5tm_sha256_init(&s);
  ps5tm_sha256_update(&s, g_detail, strlen(g_detail));
  ps5tm_sha256_final(&s, dg);
  ps5tm_sha256_hex(dg, hex);
  g_files = cJSON_CreateObject();
  cJSON_AddStringToObject(g_files, "apps/PPSA99999.json", hex);
  snprintf(g_base, sizeof g_base, "https://prosperostore.net/api/v1/");

  test_exchange();
  test_download();
  test_page();
  printf("emuupdate: %d Pruefungen, %d Fehler\n", checks, fails);
  return fails ? 1 : 0;
}
