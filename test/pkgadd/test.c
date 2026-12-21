/* Packages the file manager adds to the list of the packages tab (21.12.2026, src/pkgscan.c ps5tm_pkgscan_add). The reading of a package is
 * replaced: a "package" of this test is a text "PKT <uuid letter> <part> <parts>" filled up to 5000 bytes. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../../src/pkgscan.c"

static int checks, fails, g_gate = 1, g_left;
#define CHECK(c, ...) do { checks++; if(!(c)) { fails++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

int ps5tm_usbeject_busy(void) { return 0; }
int ps5tm_drive_enter(const char *p) { (void)p; return g_gate; }
void ps5tm_drive_leave(int t) { (void)t; g_left++; }
int ps5tm_volume_mounted_now(const char *p) { (void)p; return 1; }
void ps5tm_sysinfo_get(ps5tm_sysinfo_t *o) { memset(o, 0, sizeof(*o)); }
int ps5tm_pkglive_find(const char *id, ps5tm_pkg_t *o) { (void)id; (void)o; return -1; }
int ps5tm_pkglive_slices(const char *id, ps5tm_pkgslice_t *o, unsigned m, unsigned *n, uint64_t *t, char *e, size_t l) { (void)id; (void)o; (void)m; (void)n; (void)t; (void)e; (void)l; return -1; }
int ps5tm_pkg_part_name(const char *f, unsigned *part) { const char *p = strstr(f, ".part"); return p && sscanf(p, ".part%u", part) == 1; }
int ps5tm_pkg_parse(const char *path, ps5tm_pkg_t *o) {
  char head[64] = "", u;
  unsigned part, parts;
  FILE *f = fopen(path, "rb");
  if(!f) return -1;
  if(!fgets(head, sizeof(head), f)) head[0] = 0;
  fclose(f);
  if(sscanf(head, "PKT %c %u %u", &u, &part, &parts) != 3) return -1;
  struct stat st;
  if(stat(path, &st) != 0) return -1;
  memset(o, 0, sizeof(*o));
  snprintf(o->path, sizeof(o->path), "%s", path);
  snprintf(o->name, sizeof(o->name), "Paket %c", u);
  snprintf(o->kind, sizeof(o->kind), "base");
  o->size = (uint64_t)st.st_size; o->mtime = st.st_mtime; o->part = part; o->parts = parts;
  memset(o->uuid, u, 16);
  return 0;
}

static void put(const char *p, const char *head) {
  FILE *f = fopen(p, "wb");
  fprintf(f, "%s\n", head);
  for(int i = 0; i < 5000; i++) fputc('x', f);
  fclose(f);
}
static void scan(void) { ps5tm_pkgscan_start(); while(ps5tm_pkgscan_busy()) usleep(1000); }
static int listed_n(const char *id, int *miss) {
  cJSON *j = ps5tm_pkgscan_json(), *it;
  int n = 0;
  cJSON_ArrayForEach(it, cJSON_GetObjectItem(j, "packages")) {
    n++;
    if(id && !strcmp(cJSON_GetObjectItem(it, "id")->valuestring, id) && miss)
      *miss = cJSON_GetArraySize(cJSON_GetObjectItem(cJSON_GetObjectItem(it, "parts"), "missing"));
  }
  cJSON_Delete(j);
  return n;
}

int main(void) {
  char id[17], id2[17], err[200] = "", top[400], a[600], b[600], roots[900];
  if(!getcwd(top, sizeof(top))) return 1;
  mkdir("usb", 0755); mkdir("usb/pkg", 0755); mkdir("usb/tief", 0755); mkdir("usb/tief/unten", 0755); mkdir("innen", 0755);
  snprintf(roots, sizeof(roots), "%s/innen:%s/usb", top, top);
  setenv("PS5TM_PKG_ROOTS", roots, 1);
  snprintf(a, sizeof(a), "%s/innen", top);
  setenv("PS5TM_PKG_INTERNAL", a, 1);
  put("usb/pkg/a.pkg", "PKT a 0 0");
  put("usb/tief/unten/b.pkg", "PKT b 0 0");
  put("usb/tief/kein.pkg", "etwas anderes");
  ps5tm_pkg_t p;

  /* before any search */
  snprintf(b, sizeof(b), "%s/usb/tief/unten/b.pkg", top);
  CHECK(ps5tm_pkgscan_add(b, id, err, sizeof(err)) == 0 && strlen(id) == 16, "added: %s", err);
  CHECK(ps5tm_pkgscan_find(id, &p) == 0 && !strcmp(p.path, b), "found under its id");
  CHECK(!strcmp(g_items[0].drive, g_drives[1].mount), "its drive is the stick (%s)", g_items[0].drive);
  /* twice: one entry */
  CHECK(ps5tm_pkgscan_add(b, id2, err, sizeof(err)) == 0 && !strcmp(id, id2) && listed_n(NULL, NULL) == 1, "the second time it is the same entry");
  /* a search keeps it beside what it finds, the next one too */
  scan();
  CHECK(listed_n(NULL, NULL) == 2 && ps5tm_pkgscan_find(id, &p) == 0, "a search keeps it (%d)", listed_n(NULL, NULL));
  scan();
  CHECK(listed_n(NULL, NULL) == 2 && ps5tm_pkgscan_find(id, &p) == 0, "and the next one");
  /* one the search found itself: no second entry, and it goes with its file */
  snprintf(a, sizeof(a), "%s/usb/pkg/a.pkg", top);
  CHECK(ps5tm_pkgscan_add(a, id2, err, sizeof(err)) == 0 && listed_n(NULL, NULL) == 2, "a found one is not listed twice");
  unlink(b);
  scan();
  CHECK(listed_n(NULL, NULL) == 1 && ps5tm_pkgscan_find(id, &p) != 0, "gone with its file");
  /* what is no package, not there, on a drive being ejected */
  snprintf(b, sizeof(b), "%s/usb/tief/kein.pkg", top);
  CHECK(ps5tm_pkgscan_add(b, id, err, sizeof(err)) == 400 && !id[0], "no package: 400");
  snprintf(b, sizeof(b), "%s/usb/tief/fehlt.pkg", top);
  CHECK(ps5tm_pkgscan_add(b, id, err, sizeof(err)) == 404, "not there: 404");
  g_gate = 0;
  int left = g_left;
  CHECK(ps5tm_pkgscan_add(a, id, err, sizeof(err)) == 409 && g_left == left, "drive being ejected: 409");
  g_gate = 1;
  /* while a search runs nothing is added (it reads the old list) */
  g_st.scanning = 1;
  CHECK(ps5tm_pkgscan_add(a, id, err, sizeof(err)) == 409, "a search runs: 409");
  g_st.scanning = 0;
  /* a part brings the others of its folder, not those of another package */
  put("usb/tief/c.part2", "PKT c 2 3"); put("usb/tief/c.part1", "PKT c 1 3"); put("usb/tief/c.part3", "PKT c 3 3"); put("usb/tief/d.part1", "PKT d 1 2");
  snprintf(b, sizeof(b), "%s/usb/tief/c.part2", top);
  int miss = -1;
  CHECK(ps5tm_pkgscan_add(b, id, err, sizeof(err)) == 0, "a part is added: %s", err);
  CHECK(listed_n(id, &miss) == 2 && miss == 0, "one entry with all its parts (%d missing)", miss);
  CHECK(ps5tm_pkgscan_find(id, &p) == 0 && p.part == 1, "its id is that of the lowest part");
  scan();
  CHECK(listed_n(id, &miss) == 2 && miss == 0, "a search keeps the parts too");
  printf("pkgadd: %d checks, %d failed\n", checks, fails);
  free(g_items);
  return fails ? 1 : 0;
}
