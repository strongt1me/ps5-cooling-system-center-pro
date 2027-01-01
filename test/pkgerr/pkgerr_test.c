/* Host test: describe_native() of src/pkginstall.c. The function is cut out of the source
 * (between its marker lines) so the test always runs the real text, not a copy. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "describe_native.inc"

static int fails;
#define CHECK(c, m) do { if(!(c)) { printf("FAIL: %s\n", m); fails++; } } while(0)

int main(void) {
  char b[512];
  /* every code of the writeup that has a text: ends with the number, never the "unknown" sentence */
  static const uint32_t known[] = {
    0x80A30001,0x80A30002,0x80A30003,0x80A30004,0x80A30006,0x80A30007,0x80A30008,0x80A30009,0x80A3000A,
    0x80A3000B,0x80A3000C,0x80A3000D,0x80A3000E,0x80A3000F,0x80A30010,0x80A30011,0x80A30012,0x80A30013,
    0x80A30014,0x80A30015,0x80A30016,0x80A30017,0x80A30018,0x80A30019,0x80A30021,0x80A30022,0x80A3002D,
    0x80A3002E,0x80B21104,0x80B21121,0x80B21164,0x80B21167,0x80B2116A,0x80B2116C,0x80B2116E,0x80B2116F,0x80B21170,0x80B2100D,0x80B2100E };
  for(size_t i = 0; i < sizeof known / sizeof *known; i++) {
    describe_native((int)known[i], b, sizeof b);
    char num[32]; snprintf(num, sizeof num, "(Fehler 0x%08X).", known[i]);
    CHECK(strstr(b, num) != NULL, "number at end");
    CHECK(strstr(b, "nicht bekannt") == NULL, "known code must have a text");
  }
  /* codes that must stay unknown (no text invented) */
  describe_native((int)0x80A30005u, b, sizeof b); CHECK(strstr(b, "nicht bekannt"), "0x80A30005 unknown");
  describe_native((int)0x80A3FFFFu, b, sizeof b); CHECK(strstr(b, "nicht bekannt"), "0x80A3FFFF unknown");
  describe_native(0, b, sizeof b);               CHECK(strstr(b, "nicht bekannt"), "0 unknown");
  /* sample texts */
  describe_native((int)0x80A3000Cu, b, sizeof b); CHECK(strstr(b, "läuft gerade"), "running");
  describe_native((int)0x80A30016u, b, sizeof b); CHECK(strstr(b, "schon installiert"), "already");
  describe_native((int)0x80B2116Cu, b, sizeof b); CHECK(strstr(b, "nur einen Lizenzschlüssel"), "a DLC package without an image");
  /* tiny buffer: must not overflow (ASan) and stay terminated */
  char s[8]; describe_native((int)0x80A3000Du, s, sizeof s); CHECK(strlen(s) < sizeof s, "truncates");
  puts(fails ? "FAILED" : "pkgerr_test: ok");
  return fails != 0;
}
