/* Host test of the undo journal of src/imgedit.c (08.12.2026, Prüfrunde nach 5a3a7595). The journal holds the old bytes of every place a run
   writes, and a CRC of the new bytes per sector of the file; jr_replay decides from the image what happened:
     - nothing or part of it written (every sector old or new): played back, the image is as before (JR_REPLAYED)
     - all of it written and only the removal of the journal failed: the journal goes, the image stays (JR_NONE; it was played back before)
     - a sector neither old nor new: the journal belongs to another image, it is set aside as .fremd (JR_FOREIGN)
     - the journal cut off or damaged: set aside as .defekt (JR_DEFECT)
     - the journal could not be read just now: it stays where it is (JR_DEFECT, nothing renamed)
     - only the unfinished .undo.neu: the run had not begun to write, it goes (JR_INCOMPLETE) */
#include "../../src/imgedit.c"
#define IU_REST_S 1
#include "../../src/imgundo.c"
#include <stdarg.h>
#include <sys/wait.h>

/* what src/imgundo.c asks of the app */
static int g_gate = -1, g_gate_in, g_kraken, g_smp, g_job;
static const char *g_smp_only;          /* ShadowMountPlus knows the image under this name only */
int  ps5tm_drive_enter(const char *path) { (void)path; if(g_gate > 0) g_gate_in++; return g_gate; }
void ps5tm_drive_leave(int token) { if(token > 0) g_gate_in--; }
int  ps5tm_kraken_image_held(const char *path) { (void)path; return g_kraken; }
int  ps5tm_smp_image_mounted(const char *path) { return g_smp_only ? !strcmp(path, g_smp_only) : g_smp; }
int  ps5tm_jobs_busy_except(int self, int flags, char *why, size_t n) { (void)flags; if(g_job && g_job != self) { snprintf(why, n, "Es läuft eine Kopie"); return 1; } return 0; }
void ps5tm_log(const char *level, const char *code, const char *fmt, ...) { (void)level; (void)code; (void)fmt; }

static int g_fail, g_checks;
#define CHECK(c, ...) do { g_checks++; if(!(c)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

#define IMG    IJ_ROOT "/game.ffpkg"
#define UNDO   IMG ".undo"
#define IMG_SZ 8192u
#define OFF    1000u                    /* crosses the sector borders at 1024 and 1536 */
#define LEN    700u

static uint8_t g_old[IMG_SZ], g_new[LEN];

static void
image_put(const uint8_t *bytes, size_t n) {
  int fd = open(IMG, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if(fd < 0 || write(fd, bytes, n) != (ssize_t)n) { printf("FAIL image_put: %s\n", strerror(errno)); g_fail++; }
  if(fd >= 0) close(fd);
}

static void
image_write(uint64_t off, const uint8_t *bytes, size_t n) {
  int fd = open(IMG, O_WRONLY);
  if(fd < 0 || pwrite(fd, bytes, n, (off_t)off) != (ssize_t)n) { printf("FAIL image_write: %s\n", strerror(errno)); g_fail++; }
  if(fd >= 0) close(fd);
}

static int
image_is(const uint8_t *bytes, size_t n) {
  uint8_t b[IMG_SZ + 4096];
  int fd = open(IMG, O_RDONLY);
  if(fd < 0) return 0;
  ssize_t got = read(fd, b, sizeof(b));
  close(fd);
  return got == (ssize_t)n && !memcmp(b, bytes, n);
}

/* the journal of a run that writes g_new at OFF (and, grow: appends 4 KiB) */
static int
journal(int grow) {
  jw_t w = { .off = OFF, .old = g_old + OFF, .len = LEN, .neu = g_new, .neu_len = LEN };
  char why[300] = "";
  int rc = jr_write(IMG, &w, 1, grow ? (int64_t)IMG_SZ : -1, why, sizeof(why));
  if(rc && rc != EEXIST) printf("jr_write: %s\n", why);
  return rc;
}

static void
clean(void) {
  unlink(IMG);
  unlink(UNDO);
  unlink(UNDO ".neu");
  unlink(UNDO ".fremd");
  unlink(UNDO ".defekt");
}

/* ---- a small flat PFS image (7 blocks: superroot, flat_path_table, uroot with a.bin) that grows when fakelib/ is added ---- */
#define PIMG  IJ_ROOT "/game.ffpfs"
#define PUNDO PIMG ".undo"
#define PBS   4096u

static void
p_ino(uint8_t *t, unsigned nr, uint16_t mode, uint32_t flags, uint64_t size, uint32_t first, uint32_t blocks) {
  uint8_t *i = t + nr * P_INO;
  memset(i, 0, P_INO);
  wr16(i, mode); wr16(i + 2, 1); wr32(i + 4, flags);
  wr64(i + 8, size); wr64(i + 0x10, size);
  wr32(i + 0x60, blocks); wr32(i + 0x64, first);
  for(int k = 1; k < 12; k++) wr32(i + 0x64 + 4 * k, 0xFFFFFFFFu);
}

static uint8_t g_pimg[7 * PBS];

static void
pfs_put(void) {
  memset(g_pimg, 0, sizeof(g_pimg));
  uint8_t *img = g_pimg;
  wr64(img + 8, P_MAGIC); wr16(img + 0x1C, 0); wr32(img + 0x20, PBS);
  wr64(img + 0x30, 4); wr64(img + 0x38, 7); wr64(img + 0x40, 1);
  uint8_t *t = img + PBS;
  p_ino(t, 0, P_IDIR | P_RX, 0, PBS, 2, 1);                  /* superroot */
  p_ino(t, 1, P_IFILE | P_RX, P_FINTERNAL, 8, 3, 1);         /* flat_path_table */
  p_ino(t, 2, P_IDIR | P_RX, 0, PBS, 5, 1);                  /* uroot (block 4 free, as MkPFS leaves it) */
  p_ino(t, 3, P_IFILE | P_RX, 0, PBS, 6, 1);                 /* a.bin */
  size_t s = p_dirent(img + 2 * PBS, 1, P_DT_FILE, "flat_path_table");
  p_dirent(img + 2 * PBS + s, 2, P_DT_DIR, "uroot");
  wr32(img + 3 * PBS, p_fpt_hash("/a.bin", 0)); wr32(img + 3 * PBS + 4, 3);
  s = p_dirent(img + 5 * PBS, 2, P_DT_DOT, ".");
  s += p_dirent(img + 5 * PBS + s, 2, P_DT_DOTDOT, "..");
  p_dirent(img + 5 * PBS + s, 3, P_DT_FILE, "a.bin");
  memset(img + 6 * PBS, 0x77, PBS);
  int fd = open(PIMG, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if(fd < 0 || write(fd, g_pimg, sizeof(g_pimg)) != (ssize_t)sizeof(g_pimg)) { printf("FAIL pfs_put: %s\n", strerror(errno)); g_fail++; }
  if(fd >= 0) close(fd);
}

/* a child adds fakelib/libSceAmpr.sprx and stops at the crash point (exit 9), as a power cut or a killed app would */
static int
pfs_crash_at(const char *point) {
  fflush(stdout);
  pid_t pid = fork();
  if(pid == 0) {
    setenv("IMGEDIT_CRASH", point, 1);
    int err = 0;
    char w[400] = "";
    imged_t *c = imged_open(PIMG, &err, w, sizeof(w));
    static uint8_t sprx[5000];
    memset(sprx, 0x5A, sizeof(sprx));
    if(!c || imged_mkdir(c, "fakelib") || imged_put(c, "fakelib/libSceAmpr.sprx", sprx, sizeof(sprx))) _exit(3);
    _exit(imged_commit(c) ? 4 : 0);
  }
  int st = 0;
  waitpid(pid, &st, 0);
  return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* after recovery: the image opens; has = whether the new file is in it */
static int
pfs_state(void) {
  int err = 0;
  char w[400] = "";
  imged_t *e = imged_open(PIMG, &err, w, sizeof(w));
  if(!e) { printf("  (open: %s)\n", w); return -1; }
  int has = imged_exists(e, "fakelib/libSceAmpr.sprx") == 1;
  imged_close(e);
  return has;
}

static void
pfs_cases(void) {
  char why[400];
  /* broke off after the journaled places half way, the image had grown (audit 08.12.2026 nachmittags, A-1): every journaled place
     that was written is new, but the run is not through - it must be played back, not taken for written through */
  static const char *const points[] = { "journal", "data", "mid" };
  for(size_t i = 0; i < sizeof(points) / sizeof(points[0]); i++) {
    unlink(PUNDO); pfs_put();
    CHECK(pfs_crash_at(points[i]) == 9, "pfs grow %s: the crash point was not reached", points[i]);
    why[0] = 0;
    int r = imged_recover(PIMG, why, sizeof(why));
    CHECK(r == 1 || (r == 0 && pfs_state() == 1), "pfs grow %s: recover %d %s", points[i], r, why);
    CHECK(!exists_path(PUNDO), "pfs grow %s: the journal stayed", points[i]);
    CHECK(pfs_state() >= 0, "pfs grow %s: the image no longer opens", points[i]);
    struct stat st;
    if(r == 1) CHECK(stat(PIMG, &st) == 0 && st.st_size == (off_t)sizeof(g_pimg) && pfs_state() == 0, "pfs grow %s: not the old image", points[i]);
  }
  /* written, only the journal was not removed: the image keeps the new file */
  unlink(PUNDO); pfs_put();
  CHECK(pfs_crash_at("written") == 9, "pfs grow written: the crash point was not reached");
  CHECK(imged_recover(PIMG, why, sizeof(why)) == 0 && pfs_state() == 1 && !exists_path(PUNDO), "pfs grow written: %s", why);
  /* the whole run: the file is there; a second commit of the same editor is refused (its state is that of before the first) */
  unlink(PUNDO); pfs_put();
  {
    int err = 0;
    char w[400] = "";
    imged_t *e = imged_open(PIMG, &err, w, sizeof(w));
    static uint8_t sprx[5000];
    memset(sprx, 0x5A, sizeof(sprx));
    CHECK(e && !imged_mkdir(e, "fakelib") && !imged_put(e, "fakelib/libSceAmpr.sprx", sprx, sizeof(sprx)) && !imged_commit(e), "pfs grow: commit %s", e ? imged_why(e) : w);
    CHECK(e && imged_put(e, "fakelib/b.sprx", sprx, 10) == EINVAL && imged_commit(e) == EINVAL, "pfs: a second step after the commit was taken");
    imged_close(e);
    CHECK(pfs_state() == 1 && !exists_path(PUNDO), "pfs grow: the file is missing after the commit");
  }
  unlink(PIMG); unlink(PUNDO);
}

static int
pfs_same(const char *path, const uint8_t *bytes, size_t n) {
  uint8_t *b = malloc(n + 1);
  int fd = open(path, O_RDONLY);
  ssize_t got = fd >= 0 && b ? read(fd, b, n + 1) : -1;
  if(fd >= 0) close(fd);
  const int same = got == (ssize_t)n && !memcmp(b, bytes, n);
  free(b);
  return same;
}

/* src/imgundo.c (17.12.2026): what the app asks before it copies, moves, converts, renames or starts an image */
static void
settle_cases(void) {
  char why[500];
  g_gate = 1;
  static const char *const points[] = { "journal", "data", "mid" };
  for(size_t i = 0; i < sizeof(points) / sizeof(points[0]); i++) {
    unlink(PUNDO); pfs_put();
    CHECK(pfs_crash_at(points[i]) == 9, "settle %s: the crash point was not reached", points[i]);
    CHECK(ps5tm_image_undo_there(PIMG), "settle %s: no .undo", points[i]);
    struct stat st;
    stat(PIMG, &st);
    const off_t half = st.st_size;

    g_smp = 1;                                                   /* mounted: nothing is written, the way back stays */
    CHECK(ps5tm_image_settle(PIMG, why, sizeof(why)) == -1 && strstr(why, "eingehängt"), "mounted by ShadowMountPlus: %s", why);
    g_smp = -1;                                                  /* it does not answer, and something is still mounted below /mnt/shadowmnt */
    CHECK(ps5tm_image_settle(PIMG, why, sizeof(why)) == -1 && strstr(why, "nicht feststellen"), "not to be known: %s", why);
    g_smp = 0; g_kraken = 1;
    CHECK(ps5tm_image_settle(PIMG, why, sizeof(why)) == -1 && strstr(why, "eingehängt"), "mounted by Kraken Mount: %s", why);
    g_kraken = 0; g_gate = 0;
    CHECK(ps5tm_image_settle(PIMG, why, sizeof(why)) == -1 && strstr(why, "ausgeworfen"), "drive being ejected: %s", why);
    g_gate = 1;
    ps5tm_image_write_begin();                                   /* a change under way: its .undo is not a left-over one */
    CHECK(ps5tm_image_settle(PIMG, why, sizeof(why)) == -1 && strstr(why, "schreibt gerade"), "being written: %s", why);
    ps5tm_image_write_end();
    g_job = 5;                                                   /* another job may be reading the image; the job itself may go on */
    CHECK(ps5tm_image_settle_idle(PIMG, -1, why, sizeof(why)) == -1 && strstr(why, "Es läuft eine Kopie. Bitte danach"), "a job: %s", why);
    CHECK(ps5tm_image_settle_idle(PIMG, 4, why, sizeof(why)) == -1, "a job other than the caller's");
    g_job = 0;
    CHECK(ps5tm_image_undo_there(PIMG) && stat(PIMG, &st) == 0 && st.st_size == half, "refused: the image or its .undo was touched");

    CHECK(ps5tm_image_settle(PIMG, why, sizeof(why)) == 0 && !why[0], "settle %s: %s", points[i], why);
    /* whole either way: as before the change, or ("mid", where this small image has every place written) with it */
    CHECK(!ps5tm_image_undo_there(PIMG) && (pfs_same(PIMG, g_pimg, sizeof(g_pimg)) || (i == 2 && pfs_state() == 1)), "settle %s: the image is not whole", points[i]);
    CHECK(ps5tm_image_settle(PIMG, why, sizeof(why)) == 0, "settle %s twice: %s", points[i], why);
  }
  /* the caller's own job is no reason */
  unlink(PUNDO); pfs_put(); g_job = 4;
  CHECK(pfs_crash_at("data") == 9 && ps5tm_image_settle_idle(PIMG, 4, why, sizeof(why)) == 0 && !ps5tm_image_undo_there(PIMG), "own job: %s", why);
  g_job = 0;

  /* only a .undo.neu: a journal that was never finished goes, and while the image is mounted or a job runs it stops nothing; a complete one whose
     rename was lost with the power is played back */
  pfs_put();
  int part = open(PUNDO ".neu", O_WRONLY | O_CREAT, 0644);
  if(part >= 0) { CHECK(write(part, JR_MAGIC2, 4) == 4, "write .neu"); close(part); }
  g_smp = 1;
  CHECK(ps5tm_image_settle(PIMG, why, sizeof(why)) == 0 && exists_path(PUNDO ".neu"), "unfinished journal, mounted: %s", why);
  g_smp = 0; g_job = 5;
  CHECK(ps5tm_image_settle_idle(PIMG, -1, why, sizeof(why)) == 0 && exists_path(PUNDO ".neu"), "unfinished journal, a job: %s", why);
  g_job = 0;
  CHECK(ps5tm_image_settle(PIMG, why, sizeof(why)) == 0 && !exists_path(PUNDO ".neu") && pfs_same(PIMG, g_pimg, sizeof(g_pimg)), "unfinished journal: %s", why);
  CHECK(pfs_crash_at("data") == 9 && rename(PUNDO, PUNDO ".neu") == 0, "the rename that was lost");
  CHECK(ps5tm_image_settle(PIMG, why, sizeof(why)) == 0 && !exists_path(PUNDO ".neu") && pfs_same(PIMG, g_pimg, sizeof(g_pimg)), "complete .undo.neu: %s", why);

  /* an image changed just now: the start waits until ShadowMountPlus takes it (here 1 s instead of 10) */
  pfs_put();
  const time_t t0 = time(NULL);
  const int waited = ps5tm_image_rest(PIMG);
  CHECK(waited >= 1 && waited <= 2 && time(NULL) - t0 >= 1, "rest: %d s", waited);
  CHECK(ps5tm_image_rest(PIMG) == 0 && ps5tm_image_rest(IJ_ROOT) == 0 && ps5tm_image_rest(IJ_ROOT "/nothing.ffpfs") == 0, "rest: waited again, for a folder or for nothing");

  /* the internal storage has two names: mounted under the other one */
  g_smp_only = "/data/homebrew/x.ffpfs";
  CHECK(mounted("/user/data/homebrew/x.ffpfs") == 1 && mounted("/data/homebrew/x.ffpfs") == 1 && mounted("/data/homebrew/y.ffpfs") == 0, "/user/data");
  g_smp_only = "/user/data/homebrew/x.ffpfs";
  CHECK(mounted("/data/homebrew/x.ffpfs") == 1, "/data");
  g_smp_only = NULL;
  CHECK(g_gate_in == 0, "the drive gate was left %d times too few", g_gate_in);

  /* a damaged .undo: refused once with the reason */
  unlink(PUNDO); pfs_put();
  CHECK(pfs_crash_at("mid") == 9, "settle damaged: the crash point was not reached");
  CHECK(truncate(PUNDO, 60) == 0 && ps5tm_image_settle(PIMG, why, sizeof(why)) == -1 && strstr(why, ".defekt"), "damaged: %s", why);
  unlink(PUNDO ".defekt");

  /* other files are none of its business, even with a .undo beside them */
  pfs_put();
  CHECK(rename(PIMG, IJ_ROOT "/game.exfat") == 0, "rename");
  int fd = open(IJ_ROOT "/game.exfat.undo", O_WRONLY | O_CREAT, 0644);
  if(fd >= 0) close(fd);
  g_gate = 0;
  CHECK(ps5tm_image_settle(IJ_ROOT "/game.exfat", why, sizeof(why)) == 0 && exists_path(IJ_ROOT "/game.exfat.undo"), "exfat: %s", why);
  g_gate = 1;
  unlink(IJ_ROOT "/game.exfat"); unlink(IJ_ROOT "/game.exfat.undo");

  /* set aside and back (dupimg.c): the .undo follows the image both ways, and never goes over one that is there */
  pfs_put();
  CHECK(pfs_crash_at("data") == 9, "follow: the crash point was not reached");
  CHECK(rename(PIMG, PIMG ".off") == 0, "rename .off");
  ps5tm_image_undo_follow(PIMG, PIMG ".off");
  CHECK(!exists_path(PUNDO) && exists_path(PIMG ".off.undo"), "follow to .off");
  CHECK(rename(PIMG ".off", PIMG) == 0, "rename back");
  fd = open(PUNDO, O_WRONLY | O_CREAT, 0644);
  if(fd >= 0) close(fd);
  ps5tm_image_undo_follow(PIMG ".off", PIMG);
  CHECK(exists_path(PIMG ".off.undo"), "follow went over a file");
  unlink(PUNDO);
  ps5tm_image_undo_follow(PIMG ".off", PIMG);
  CHECK(ps5tm_image_settle(PIMG, why, sizeof(why)) == 0 && pfs_same(PIMG, g_pimg, sizeof(g_pimg)), "follow back: %s", why);

  /* deleted: its .undo goes with it, not before and not what was set aside */
  CHECK(pfs_crash_at("data") == 9, "delete: the crash point was not reached");
  fd = open(PUNDO ".fremd", O_WRONLY | O_CREAT, 0644);
  if(fd >= 0) close(fd);
  ps5tm_image_undo_delete(PIMG);
  CHECK(exists_path(PUNDO), "the .undo went while the image is there");
  unlink(PIMG);
  ps5tm_image_undo_delete(PIMG);
  CHECK(!exists_path(PUNDO) && exists_path(PUNDO ".fremd"), "deleted: .undo or .undo.fremd");
  unlink(PUNDO ".fremd");
}

int
main(void) {
  for(size_t i = 0; i < IMG_SZ; i++) g_old[i] = (uint8_t)(i * 7 + 3);
  for(size_t i = 0; i < LEN; i++) g_new[i] = (uint8_t)(0xA5 ^ i);
  char why[300];

  /* broke off before writing: played back (the same bytes), the journal goes */
  clean(); image_put(g_old, IMG_SZ);
  CHECK(journal(0) == 0, "journal 1");
  CHECK(jr_replay(IMG, 0, why, sizeof(why)) == JR_REPLAYED, "nothing written: %s", why);
  CHECK(image_is(g_old, IMG_SZ) && !exists_path(UNDO), "nothing written: image or journal");

  /* broke off half way (the first sector part new, the rest old): back to the old bytes */
  clean(); image_put(g_old, IMG_SZ);
  CHECK(journal(0) == 0, "journal 2");
  image_write(OFF, g_new, 24);                                  /* up to the border at 1024 */
  CHECK(imged_recover(IMG, why, sizeof(why)) == 1, "half written: %s", why);
  CHECK(image_is(g_old, IMG_SZ) && !exists_path(UNDO), "half written: not played back");

  /* written through, only the removal of the journal failed: the image stays new (A1-7) */
  clean(); image_put(g_old, IMG_SZ);
  CHECK(journal(0) == 0, "journal 3");
  image_write(OFF, g_new, LEN);
  uint8_t want[IMG_SZ];
  memcpy(want, g_old, IMG_SZ);
  memcpy(want + OFF, g_new, LEN);
  CHECK(imged_recover(IMG, why, sizeof(why)) == 0, "written through: %s", why);
  CHECK(image_is(want, IMG_SZ), "written through: the image was played back");
  CHECK(!exists_path(UNDO), "written through: the journal stayed");

  /* the run itself failed (own): played back even though every place is new */
  clean(); image_put(g_old, IMG_SZ);
  CHECK(journal(0) == 0, "journal 4");
  image_write(OFF, g_new, LEN);
  CHECK(jr_replay(IMG, 1, why, sizeof(why)) == JR_REPLAYED, "own: %s", why);
  CHECK(image_is(g_old, IMG_SZ), "own: not played back");

  /* the image grew: playing back cuts it to the old length */
  clean(); image_put(g_old, IMG_SZ);
  CHECK(journal(1) == 0, "journal 5");
  {
    uint8_t more[4096];
    memset(more, 0x5A, sizeof(more));
    image_write(IMG_SZ, more, sizeof(more));
  }
  CHECK(imged_recover(IMG, why, sizeof(why)) == 1, "grown: %s", why);
  CHECK(image_is(g_old, IMG_SZ), "grown: length or bytes");

  /* a sector that is neither old nor new: the journal is another image's, set aside, the image untouched */
  clean(); image_put(g_old, IMG_SZ);
  CHECK(journal(0) == 0, "journal 6");
  {
    uint8_t other[LEN];
    memset(other, 0x11, sizeof(other));
    image_write(OFF, other, LEN);
    memcpy(want, g_old, IMG_SZ);
    memcpy(want + OFF, other, LEN);
  }
  CHECK(imged_recover(IMG, why, sizeof(why)) == 2, "foreign: %s", why);
  CHECK(image_is(want, IMG_SZ) && !exists_path(UNDO) && exists_path(UNDO ".fremd"), "foreign: image or journal");

  /* a journal without its end mark: set aside as damaged */
  clean(); image_put(g_old, IMG_SZ);
  CHECK(journal(0) == 0, "journal 7");
  {
    struct stat st;
    stat(UNDO, &st);
    CHECK(truncate(UNDO, st.st_size - 3) == 0, "truncate");
  }
  CHECK(imged_recover(IMG, why, sizeof(why)) == -1, "cut off: %s", why);
  CHECK(!exists_path(UNDO) && exists_path(UNDO ".defekt"), "cut off: not set aside");

  /* a journal that cannot be read just now (A1-1): it stays as it is, nothing renamed, the image untouched */
  if(geteuid() != 0) {
    clean(); image_put(g_old, IMG_SZ);
    CHECK(journal(0) == 0, "journal 8");
    image_write(OFF, g_new, 24);
    memcpy(want, g_old, IMG_SZ);
    memcpy(want + OFF, g_new, 24);
    chmod(UNDO, 0);
    CHECK(imged_recover(IMG, why, sizeof(why)) == -1, "unreadable: %s", why);
    CHECK(exists_path(UNDO) && !exists_path(UNDO ".defekt") && !exists_path(UNDO ".fremd"), "unreadable: the journal was moved");
    CHECK(image_is(want, IMG_SZ), "unreadable: the image was changed");
    chmod(UNDO, 0644);
    CHECK(imged_recover(IMG, why, sizeof(why)) == 1 && image_is(g_old, IMG_SZ), "readable again: %s", why);
  } else {
    printf("(root: the unreadable journal is skipped)\n");
  }

  /* only the unfinished .undo.neu: the run had not begun, it goes */
  clean(); image_put(g_old, IMG_SZ);
  {
    int fd = open(UNDO ".neu", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if(fd >= 0) { (void)!write(fd, JR_MAGIC2, 5); close(fd); }
  }
  CHECK(imged_recover(IMG, why, sizeof(why)) == 0 && !exists_path(UNDO ".neu"), "unfinished: %s", why);
  CHECK(image_is(g_old, IMG_SZ), "unfinished: the image was changed");

  /* a new run beside an old journal: refused while the old one is open, taken when that run was written through */
  clean(); image_put(g_old, IMG_SZ);
  CHECK(journal(0) == 0, "journal 9");
  CHECK(journal(0) == EEXIST, "beside an open journal: not refused");
  image_write(OFF, g_new, LEN);
  CHECK(journal(0) == 0, "beside a written-through journal: refused");

  clean();
  pfs_cases();
  settle_cases();
  if(g_fail) { printf("%d of %d failed\n", g_fail, g_checks); return 1; }
  printf("imgjournal: %d checks passed\n", g_checks);
  return 0;
}
