/* Host test of src/gamedelete.c (30.12.2026): a big image is shortened step by step, a folder emptied file by file. Broken off half way, what is left must be
   taken neither for the game nor for a whole backup. The unit is included: its statics are what is tried. */
#include "gamedelete.c"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if(!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

/* ---- the parts of the app the tried functions reach */
void ps5tm_log(const char *level, const char *code, const char *fmt, ...) { (void)level; (void)code; (void)fmt; }
uint64_t ps5tm_mono_ms(void) { return 1000; }
uint64_t ps5tm_now_ms(void) { return 1000; }
void ps5tm_sysinfo_get(ps5tm_sysinfo_t *o) { memset(o, 0, sizeof(*o)); }
int  ps5tm_drive_enter(const char *p) { (void)p; return 1; }
void ps5tm_drive_leave(int g) { (void)g; }
void ps5tm_image_undo_delete(const char *p) { (void)p; }

/* ---- faults: the n-th unlink or ftruncate ends everything after it, as a pulled drive does */
static int g_unlinks_left = -1, g_steps_left = -1, g_rename_fails;
int __real_unlink(const char *p);
int __real_ftruncate(int fd, off_t n);
int __real_rename(const char *a, const char *b);
int
__wrap_unlink(const char *p) {
  if(g_unlinks_left == 0 || g_steps_left == 0) { errno = EIO; return -1; }
  if(g_unlinks_left > 0) g_unlinks_left--;
  return __real_unlink(p);
}
int
__wrap_ftruncate(int fd, off_t n) {
  if(g_steps_left == 0) { errno = EIO; return -1; }
  if(g_steps_left > 0) g_steps_left--;
  return __real_ftruncate(fd, n);
}
int
__wrap_rename(const char *a, const char *b) {
  if(g_rename_fails) { errno = EPERM; return -1; }
  return __real_rename(a, b);
}

#define BK DL_ROOT "/data/PS5-Sicherung/Spiele"
static struct stat g_st;
static int     exists(const char *p) { return lstat(p, &g_st) == 0; }
static int64_t size(const char *p) { return lstat(p, &g_st) == 0 ? (int64_t)g_st.st_size : -1; }

static void
put(const char *p, off_t n) {
  int fd = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if(fd < 0 || __real_ftruncate(fd, n) != 0) { perror(p); exit(2); }
  close(fd);
}

static int
del(const char *p, char *why, size_t n) {
  uint64_t files = 0, bytes = 0;
  why[0] = 0;
  return delete_path(p, 0, 100, &files, &bytes, why, n);
}

static void
backup(void) {
  dl_args_t a;
  memset(&a, 0, sizeof(a));
  snprintf(a.id, sizeof(a.id), "%s", BK "/Spiel");
  run_backup(&a);
}

static void
make_folder(void) {
  mkdir(BK "/Spiel", 0777);
  mkdir(BK "/Spiel/sce_sys", 0777);
  put(BK "/Spiel/sce_sys/param.json", 10);
  put(BK "/Spiel/sce_sys/icon0.png", 10);
  put(BK "/Spiel/eboot.bin", 10);
  put(BK "/Spiel/a.pak", 10);
  put(BK "/Spiel/b.pak", 10);
}

int
main(void) {
  const char *img = DL_ROOT "/data/games/x.exfat", *gone = DL_ROOT "/data/games/x.exfat" DL_GONE_SUFFIX;
  char why[640];
  mkdir(DL_ROOT "/data/games", 0777);

  /* 1. nothing goes wrong: nothing is left, under neither name */
  put(img, 5 << 20);
  CHECK(del(img, why, sizeof(why)) == 0 && !exists(img) && !exists(gone), "whole: %s", why);

  /* 2. broken off after two steps: the shorter rest does not carry the game's name, and the message says which one it has */
  put(img, 5 << 20);
  g_steps_left = 2;
  CHECK(del(img, why, sizeof(why)) != 0 && !exists(img), "the name is free");
  CHECK(size(gone) == 3 << 20, "the rest: %lld", (long long)size(gone));
  CHECK(strstr(why, DL_GONE_SUFFIX), "named: %s", why);
  g_steps_left = -1;
  CHECK(del(gone, why, sizeof(why)) == 0 && !exists(gone), "the rest can be deleted: %s", why);

  /* 3. not a byte gone yet: the image has its name back */
  put(img, 5 << 20);
  g_steps_left = 0;
  CHECK(del(img, why, sizeof(why)) != 0 && size(img) == 5 << 20 && !exists(gone), "untouched");
  g_steps_left = -1;

  /* 4. a drive that takes no new name: deleted as before */
  g_rename_fails = 1;
  CHECK(del(img, why, sizeof(why)) == 0 && !exists(img), "without a new name: %s", why);
  g_rename_fails = 0;

  /* 5. a small file and a second name of a file: no new name, the other name keeps its content */
  put(img, 1000);
  CHECK(del(img, why, sizeof(why)) == 0 && !exists(img), "small: %s", why);
  put(img, 5 << 20);
  if(link(img, DL_ROOT "/data/games/zweiter") != 0) exit(2);
  CHECK(del(img, why, sizeof(why)) == 0 && size(DL_ROOT "/data/games/zweiter") == 5 << 20, "a second name keeps it all");

  /* 6. a backup folder: broken off at every single file it is known as unfinished and has no param.json; then the rest goes in one go */
  for(int n = 1; n <= 4; n++) {
    make_folder();
    g_unlinks_left = n;
    backup();
    g_unlinks_left = -1;
    CHECK(g_job.state == DL_FAILED, "%d: %s", n, k_state[g_job.state]);
    static backup_t b[8];
    const int found = list_backups(b, 8);
    CHECK(found == 1 && b[0].unfinished && !exists(BK "/Spiel/sce_sys/param.json"), "%d files gone: found %d, unfinished %d", n, found, b[0].unfinished);
    backup();
    CHECK(g_job.state == DL_DONE && !exists(BK "/Spiel"), "%d: the rest: %s", n, g_job.error);
  }
  make_folder();
  backup();
  CHECK(g_job.state == DL_DONE && !exists(BK "/Spiel"), "whole folder: %s", g_job.error);

  /* 7. what is no place for deleting, or lies behind a link, keeps its param.json */
  make_folder();
  if(symlink(BK "/Spiel", DL_ROOT "/data/games/verweis") != 0) exit(2);
  CHECK(!drop_game_marks(DL_ROOT "/data/games/verweis") && !drop_game_marks(DL_ROOT "/anders/Spiel") && exists(BK "/Spiel/sce_sys/param.json"), "kept");
  CHECK(del(DL_ROOT "/data/games/verweis", why, sizeof(why)) != 0 && exists(BK "/Spiel/eboot.bin"), "a link is refused");

  printf("gamedelete: %d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
