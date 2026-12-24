/* Host test of src/dump_unpkg.c: made-up app.pkg and patch.pkg of one game, unpacked into one sce_sys the way dump_job.c does it (the update first, then
 * the game). What the update brings anew wins, what describes a package stays the game's, and param.sfo gets the update's version. */
#include "dump_image.h"
#include "dump_unpkg.h"
#include "ps5tm.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int fails, checks;
#define CHECK(c) do { checks++; if(!(c)) { fails++; printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while(0)

void ps5tm_log(const char *l, const char *c, const char *f, ...) { (void)l; (void)c; (void)f; }
int  ps5tm_path_drive_present(const char *p) { (void)p; return 1; }

static void be(uint8_t *p, uint32_t v, int n) { while(n--) { p[n] = (uint8_t)v; v >>= 8; } }
static void le(uint8_t *p, uint32_t v, int n) { for(int i = 0; i < n; i++) p[i] = (uint8_t)(v >> (8 * i)); }

/* APP_VER (8 bytes of room) and CATEGORY (4) */
static size_t
make_sfo(uint8_t *o, const char *ver, const char *cat) {
  memset(o, 0, 128);
  memcpy(o, "\0PSF\1\1\0\0", 8);
  le(o + 8, 52, 4); le(o + 12, 72, 4); le(o + 16, 2, 4);
  le(o + 20, 0, 2); le(o + 22, 0x204, 2); le(o + 24, (uint32_t)strlen(ver) + 1, 4); le(o + 28, 8, 4); le(o + 32, 0, 4);
  le(o + 36, 8, 2); le(o + 38, 0x204, 2); le(o + 40, (uint32_t)strlen(cat) + 1, 4); le(o + 44, 4, 4); le(o + 48, 8, 4);
  memcpy(o + 52, "APP_VER\0CATEGORY", 17);
  strcpy((char *)o + 72, ver);
  strcpy((char *)o + 80, cat);
  return 84;
}

typedef struct { uint32_t type; const char *name; const void *data; size_t len; int enc; } ent_t;

static void
make_pkg(const char *path, const ent_t *e, unsigned n) {
  static uint8_t o[65536];
  memset(o, 0, sizeof(o));
  memcpy(o, "\x7F" "CNT", 4);
  be(o + 0x12, n + 1, 2);
  be(o + 0x18, 0x100, 4);
  uint32_t names = 0x2000, nl = 1, at = 0x3000;
  for(unsigned i = 0; i < n; i++) {
    uint8_t *t = o + 0x100 + 32 * (i + 1);
    be(t, e[i].type, 4);
    be(t + 4, nl, 4);
    if(e[i].enc) be(t + 8, 0x80000000u, 4);
    strcpy((char *)o + names + nl, e[i].name);
    nl += (uint32_t)strlen(e[i].name) + 1;
    be(t + 16, at, 4);
    be(t + 20, (uint32_t)e[i].len, 4);
    memcpy(o + at, e[i].data, e[i].len);
    at += ((uint32_t)e[i].len + 15) & ~15u;
  }
  be(o + 0x100, 0x200, 4); be(o + 0x110, names, 4); be(o + 0x114, nl, 4);
  FILE *f = fopen(path, "wb");
  fwrite(o, 1, at, f);
  fclose(f);
}

static const char *
text(const char *dir, const char *rel) {
  static char b[256];
  char p[512];
  memset(b, 0, sizeof(b));
  snprintf(p, sizeof(p), "%s/%s", dir, rel);
  FILE *f = fopen(p, "rb");
  if(!f) return "(fehlt)";
  if(fread(b, 1, sizeof(b) - 1, f) == 0) b[0] = 0;
  fclose(f);
  return b;
}

int
main(int argc, char **argv) {
  const char *dir = argc > 1 ? argv[1] : ".";
  char app[512], upd[512], sce[512];
  snprintf(app, sizeof(app), "%s/app.pkg", dir);
  snprintf(upd, sizeof(upd), "%s/patch.pkg", dir);
  snprintf(sce, sizeof(sce), "%s/sce_sys", dir);
  uint8_t s1[128], s2[128];
  const size_t n1 = make_sfo(s1, "01.00", "gd"), n2 = make_sfo(s2, "01.02", "gp");
  const ent_t a[] = { { 0x1000, "param.sfo", s1, n1, 0 }, { 0x1200, "icon0.png", "altes Bild", 10, 0 }, { 0x1400, "trophy/trophy00.trp", "alt", 3, 0 },
                      { 0x1001, "playgo-chunk.dat", "Spiel", 5, 0 }, { 0x400, "license.dat", "L1", 2, 0 }, { 0x1006, "pic1.png", "nur im Spiel", 12, 0 } };
  const ent_t u[] = { { 0x1000, "param.sfo", s2, n2, 0 }, { 0x1200, "icon0.png", "neues Bild", 10, 0 }, { 0x1400, "trophy/trophy00.trp", "neu", 3, 0 },
                      { 0x1001, "playgo-chunk.dat", "Update", 6, 0 }, { 0x400, "license.dat", "L2", 2, 0 }, { 0x409, "psreserved.dat", "P", 1, 0 },
                      { 0x1260, "changeinfo/changeinfo.xml", "<xml>", 5, 0 } };
  make_pkg(app, a, 6);
  make_pkg(upd, u, 7);

  dj_unpkg_res_t r;
  CHECK(ps5tm_dump_unpkg_ps4_update(upd, sce, NULL, NULL, NULL, &r) == 0);
  CHECK(r.extracted == 3 && !strcmp(r.app_ver, "01.02"));
  CHECK(!strcmp(text(sce, "param.sfo"), "(fehlt)") && !strcmp(text(sce, "playgo-chunk.dat"), "(fehlt)"));
  CHECK(ps5tm_dump_unpkg_ps4(app, sce, ".teil", NULL, NULL, NULL, &r) == 0);
  CHECK(r.extracted == 4 && r.existing == 2 && r.deferred[1] == 1);
  CHECK(!strcmp(text(sce, "icon0.png"), "neues Bild") && !strcmp(text(sce, "trophy/trophy00.trp"), "neu"));
  CHECK(!strcmp(text(sce, "pic1.png"), "nur im Spiel") && !strcmp(text(sce, "changeinfo/changeinfo.xml"), "<xml>"));
  CHECK(!strcmp(text(sce, "playgo-chunk.dat"), "Spiel") && !strcmp(text(sce, "license.dat"), "L1"));
  /* the second pass of dump_job.c, with the update's own part, changes none of it */
  CHECK(ps5tm_dump_unpkg_ps4(upd, sce, ".teil", NULL, NULL, NULL, &r) == 0);
  CHECK(r.extracted == 1 && r.deferred[1] == 0 && !strcmp(text(sce, "license.dat"), "L1") && !strcmp(text(sce, "psreserved.dat"), "P"));
  CHECK(!memcmp(text(sce, "param.sfo.teil"), s1, n1));

  /* Encrypted entries (24.12.2026) are no files: the game's readable trophy file stays the one that counts, whatever the update holds; the license
     files, encrypted by nature, are written as before. */
  {
    char sce2[520];
    snprintf(sce2, sizeof(sce2), "%s/sce_sys2", dir);
    const ent_t a2[] = { { 0x1000, "param.sfo", s1, n1, 0 }, { 0x403, "npbind.dat", "xx", 2, 1 }, { 0x402, "nptitle.dat", "yy", 2, 1 },
                         { 0x1400, "trophy/trophy00.trp", "lesbar", 6, 0 }, { 0x400, "license.dat", "L1", 2, 1 }, { 0x401, "license.info", "L3", 2, 1 } };
    const ent_t u2[] = { { 0x1000, "param.sfo", s2, n2, 0 }, { 0x1400, "trophy/trophy00.trp", "Salat", 5, 1 }, { 0x1200, "icon0.png", "neues Bild", 10, 0 } };
    make_pkg(app, a2, 6);
    make_pkg(upd, u2, 3);
    CHECK(ps5tm_dump_unpkg_ps4_update(upd, sce2, NULL, NULL, NULL, &r) == 0 && r.extracted == 1 && r.skipped == 1 && !strcmp(r.app_ver, "01.02"));
    CHECK(ps5tm_dump_unpkg_ps4(app, sce2, ".teil", NULL, NULL, NULL, &r) == 0 && r.extracted == 4 && r.skipped == 2);
    CHECK(!strcmp(text(sce2, "trophy/trophy00.trp"), "lesbar"));
    CHECK(!strcmp(text(sce2, "npbind.dat"), "(fehlt)") && !strcmp(text(sce2, "nptitle.dat"), "(fehlt)"));
    CHECK(!strcmp(text(sce2, "license.dat"), "L1") && !strcmp(text(sce2, "license.info"), "L3"));
  }

  /* the version */
  char v[16];
  CHECK(dimg_sfo_set_text(s1, n1, "APP_VER", "01.02") == 0 && dimg_sfo_text(s1, n1, "APP_VER", v, sizeof(v)) == 0 && !strcmp(v, "01.02"));
  CHECK(dimg_sfo_text(s1, n1, "CATEGORY", v, sizeof(v)) == 0 && !strcmp(v, "gd"));
  CHECK(dimg_sfo_set_text(s1, n1, "APP_VER", "01.02") == 1);
  CHECK(dimg_sfo_set_text(s1, n1, "APP_VER", "1") == 0 && dimg_sfo_text(s1, n1, "APP_VER", v, sizeof(v)) == 0 && !strcmp(v, "1") && s1[74] == 0 && s1[76] == 0);
  CHECK(dimg_sfo_set_text(s1, n1, "APP_VER", "01.02.34") == -1 && dimg_sfo_set_text(s1, n1, "TITLE", "x") == -1);
  CHECK(dimg_sfo_set_text(s1, n1 - 3, "CATEGORY", "gp") == -1 && dimg_sfo_set_text(s1, 10, "APP_VER", "1") == -1);
  printf("dumpunpkg: %d Prüfungen, %d Fehler\n", checks, fails);
  return fails != 0;
}
