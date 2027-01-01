/* Host test (21.12.2026): index_size of src/pkgparse.c. A PS5 package is a FIH header, the image, the container (CNT) and, in a very big one, an index
 * behind it; the container says at 0x428 where it ends. The sizes of the first case are those of a real package of 212 GB. */
#include "../../src/pkgparse.c"

int  ps5tm_drive_enter(const char *path) { (void)path; return 1; }
void ps5tm_drive_leave(int gate) { (void)gate; }

static uint64_t g_cnt, g_end, g_img_at, g_img_len;
static uint32_t g_type;
static const char *g_magic;

static void
put_be(uint8_t *p, uint64_t v, int n) { for(int i = n - 1; i >= 0; i--, v >>= 8) p[i] = (uint8_t)v; }

/* the package: zeros, but for the header, the start of the container and one table entry */
static int
rd(void *ctx, void *buf, size_t n, uint64_t off) {
  static uint8_t head[0x200], cnt[0x1000];
  const uint64_t total = *(uint64_t *)ctx;
  if(off + n > total) return -1;
  memset(head, 0, sizeof(head));
  memset(cnt, 0, sizeof(cnt));
  memcpy(head, g_magic, 4);
  for(int i = 0; i < 8; i++) head[0x58 + i] = (uint8_t)(g_cnt >> (8 * i));
  memcpy(cnt, "\x7f" "CNT", 4);
  put_be(cnt + 0x10, 1, 4);
  put_be(cnt + 0x18, 0x800, 4);
  put_be(cnt + 0x428, g_end, 8);
  put_be(cnt + 0x410, g_img_at, 8);
  put_be(cnt + 0x418, g_img_len, 8);
  put_be(cnt + 0x74, g_type, 4);
  if(g_type) {                                                      /* the head Dump Forge 0.7.4 writes for a DLC that is a licence key alone */
    put_be(cnt + 4, 0x20001, 4);
    put_be(cnt + 0x78, 0x08000000, 4);
    memcpy(cnt + 0x40, "EP0000-PPSA01234_00-UNLOCK0000000000", 36);
  }
  if(!strcmp(g_magic, "\x7f" "CNT")) memcpy(head, cnt, sizeof(head));
  for(size_t i = 0; i < n; i++) {
    const uint64_t at = off + i;
    ((uint8_t *)buf)[i] = at < sizeof(head) ? head[at] : at >= g_cnt && at - g_cnt < sizeof(cnt) ? cnt[at - g_cnt] : 0;
  }
  return 0;
}

static int g_ok, g_fail;

static void
is(const char *what, const char *magic, uint64_t total, uint64_t cnt, uint64_t end, uint64_t want) {
  static ps5tm_pkg_t p;
  g_magic = magic;
  g_cnt = cnt;
  g_end = end;
  (void)ps5tm_pkg_parse_reader(rd, &total, total, "a.pkg", &p);
  if(p.index_size == want) g_ok++;
  else { g_fail++; printf("FAIL %s: %llu, not %llu\n", what, (unsigned long long)p.index_size, (unsigned long long)want); }
}

/* Where the game image of a package ends as its head states it (26.12.2026): a PS4 package that ends before that is not complete. */
static void
image(const char *what, const char *magic, uint64_t total, uint64_t cnt, uint64_t at, uint64_t len, uint64_t want) {
  static ps5tm_pkg_t p;
  g_magic = magic;
  g_cnt = cnt;
  g_end = 0;
  g_img_at = at;
  g_img_len = len;
  (void)ps5tm_pkg_parse_reader(rd, &total, total, "a.pkg", &p);
  g_img_at = g_img_len = 0;
  if(p.image_end == want) g_ok++;
  else { g_fail++; printf("FAIL %s: %llu, not %llu\n", what, (unsigned long long)p.image_end, (unsigned long long)want); }
}

int
main(void) {
  const char *fih = "\x7f" "FIH";
  is("212 GB", fih, 212315237113u, 211780829184u, 211933528064u, 381709049u);
  is("a small package ends with the container", fih, 107544576u, 81854464u, 107544576u, 0);
  is("the field is empty", fih, 107544576u, 81854464u, 0, 0);
  is("it points in front of the container", fih, 107544576u, 81854464u, 81854464u, 0);
  is("it points behind the package", fih, 107544576u, 81854464u, 107544577u, 0);
  is("the package ends inside the container's head", fih, 81854464u + 0x100, 81854464u, 81854464u + 0x80, 0);
  is("a PS4 package has none", "\x7f" "CNT", 107544576u, 0, 90000000u, 0);
  const char *ps4 = "\x7f" "CNT";
  image("a whole PS4 package", ps4, 0x80000u + 0x50000000u, 0, 0x80000u, 0x50000000u, 0x50080000u);
  image("the same, half copied: the head says the same", ps4, 0x20000000u, 0, 0x80000u, 0x50000000u, 0x50080000u);
  image("no image (an add-on that is only a licence)", ps4, 0x20000u, 0, 0, 0, 0);
  image("an image without a length", ps4, 0x20000u, 0, 0x80000u, 0, 0);
  image("an image inside the head is nonsense", ps4, 0x20000u, 0, 0x80u, 0x50000000u, 0);
  image("a length no file has is nonsense", ps4, 0x20000u, 0, 0x80000u, UINT64_MAX - 0x1000, 0);
  image("a PS5 package: its container's field is not looked at", fih, 107544576u, 81854464u, 0x80000u, 0x50000000u, 0);
  {
    static ps5tm_pkg_t p;
    uint64_t total = 0x20000u;
    g_magic = ps4; g_cnt = 0; g_end = 0; g_type = 0x22;
    const int rc = ps5tm_pkg_parse_reader(rd, &total, total, "a.pkg", &p);
    const int good = rc == 0 && p.valid && !strcmp(p.kind, "dlc") && !strcmp(p.title_id, "PPSA01234") && p.plat == platform_of("PPSA01234", 5) &&
                     p.sfo_bad == SFOSAFE_OK && p.image_end == 0;
    if(good) g_ok++; else { g_fail++; printf("FAIL a PS5 licence key alone: rc %d kind %s title %s sfo %d\n", rc, p.kind, p.title_id, p.sfo_bad); }
  }
  printf("pkgindex: %d ok, %d failed\n", g_ok, g_fail);
  return g_fail != 0;
}
