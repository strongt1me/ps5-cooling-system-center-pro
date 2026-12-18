/* Host test of the list "Dumps aus dem Disc-Bereich" (src/dump_lib.c, 18.12.2026): where the search looks. On a stick or an M.2 drive it walks from the
   top; on the console's own storage only below "homebrew" - and, since this test, in the folder of the dump settings. Before that a dump on the console's
   storage in a folder of the user's own ("Test Einzeln") was written but never listed, so the list could not delete it either. The drives are folders of
   the test's own (DL_ROOT). */
#include "../../src/dump_lib.c"

static int g_fail, g_checks;
#define CHECK(c, ...) do { g_checks++; if(!(c)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

/* ---- the rest of the app ---- */
static char g_subdir[96];
static int  g_entered;
void ps5tm_dump_subdir(char *out, size_t len) { snprintf(out, len, "%s", g_subdir); }
unsigned ps5tm_pkg_drives(ps5tm_pkgdrive_t *out, unsigned max) {
  if(max < 2) return 0;
  memset(out, 0, 2 * sizeof(*out));
  snprintf(out[0].mount, sizeof(out[0].mount), "/user");
  snprintf(out[0].base, sizeof(out[0].base), "%s", DL_ROOT "/data");
  snprintf(out[0].label, sizeof(out[0].label), "Interne SSD");
  out[0].internal = 1;
  snprintf(out[1].mount, sizeof(out[1].mount), "/mnt/usb0");
  snprintf(out[1].base, sizeof(out[1].base), "%s", DL_ROOT "/usb0");
  snprintf(out[1].label, sizeof(out[1].label), "usb0");
  return 2;
}
int ps5tm_library_update_titles(ps5tm_libupd_t *out, int max) { (void)out; (void)max; return 0; }
int ps5tm_drive_enter(const char *path) { (void)path; g_entered++; return 1; }
void ps5tm_drive_leave(int token) { (void)token; g_entered--; }
int ps5tm_usbeject_busy(void) { return 0; }
#undef pthread_create
int ps5tm_thread_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *x) { (void)a; return pthread_create(t, NULL, f, x); }

/* ---- the "drives" ---- */
static void
mkdirs(const char *path) {
  char p[768];
  snprintf(p, sizeof(p), "%s", path);
  for(char *s = p + 1; *s; s++)
    if(*s == '/') { *s = 0; mkdir(p, 0755); *s = '/'; }
  mkdir(p, 0755);
}

/* a dump as the Disc tab leaves it: the folder with sce_sys and the info file next to it */
static void
mk_dump(const char *drive, const char *dir, const char *folder, const char *origin) {
  char p[768];
  snprintf(p, sizeof(p), DL_ROOT "/%s/%s/%s/sce_sys", drive, dir, folder);
  mkdirs(p);
  snprintf(p, sizeof(p), DL_ROOT "/%s/%s/%s" INFO_SUFFIX, drive, dir, folder);
  FILE *f = fopen(p, "w");
  if(!f) { printf("cannot write %s\n", p); exit(2); }
  fprintf(f, "{\"origin\":\"%s\",\"state\":\"done\",\"title\":\"Test\"}", origin);
  fclose(f);
}

static void
scan(const char *subdir) {
  snprintf(g_subdir, sizeof(g_subdir), "%s", subdir);
  CHECK(ps5tm_dumplib_start(0) == 1, "the search did not start");
  for(int i = 0; i < 2000 && ps5tm_dumplib_busy(); i++) usleep(5 * 1000);
  CHECK(!ps5tm_dumplib_busy(), "the search did not end");
  CHECK(g_entered == 0, "a drive was entered and not left (%d)", g_entered);
}

/* how often the list names this dump */
static int
listed(const char *mount, const char *dir, const char *folder) {
  int n = 0;
  cJSON *j = ps5tm_dumplib_json();
  const cJSON *e;
  cJSON_ArrayForEach(e, cJSON_GetObjectItem(j, "dumps")) {
    const cJSON *m = cJSON_GetObjectItem(e, "mount"), *d = cJSON_GetObjectItem(e, "dir"), *f = cJSON_GetObjectItem(e, "folder");
    if(cJSON_IsString(m) && cJSON_IsString(d) && cJSON_IsString(f) && !strcmp(m->valuestring, mount) && !strcmp(d->valuestring, dir) &&
       !strcmp(f->valuestring, folder))
      n++;
  }
  cJSON_Delete(j);
  return n;
}

static int
total(void) {
  cJSON *j = ps5tm_dumplib_json();
  const int n = cJSON_GetArraySize(cJSON_GetObjectItem(j, "dumps"));
  cJSON_Delete(j);
  return n;
}

int
main(void) {
  mk_dump("data", "homebrew/ps5-app-dumper/dumps", "PPSA00001_Standard", "disc-tab");
  mk_dump("data", "Test Einzeln", "CUSA00002_Eigener_Ordner", "disc-tab");
  mk_dump("data", "Test Einzeln", "PPSA00003_Fremd", "other-tool");
  mk_dump("data", "Woanders", "PPSA00004_Nicht_gesucht", "disc-tab");
  mk_dump("data", "Spiele/PS5/Dumps", "PPSA00005_Drei_Ebenen", "disc-tab");
  mk_dump("data", "homebrew/eigene", "PPSA00006_Unter_homebrew", "disc-tab");
  mk_dump("usb0", "Test Einzeln", "PPSA00007_Stick", "disc-tab");

  /* the folder the app ships with: only below "homebrew" on the console's storage, the stick from the top */
  scan("homebrew/ps5-app-dumper/dumps");
  CHECK(listed("/user", "homebrew/ps5-app-dumper/dumps", "PPSA00001_Standard") == 1, "the dump in the standard folder is missing");
  CHECK(listed("/user", "homebrew/eigene", "PPSA00006_Unter_homebrew") == 1, "the dump below homebrew is missing");
  CHECK(listed("/mnt/usb0", "Test Einzeln", "PPSA00007_Stick") == 1, "the dump on the stick is missing");
  CHECK(listed("/user", "Test Einzeln", "CUSA00002_Eigener_Ordner") == 0, "a folder that is not the settings' was searched on the console's storage");
  CHECK(total() == 3, "%d dumps listed, 3 expected", total());

  /* a folder of the user's own on the console's storage: its dumps are listed, a foreign folder in it and other folders are not */
  scan("Test Einzeln");
  CHECK(listed("/user", "Test Einzeln", "CUSA00002_Eigener_Ordner") == 1, "the dump in the settings' folder on the console's storage is missing");
  CHECK(listed("/user", "Test Einzeln", "PPSA00003_Fremd") == 0, "a folder without the Disc tab's mark was listed");
  CHECK(listed("/user", "Woanders", "PPSA00004_Nicht_gesucht") == 0, "the console's storage was searched outside homebrew and the settings' folder");
  CHECK(listed("/user", "homebrew/ps5-app-dumper/dumps", "PPSA00001_Standard") == 1, "the dump in the standard folder is missing");
  CHECK(total() == 4, "%d dumps listed, 4 expected", total());
  {
    char dest[512] = "", state[32] = "", err[256] = "";
    const int rc = ps5tm_dumplib_locate("/user", "Test Einzeln", "CUSA00002_Eigener_Ordner", dest, sizeof(dest), state, sizeof(state), err, sizeof(err));
    CHECK(rc == 200 && !strcmp(dest, DL_ROOT "/data/Test Einzeln") && !strcmp(state, "done"), "locate: %d \"%s\" \"%s\" %s", rc, dest, state, err);
    CHECK(ps5tm_dumplib_is_ours(dest, "CUSA00002_Eigener_Ordner") == 1, "the dump is not taken for one of the Disc tab");
  }

  /* three folders deep */
  scan("Spiele/PS5/Dumps");
  CHECK(listed("/user", "Spiele/PS5/Dumps", "PPSA00005_Drei_Ebenen") == 1, "the dump three folders deep is missing");
  CHECK(total() == 4, "%d dumps listed, 4 expected", total());

  /* a folder below homebrew is found by the walk of homebrew already: once, not twice */
  scan("homebrew/eigene");
  CHECK(listed("/user", "homebrew/eigene", "PPSA00006_Unter_homebrew") == 1, "the dump below homebrew is listed %d times",
        listed("/user", "homebrew/eigene", "PPSA00006_Unter_homebrew"));
  CHECK(total() == 3, "%d dumps listed, 3 expected", total());
  scan("homebrew");
  CHECK(total() == 3, "%d dumps listed, 3 expected", total());

  /* no folder (the stored name was not safe), and one that is not there */
  scan("");
  CHECK(total() == 3, "%d dumps listed, 3 expected", total());
  scan("Gibt es nicht");
  CHECK(total() == 3, "%d dumps listed, 3 expected", total());

  printf("dumplib: %d checks, %d failed\n", g_checks, g_fail);
  if(!g_fail) printf("dumplib: ok\n");
  return g_fail ? 1 : 0;
}
