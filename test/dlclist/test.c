/* Host test of src/dlclist.h: the DLC a game's dlc_emu.ini lists, read as Dump Forge 0.6.1 reads it (30.11.2026). */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>

#include "dlclist.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if(!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

static int
parse(const char *text, ps5tm_dlc_t *out, int max) {
  return ps5tm_dlc_parse(text, strlen(text), out, max);
}

int
main(void) {
  ps5tm_dlc_t d[PS5TM_DLC_MAX];
  char id[PS5TM_DLC_ID_LEN + 1];

  /* content ids */
  CHECK(ps5tm_dlc_content_id("EP9000-PPSA01325_00-BONUSLEVELS00001", 36, id) && !strcmp(id, "EP9000-PPSA01325_00-BONUSLEVELS00001"), "a valid id");
  CHECK(ps5tm_dlc_content_id("EP9000-PPSA01325_00-BONUSLEVELS00001-ac", 39, id) && !strcmp(id, "EP9000-PPSA01325_00-BONUSLEVELS00001"), "-ac dropped");
  CHECK(!ps5tm_dlc_content_id("ep9000-PPSA01325_00-BONUSLEVELS00001", 36, id), "lower-case region refused");
  CHECK(!ps5tm_dlc_content_id("EP9000-PPSA01325_00-bonuslevels00001", 36, id), "lower-case label refused");
  CHECK(!ps5tm_dlc_content_id("EP9000-PPSA01325_00-BONUSLEVELS0000", 35, id), "too short refused");
  CHECK(!ps5tm_dlc_content_id("EP9000/PPSA01325_00-BONUSLEVELS00001", 36, id), "wrong separator refused");
  CHECK(!ps5tm_dlc_content_id("EP9000-PPSA01325_00-BONUS/../00001AB", 36, id), "a path is no id");

  /* the folder of a mount point */
  char f[160];
  CHECK(ps5tm_dlc_folder_of("/app0/dlc/bonus/", f, sizeof f) && !strcmp(f, "dlc/bonus"), "folder with slash at the end");
  CHECK(!ps5tm_dlc_folder_of("/app0/", f, sizeof f), "empty folder refused");
  CHECK(!ps5tm_dlc_folder_of("/app0/../x", f, sizeof f), ".. refused");
  CHECK(!ps5tm_dlc_folder_of("/app0/a//b", f, sizeof f), "empty part refused");
  CHECK(!ps5tm_dlc_folder_of("/data/x", f, sizeof f), "another prefix refused");
  CHECK(!ps5tm_dlc_folder_of("/app0/a\\b", f, sizeof f), "backslash refused");

  /* a typical file: BOM, names in comments, PSAC with data, PSAC without, PSAL, an unknown section, a repeated id */
  const char *ini =
    "\xEF\xBB\xBF[settings]\n"
    "content_id = EP9000-PPSA01325_00-NOTADLCATALL0001\n"
    "\n"
    "# Bonus-Level-Paket\n"
    "[PSAC] ; first one\n"
    "Content_ID = EP9000-PPSA01325_00-BONUSLEVELS00001\n"
    "mount_point = /app0/dlc01/\n"
    "\n"
    "; Kostüm-Set\n"
    "[psac]\n"
    "content_id=EP9000-PPSA01325_00-COSTUMESET000002-ac\n"
    "download_status = NO_EXTRA_DATA\n"
    "mount_point = /app0/dlc02\n"
    "# ======\n"
    "[PSAL]\n"
    "content_id = EP9000-PPSA01325_00-SOUNDTRACK000003\n"
    "# a = b\n"
    "[PSAC]\n"
    "content_id = EP9000-PPSA01325_00-BONUSLEVELS00001\n"
    "mount_point = /app0/other\n"
    "[PSAC]\n"
    "content_id = broken\n"
    "content_id = EP9000-PPSA01325_00-SECONDIDNOTUSED1\n";
  int n = parse(ini, d, PS5TM_DLC_MAX);
  CHECK(n == 3, "three entries, got %d", n);
  if(n == 3) {
    CHECK(!strcmp(d[0].content_id, "EP9000-PPSA01325_00-BONUSLEVELS00001") && !strcmp(d[0].section, "PSAC"), "first: PSAC");
    CHECK(!strcmp(d[0].name, "Bonus-Level-Paket"), "first: name from the comment, got '%s'", d[0].name);
    CHECK(!strcmp(d[0].status, "INSTALLED") && !strcmp(d[0].folder, "dlc01"), "first: INSTALLED, folder dlc01 (got '%s', '%s')", d[0].status, d[0].folder);
    CHECK(!strcmp(d[1].content_id, "EP9000-PPSA01325_00-COSTUMESET000002"), "second: -ac dropped");
    CHECK(!strcmp(d[1].name, "Kostüm-Set"), "second: name after ';'");
    CHECK(!strcmp(d[1].status, "NO_EXTRA_DATA") && !d[1].folder[0], "second: no data");
    CHECK(!strcmp(d[2].section, "PSAL") && !d[2].folder[0] && !d[2].name[0], "third: licence, a rule line is no name");
  }

  /* only max entries, CRLF lines, a section at the very end without a newline */
  const char *crlf = "[PSAC]\r\ncontent_id = EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1\r\nmount_point=/app0/a\r\n"
                     "[PSAC]\r\ncontent_id = EP9000-PPSA01325_00-AAAAAAAAAAAAAAA2\r\n"
                     "[PSAL]\r\ncontent_id = EP9000-PPSA01325_00-AAAAAAAAAAAAAAA3";
  n = parse(crlf, d, PS5TM_DLC_MAX);
  CHECK(n == 3 && !strcmp(d[0].folder, "a") && !strcmp(d[2].content_id, "EP9000-PPSA01325_00-AAAAAAAAAAAAAAA3"), "CRLF and no newline at the end, got %d", n);
  n = parse(crlf, d, 2);
  CHECK(n == 2, "at most max, got %d", n);

  /* nothing useful */
  CHECK(parse("", d, PS5TM_DLC_MAX) == 0, "empty");
  CHECK(parse("[PSAC]\nmount_point=/app0/x\n", d, PS5TM_DLC_MAX) == 0, "no content id");
  CHECK(parse("garbage\0[PSAC]", d, PS5TM_DLC_MAX) == 0, "binary");

  /* as Dump Forge's entries() (audit 30.11.2026) */
  n = parse("[PSAC]\ncontent_id = EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1\n[PSAC broken\nmount_point = /app0/x\n", d, PS5TM_DLC_MAX);
  CHECK(n == 1 && !strcmp(d[0].folder, "x"), "a [ line without ] is no head: the keys after it stay in the section, got %d '%s'", n, n ? d[0].folder : "");
  n = parse("\xEF\xBB\xBF\xEF\xBB\xBF[PSAL]\ncontent_id = EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1\n", d, PS5TM_DLC_MAX);
  CHECK(n == 1, "two byte-order marks at the start, got %d", n);
  n = parse("[PSAC]\ncontent_id =\xC2\xA0" "EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1\xE3\x80\x80\nmount_point = /app0/d\xC2\xA0\n", d, PS5TM_DLC_MAX);
  CHECK(n == 1 && !strcmp(d[0].folder, "d"), "Unicode spaces around values are trimmed, got %d '%s'", n, n ? d[0].folder : "");
  {
    static const char nul[] = "[PSAL]\ncontent_id = EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1\0x\n";
    CHECK(ps5tm_dlc_parse(nul, sizeof(nul) - 1, d, PS5TM_DLC_MAX) == 0, "a NUL inside the value makes it no id");
  }
  {
    char big[700];
    int k = snprintf(big, sizeof big, "[PSAC]\ncontent_id = EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1\nmount_point = /app0/");
    for(int r = 0; r < 25; r++) k += snprintf(big + k, sizeof big - (size_t)k, "folder%03d/", r);   /* 250 bytes after /app0/ */
    n = parse(big, d, PS5TM_DLC_MAX);
    CHECK(n == 1 && strlen(d[0].folder) == 249, "a long mount point is kept whole, got %zu", n ? strlen(d[0].folder) : (size_t)0);
  }
  {
    char ini2[300] = "# ";
    for(int r = 0; r < 48; r++) strcat(ini2, "a");                                   /* 48 + 24 two-byte letters: past the 95 bytes of a name */
    for(int r = 0; r < 24; r++) strcat(ini2, "\xC3\xBC");
    strcat(ini2, "\n[PSAL]\ncontent_id = EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1\n");
    n = parse(ini2, d, PS5TM_DLC_MAX);
    const size_t nl2 = n ? strlen(d[0].name) : 0;
    CHECK(n == 1 && nl2 == 48 + 2 * 23 && ((unsigned char)d[0].name[nl2 - 1] == 0xBC), "a long name is cut before a whole character, got %zu", nl2);
  }
  n = parse("[PSAC]\ncontent_id = EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1\ndownload_status =\ndownload_status = NO_EXTRA_DATA\nmount_point=/app0/z\n", d, PS5TM_DLC_MAX);
  CHECK(n == 1 && !strcmp(d[0].status, "INSTALLED") && !strcmp(d[0].folder, "z"), "an empty first status counts as INSTALLED");

  /* NULs in keys, heads and the status, and names, as Dump Forge reads them (review 30.11.2026) */
  {
    static const char h[] = "[PSAC\0x]\ncontent_id = EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1\n";
    CHECK(ps5tm_dlc_parse(h, sizeof(h) - 1, d, PS5TM_DLC_MAX) == 0, "a head with a NUL is no PSAC");
    static const char k[] = "[PSAL]\ncontent_id\0x = EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1\n";
    CHECK(ps5tm_dlc_parse(k, sizeof(k) - 1, d, PS5TM_DLC_MAX) == 0, "a key with a NUL is no content_id");
    static const char k2[] = "[PSAL]\ncontent_id\0 = bad\ncontent_id = EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1\n";
    CHECK(ps5tm_dlc_parse(k2, sizeof(k2) - 1, d, PS5TM_DLC_MAX) == 1, "the real content_id after one with a NUL counts");
    static const char st[] = "[PSAC]\ncontent_id = EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1\ndownload_status = NO_EXTRA_DATA\0x\nmount_point = /app0/q\n";
    n = ps5tm_dlc_parse(st, sizeof(st) - 1, d, PS5TM_DLC_MAX);
    CHECK(n == 1 && !strcmp(d[0].folder, "q"), "a status with a NUL is not NO_EXTRA_DATA, got %d '%s'", n, n ? d[0].folder : "");
  }
  n = parse("# \xE2\x80\x94\n[PSAL]\ncontent_id = EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1\n", d, PS5TM_DLC_MAX);
  CHECK(n == 1 && !d[0].name[0], "a dash alone is no name, got '%s'", n ? d[0].name : "");
  n = parse("# \xD0\x94\xD0\xBE\xD0\xBF\n[PSAL]\ncontent_id = EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1\n", d, PS5TM_DLC_MAX);
  CHECK(n == 1 && !strcmp(d[0].name, "\xD0\x94\xD0\xBE\xD0\xBF"), "a Cyrillic name counts");
  n = parse("# \xFF\xFE\n[PSAL]\ncontent_id = EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1\n", d, PS5TM_DLC_MAX);
  CHECK(n == 1 && !d[0].name[0], "invalid UTF-8 alone is no name");
  n = parse("# \xE0\x82\xAA \xED\xA0\x80 \xF4\x90\x80\x80 \xEF\xBB\xBF \xE2\x98\x85 \xE2\x82\xAC \xF0\x9F\x98\x80\n[PSAL]\ncontent_id = EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1\n", d, PS5TM_DLC_MAX);
  CHECK(n == 1 && !d[0].name[0], "overlong, surrogate, past U+10FFFF, BOM, star, euro, emoji: no name, got '%s'", n ? d[0].name : "");

  /* the licence key: of the section, else of entitlements.txt (01.01.2027) */
  n = parse("[PSAL]\ncontent_id = EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1\nEntitlement_Key = 00112233445566778899AABBCCDDEEFF\nentitlement_key = x\n"
            "[PSAC]\ncontent_id = EP9000-PPSA01325_00-AAAAAAAAAAAAAAA2\nentitlement_key =\n[PSAC]\ncontent_id = EP9000-PPSA01325_00-AAAAAAAAAAAAAAA3\n", d, PS5TM_DLC_MAX);
  CHECK(n == 3 && d[0].has_key && !strcmp(d[0].key, "00112233445566778899AABBCCDDEEFF"), "the first key of a section, got %d '%s'", n, n ? d[0].key : "");
  CHECK(n == 3 && d[1].has_key && !d[1].key[0] && !d[2].has_key, "an empty key line is one, none is none");
  {
    static const char ent[] = "\xEF\xBB\xBF" "aaaaaaaaaaaaaaa1  00112233445566778899aabbccddeeff \r\nAAAAAAAAAAAAAAA11 1\nAAAAAAAAAAAAAAA2\nAAAAAAAAAAAAAAA3\tAB";
    char k[72] = "-";
    CHECK(ps5tm_dlc_txt_key(ent, sizeof(ent) - 1, "EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1", k, sizeof k) && !strcmp(k, "00112233445566778899aabbccddeeff"), "a key of entitlements.txt, got '%s'", k);
    CHECK(ps5tm_dlc_txt_key(ent, sizeof(ent) - 1, "EP9000-PPSA01325_00-AAAAAAAAAAAAAAA2", k, sizeof k) && !k[0], "a line without a key, got '%s'", k);
    CHECK(ps5tm_dlc_txt_key(ent, sizeof(ent) - 1, "EP9000-PPSA01325_00-AAAAAAAAAAAAAAA3", k, sizeof k) && !strcmp(k, "AB"), "the last line without an end, got '%s'", k);
    CHECK(!ps5tm_dlc_txt_key(ent, sizeof(ent) - 1, "EP9000-PPSA01325_00-AAAAAAAAAAAAAAA4", k, sizeof k), "no line for it");
    CHECK(!ps5tm_dlc_txt_key("", 0, "EP9000-PPSA01325_00-AAAAAAAAAAAAAAA4", k, sizeof k), "an empty file");
  }
  /* the section of the helper folder's own list: read back as Dump Forge would read it */
  n = parse("# Gold\n[PSAL]\ncontent_id = EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1\n", d, PS5TM_DLC_MAX);
  {
    char o[400];
    ps5tm_dlc_t b[2];
    int w = ps5tm_dlc_helper_section(o, sizeof o, &d[0], "00112233445566778899AABBCCDDEEFF", "licence");
    CHECK(w == (int)strlen(o) && parse(o, b, 2) == 1 && !strcmp(b[0].section, "PSAC") && !strcmp(b[0].folder, "licence") && !strcmp(b[0].name, "Gold") &&
          !strcmp(b[0].key, "00112233445566778899AABBCCDDEEFF") && !strcmp(b[0].content_id, d[0].content_id), "with a key: the small file as its data, got '%s'", o);
    w = ps5tm_dlc_helper_section(o, sizeof o, &d[0], NULL, "licence");
    CHECK(w > 0 && parse(o, b, 2) == 1 && !strcmp(b[0].section, "PSAL") && !b[0].folder[0] && !b[0].has_key, "without a key: as it was, got '%s'", o);
    CHECK(ps5tm_dlc_helper_section(o, 60, &d[0], NULL, "licence") == -1 && ps5tm_dlc_helper_section(o, 60, &d[0], "x", "licence") == -1, "too small a buffer");
    memset(d[0].name, 'a', sizeof(d[0].name) - 1);
    memset(d[0].key, 'b', sizeof(d[0].key) - 1);
    CHECK(ps5tm_dlc_helper_section(o, sizeof o, &d[0], d[0].key, "licence") < 300, "the longest section fits the room gameconvert.c takes for one");
  }

  /* where the console keeps an installed DLC (as seen on a Slim, 01.01.2027) */
  {
    char top[] = "/tmp/dlclistXXXXXX", a[200], b[200];
    CHECK(mkdtemp(top) != NULL, "a folder for the test");
    static const char *const parts[] = { "a", "b", "b/addcont", "b/addcont/PPSA01325", "b/addcont/PPSA01325/AAAAAAAAAAAAAAA1", "b/addcont/PPSA01325/AAAAAAAAAAAAAAA2" };
    for(size_t i = 0; i < sizeof parts / sizeof *parts; i++) { snprintf(a, sizeof a, "%s/%s", top, parts[i]); mkdir(a, 0755); }
    snprintf(a, sizeof a, "%s/b/addcont/PPSA01325/AAAAAAAAAAAAAAA1/ac.pkg", top);
    FILE *fp = fopen(a, "w");
    if(fp) fclose(fp);
    char r1[100], r2[100];
    snprintf(r1, sizeof r1, "%s/a", top);
    snprintf(r2, sizeof r2, "%s/b", top);
    const char *roots[] = { r1, r2, NULL };
    CHECK(ps5tm_dlc_on_console(roots, "PPSA01325", "EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1"), "found by its label, under the second root");
    CHECK(!ps5tm_dlc_on_console(roots, "PPSA01325", "EP9000-PPSA01325_00-AAAAAAAAAAAAAAA2"), "a folder without the package is no installed DLC");
    CHECK(!ps5tm_dlc_on_console(roots, "PPSA01326", "EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1"), "another game");
    CHECK(!ps5tm_dlc_on_console(roots, "", "EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1") && !ps5tm_dlc_on_console(roots, "PPSA01325", "AAAAAAAAAAAAAAA1") &&
          !ps5tm_dlc_on_console(roots, "../PPSA01325", "EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1"), "no ids: no");
    unlink(a);
    for(size_t i = sizeof parts / sizeof *parts; i-- > 0;) { snprintf(b, sizeof b, "%s/%s", top, parts[i]); rmdir(b); }
    rmdir(top);
  }

  printf("dlclist: %d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
