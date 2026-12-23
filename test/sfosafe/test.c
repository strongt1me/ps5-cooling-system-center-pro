/* Host test (22.12.2026) of src/sfosafe.h, of sfo_bad in src/pkgparse.c and of the param.sfo dimg_write_overlay lays over a PS4 folder. */
#include "../../src/pkgparse.c"
#include "../../src/dump_image.h"

int  ps5tm_drive_enter(const char *path) { (void)path; return 1; }
void ps5tm_drive_leave(int gate) { (void)gate; }
int  ps5tm_path_drive_present(const char *path);
int  ps5tm_path_drive_present(const char *path) { (void)path; return 1; }

static int g_ok, g_fail;
#define CHECK(c, what) do { if(c) g_ok++; else { g_fail++; printf("FAIL line %d: %s\n", __LINE__, what); } } while(0)

#define CID "EP0001-CUSA12345_00-ABCDEFGH01234567"

typedef struct { const char *key; int num; const char *text; uint32_t room; } ent_t;

static void put32(uint8_t *p, uint32_t v) { for(int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }

/* a param.sfo of these entries, as the tools write it */
static size_t
make(uint8_t *d, const ent_t *e, uint32_t n) {
  size_t keys = 20 + (size_t)n * 16, k = 0, v = 0;
  for(uint32_t i = 0; i < n; i++) k += strlen(e[i].key) + 1;
  const size_t vals = (keys + k + 3) & ~(size_t)3;
  memset(d, 0, 8192);
  memcpy(d, "\0PSF\1\1\0\0", 8);
  put32(d + 8, (uint32_t)keys);
  put32(d + 12, (uint32_t)vals);
  put32(d + 16, n);
  k = 0;
  for(uint32_t i = 0; i < n; i++) {
    uint8_t *r = d + 20 + (size_t)i * 16;
    r[0] = (uint8_t)k;
    r[1] = (uint8_t)(k >> 8);
    r[2] = 4;
    r[3] = e[i].num ? 4 : 2;
    const uint32_t len = e[i].num ? 4 : (uint32_t)strlen(e[i].text) + 1;
    put32(r + 4, len);
    put32(r + 8, e[i].num ? 4 : e[i].room);
    put32(r + 12, (uint32_t)v);
    memcpy(d + keys + k, e[i].key, strlen(e[i].key) + 1);
    if(e[i].num) put32(d + vals + v, 7);
    else memcpy(d + vals + v, e[i].text, len);
    k += strlen(e[i].key) + 1;
    v += e[i].num ? 4 : e[i].room;
  }
  return vals + v;
}

static const ent_t k_good[] = {
  { "APP_VER", 0, "01.05", 8 }, { "ATTRIBUTE", 1, NULL, 4 }, { "CATEGORY", 0, "gd", 4 }, { "CONTENT_ID", 0, CID, 48 },
  { "SERVICE_ID_ADDCONT_ADD_1", 0, "", 20 }, { "SERVICE_ID_ADDCONT_ADD_2", 0, "EP0001-CUSA12345_00", 20 },
  { "TITLE", 0, "Probe", 128 }, { "TITLE_ID", 0, "CUSA12345", 12 }, { "VERSION", 0, "01.00", 8 } };
#define NGOOD (sizeof(k_good) / sizeof(k_good[0]))

static uint8_t g_sfo[8192];

/* the good file with entry i set to text */
static size_t
with(int i, const char *text) {
  ent_t e[NGOOD];
  memcpy(e, k_good, sizeof(e));
  if(i >= 0) e[i].text = text;
  return make(g_sfo, e, NGOOD);
}

static int
chk(size_t n, char *field, size_t fn) { return sfosafe_check(g_sfo, n, CID, field, fn); }

static void
rules(void) {
  char f[40];
  size_t n = with(-1, NULL);
  CHECK(chk(n, f, sizeof(f)) == SFOSAFE_OK && !f[0], "a good file");
  n = with(4, "\n\n\n");
  CHECK(chk(n, f, sizeof(f)) == SFOSAFE_ADDCONT && !strcmp(f, "SERVICE_ID_ADDCONT_ADD_1"), "line breaks in a service id");
  n = with(5, "EP0001-CUSA1234_00");
  CHECK(chk(n, f, sizeof(f)) == SFOSAFE_ADDCONT && !strcmp(f, "SERVICE_ID_ADDCONT_ADD_2"), "a service id that is too short");
  n = with(7, "CUSA1234");
  CHECK(chk(n, f, sizeof(f)) == SFOSAFE_FIELD && !strcmp(f, "TITLE_ID"), "a title id that is too short");
  n = with(7, "CUSA54321");
  CHECK(chk(n, f, sizeof(f)) == SFOSAFE_FIELD && !strcmp(f, "TITLE_ID"), "a title id that is not the header's");
  n = with(3, "EP0001-CUSA12345_00-ABCDEFGH0123456x");
  CHECK(chk(n, f, sizeof(f)) == SFOSAFE_FIELD && !strcmp(f, "CONTENT_ID"), "a content id with a small letter");
  n = with(3, "EP0002-CUSA12345_00-ABCDEFGH01234567");
  CHECK(chk(n, f, sizeof(f)) == SFOSAFE_FIELD && !strcmp(f, "CONTENT_ID"), "a content id that is not the header's");
  n = with(0, "1.05");
  CHECK(chk(n, f, sizeof(f)) == SFOSAFE_FIELD && !strcmp(f, "APP_VER"), "a version that is not 99.99");
  n = with(8, "\n");
  CHECK(chk(n, f, sizeof(f)) == SFOSAFE_FIELD && !strcmp(f, "VERSION"), "a line break as the version");
  n = with(-1, NULL);
  CHECK(sfosafe_check(g_sfo, n, "", f, sizeof(f)) == SFOSAFE_FIELD && !strcmp(f, "CONTENT_ID"), "a header without a content id: said as the content id");
  CHECK(sfosafe_check(g_sfo, n, "up0001-cusa12345_00-abcdefgh01234567", f, sizeof(f)) == SFOSAFE_FIELD && !strcmp(f, "CONTENT_ID"),
        "a header whose content id is not one: said as that, not as the title id that is compared first");
  CHECK(sfosafe_check(g_sfo, n, "short", f, sizeof(f)) == SFOSAFE_FIELD && !strcmp(f, "CONTENT_ID"), "... and a header's id that is too short is not read past its end");
  CHECK(sfosafe_check(g_sfo, n, CID, NULL, 0) == SFOSAFE_OK, "no field wanted");

  /* absent versions are fine, an absent title id is not */
  n = make(g_sfo, k_good + 1, 6);                                  /* without APP_VER, TITLE_ID and VERSION */
  CHECK(chk(n, f, sizeof(f)) == SFOSAFE_FIELD && !strcmp(f, "TITLE_ID"), "no title id");
  n = make(g_sfo, k_good + 1, 7);                                  /* without APP_VER and VERSION */
  CHECK(chk(n, f, sizeof(f)) == SFOSAFE_OK, "no versions");
  const ent_t num[] = { { "CONTENT_ID", 0, CID, 48 }, { "SERVICE_ID_ADDCONT_ADD_3", 1, NULL, 4 }, { "TITLE_ID", 0, "CUSA12345", 12 } };
  n = make(g_sfo, num, 3);
  CHECK(chk(n, f, sizeof(f)) == SFOSAFE_ADDCONT, "a service id that is a number");
  CHECK(sfosafe_blank(g_sfo, n) == 0 && sfosafe_left(g_sfo, n) == SFOSAFE_ADDCONT, "a number is not blanked, and that is told");

  /* damaged files */
  n = with(-1, NULL);
  CHECK(sfosafe_check(g_sfo, 19, CID, f, sizeof(f)) == SFOSAFE_DAMAGED, "shorter than the head");
  CHECK(sfosafe_check(NULL, 0, CID, f, sizeof(f)) == SFOSAFE_DAMAGED, "no file");
  put32(g_sfo + 16, 100000);
  CHECK(chk(n, f, sizeof(f)) == SFOSAFE_DAMAGED && !f[0], "more entries than the file can hold");
  CHECK(sfosafe_blank(g_sfo, n) == -1, "... is not blanked either");
  n = with(-1, NULL);
  put32(g_sfo + 20 + 16 * 6 + 12, 0xFFFFFFF0u);
  CHECK(chk(n, f, sizeof(f)) == SFOSAFE_DAMAGED, "a value outside the file");
  n = with(-1, NULL);
  put32(g_sfo + 8, 0xFFFFFFF0u);
  CHECK(chk(n, f, sizeof(f)) == SFOSAFE_DAMAGED, "the keys outside the file");
  /* cut at every length, and every byte of the head and the table turned over: read within the file (the sanitizer watches), never a crash */
  n = with(4, "\n\n\n");
  unsigned fine_but_left = 0, refused_but_written = 0, tried = 0;
  for(size_t l = 0; l <= n; l++) {
    uint8_t *c = malloc(l ? l : 1), *w = malloc(l ? l : 1);
    memcpy(c, g_sfo, l);
    memcpy(w, g_sfo, l);
    if(sfosafe_check(c, l, CID, f, sizeof(f)) == SFOSAFE_OK && sfosafe_left(c, l) != SFOSAFE_OK) fine_but_left++;
    if(sfosafe_blank(c, l) == -1 && memcmp(c, w, l)) refused_but_written++;
    tried++;
    free(c);
    free(w);
  }
  for(size_t i = 0; i < 20 + NGOOD * 16; i++)
    for(int b = 0; b < 8; b++) {
      uint8_t *c = malloc(n), *w = malloc(n);
      memcpy(c, g_sfo, n);
      c[i] ^= (uint8_t)(1 << b);
      memcpy(w, c, n);
      if(sfosafe_check(c, n, CID, f, sizeof(f)) == SFOSAFE_OK && sfosafe_left(c, n) != SFOSAFE_OK) fine_but_left++;
      if(sfosafe_blank(c, n) == -1 && memcmp(c, w, n)) refused_but_written++;
      tried++;
      free(c);
      free(w);
    }
  CHECK(tried > 1000 && fine_but_left == 0, "cut and turned-over files: none is called fine and has a field left to blank");
  CHECK(refused_but_written == 0, "... and none that is refused was written into");

  /* a key from a foreign file that is longer than the message's room: cut, and nothing written behind it */
  {
    struct { char f[40]; char guard[8]; } m;
    memset(&m, 0x55, sizeof(m));
    const ent_t lk[] = { { "CONTENT_ID", 0, CID, 48 }, { "SERVICE_ID_ADDCONT_ADD_9999999999999999999999999999999999999999", 0, "\n", 4 }, { "TITLE_ID", 0, "CUSA12345", 12 } };
    n = make(g_sfo, lk, 3);
    CHECK(sfosafe_check(g_sfo, n, CID, m.f, sizeof(m.f)) == SFOSAFE_ADDCONT && strlen(m.f) == 39 && !strncmp(m.f, "SERVICE_ID_ADDCONT_ADD_9", 24), "a key longer than the field's room is cut");
    int whole = 1;
    for(size_t i = 0; i < sizeof(m.guard); i++) whole &= m.guard[i] == 0x55;
    CHECK(whole, "... and nothing is written behind it");
  }
  /* two entries of one name: the first counts, as the console reads it */
  {
    const ent_t good_first[] = { { "CONTENT_ID", 0, CID, 48 }, { "TITLE_ID", 0, "CUSA12345", 12 }, { "TITLE_ID", 0, "x", 12 } };
    const ent_t bad_first[] = { { "CONTENT_ID", 0, CID, 48 }, { "TITLE_ID", 0, "x", 12 }, { "TITLE_ID", 0, "CUSA12345", 12 } };
    n = make(g_sfo, good_first, 3);
    CHECK(chk(n, f, sizeof(f)) == SFOSAFE_OK, "a good title id before a bad one of the same name: fine");
    n = make(g_sfo, bad_first, 3);
    CHECK(chk(n, f, sizeof(f)) == SFOSAFE_FIELD && !strcmp(f, "TITLE_ID"), "a bad one first: refused");
  }
  {
    const ent_t no_cid[] = { { "CATEGORY", 0, "gd", 4 }, { "TITLE_ID", 0, "CUSA12345", 12 } };
    n = make(g_sfo, no_cid, 2);
    CHECK(chk(n, f, sizeof(f)) == SFOSAFE_FIELD && !strcmp(f, "CONTENT_ID"), "no content id");
    const ent_t num_tid[] = { { "CONTENT_ID", 0, CID, 48 }, { "TITLE_ID", 1, NULL, 4 } };
    n = make(g_sfo, num_tid, 2);
    CHECK(chk(n, f, sizeof(f)) == SFOSAFE_FIELD && !strcmp(f, "TITLE_ID"), "a title id that is a number");
  }
  /* no header to compare with (a game folder): the form alone counts */
  n = with(-1, NULL);
  CHECK(sfosafe_check(g_sfo, n, NULL, f, sizeof(f)) == SFOSAFE_OK && !f[0], "without a header: a good file");
  n = with(7, "CUSA54321");
  CHECK(sfosafe_check(g_sfo, n, NULL, f, sizeof(f)) == SFOSAFE_OK, "... a title id of the right form is not compared with anything");
  n = with(7, "CUSA1234\n");
  CHECK(sfosafe_check(g_sfo, n, NULL, f, sizeof(f)) == SFOSAFE_FIELD && !strcmp(f, "TITLE_ID"), "... a line break behind a title id is seen");
  n = with(4, "\n\n\n");
  CHECK(sfosafe_check(g_sfo, n, NULL, f, sizeof(f)) == SFOSAFE_ADDCONT, "... and so is the add-on field");
}

static void
blank(void) {
  static uint8_t before[8192];
  char f[40];
  ent_t e[NGOOD];
  size_t n = with(4, "\n\n\n");
  memcpy(before, g_sfo, sizeof(before));
  CHECK(sfosafe_blank(g_sfo, n) == 1, "one field blanked");
  CHECK(chk(n, f, sizeof(f)) == SFOSAFE_OK, "then the file is fine");
  size_t diff = 0;
  for(size_t i = 0; i < n; i++) diff += g_sfo[i] != before[i];
  CHECK(diff == 4, "only the three line breaks and the length change");
  CHECK(sfosafe_blank(g_sfo, n) == 0, "nothing left to blank");
  char t[64];
  CHECK(dimg_sfo_text(g_sfo, n, "SERVICE_ID_ADDCONT_ADD_1", t, sizeof(t)) == 0 && !t[0], "the app's own reader sees an empty text");
  CHECK(dimg_sfo_text(g_sfo, n, "SERVICE_ID_ADDCONT_ADD_2", t, sizeof(t)) == 0 && !strcmp(t, "EP0001-CUSA12345_00"), "a good one stays");
  n = with(-1, NULL);
  CHECK(sfosafe_blank(g_sfo, n) == 0 && sfosafe_left(g_sfo, n) == SFOSAFE_OK, "a good file stays as it is");
  /* a room that runs past the end of the file: blanked as far as the file goes, nothing left (review 22.12.2026: it was skipped without a word) */
  memcpy(e, k_good, sizeof(e));
  e[8].key = "SERVICE_ID_ADDCONT_ADD_9";                            /* the last entry, its value at the end of the file */
  e[8].text = "\n";
  n = make(g_sfo, e, NGOOD);
  put32(g_sfo + 20 + 16 * 8 + 8, 4096);
  CHECK(sfosafe_left(g_sfo, n) == SFOSAFE_ADDCONT && sfosafe_blank(g_sfo, n) == 1 && sfosafe_left(g_sfo, n) == SFOSAFE_OK, "a room past the end is blanked up to the end");
  /* a room of megabytes in the middle of the file (review 22.12.2026): the values behind it stay, TITLE_ID and VERSION are just what must stay right */
  n = with(4, "\n\n\n");
  put32(g_sfo + 20 + 16 * 4 + 8, 0x00400000);
  memcpy(before, g_sfo, n);
  CHECK(sfosafe_blank(g_sfo, n) == 1 && sfosafe_check(g_sfo, n, CID, f, sizeof(f)) == SFOSAFE_OK, "a huge room: blanked, and the ids behind it stay right");
  {
    char t[64];
    size_t diff = 0;
    for(size_t i = 0; i < n; i++) diff += g_sfo[i] != before[i];
    CHECK(diff == 4 && dimg_sfo_text(g_sfo, n, "TITLE_ID", t, sizeof(t)) == 0 && !strcmp(t, "CUSA12345"), "... only its own three bytes and its length changed");
  }
  /* two entries on one value: not a file to write into, nothing is changed and nothing is called fine */
  n = with(4, "\n\n\n");
  put32(g_sfo + 20 + 16 * 7 + 12, sfosafe_le32(g_sfo + 20 + 16 * 4 + 12));        /* TITLE_ID lies where the add-on id lies */
  memcpy(before, g_sfo, n);
  CHECK(sfosafe_blank(g_sfo, n) == -1 && !memcmp(before, g_sfo, n) && sfosafe_left(g_sfo, n) == SFOSAFE_ADDCONT, "a value on another one: left alone, and told");
  /* more entries than any real file has: damaged, not counted through */
  {
    static uint8_t big[20 + 16 * 2000 + 64];
    memset(big, 0, sizeof(big));
    memcpy(big, "\0PSF\1\1\0\0", 8);
    put32(big + 8, 20 + 16 * 2000);
    put32(big + 12, 20 + 16 * 2000 + 8);
    put32(big + 16, 2000);
    CHECK(sfosafe_check(big, sizeof(big), CID, f, sizeof(f)) == SFOSAFE_DAMAGED && sfosafe_blank(big, sizeof(big)) == -1 && sfosafe_left(big, sizeof(big)) == SFOSAFE_DAMAGED,
          "2000 entries: damaged");
  }
  /* a text of the other kind (0x0004) is blanked as well */
  n = with(4, "x\ny");
  g_sfo[20 + 16 * 4 + 2] = 4;
  g_sfo[20 + 16 * 4 + 3] = 0;
  CHECK(sfosafe_blank(g_sfo, n) == 1 && sfosafe_left(g_sfo, n) == SFOSAFE_OK, "a text without an end mark is blanked too");
  /* values that lie inside the table: nothing is written there */
  n = with(4, "\n\n\n");
  memcpy(before, g_sfo, sizeof(before));
  put32(g_sfo + 12, 24);
  memcpy(before, g_sfo, n);
  CHECK(sfosafe_blank(g_sfo, n) == -1 && !memcmp(before, g_sfo, n), "a file that is not laid out as the tools write it is not written into");
}

/* ---- a package in memory: the container's head, a table of one or two entries, the names and the file */
static uint8_t g_pkg[0x10000];

static void
be(uint8_t *p, uint64_t v, int n) { for(int i = n - 1; i >= 0; i--, v >>= 8) p[i] = (uint8_t)v; }

static uint64_t g_rd_fail;                                         /* a read that begins here fails (a stick that drops out), 0 = none */

static int
rd(void *ctx, void *buf, size_t n, uint64_t off) {
  (void)ctx;
  if(g_rd_fail && off == g_rd_fail) return -1;
  if(off + n > sizeof(g_pkg)) return -1;
  memcpy(buf, g_pkg + off, n);
  return 0;
}

static int g_fih;                                                  /* 1: a PS5 package, the container behind its own head */

static void
pkg(uint32_t content_type, uint32_t id, const uint8_t *file, size_t len, ps5tm_pkg_t *p) {
  memset(g_pkg, 0, sizeof(g_pkg));
  memcpy(g_pkg, "\x7f" "CNT", 4);
  be(g_pkg + 4, 0x83000001u, 4);
  be(g_pkg + 0x10, 1, 4);
  be(g_pkg + 0x18, 0x800, 4);
  memcpy(g_pkg + 0x40, CID, 36);
  be(g_pkg + 0x74, content_type, 4);
  be(g_pkg + 0x800, id, 4);
  be(g_pkg + 0x800 + 16, 0x2000, 4);
  be(g_pkg + 0x800 + 20, len, 4);
  memcpy(g_pkg + 0x2000, file, len);
  if(g_fih) {
    memmove(g_pkg + 0x4000, g_pkg, 0x4000);
    memset(g_pkg, 0, 0x4000);
    memcpy(g_pkg, "\x7f" "FIH", 4);
    g_pkg[0x58 + 1] = 0x40;                                         /* where the container begins: 0x4000 */
  }
  (void)ps5tm_pkg_parse_reader(rd, NULL, sizeof(g_pkg), "a.pkg", p);
}

static void
packages(void) {
  static ps5tm_pkg_t p;
  size_t n = with(-1, NULL);
  pkg(0x1A, 0x1000, g_sfo, n, &p);
  CHECK(p.valid && p.plat == 4 && !strcmp(p.kind, "base") && p.sfo_bad == SFOSAFE_OK, "a good PS4 game");
  n = with(4, "\n\n\n");
  pkg(0x1A, 0x1000, g_sfo, n, &p);
  CHECK(p.valid && p.sfo_bad == SFOSAFE_ADDCONT && !strcmp(p.sfo_field, "SERVICE_ID_ADDCONT_ADD_1"), "a PS4 game with line breaks in it");
  pkg(0x1B, 0x1000, g_sfo, n, &p);
  CHECK(!strcmp(p.kind, "dlc") && p.sfo_bad == SFOSAFE_OK && !p.sfo_field[0], "an add-on is not judged");
  pkg(0x1C, 0x1000, g_sfo, n, &p);
  CHECK(p.valid && p.sfo_bad == SFOSAFE_OK && !p.sfo_field[0], "... nor one of the second add-on type");
  pkg(0x21, 0x1000, g_sfo, n, &p);
  CHECK(p.valid && p.sfo_bad == SFOSAFE_OK && !p.sfo_field[0], "... nor one of the third");
  pkg(0x1D, 0x1000, g_sfo, n, &p);
  CHECK(p.valid && p.sfo_bad == SFOSAFE_ADDCONT, "the type next to them is judged");
  /* the first param.sfo counts whether it can be read or not: one that lies outside the file is not passed over for a good second one */
  {
    static uint8_t good[8192];
    const size_t gn = with(-1, NULL);
    memcpy(good, g_sfo, gn);
    pkg(0x1A, 0x1000, good, gn, &p);
    CHECK(p.sfo_bad == SFOSAFE_OK, "(a good one alone)");
    be(g_pkg + 0x10, 2, 4);                                         /* two entries: the first one's size leaves the file, the second is the good one */
    memcpy(g_pkg + 0x800 + 32, g_pkg + 0x800, 32);
    be(g_pkg + 0x800 + 20, 0x7FFFFFFF, 4);
    CHECK(ps5tm_pkg_parse_reader(rd, NULL, sizeof(g_pkg), "a.pkg", &p) == 0 && p.sfo_bad == SFOSAFE_DAMAGED, "a first param.sfo outside the file: damaged, the second does not count");
    /* one that is there and cannot be read now (a read error): nothing is known, and nothing is said of the package */
    pkg(0x1A, 0x1000, good, gn, &p);
    g_rd_fail = 0x2000;
    CHECK(ps5tm_pkg_parse_reader(rd, NULL, sizeof(g_pkg), "a.pkg", &p) != 0, "a param.sfo that cannot be read now: the package counts as unread, not as damaged");
    g_rd_fail = 0;
    CHECK(ps5tm_pkg_parse_reader(rd, NULL, sizeof(g_pkg), "a.pkg", &p) == 0 && p.valid && p.sfo_bad == SFOSAFE_OK, "... and is read the next time");
  }
  pkg(0x1A, 0x1200, g_sfo, n, &p);
  CHECK(p.plat == 4 && p.sfo_bad == SFOSAFE_DAMAGED, "a PS4 package without a param.sfo");
  ent_t e[NGOOD];
  memcpy(e, k_good, sizeof(e));
  e[2].text = "ac";
  e[4].text = "\n\n\n";
  n = make(g_sfo, e, NGOOD);
  pkg(0x1A, 0x1000, g_sfo, n, &p);
  CHECK(p.sfo_bad == SFOSAFE_ADDCONT, "an add-on only by its category is judged: the content type says what it is, as for Kraken Mount");
  e[2].key = "CATEGORZ";                                           /* no category that can be read: the app calls it a DLC, and it is judged all the same */
  n = make(g_sfo, e, NGOOD);
  pkg(0x1A, 0x1000, g_sfo, n, &p);
  CHECK(p.sfo_bad == SFOSAFE_ADDCONT, "a game without a category is judged");
  const char *json = "{\"titleId\":\"PPSA12345\",\"contentVersion\":\"01.000.000\",\"applicationCategoryType\":0}";
  g_fih = 1;
  pkg(0x20, 0x2000, (const uint8_t *)json, strlen(json), &p);
  g_fih = 0;
  CHECK(p.valid && p.plat == 5 && p.sfo_bad == SFOSAFE_OK, "a PS5 package (its own head in front of the container) is not judged");
  /* a bare container: a param.sfo that is there is judged, whatever title id or param.json is laid beside it (review 22.12.2026: either one let it through
     unjudged). Without one there is nothing the console could stumble over, and a PS5 package that keeps the container at the start is not called a
     damaged PS4 package. */
  pkg(0x1A, 0x2000, (const uint8_t *)json, strlen(json), &p);
  CHECK(p.valid && p.plat == 5 && p.sfo_bad == SFOSAFE_OK, "a bare container with a param.json and no param.sfo is a PS5 package: not judged");
  {
    static uint8_t bad[8192];
    const size_t bn = with(4, "\n\n\n");
    memcpy(bad, g_sfo, bn);
    pkg(0x1A, 0x2000, (const uint8_t *)json, strlen(json), &p);    /* ... and the same with a param.sfo beside the param.json */
    be(g_pkg + 0x10, 2, 4);
    be(g_pkg + 0x800 + 32, 0x1000, 4);
    be(g_pkg + 0x800 + 32 + 16, 0x3000, 4);
    be(g_pkg + 0x800 + 32 + 20, bn, 4);
    memcpy(g_pkg + 0x3000, bad, bn);
    CHECK(ps5tm_pkg_parse_reader(rd, NULL, sizeof(g_pkg), "a.pkg", &p) == 0 && p.sfo_bad == SFOSAFE_ADDCONT, "a param.json laid beside a bad param.sfo does not hide it");
  }
  memcpy(e, k_good, sizeof(e));
  e[3].text = "EP0001-PPSA12345_00-ABCDEFGH01234567";
  e[4].text = "\n\n\n";
  e[7].text = "PPSA12345";
  n = make(g_sfo, e, NGOOD);
  pkg(0x1A, 0x1000, g_sfo, n, &p);
  memcpy(g_pkg + 0x40, "EP0001-PPSA12345_00-ABCDEFGH01234567", 36);
  (void)ps5tm_pkg_parse_reader(rd, NULL, sizeof(g_pkg), "a.pkg", &p);
  CHECK(p.sfo_bad == SFOSAFE_ADDCONT, "a bare container that calls itself PPSA is judged all the same");

}

/* ---- the file laid over a PS4 folder */
static int
put_file(const char *path, const void *d, size_t n) {
  FILE *f = fopen(path, "wb");
  if(!f) return -1;
  const int ok = fwrite(d, 1, n, f) == n;
  return fclose(f) == 0 && ok ? 0 : -1;
}

static long
get_file(const char *path, uint8_t *d, size_t room) {
  FILE *f = fopen(path, "rb");
  if(!f) return -1;
  const size_t n = fread(d, 1, room, f);
  fclose(f);
  return (long)n;
}

static void
overlay(const char *work) {
  char base[600], over[600], p[700], err[300] = "";
  snprintf(base, sizeof(base), "%s/game", work);
  snprintf(over, sizeof(over), "%s/over", work);
  mkdir(base, 0755);
  snprintf(p, sizeof(p), "%s/sce_sys", base);
  mkdir(p, 0755);
  snprintf(p, sizeof(p), "%s/eboot.bin", base);
  put_file(p, "x", 1);
  size_t n = with(4, "\n\n\n");
  char src[700];
  snprintf(src, sizeof(src), "%s/sce_sys/param.sfo", base);
  put_file(src, g_sfo, n);
  dimg_info_t info;
  CHECK(dimg_check(base, NULL, &info, err, sizeof(err)) == 0, err);
  int fixed = -1, blanked = -1;
  CHECK(dimg_write_overlay(base, NULL, over, &info, &fixed, &blanked, err, sizeof(err)) == 0 && fixed == 0 && blanked == 1, "one field blanked for the image");
  static uint8_t got[8192], was[8192];
  char f[40];
  snprintf(p, sizeof(p), "%s/sce_sys/param.sfo", over);
  CHECK(get_file(p, got, sizeof(got)) == (long)n && sfosafe_check(got, n, CID, f, sizeof(f)) == SFOSAFE_OK, "the image's param.sfo is as long and fine");
  CHECK(get_file(src, was, sizeof(was)) == (long)n && !memcmp(was, g_sfo, n), "the folder's own stays as it is");

  /* a good one the next time: no file of its own, and the one of the last run is gone */
  n = with(-1, NULL);
  put_file(src, g_sfo, n);
  CHECK(dimg_write_overlay(base, NULL, over, &info, &fixed, &blanked, err, sizeof(err)) == 0 && blanked == 0, "nothing to blank");
  CHECK(access(p, F_OK) != 0, "no param.sfo laid over");
  n = with(4, "x");
  put_file(src, g_sfo, n);
  (void)dimg_write_overlay(base, NULL, over, &info, &fixed, &blanked, err, sizeof(err));
  dimg_remove_overlay(over);
  CHECK(access(over, F_OK) != 0, "the folder of the additional files is gone afterwards");

  /* a folder with a param.json of its own (review 22.12.2026): only the blanked param.sfo is laid over it, and only when there is one to blank */
  n = with(4, "\n\n\n");
  put_file(src, g_sfo, n);
  blanked = -1;
  CHECK(dimg_write_sfo_overlay(base, over, &blanked, err, sizeof(err)) == 0 && blanked == 1, "its param.sfo is blanked for the image");
  CHECK(get_file(p, got, sizeof(got)) == (long)n && sfosafe_check(got, n, CID, f, sizeof(f)) == SFOSAFE_OK, "... and is fine");
  snprintf(src, sizeof(src), "%s/sce_sys/param.json", over);
  CHECK(access(src, F_OK) != 0, "... and no param.json is laid over the folder's own");
  dimg_remove_overlay(over);
  snprintf(src, sizeof(src), "%s/sce_sys/param.sfo", base);
  n = with(-1, NULL);
  put_file(src, g_sfo, n);
  CHECK(dimg_write_sfo_overlay(base, over, &blanked, err, sizeof(err)) == 0 && blanked == 0 && access(over, F_OK) != 0, "a good one: nothing is written");
  /* one that cannot be blanked (a number): no image, with the reason, by either way */
  const ent_t num[] = { { "CATEGORY", 0, "gd", 4 }, { "CONTENT_ID", 0, CID, 48 }, { "SERVICE_ID_ADDCONT_ADD_3", 1, NULL, 4 }, { "TITLE", 0, "Probe", 128 }, { "TITLE_ID", 0, "CUSA12345", 12 } };
  n = make(g_sfo, num, 5);
  put_file(src, g_sfo, n);
  err[0] = 0;
  CHECK(dimg_write_sfo_overlay(base, over, &blanked, err, sizeof(err)) == -1 && strstr(err, "SERVICE_ID_ADDCONT_ADD"), "a number in its place: refused");
  err[0] = 0;
  CHECK(dimg_write_overlay(base, NULL, over, &info, &fixed, &blanked, err, sizeof(err)) == -1 && strstr(err, "SERVICE_ID_ADDCONT_ADD"), "... for a PS4 folder too");
  dimg_remove_overlay(over);
  /* a param.sfo that is damaged as a whole beside a param.json: nothing in it can be blanked, the folder becomes an image as it did before the file was
     looked at, and it is named for the log (review 22.12.2026, second round: refusing it kept a homebrew folder with a stray one from converting) */
  put_file(src, "kein SFO, nur Text, aber lang genug fuer den Kopf", 49);
  err[0] = 0;
  blanked = -1;
  CHECK(dimg_write_sfo_overlay(base, over, &blanked, err, sizeof(err)) == 0 && blanked == 0 && !err[0] && access(over, F_OK) != 0, "a damaged one beside a param.json: nothing written, no refusal");
  f[0] = 'x';
  CHECK(dimg_sfo_odd_field(base, NULL, f, sizeof(f)) == 2 && !f[0], "... and said as damaged, with no field");
  CHECK(dimg_sfo_addcont_bad(base) == 0, "... and it has no add-on field to speak of");
  err[0] = 0;
  CHECK(dimg_check(base, NULL, &info, err, sizeof(err)) != 0 && strstr(err, "param.sfo"), "a PS4 folder with such a file stays refused (no param.json can be built of it)");
  /* the app's own files: another answer than for the game's (500, not 409, at the start) */
  {
    char block[700];
    snprintf(block, sizeof(block), "%s/block", work);
    put_file(block, "x", 1);                                  /* a file where the folder of the additional files should be */
    snprintf(p, sizeof(p), "%s/block/over", work);
    n = with(4, "\n\n\n");
    put_file(src, g_sfo, n);
    err[0] = 0;
    CHECK(dimg_write_sfo_overlay(base, p, &blanked, err, sizeof(err)) == DIMG_ERR_APP && err[0], "the folder of the additional files cannot be made: the app's side");
    CHECK(dimg_check(base, NULL, &info, err, sizeof(err)) == 0, err);
    err[0] = 0;
    CHECK(dimg_write_overlay(base, NULL, p, &info, &fixed, &blanked, err, sizeof(err)) == DIMG_ERR_APP && err[0], "... for a PS4 folder too");
    CHECK(DIMG_ERR_GAME == -1 && DIMG_ERR_APP != DIMG_ERR_GAME, "(the two answers differ)");
    unlink(block);
    snprintf(p, sizeof(p), "%s/sce_sys/param.sfo", over);
  }
  /* what the start asks before an image with packs, which Dump Forge writes from the folder as it is */
  n = with(4, "\n\n\n");
  put_file(src, g_sfo, n);
  CHECK(dimg_sfo_addcont_bad(base) == 1, "a malformed add-on id that would be blanked: said");
  n = make(g_sfo, num, 5);
  put_file(src, g_sfo, n);
  CHECK(dimg_sfo_addcont_bad(base) == 1, "one that cannot be blanked: said too");
  n = with(-1, NULL);
  put_file(src, g_sfo, n);
  CHECK(dimg_sfo_addcont_bad(base) == 0, "a good file: none");
  n = with(7, "CUSA1234\n");
  put_file(src, g_sfo, n);
  CHECK(dimg_sfo_addcont_bad(base) == 0, "an odd title id is not this one's business");
  /* one that is too big to be one cannot be read: refused, and said as what it is */
  {
    static uint8_t big[300 * 1024];
    put_file(src, big, sizeof(big));
    err[0] = 0;
    CHECK(dimg_write_sfo_overlay(base, over, &blanked, err, sizeof(err)) == DIMG_ERR_GAME && strstr(err, "nicht lesen") && !strstr(err, "beschädigt"), "one that cannot be read: refused, not called damaged");
    CHECK(dimg_sfo_addcont_bad(base) == 0, "... and nothing is said of its fields");
  }
  /* none, or a link in its place: nothing of it goes into an image (the writers take ordinary files only), so there is nothing to blank and nothing to refuse */
  unlink(src);
  blanked = -1;
  CHECK(dimg_write_sfo_overlay(base, over, &blanked, err, sizeof(err)) == 0 && blanked == 0 && access(over, F_OK) != 0, "no param.sfo: nothing to do");
  CHECK(dimg_sfo_addcont_bad(base) == 0, "... and none to judge");
  snprintf(p, sizeof(p), "%s/elsewhere.sfo", work);
  n = with(4, "\n\n\n");
  put_file(p, g_sfo, n);
  CHECK(symlink(p, src) == 0, "(a link is made)");
  blanked = -1;
  CHECK(dimg_write_sfo_overlay(base, over, &blanked, err, sizeof(err)) == 0 && blanked == 0 && access(over, F_OK) != 0, "a link in its place: nothing to do");
  unlink(src);
  /* an id field that is not as the tools write it is named for the log; the image is made all the same */
  n = with(7, "CUSA1234\n");
  put_file(src, g_sfo, n);
  CHECK(dimg_sfo_odd_field(base, NULL, f, sizeof(f)) == 1 && !strcmp(f, "TITLE_ID"), "an odd title id is named");
  CHECK(dimg_write_sfo_overlay(base, over, &blanked, err, sizeof(err)) == 0 && blanked == 0, "... and is no reason against the image");
  n = with(-1, NULL);
  put_file(src, g_sfo, n);
  CHECK(dimg_sfo_odd_field(base, NULL, f, sizeof(f)) == 0 && !f[0], "a good file has no odd field");
  n = with(4, "\n\n\n");
  put_file(src, g_sfo, n);
  CHECK(dimg_sfo_odd_field(base, NULL, f, sizeof(f)) == 0, "the add-on field is not this one's business (it is blanked)");
  unlink(src);
  CHECK(dimg_sfo_odd_field(base, NULL, f, sizeof(f)) == 0, "no file: no odd field");
}

int
main(int argc, char **argv) {
  rules();
  blank();
  packages();
  overlay(argc > 1 ? argv[1] : "/tmp");
  printf("sfosafe: %d ok, %d failed\n", g_ok, g_fail);
  return g_fail != 0;
}
