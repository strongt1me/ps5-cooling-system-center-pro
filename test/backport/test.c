/* Host test, see run.sh. */
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "imgread.h"
#include "ps5tm.h"
#include "third_party/cJSON.h"
#include "vercmp.h"

static int g_merges, g_kraken_merges, g_checks, g_fails;
#define CHECK(c, ...) do { g_checks++; if(!(c)) { g_fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

/* ---------------------------------------------------------------- stand-ins for the rest of the app */

int ps5tm_smp_merges_fakelib(void) { return g_merges; }
int ps5tm_kraken_merges_fakelib(void) { return g_kraken_merges; }
int ps5tm_smp_available(char *v, size_t n) { if(v && n) v[0] = 0; return 1; }
int ps5tm_usbeject_settling(const char *p) { (void)p; return 0; }
void ps5tm_config_smp_version(char *out, size_t n) { snprintf(out, n, "auto"); }
void ps5tm_log(const char *level, const char *code, const char *fmt, ...) { (void)level; (void)code; (void)fmt; }
void ps5tm_amprng_json(struct cJSON *o) { (void)o; }
const char *ps5tm_amprng_name(void) { return "libSceAmpr.sprx-0.5.4-ng"; }
int
ps5tm_thread_create(pthread_t *t, const pthread_attr_t *a, void *(*fn)(void *), void *arg) {
  return (pthread_create)(t, a, fn, arg);              /* in brackets: the C library's, not the macro of ps5tm.h */
}
const ps5tm_emu_blob_t ps5tm_emu_blobs[1], ps5tm_playgo_blobs[1];
const unsigned ps5tm_emu_blob_count = 0, ps5tm_playgo_blob_count = 0;

#include "library.inc"                       /* lib_mods_t, scan_fakelib, ps5tm_backport_dir, overlay_backports of src/library.c */

static ps5tm_libdel_t g_game;
int
ps5tm_library_delete_info(const char *id, ps5tm_libdel_t *out) {
  if(strcmp(id, "PPSA99998")) return -1;
  *out = g_game;
  return 0;
}

/* An "image" is a file with its content in the folder <file>.d beside it. */
struct imgr { char dir[512]; };
imgr_t *
imgr_open(const char *path, char *err, size_t n) {
  (void)err; (void)n;
  imgr_t *r = calloc(1, sizeof(*r));
  if(r) snprintf(r->dir, sizeof(r->dir), "%s.d", path);
  return r;
}
void imgr_close(imgr_t *r) { free(r); }
long
imgr_pread(imgr_t *r, const char *path, uint64_t off, void *buf, size_t n) {
  char p[1024];
  snprintf(p, sizeof(p), "%s%s", r->dir, path);
  FILE *f = fopen(p, "rb");
  if(!f) return -1;
  fseek(f, (long)off, SEEK_SET);
  const size_t got = fread(buf, 1, n, f);
  fclose(f);
  return (long)got;
}
int
imgr_list(imgr_t *r, const char *path, int (*cb)(const char *, int, void *), void *ctx) {
  char p[1024];
  snprintf(p, sizeof(p), "%s%s", r->dir, path);
  DIR *d = opendir(p);
  if(!d) return -1;
  struct dirent *e;
  while(cb && (e = readdir(d))) if(e->d_name[0] != '.' && cb(e->d_name, e->d_type == DT_DIR, ctx)) break;
  closedir(d);
  return 0;
}

/* ---------------------------------------------------------------- helpers */

#define GAMES ROOT "/homebrew"
#define GAME  GAMES "/PPSA99998-app"
#define IMAGE GAMES "/PPSA99998.ffpfsc"
#define BP    GAMES "/backports/PPSA99998"
#define P64   "................................................................"
#define EMU   "\x4f\x15\x3d\x1d" P64 P64 P64 P64 "[AMPR_EMU] "      /* the header and the mark of a build of ampr_emu, longer than a header */
#define OWN   "\x4f\x15\x3d\x1d..... own library "

static void
put(const char *path, const char *text) {
  char dir[1024];
  snprintf(dir, sizeof(dir), "%s", path);
  for(char *p = dir + 1; *p; p++) if(*p == '/') { *p = 0; mkdir(dir, 0755); *p = '/'; }
  if(!text) { mkdir(path, 0755); return; }
  FILE *f = fopen(path, "wb");
  if(!f) { printf("cannot write %s\n", path); exit(1); }
  fputs(text, f);
  fclose(f);
}

static int
holds(const char *path, const char *text) {
  char b[1024] = "";
  FILE *f = fopen(path, "rb");
  if(!f) return 0;
  const size_t n = fread(b, 1, sizeof(b) - 1, f);
  fclose(f);
  return n == strlen(text) && !memcmp(b, text, n);
}

static void
clean(void) {
  if(system("rm -rf '" ROOT "/homebrew' && mkdir -p '" ROOT "/homebrew'") != 0) exit(1);
}

static lib_mods_t
marks(void) {
  lib_game_t g;
  memset(&g, 0, sizeof(g));
  snprintf(g.title_id, sizeof(g.title_id), "PPSA99998");
  snprintf(g.source, sizeof(g.source), GAME);
  snprintf(g.real_path, sizeof(g.real_path), GAME);
  scan_fakelib(GAME, &g.mods);
  overlay_backports(&g, &g.mods);
  return g.mods;
}

static int
has(const lib_mods_t *m, const char *nm) {
  int n = 0;
  for(int i = 0; i < m->nlibs; i++) n += !strcasecmp(m->libs[i], nm);
  return n;
}

static int yes(const cJSON *o, const char *k) { return cJSON_IsTrue(cJSON_GetObjectItem(o, k)); }
static const char *str(const cJSON *o, const char *k) { const cJSON *v = cJSON_GetObjectItem(o, k); return cJSON_IsString(v) ? v->valuestring : ""; }

/* ---------------------------------------------------------------- the list of games */

static void
test_marks(void) {
  /* only the game */
  clean();
  put(GAME "/fakelib/libSceAmpr.sprx", OWN);
  put(GAME "/fakelib/libSceNpFoo.sprx", OWN);
  for(g_merges = 0; g_merges < 2; g_merges++) {
    lib_mods_t m = marks();
    CHECK(m.bp_from == 1 && m.nlibs == 2 && m.ampr && m.extra_libs == 1, "the game alone (%d): %d %d", g_merges, m.bp_from, m.nlibs);
  }
  /* a backport folder beside it: its libraries alone before 1.7beta14, both since; one of the same name counts once */
  put(BP "/fakelib/libScePlayGo.sprx", OWN);
  put(BP "/fakelib/LIBSCENPFOO.sprx", OWN);
  g_merges = 0;
  lib_mods_t m = marks();
  CHECK(m.bp_from == 2 && m.nlibs == 2 && !m.ampr && m.playgo && m.extra_libs == 1, "before: the backport folder alone: %d %d", m.bp_from, m.nlibs);
  g_merges = 1;
  m = marks();
  CHECK(m.bp_from == 3 && m.nlibs == 3 && m.ampr && m.playgo && m.extra_libs == 1, "since: both together: %d %d %d", m.bp_from, m.nlibs, m.extra_libs);
  CHECK(has(&m, "libSceNpFoo.sprx") == 1, "the same name counts once");
  /* a game Kraken Mount plays itself: its version decides (0.6.3 on both), not ShadowMountPlus's */
  for(int s = 0; s < 2; s++)
    for(g_kraken_merges = 0; g_kraken_merges < 2; g_kraken_merges++) {
      lib_game_t g;
      memset(&g, 0, sizeof(g));
      snprintf(g.title_id, sizeof(g.title_id), "PPSA99998");
      snprintf(g.source, sizeof(g.source), "%s", GAME);
      snprintf(g.real_path, sizeof(g.real_path), "%s", GAME);
      g.kraken_held = 1;
      g_merges = s;
      scan_libdir(GAME "/fakelib", &g.mods);
      overlay_backports(&g, &g.mods);
      CHECK(g.mods.bp_from == (g_kraken_merges ? 3 : 2) && g.mods.nlibs == (g_kraken_merges ? 3 : 2), "Kraken Mount %d, ShadowMountPlus %d: %d %d",
            g_kraken_merges, s, g.mods.bp_from, g.mods.nlibs);
    }
  g_kraken_merges = 0;
  g_merges = 1;
  /* the backport brings everything the game has: nothing comes from the game */
  put(BP "/fakelib/libSceAmpr.sprx", OWN);
  m = marks();
  CHECK(m.bp_from == 2 && m.nlibs == 3, "nothing left to add: %d %d", m.bp_from, m.nlibs);
  /* more than the names that are kept: counted all the same */
  for(int i = 0; i < 6; i++) { char p[300]; snprintf(p, sizeof(p), GAME "/fakelib/libExtra%d.sprx", i); put(p, OWN); }
  m = marks();
  CHECK(m.nlibs == MOD_LIB_NAMES && m.nlibs + m.more_libs == 9 && m.bp_from == 3, "names cut, number kept: %d + %d", m.nlibs, m.more_libs);
  /* an image that is not mounted: what is remembered of it is taken */
  {
    lib_game_t g;
    memset(&g, 0, sizeof(g));
    snprintf(g.title_id, sizeof(g.title_id), "PPSA99998");
    snprintf(g.source, sizeof(g.source), "/mnt/shadowmnt/not-there");
    snprintf(g.real_path, sizeof(g.real_path), IMAGE);
    fakelib_add(&g.mods, "libSceNpFoo.sprx");
    fakelib_add(&g.mods, "libSceOther.sprx");
    overlay_backports(&g, &g.mods);
    CHECK(g.mods.bp_from == 3 && g.mods.nlibs == 4 && has(&g.mods, "libSceOther.sprx") == 1, "an image that is not mounted: %d %d", g.mods.bp_from, g.mods.nlibs);
  }
  /* a fakelib2 counts alone, on either side */
  put(BP "/fakelib2/libSceOnly.sprx", OWN);
  m = marks();
  CHECK(m.bp_from == 2 && m.fakelib2 && m.nlibs == 1 && !m.ampr, "the backport's fakelib2 alone: %d", m.nlibs);
  clean();
  put(GAME "/fakelib2/libSceAmpr.sprx", OWN);
  put(BP "/fakelib/libScePlayGo.sprx", OWN);
  m = marks();
  CHECK(m.bp_from == 2 && !m.fakelib2 && m.nlibs == 1 && !m.ampr, "the game's fakelib2 is not added");
  /* an empty backport fakelib */
  clean();
  put(GAME "/fakelib/libSceAmpr.sprx", OWN);
  put(BP "/fakelib", NULL);
  m = marks();
  CHECK(m.bp_from == 1 && m.ampr, "an empty backport folder adds nothing");
}

/* ---------------------------------------------------------------- the window and the change */

#define STORE "libSceAmpr.sprx-0.4.2.1-nolog"

static void
test_window(void) {
  char note[600], why[300];
  int http;
  put(ROOT "/data/AMPR_EMU/" STORE, EMU "new");

  /* a game folder with a backport fakelib beside it: the file goes there (refused from 19.11. to 23.12.2026) */
  clean();
  snprintf(g_game.name, sizeof(g_game.name), "Test");
  snprintf(g_game.format, sizeof(g_game.format), "folder");
  snprintf(g_game.path, sizeof(g_game.path), GAME);
  g_game.smp = 1;
  put(GAME "/fakelib/libSceAmpr.sprx", EMU "old");
  put(BP "/fakelib/libSceNpFoo.sprx", OWN);
  for(g_merges = 0; g_merges < 2; g_merges++) {
    cJSON *o = ps5tm_amprlib_state("ampr", "PPSA99998", "", &http);
    const cJSON *in = cJSON_GetObjectItem(o, "installed");
    CHECK(http == 200 && !strcmp(str(o, "place"), "backport") && yes(o, "can_change"), "a folder with a backport fakelib can be changed: %s / %s", str(o, "place"), str(o, "why"));
    CHECK(!yes(in, "present") && yes(in, "game_lib_emu"), "not in the backport folder, but in the game");
    CHECK(yes(in, "game_lib_used") == g_merges, "the game's own counts only since 1.7beta14 (%d)", g_merges);
    CHECK(!yes(o, "kraken_ng"), "ShadowMountPlus plays it: no word of Kraken Mount's NG");
    cJSON_Delete(o);
    g_game.kraken_held = 1;                              /* Kraken Mount plays it: its version decides (0.6.3 on) */
    g_kraken_merges = !g_merges;
    o = ps5tm_amprlib_state("ampr", "PPSA99998", "", &http);
    CHECK(yes(cJSON_GetObjectItem(o, "installed"), "game_lib_used") == g_kraken_merges, "... or since Kraken Mount 0.6.3 (%d)", g_kraken_merges);
    CHECK(yes(o, "kraken_ng"), "Kraken Mount plays it: its own NG goes over libSceAmpr.sprx");
    cJSON_Delete(o);
    o = ps5tm_amprlib_state("playgo", "PPSA99998", "", &http);
    CHECK(http == 200 && !yes(o, "kraken_ng"), "... and over no other library");
    cJSON_Delete(o);
    g_game.kraken_held = g_kraken_merges = 0;
  }
  g_merges = 1;
  int rc = ps5tm_amprlib_run("ampr", "apply", "PPSA99998", NULL, STORE, note, sizeof(note), why, sizeof(why));
  CHECK(rc == 0 && holds(BP "/fakelib/libSceAmpr.sprx", EMU "new"), "put into the backport folder: %d %s", rc, why);
  CHECK(holds(GAME "/fakelib/libSceAmpr.sprx", EMU "old") && holds(BP "/fakelib/libSceNpFoo.sprx", OWN), "the game and the rest stay as they are");
  cJSON *o = ps5tm_amprlib_state("ampr", "PPSA99998", "", &http);
  const cJSON *in = cJSON_GetObjectItem(o, "installed");
  CHECK(yes(in, "present") && yes(in, "known") && !yes(in, "game_lib_used"), "now the backport's file counts");
  cJSON_Delete(o);
  rc = ps5tm_amprlib_run("ampr", "remove", "PPSA99998", NULL, NULL, note, sizeof(note), why, sizeof(why));
  CHECK(rc == 0 && access(BP "/fakelib/libSceAmpr.sprx", F_OK) != 0 && access(BP "/fakelib/libSceNpFoo.sprx", F_OK) == 0, "taken out again: %d %s", rc, why);

  /* a fakelib2 in the backport folder still stands in the way, and says so */
  put(BP "/fakelib2/libSceOnly.sprx", OWN);
  o = ps5tm_amprlib_state("ampr", "PPSA99998", "", &http);
  CHECK(!yes(o, "can_change") && strstr(str(o, "why"), "fakelib2") && !yes(cJSON_GetObjectItem(o, "installed"), "game_lib_used"), "fakelib2: %s", str(o, "why"));
  cJSON_Delete(o);

  /* a game folder without a backport folder is changed in place, as before; a backport folder without any fakelib changes nothing about that */
  clean();
  put(GAME "/fakelib/libSceAmpr.sprx", OWN);
  put(BP "/ampr_emu.index", "x");
  o = ps5tm_amprlib_state("ampr", "PPSA99998", "", &http);
  CHECK(!strcmp(str(o, "place"), "game") && yes(o, "can_change") && !yes(o, "place_choice"), "in place: %s", str(o, "place"));
  cJSON_Delete(o);

  /* a compressed image: a new backport folder gets the game's own files along, whatever ShadowMountPlus runs */
  for(g_merges = 0; g_merges < 2; g_merges++) {
    clean();
    snprintf(g_game.format, sizeof(g_game.format), "ffpfsc");
    snprintf(g_game.path, sizeof(g_game.path), IMAGE);
    put(IMAGE, "image");
    put(IMAGE ".d/fakelib/libSceAmpr.sprx", OWN);
    put(IMAGE ".d/fakelib/libSceNpFoo.sprx", OWN "foo");
    rc = ps5tm_amprlib_run("ampr", "apply", "PPSA99998", NULL, STORE, note, sizeof(note), why, sizeof(why));
    CHECK(rc == 0 && holds(BP "/fakelib/libSceAmpr.sprx", EMU "new") && holds(BP "/fakelib/libSceNpFoo.sprx", OWN "foo"), "compressed (%d): %d %s", g_merges, rc, why);
    CHECK(holds(BP "/fakelib/libSceAmpr.sprx.orig", OWN), "the game's own file is kept");
    CHECK(strstr(note, "sind 1 Dateien mitkopiert") != NULL, "the note says so: %s", note);
  }
}

/* ---------------------------------------------------------------- packs: which file must read them */

#define PACKS "AMPRPAK4"                               /* the mark of a build that reads LZ4 packs */
#define NG    "\x4f\x15\x3d\x1d" P64 P64 P64 P64 "ampr-emu-ng 0.5.4 " PACKS " AMPRZPK1"      /* AMPR EMU NG: both kinds of packs */

static void
test_packs(void) {
  char warn[400], why[400];
  clean();
  snprintf(g_game.format, sizeof(g_game.format), "folder");
  snprintf(g_game.path, sizeof(g_game.path), GAME);
  put(GAME "/ampr_assets.index", "x");
  put(GAME "/fakelib/libSceAmpr.sprx", EMU PACKS);
  put(BP "/fakelib/libSceNpFoo.sprx", OWN);
  g_merges = 0;
  int rc = ps5tm_amprlib_pack_check("PPSA99998", GAME, 0, 0, warn, sizeof(warn), why, sizeof(why));
  CHECK(rc == 1, "before 1.7beta14 the reader in the game is hidden: %d", rc);
  g_merges = 1;
  rc = ps5tm_amprlib_pack_check("PPSA99998", GAME, 0, 0, warn, sizeof(warn), why, sizeof(why));
  CHECK(rc == 0, "since then it counts: %d %s", rc, why);
  /* the backport's own file without the reader wins in both */
  put(BP "/fakelib/libSceAmpr.sprx", OWN);
  rc = ps5tm_amprlib_pack_check("PPSA99998", GAME, 0, 0, warn, sizeof(warn), why, sizeof(why));
  CHECK(rc == 1, "a file of the backport folder without the reader wins: %d", rc);
  /* ... and one with the reader stays: packing with LZ4 asks exactly this before it would put another file over it (imgjob_lz4.inc
     lz4_install_apr; at the Slim an AMPR EMU NG in the backport folder was replaced and the game ended at its start, 24.12.2026) */
  for(g_merges = 0; g_merges < 2; g_merges++) {
    put(BP "/fakelib/libSceAmpr.sprx", EMU PACKS);
    rc = ps5tm_amprlib_pack_check("PPSA99998", GAME, 0, 0, warn, sizeof(warn), why, sizeof(why));
    CHECK(rc == 0, "the backport folder's own reader counts (%d): %d %s", g_merges, rc, why);
    put(GAME "/fakelib/libSceAmpr.sprx", OWN);                    /* whatever the game itself holds */
    rc = ps5tm_amprlib_pack_check("PPSA99998", GAME, 0, 0, warn, sizeof(warn), why, sizeof(why));
    CHECK(rc == 0, "... also over a file of the game without it (%d): %d %s", g_merges, rc, why);
    put(GAME "/fakelib/libSceAmpr.sprx", EMU PACKS);
  }
  g_merges = 1;
  /* no reader: with repair the app's AMPR EMU NG goes in, for LZ4 packs as for zstd packs (test-pack for LZ4 until 24.12.2026) */
  put(ROOT "/data/AMPR_EMU/libSceAmpr.sprx-0.5.4-ng", NG);
  for(int zstd = 0; zstd < 2; zstd++) {
    put(BP "/fakelib/libSceAmpr.sprx", OWN);
    rc = ps5tm_amprlib_pack_check("PPSA99998", GAME, 1, zstd, warn, sizeof(warn), why, sizeof(why));
    CHECK(rc == 1 && holds(BP "/fakelib/libSceAmpr.sprx", NG), "NG into the backport folder (zstd %d): %d %s", zstd, rc, why);
    rc = ps5tm_amprlib_pack_check("PPSA99998", GAME, 1, zstd, warn, sizeof(warn), why, sizeof(why));
    CHECK(rc == 0, "... and then there is nothing left to do (zstd %d): %d %s", zstd, rc, why);
  }
  clean();
  put(GAME "/ampr_assets.index", "x");
  rc = ps5tm_amprlib_pack_check("PPSA99998", GAME, 1, 0, warn, sizeof(warn), why, sizeof(why));
  CHECK(rc == 1 && holds(GAME "/fakelib/libSceAmpr.sprx", NG), "NG into a game folder without a backport folder: %d %s", rc, why);
}

int
main(void) {
  test_marks();
  test_window();
  test_packs();
  printf("%d checks, %d failed\n", g_checks, g_fails);
  return g_fails != 0;
}
