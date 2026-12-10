/* Which AMPR EMU NG Kraken Mount gets from the app (src/krakenampr.h). */
#include <stdio.h>
#include <string.h>

#include "krakenampr.h"

static int g_checks, g_failed;
#define CHECK(x) do { g_checks++; if(!(x)) { g_failed++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while(0)

/* our build: 0.5.3, 708144 bytes, crc 0x00001a2b */
static int
decide(int exists, size_t len, uint32_t crc, const char *mark) {
  return ps5tm_krampr_decide(exists, len, crc, mark, "0.5.3", 708144, 0x00001a2b);
}

int
main(void) {
  char m[64], v[32];
  CHECK(ps5tm_krampr_mark(m, sizeof m, "0.5.3", 708144, 0x1a2b) == 0 && !strcmp(m, "v0.5.3 708144 00001a2b"));
  CHECK(ps5tm_krampr_records(m, 708144, 0x1a2b, v, sizeof v) && !strcmp(v, "v0.5.3"));
  CHECK(ps5tm_krampr_mark(m, 8, "0.5.3", 708144, 0x1a2b) == -1);

  /* nothing there */
  CHECK(decide(0, 0, 0, NULL) == PS5TM_KRAMPR_WRITE);
  /* already the app's build, recorded or not */
  CHECK(decide(1, 708144, 0x1a2b, "v0.5.3 708144 00001a2b") == PS5TM_KRAMPR_KEEP);
  CHECK(decide(1, 708144, 0x1a2b, NULL) == PS5TM_KRAMPR_MARK);
  CHECK(decide(1, 708144, 0x1a2b, "v0.5.1 600000 deadbeef") == PS5TM_KRAMPR_MARK);
  /* an older copy Kraken Mount put there itself, also in the form of v0.4.0 */
  CHECK(decide(1, 600000, 0xdeadbeef, "v0.5.1 600000 deadbeef\n") == PS5TM_KRAMPR_WRITE);
  CHECK(decide(1, 600000, 0xdeadbeef, "600000 deadbeef") == PS5TM_KRAMPR_WRITE);
  /* a newer one it fetched, and the same version with other bytes */
  CHECK(decide(1, 600000, 0xdeadbeef, "v0.5.4 600000 deadbeef") == PS5TM_KRAMPR_KEEP);
  CHECK(decide(1, 600000, 0xdeadbeef, "v0.10.0 600000 deadbeef") == PS5TM_KRAMPR_KEEP);
  CHECK(decide(1, 600000, 0xdeadbeef, "v0.5.3 600000 deadbeef") == PS5TM_KRAMPR_KEEP);
  /* put there by hand: no record, a record of another file, a damaged record */
  CHECK(decide(1, 600000, 0xdeadbeef, NULL) == PS5TM_KRAMPR_KEEP);
  CHECK(decide(1, 600001, 0xdeadbeef, "v0.5.1 600000 deadbeef") == PS5TM_KRAMPR_KEEP);
  CHECK(decide(1, 600000, 0xdeadbee0, "v0.5.1 600000 deadbeef") == PS5TM_KRAMPR_KEEP);
  CHECK(decide(1, 600000, 0xdeadbeef, "v0.5.1 600000 deadbeef more") == PS5TM_KRAMPR_KEEP);
  CHECK(decide(1, 600000, 0xdeadbeef, "v0.5.1 600000x deadbeef") == PS5TM_KRAMPR_KEEP);
  CHECK(decide(1, 600000, 0xdeadbeef, "") == PS5TM_KRAMPR_KEEP);
  CHECK(decide(1, 0, 0, NULL) == PS5TM_KRAMPR_KEEP);

  printf("krakenampr: %d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
