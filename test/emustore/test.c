/* Host test of src/emucat.c (the catalog of the "Emulatoren" area): signature, hashes, index and detail parser, texts, addresses.
 * fixtures/manifest.json + manifest.sig are the catalog's own files as served on 09.12.2026 (so the two keys are proven right),
 * detail_PPSA92280.json is the detail file that manifest lists. The other data is made up. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "emucat.h"
#include "third_party/cJSON.h"

static int fails, checks;
#define CHECK(x) do { checks++; if(!(x)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); } } while(0)

static char *
slurp(const char *p, size_t *n) {
  FILE *f = fopen(p, "rb");
  if(!f) { printf("no file %s\n", p); exit(2); }
  fseek(f, 0, SEEK_END);
  long l = ftell(f);
  fseek(f, 0, SEEK_SET);
  char *b = malloc((size_t)l + 1);
  if(fread(b, 1, (size_t)l, f) != (size_t)l) exit(2);
  b[l] = 0;
  fclose(f);
  *n = (size_t)l;
  return b;
}

static void
test_signature(const char *dir) {
  char path[512], err[160];
  size_t n, sn, dn;
  snprintf(path, sizeof path, "%s/manifest.json", dir);
  char *man = slurp(path, &n);
  snprintf(path, sizeof path, "%s/manifest.sig", dir);
  char *sig = slurp(path, &sn);
  snprintf(path, sizeof path, "%s/detail_PPSA92280.json", dir);
  char *det = slurp(path, &dn);
  CHECK(sn == 64);

  cJSON *files = NULL;
  uint64_t seq = 0;
  CHECK(emucat_manifest_verify(man, n, (const uint8_t *)sig, 0, &seq, &files, err, sizeof err) == 0);
  CHECK(seq > 0);
  CHECK(files != NULL);
  char hex[65];
  CHECK(emucat_manifest_digest(files, "index.json", hex) == 1);
  CHECK(emucat_manifest_has(files, "apps/PPSA92280.json", det, dn) == 1);
  det[10] ^= 1;
  CHECK(emucat_manifest_has(files, "apps/PPSA92280.json", det, dn) == 0);
  det[10] ^= 1;
  CHECK(emucat_manifest_has(files, "apps/PPSA00000.json", det, dn) == 0);
  cJSON_Delete(files);

  /* the same sequence is accepted, an older catalog is refused */
  files = NULL;
  CHECK(emucat_manifest_verify(man, n, (const uint8_t *)sig, seq, &seq, &files, err, sizeof err) == 0);
  cJSON_Delete(files);
  files = NULL;
  CHECK(emucat_manifest_verify(man, n, (const uint8_t *)sig, seq + 1, NULL, &files, err, sizeof err) != 0);
  CHECK(strstr(err, "älterer") != NULL);

  /* a changed body or signature is refused */
  man[20] ^= 1;
  CHECK(emucat_manifest_verify(man, n, (const uint8_t *)sig, 0, NULL, &files, err, sizeof err) != 0);
  man[20] ^= 1;
  sig[0] ^= 1;
  CHECK(emucat_manifest_verify(man, n, (const uint8_t *)sig, 0, NULL, &files, err, sizeof err) != 0);
  free(man);
  free(sig);
  free(det);
}

static const char *k_index =
  "{\"schema\":3,\"generated\":\"2026-12-09T18:03:38Z\",\"apps\":["
  "{\"id\":\"PPSA11111\",\"titleid\":\"PPSA11111\",\"status\":\"available\",\"category\":\"emulators\",\"name\":\"ForgeNX – Switch Emulator\","
  "\"author\":\"A\",\"version\":\"1.0\",\"content_version\":\"01.000.000\",\"size\":1000,\"sandbox\":\"leaves\","
  "\"description\":\"A Nintendo Switch emulator\\nfor the Sony PlayStation\",\"icon_hash\":\"0b899fd746d7cc13\","
  "\"icon_small\":\"https://prosperostore.net/api/v1/icons/PPSA11111-256.png?v=1\"},"
  "{\"id\":\"PPSA22222\",\"titleid\":\"PPSA22222\",\"status\":\"available\",\"category\":\"music\",\"name\":\"Music\"},"
  "{\"id\":\"PPSA33333\",\"titleid\":\"PPSA33333\",\"status\":\"coming_soon\",\"category\":\"emulators\",\"name\":\"Soon\"},"
  "{\"id\":\"CUSA00001\",\"titleid\":\"CUSA00001\",\"status\":\"available\",\"category\":\"emulators\",\"name\":\"Wrong\"},"
  "{\"id\":\"PPSA44444\",\"titleid\":\"PPSA44444\",\"status\":\"available\",\"category\":\"emulators\",\"name\":\"Icon elsewhere\","
  "\"icon_small\":\"https://evil.example/i.png\",\"sandbox\":\"maybe\",\"size\":-5,\"content_version\":\"1.0\"}"
  "],\"shared\":["
  "{\"id\":\"PPSA11111-alt\",\"titleid\":\"PPSA11111\",\"status\":\"available\",\"category\":\"emulators\",\"name\":\"Second\"},"
  "{\"id\":\"PPSA11111/../x\",\"titleid\":\"PPSA11111\",\"status\":\"available\",\"category\":\"emulators\",\"name\":\"Bad id\"}]}";

static void
test_index(void) {
  static emucat_entry_t e[8];
  char gen[16];
  int n = emucat_parse_index(k_index, strlen(k_index), e, 8, gen, sizeof gen);
  CHECK(n == 3);
  CHECK(!strcmp(gen, "2026-12-09"));
  CHECK(!strcmp(e[0].id, "PPSA11111"));
  CHECK(!strcmp(e[0].name, "ForgeNX – Emulator"));
  CHECK(!strcmp(e[0].desc, "A emulator for the PlayStation"));
  CHECK(!strcmp(e[0].sandbox, "leaves"));
  CHECK(!strcmp(e[0].content_version, "01.000.000"));
  CHECK(e[0].size == 1000);
  CHECK(e[0].icon[0] != 0);
  CHECK(!strcmp(e[0].icon_hash, "0b899fd746d7cc13"));
  CHECK(!strcmp(e[1].id, "PPSA44444"));
  CHECK(e[1].icon[0] == 0);
  CHECK(e[1].sandbox[0] == 0);
  CHECK(e[1].size == 0);
  CHECK(e[1].content_version[0] == 0);
  CHECK(!strcmp(e[2].id, "PPSA11111-alt"));
  CHECK(!strcmp(e[2].title_id, "PPSA11111"));
  CHECK(emucat_parse_index("{}", 2, e, 8, NULL, 0) == -1);
  CHECK(emucat_parse_index("{\"apps\":5}", 10, e, 8, NULL, 0) == -1);
  CHECK(emucat_parse_index("not json", 8, e, 8, NULL, 0) == -1);
  CHECK(emucat_parse_index(k_index, strlen(k_index), e, 1, NULL, 0) == 1);
}

static void
test_detail(const char *dir) {
  char path[512], err[160];
  size_t dn;
  snprintf(path, sizeof path, "%s/detail_PPSA92280.json", dir);
  char *det = slurp(path, &dn);
  emucat_entry_t e;
  memset(&e, 0, sizeof e);
  strcpy(e.id, "PPSA92280");
  strcpy(e.title_id, "PPSA92280");
  emucat_detail_t d;
  CHECK(emucat_parse_detail(det, dn, &e, &d, err, sizeof err) == 0);
  CHECK(!strcmp(d.title_id, "PPSA92280"));
  CHECK(!strncmp(d.url, "https://github.com/", 19));
  CHECK(strlen(d.sha256) == 64);
  CHECK(d.size == 1040281);
  CHECK(!strcmp(d.content_version, "00.005.000"));
  CHECK(!strcmp(d.sandbox, "stays"));
  strcpy(e.title_id, "PPSA00001");
  CHECK(emucat_parse_detail(det, dn, &e, &d, err, sizeof err) != 0);
  strcpy(e.title_id, "PPSA92280");
  static const char *bad[] = {
    "{\"titleid\":\"PPSA92280\",\"status\":\"available\",\"format\":\"zip\",\"size\":5,\"sha256\":\"80b14507838cd835fca794a493cde6b4cf0e7ca923afafaa1bc37c08f8fca6ec\",\"artifact_url\":\"https://evil.example/x.zip\"}",
    "{\"titleid\":\"PPSA92280\",\"status\":\"available\",\"format\":\"zip\",\"size\":5,\"sha256\":\"80b1\",\"artifact_url\":\"https://github.com/a/b/releases/download/v/x.zip\"}",
    "{\"titleid\":\"PPSA92280\",\"status\":\"available\",\"format\":\"zip\",\"size\":0,\"sha256\":\"80b14507838cd835fca794a493cde6b4cf0e7ca923afafaa1bc37c08f8fca6ec\",\"artifact_url\":\"https://github.com/a/b/releases/download/v/x.zip\"}",
    "{\"titleid\":\"PPSA92280\",\"status\":\"available\",\"format\":\"pkg\",\"size\":5,\"sha256\":\"80b14507838cd835fca794a493cde6b4cf0e7ca923afafaa1bc37c08f8fca6ec\",\"artifact_url\":\"https://github.com/a/b/releases/download/v/x.zip\"}",
  };
  for(size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
    CHECK(emucat_parse_detail(bad[i], strlen(bad[i]), &e, &d, err, sizeof err) != 0);
  free(det);
}

static void
test_text(void) {
  char o[64];
  emucat_clean_text("  Nintendo   Switch Emulator ", o, sizeof o);
  CHECK(!strcmp(o, "Emulator"));
  emucat_clean_text("Switchblade Nintendos", o, sizeof o);
  CHECK(!strcmp(o, "Switchblade Nintendos"));
  emucat_clean_text("sony emulator, nintendo", o, sizeof o);
  CHECK(!strcmp(o, "emulator"));
  emucat_clean_text("a\x01\x02\tb\n", o, sizeof o);
  CHECK(!strcmp(o, "a b"));
  emucat_clean_text("aaaaaaaaaaaaaaaaaaaa", o, 10);
  CHECK(!strcmp(o, "aaaaaa..."));
  emucat_clean_text("ääääääääääää", o, 10);              /* two bytes each: never cut in the middle */
  CHECK(!strcmp(o, "äää..."));
  emucat_clean_text(NULL, o, sizeof o);
  CHECK(o[0] == 0);
  emucat_clean_text("\xff\xfe""ok", o, sizeof o);
  CHECK(!strcmp(o, "ok"));
}

static void
test_urls(void) {
  CHECK(emucat_artifact_url_ok("https://github.com/o/r/releases/download/v1/a.zip") == 1);
  CHECK(emucat_artifact_url_ok("http://github.com/o/r/a.zip") == 0);
  CHECK(emucat_artifact_url_ok("https://github.com:8443/o/r/a.zip") == 0);
  CHECK(emucat_artifact_url_ok("https://github.com.evil.example/a.zip") == 0);
  CHECK(emucat_artifact_url_ok("https://evil.example@github.com/a.zip") == 0);
  CHECK(emucat_artifact_url_ok("https://github.com/o/../a.zip") == 0);
  CHECK(emucat_artifact_url_ok("https://github.com") == 0);
  CHECK(emucat_artifact_url_ok("https://github.com/a b") == 0);
  CHECK(emucat_artifact_hop_ok("release-assets.githubusercontent.com", 1) == 1);
  CHECK(emucat_artifact_hop_ok("raw.githubusercontent.com", 1) == 0);
  CHECK(emucat_artifact_hop_ok("github.com", 0) == 0);
  CHECK(emucat_catalog_hop_ok("prosperostore.net", 1) == 1);
  CHECK(emucat_catalog_hop_ok("prosperostore.net.evil.example", 1) == 0);
  CHECK(emucat_icon_url_ok("https://prosperostore.net/api/v1/icons/PPSA1-256.png?v=1") == 1);
  CHECK(emucat_icon_url_ok("https://darkxex.github.io/ps5-homebrew-catalog/api/v1/icons/x.png") == 1);
  CHECK(emucat_icon_url_ok("https://prosperostore.net/other/x.png") == 0);
  CHECK(emucat_icon_url_ok("https://github.com/api/v1/icons/x.png") == 0);
}

static void
test_ids(void) {
  CHECK(emucat_title_id_ok("PPSA92280"));
  CHECK(!emucat_title_id_ok("CUSA12345"));
  CHECK(!emucat_title_id_ok("NPXS12345"));
  CHECK(!emucat_title_id_ok("PPSA9228"));
  CHECK(!emucat_title_id_ok("ppsa92280"));
  CHECK(emucat_record_id_ok("PPSA92280-alt-2"));
  CHECK(!emucat_record_id_ok("PPSA92280-"));
  CHECK(!emucat_record_id_ok("PPSA92280-A"));
  CHECK(!emucat_record_id_ok("PPSA92280/x"));
  CHECK(emucat_version_newer("01.000.001", "01.000.000"));
  CHECK(!emucat_version_newer("01.000.000", "01.000.000"));
  CHECK(!emucat_version_newer("02", "01.000.000"));
}

int
main(int argc, char **argv) {
  const char *dir = argc > 1 ? argv[1] : "test/emustore/fixtures";
  test_signature(dir);
  test_index();
  test_detail(dir);
  test_text();
  test_urls();
  test_ids();
  const char *real = getenv("EMUCAT_INDEX");
  if(real && *real) {
    size_t n;
    char *ix = slurp(real, &n);
    static emucat_entry_t all[EMUCAT_MAX_ENTRIES];
    char gen[16];
    int c = emucat_parse_index(ix, n, all, EMUCAT_MAX_ENTRIES, gen, sizeof gen);
    printf("real index of %s: %d emulators\n", gen, c);
    CHECK(c > 0);
    for(int i = 0; i < c; i++) CHECK(all[i].name[0] && all[i].icon[0]);
    free(ix);
  }
  printf("%d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
