/* Host test (22.12.2026): evaluate() of src/pkginstall.c, the one place that decides whether a package is given to the console. It is cut out of the source
 * (run.sh). test/sfosafe shows that the reader marks a param.sfo that can power the console off; this shows that the installer then refuses, before anything
 * of the console is asked, and that a package split into parts is judged by what is in the parts, not by their header, which never carries the mark. */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "pkginst.h"
#include "ps5tm.h"
#include "sfosafe.h"

static int g_bad, g_good;
#define CHECK(c, what) do { if(c) g_good++; else { g_bad++; printf("FAIL %s (line %d)\n", what, __LINE__); } } while(0)

/* the test's own world */
static ps5tm_pkg_t g_found, g_real;                      /* what the search knows of the package, and what is in its parts */
static uint64_t g_total, g_free;
static int g_asked_console, g_free_known, g_installed, g_real_rc;

int
ps5tm_pkgscan_find(const char *id, ps5tm_pkg_t *out) {
  (void)id;
  *out = g_found;
  return 0;
}

int
ps5tm_pkgscan_slices(const char *id, ps5tm_pkgslice_t *out, unsigned max, unsigned *n, uint64_t *total, char *why, size_t why_len) {
  (void)id; (void)max; (void)why; (void)why_len;
  memset(out, 0, sizeof(*out));
  snprintf(out->path, sizeof(out->path), "%sx", PKGLIVE_PREFIX);      /* no file on the PC to look at */
  out->size = g_total;
  *n = 1;
  *total = g_total;
  return 0;
}

int
ps5tm_pkg_parse_slices(const ps5tm_pkgslice_t *sl, unsigned n, uint64_t total, ps5tm_pkg_t *out) {
  (void)sl; (void)n; (void)total;
  *out = g_real;
  return g_real_rc;
}

void
ps5tm_gamestate_get(ps5tm_gamestate_t *out) {
  memset(out, 0, sizeof(*out));
  g_asked_console++;
}

int ps5tm_pkginst_busy(void) { g_asked_console++; return 0; }

unsigned
ps5tm_pkg_drives(ps5tm_pkgdrive_t *out, unsigned max) {
  (void)max;
  memset(out, 0, sizeof(*out));
  if(!g_free_known) return 0;
  out->internal = 1;
  out->free_bytes = g_free;
  return 1;
}

static int other_job_active(void) { return 0; }
static int content_present(const ps5tm_pkg_t *p) { (void)p; g_asked_console++; return 0; }
static int kraken_plays(const char *t) { (void)t; return 0; }
static void norm_version(const char *v, char *out, size_t n) { snprintf(out, n, "%s", v); }
static int ver_cmp(const char *a, const char *b) { return strcmp(a, b); }

static int
installed_state(const char *title_id, char *ver, size_t ver_len) {
  (void)title_id;
  g_asked_console++;
  if(ver_len) ver[0] = 0;
  return g_installed;
}

#include "evaluate.inc"

static void
game(ps5tm_pkg_t *p, const char *kind) {
  memset(p, 0, sizeof(*p));
  p->valid = 1;
  p->plat = 4;
  snprintf(p->title_id, sizeof(p->title_id), "CUSA12345");
  snprintf(p->content_id, sizeof(p->content_id), "EP0001-CUSA12345_00-ABCDEFGH01234567");
  snprintf(p->kind, sizeof(p->kind), "%s", kind);
  snprintf(p->version, sizeof(p->version), "01.00");
}

static eval_t g_e;                                       /* some hundred kilobytes: not on the stack */

static void
run(void) {
  g_asked_console = 0;
  evaluate("x", &g_e);
}

int
main(void) {
  const uint64_t GiB = 1ull << 30;
  g_total = 10 * GiB;
  g_free_known = 1;
  g_free = 100 * GiB;
  g_installed = 0;

  /* a good PS4 game: nothing about the param.sfo, and it may be installed */
  game(&g_found, "base");
  run();
  CHECK(g_e.http == 200 && !g_e.block[0], "a good PS4 game is not refused");
  CHECK(!strstr(g_e.warn, "param.sfo") && !strstr(g_e.block, "param.sfo"), "... and nothing is said of its param.sfo");
  CHECK(g_asked_console > 0, "... and the console was asked whether it is there already");

  /* a damaged add-on field: refused with its name, before anything of the console is asked */
  game(&g_found, "base");
  g_found.sfo_bad = SFOSAFE_ADDCONT;
  snprintf(g_found.sfo_field, sizeof(g_found.sfo_field), "SERVICE_ID_ADDCONT_ADD_1");
  run();
  CHECK(g_e.http == 409 && strstr(g_e.block, "SERVICE_ID_ADDCONT_ADD_1") && strstr(g_e.block, "ausschalten"), "a damaged add-on field: refused, the field is named");
  CHECK(!g_e.transient, "... and not as \"not now\": trying again changes nothing");
  CHECK(g_asked_console == 0, "... before the console is asked anything");

  /* another id field */
  game(&g_found, "update");
  g_installed = 1;
  g_found.sfo_bad = SFOSAFE_FIELD;
  snprintf(g_found.sfo_field, sizeof(g_found.sfo_field), "TITLE_ID");
  run();
  CHECK(g_e.http == 409 && strstr(g_e.block, "TITLE_ID") && !strstr(g_e.block, "Dump Forge"), "a bad id field of an update: refused, the field is named");
  g_installed = 0;

  /* no param.sfo, or one that cannot be read as one */
  game(&g_found, "base");
  g_found.sfo_bad = SFOSAFE_DAMAGED;
  run();
  CHECK(g_e.http == 409 && strstr(g_e.block, "fehlt oder ist beschädigt"), "a missing or damaged param.sfo: refused");

  /* parts: their header never carries the mark, what is in them does */
  game(&g_found, "base");
  g_found.parts = 2;
  game(&g_real, "base");
  g_real.sfo_bad = SFOSAFE_FIELD;
  snprintf(g_real.sfo_field, sizeof(g_real.sfo_field), "CONTENT_ID");
  g_real_rc = 0;
  run();
  CHECK(g_e.http == 409 && strstr(g_e.block, "CONTENT_ID"), "a split package is judged by the package in its parts");
  CHECK(g_asked_console == 0, "... before the console is asked anything");
  g_real.sfo_bad = 0;
  g_real.sfo_field[0] = 0;
  run();
  CHECK(g_e.http == 200 && !g_e.block[0], "good parts are not refused");
  g_real_rc = -1;
  run();
  CHECK(g_e.http == 409 && strstr(g_e.block, "Teile"), "parts that cannot be read as a package: refused");
  g_real_rc = 0;

  /* an add-on is not judged by the reader (its mark is 0) and goes the usual way */
  game(&g_found, "dlc");
  run();
  CHECK(g_e.http == 200 && !g_e.block[0], "an add-on without a mark is not refused");

  /* a PS4 package whose file ends before its game image does (26.12.2026) */
  game(&g_found, "base");
  g_found.image_end = g_total;
  run();
  CHECK(g_e.http == 200 && !g_e.block[0], "a package that ends with its image is complete");
  g_found.image_end = g_total + 1;
  run();
  CHECK(g_e.http == 409 && strstr(g_e.block, "unvollständig") && strstr(g_e.block, "fehlen 1 MB von 10241 MB"), "one byte is missing: refused, with how much");
  CHECK(!g_e.transient && g_asked_console == 0, "... not as \"not now\", and before the console is asked anything");
  g_found.image_end = 2 * g_total;
  g_found.sfo_bad = SFOSAFE_DAMAGED;
  run();
  CHECK(strstr(g_e.block, "fehlen 10240 MB von 20480 MB") && !strstr(g_e.block, "param.sfo"), "half of it is missing: that is said, not that its param.sfo is damaged");
  game(&g_found, "base");
  g_found.parts = 2;
  game(&g_real, "base");
  g_real.image_end = g_total + 5 * GiB;
  run();
  CHECK(g_e.http == 409 && strstr(g_e.block, "fehlen 5120 MB"), "parts: the package in them is judged");
  game(&g_found, "base");
  g_found.plat = 5;
  g_found.image_end = 2 * g_total;
  run();
  CHECK(g_e.http == 200 && !g_e.block[0], "a PS5 package is not judged by it");
  game(&g_found, "dlc");
  g_found.image_end = 2 * g_total;
  run();
  CHECK(g_e.http == 200 && !g_e.block[0], "nor is an add-on");

  /* the room the console wants: the package, a fifth of it and 2 GiB (0x80B21104 below that) */
  game(&g_found, "base");
  g_free = 14 * GiB;
  run();
  CHECK(g_e.http == 200 && !strstr(g_e.warn, "GB frei"), "10 GiB with 14 GiB free: no word about room");
  g_free = 14 * GiB - 1;
  run();
  CHECK(g_e.http == 200 && strstr(g_e.warn, "GB frei") && strstr(g_e.warn, "14"), "one byte less: the warning, with what the console asks for");
  CHECK(PI_SPACE_NEED(10 * GiB) == 14 * GiB && PI_SPACE_NEED(0ull) == 2 * GiB, "the sum itself");
  g_free_known = 0;
  run();
  CHECK(strstr(g_e.warn, "ließ sich nicht feststellen") != NULL, "free room unknown: said");

  /* three warnings at once still end with a whole sentence (512 bytes cut the last one) */
  game(&g_found, "update");
  g_found.parts = 2;
  game(&g_real, "base");
  snprintf(g_real.kind, sizeof(g_real.kind), "update");
  snprintf(g_found.kind, sizeof(g_found.kind), "base");
  g_found.version[0] = 0;
  g_real.version[0] = 0;
  g_installed = 1;
  g_free_known = 1;
  g_free = GiB;
  run();
  {
    const size_t l = strlen(g_e.warn);
    CHECK(g_e.http == 200 && strstr(g_e.warn, "Es gilt, was im Paket steht.") && strstr(g_e.warn, "nicht bestätigen.") && strstr(g_e.warn, "GB frei"),
          "kind, version and room: all three are said");
    CHECK(l > 0 && l + 1 < sizeof(g_e.warn) && g_e.warn[l - 1] == '.', "... and the last one is whole");
  }

  printf("pkgeval: %d ok, %d failed\n", g_good, g_bad);
  return g_bad ? 1 : 0;
}
