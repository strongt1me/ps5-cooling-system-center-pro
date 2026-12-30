/* Host test of the dump's destination folder (05.12.2026): dump_run made it before anything was looked at, so a dump refused for FAT32, for room, for
   a game that is no longer mounted, or cancelled while measuring, left an empty folder on the drive. It is made now once the dump is measured and
   fits; this test runs dump_run itself against folders of its own (DD_ROOT) and looks at what is on the "drive" afterwards. */
#include "../../src/dump_job.c"

static int g_fail, g_checks;
#define CHECK(c, ...) do { g_checks++; if(!(c)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

/* ---- the rest of the app ---- */
static int g_present = 1;
int ps5tm_path_drive_present(const char *path) { (void)path; return g_present; }
void ps5tm_log(const char *level, const char *code, const char *fmt, ...) { (void)level; (void)code; (void)fmt; }
void ps5tm_notify(const char *fmt, ...) { (void)fmt; }
void ps5tm_notify_plain(const char *fmt, ...) { (void)fmt; }
uint64_t ps5tm_mono_ms(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u; }
void ps5tm_powerguard_hold(void) {}
int ps5tm_usbeject_active(void) { return 0; }
int ps5tm_usbeject_settling(const char *path) { (void)path; return 0; }
void ps5tm_powerguard_release(void) {}
void ps5tm_library_forget_at(const char *where) { (void)where; }
int ps5tm_dumplib_start(int measure) { (void)measure; return 1; }
void ps5tm_hist_add(const char *kind, const char *title, const char *detail, const char *result, const char *error, uint64_t bytes, uint64_t dur_ms) {
  (void)kind; (void)title; (void)detail; (void)result; (void)error; (void)bytes; (void)dur_ms;
}
int ps5tm_io_parallel(const char *src, const char *dst, char *why, size_t why_len) { (void)src; (void)dst; snprintf(why, why_len, "Test"); return 0; }
int ps5tm_dump_self_supported(void) { return 0; }
int ps5tm_dump_self_count(const char *src_root, volatile int *cancel, unsigned *count, uint64_t *largest, uint64_t *bytes) {
  (void)src_root; (void)cancel; *count = 0; *largest = 0; *bytes = 0; return 0;
}
int ps5tm_dump_self_run(const char *src_root, const char *dst_root, const char *temp_suffix, int fself, int keep_plain, volatile int *cancel, dj_self_cb_t cb,
                        void *ctx, dj_self_res_t *res) {
  (void)src_root; (void)dst_root; (void)temp_suffix; (void)fself; (void)keep_plain; (void)cancel; (void)cb; (void)ctx; (void)res; return -1;
}
int ps5tm_dump_backport_run(const char *dst_root, int is_ps4, int level, volatile int *cancel, dj_bp_cb_t cb, void *ctx, dj_bp_res_t *res) {
  (void)dst_root; (void)is_ps4; (void)level; (void)cancel; (void)cb; (void)ctx; (void)res; return -1;
}
uint32_t ps5tm_dump_bp_ps4_target(int level) { (void)level; return 0; }
void ps5tm_dump_bp_ps5_target(int level, uint32_t *ps5_sdk, uint32_t *ps4_sdk) { (void)level; *ps5_sdk = 0; *ps4_sdk = 0; }
static const char *g_npwr;                                   /* the trophy ID the game's npbind.dat names; NULL: none */
int ps5tm_dump_npwr(const char *npbind, char *out, size_t n) { (void)npbind; if(!g_npwr) return -1; snprintf(out, n, "%s", g_npwr); return 0; }
int ps5tm_dump_pfs_extract(const char *img, const char *out_dir, const char *defer_suffix, volatile int *cancel, dj_pfs_progress_cb pcb, dj_pfs_file_cb fcb,
                           void *ctx, int want_crc, int *cb_rc, char *why, size_t wn) {
  (void)img; (void)out_dir; (void)defer_suffix; (void)cancel; (void)pcb; (void)fcb; (void)ctx; (void)want_crc; (void)cb_rc; (void)why; (void)wn; return -1;
}
int ps5tm_dump_pfs_measure(const char *img, volatile int *cancel, dj_pfs_stat_t *st, char *why, size_t wn) {
  (void)img; (void)cancel; (void)st; (void)why; (void)wn; return -1;
}
int ps5tm_dump_unpkg(const char *pkg, const char *sce_dir, const char *defer_suffix, volatile int *cancel, dj_unpkg_cb_t cb, void *ctx, dj_unpkg_res_t *res) {
  (void)pkg; (void)sce_dir; (void)defer_suffix; (void)cancel; (void)cb; (void)ctx; (void)res; return -1;
}
int ps5tm_dump_unpkg_ps4(const char *pkg, const char *sce_dir, const char *defer_suffix, volatile int *cancel, dj_unpkg_cb_t cb, void *ctx, dj_unpkg_res_t *res) {
  (void)pkg; (void)sce_dir; (void)defer_suffix; (void)cancel; (void)cb; (void)ctx; (void)res; return -1;
}
int ps5tm_dump_unpkg_ps4_update(const char *pkg, const char *sce_dir, volatile int *cancel, dj_unpkg_cb_t cb, void *ctx, dj_unpkg_res_t *res) {
  (void)pkg; (void)sce_dir; (void)cancel; (void)cb; (void)ctx; (void)res; return -1;
}
int dimg_sfo_set_text(uint8_t *sfo, size_t sfo_len, const char *key, const char *val) { (void)sfo; (void)sfo_len; (void)key; (void)val; return -1; }
int ps5tm_dumplib_locate(const char *mount, const char *dir, const char *folder, char *dest, size_t dest_len, char *state, size_t state_len, char *err,
                         size_t err_len) {
  (void)mount; (void)dir; (void)folder; (void)dest; (void)dest_len; (void)state; (void)state_len; (void)err; (void)err_len; return 404;
}
int ps5tm_dumpq_action(const struct cJSON *body, char *msg, size_t msg_len) { (void)body; (void)msg; (void)msg_len; return 400; }
int ps5tm_dumpq_active(void) { return 0; }
struct cJSON *ps5tm_dumpq_json(void) { return NULL; }
int ps5tm_filejobs_busy_for_dump(char *err, size_t err_len) { (void)err; (void)err_len; return 0; }
int ps5tm_game_switching(void) { return 0; }
void ps5tm_gamestate_get(ps5tm_gamestate_t *out) { memset(out, 0, sizeof(*out)); }
int ps5tm_library_delete_info(const char *title_id, ps5tm_libdel_t *out) { (void)title_id; (void)out; return -1; }
int ps5tm_library_launch_info(const char *title_id, char *name, size_t name_len, char *link, size_t link_len) {
  (void)title_id; (void)name; (void)name_len; (void)link; (void)link_len; return -1;
}
int ps5tm_procmgr_appinfo_ready(void) { return 0; }
int ps5tm_procmgr_closing(void) { return 0; }
int ps5tm_procmgr_game_title(uint32_t want_app_id, char *out, size_t out_len) { (void)want_app_id; (void)out; (void)out_len; return -1; }
int ps5tm_smp_find(const char *title_id, ps5tm_smp_game_t *out) { (void)title_id; (void)out; return -1; }
void ps5tm_sysinfo_get(ps5tm_sysinfo_t *out) { memset(out, 0, sizeof(*out)); }
int ps5tm_thread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start)(void *), void *arg) { return (pthread_create)(thread, attr, start, arg); }   /* in brackets: ps5tm.h turns the plain name into this function */
int ps5tm_drive_enter(const char *path) { (void)path; return 1; }
void ps5tm_drive_leave(int token) { (void)token; }
void ps5tm_drop_cache(int fd) { (void)fd; }
int ps5tm_digest_fd(int fd, uint64_t size, uint32_t *crc, uint8_t sha[32], const int *cancel, void (*progress)(void *ctx, uint64_t done), void *progress_ctx,
                    char *err, size_t err_len) {
  (void)fd; (void)size; (void)crc; (void)sha; (void)cancel; (void)progress; (void)progress_ctx; (void)err; (void)err_len; return -1;
}
ps5tm_prefetch_t *ps5tm_prefetch_start(ps5tm_read_fn rd, void *ctx, size_t chunk, unsigned nbuf) { (void)rd; (void)ctx; (void)chunk; (void)nbuf; return NULL; }
ssize_t ps5tm_prefetch_read(void *pf, void *buf, size_t len) { (void)pf; (void)buf; (void)len; return -1; }
void ps5tm_prefetch_stop(ps5tm_prefetch_t *pf) { (void)pf; }
ps5tm_sums_t *ps5tm_sums_open(const char *path, char *err, size_t err_len) { (void)path; (void)err; (void)err_len; return NULL; }
int ps5tm_sums_add(ps5tm_sums_t *s, const uint8_t sha[32], const char *name) { (void)s; (void)sha; (void)name; return 0; }
int ps5tm_sums_close(ps5tm_sums_t *s, char *err, size_t err_len) { (void)s; (void)err; (void)err_len; return 0; }
void ps5tm_sums_abort(ps5tm_sums_t *s) { (void)s; }
uint32_t libdeflate_crc32(uint32_t crc, const void *buffer, size_t len) { (void)buffer; (void)len; return crc; }

/* ---- the test's own folders ---- */
#define DRIVE   DD_ROOT "/drive"
#define DEST    DRIVE "/Dumps/Meine"

static void
put(const char *path, const char *text, off_t size) {
  char dir[PATH_MAX];
  snprintf(dir, sizeof(dir), "%s", path);
  *strrchr(dir, '/') = 0;
  mkdir_p(dir);
  int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if(fd < 0) { printf("FAIL put %s: %s\n", path, strerror(errno)); g_fail++; return; }
  if(text && write(fd, text, strlen(text)) != (ssize_t)strlen(text)) g_fail++;
  if(size && ftruncate(fd, size) != 0) { printf("FAIL ftruncate %s: %s\n", path, strerror(errno)); g_fail++; }   /* sparse: no room is taken */
  close(fd);
}

static int
exists(const char *p) {
  struct stat st;
  return lstat(p, &st) == 0;
}

/* One dump of `tid` to DEST; the state it ended in. */
static int
run(const char *tid, const char *fstype, int cancel_first, int console) {
  dj_args_t *a = calloc(1, sizeof(*a));
  snprintf(a->title_id, sizeof(a->title_id), "%s", tid);
  snprintf(a->name, sizeof(a->name), "Testspiel");
  snprintf(a->base, sizeof(a->base), "%s", DRIVE);
  snprintf(a->dest, sizeof(a->dest), "%s", DEST);
  snprintf(a->origin, sizeof(a->origin), "disc-tab");
  a->console = console;
  a->cfg = g_cfg;
  a->cfg.folder_titles = 0;
  a->cfg.dump_dlc = 0;
  a->cfg.verify = 0;
  g_test_fstype = fstype;
  memset(&g_job, 0, sizeof(g_job));
  g_cancel = cancel_first;
  (void)dump_run(a);
  g_cancel = 0;
  return g_job.state;
}

int
main(void) {
  mkdir_p(DRIVE);
  mkdir_p(DD_ROOT "/data");
  put(DD_ROOT "/sandbox/PPSA00001-app0/eboot.bin", "klein", 0);
  put(DD_ROOT "/sandbox/PPSA00001-app0/sce_sys/param.json", "{}", 0);
  put(DD_ROOT "/sandbox/PPSA00002-app0/eboot.bin", "gross", 0);
  put(DD_ROOT "/sandbox/PPSA00002-app0/data/big.pak", NULL, (off_t)DJ_FAT32_MAX + 2);
  put(DD_ROOT "/sandbox/PPSA00002-app0/sce_sys/param.json", "{}", 0);

  /* refused: nothing of the folder for the dumps is on the drive afterwards, not even its first level */
  int st = run("PPSA00002", PS5TM_FS_UNSURE, 0, 0);
  CHECK(st == DJ_FAILED && !strcmp(g_job.error, PS5TM_FS_UNSURE_WORDS), "unsure: state %d, \"%s\"", st, g_job.error);
  CHECK(!exists(DRIVE "/Dumps"), "unsure: the folder for the dumps was made");

  st = run("PPSA00002", "msdosfs", 0, 0);
  CHECK(st == DJ_FAILED && strstr(g_job.error, "FAT32"), "FAT32: state %d, \"%s\"", st, g_job.error);
  CHECK(!exists(DRIVE "/Dumps"), "FAT32: the folder for the dumps was made");

  st = run("PPSA00009", "exfatfs", 0, 0);                    /* no such mount */
  CHECK(st == DJ_FAILED && strstr(g_job.error, "nicht mehr eingehängt"), "not mounted: state %d, \"%s\"", st, g_job.error);
  CHECK(!exists(DRIVE "/Dumps"), "not mounted: the folder for the dumps was made");

  st = run("PPSA00001", "exfatfs", 1, 0);                    /* cancelled while measuring */
  CHECK(st == DJ_CANCELLED, "cancelled: state %d, \"%s\"", st, g_job.error);
  CHECK(!exists(DRIVE "/Dumps"), "cancelled: the folder for the dumps was made");

  st = run("PPSA00002", "exfatfs", 0, 1);                    /* the console's own storage keeps 10 GB free: a 4-GB game on a drive of the test never fits... */
  if(st == DJ_FAILED && strstr(g_job.error, "Zu wenig Platz")) CHECK(!exists(DRIVE "/Dumps"), "no room: the folder for the dumps was made");
  else if(st == DJ_DONE) (void)remove_dump_folder(DEST, "PPSA00002-app0");   /* ...unless the test's drive has 14 GB free: then it is a dump like the one below */
  else CHECK(0, "no room: state %d, \"%s\"", st, g_job.error);
  char rm[PATH_MAX];
  snprintf(rm, sizeof(rm), "%s", DRIVE "/Dumps");
  (void)remove_tree(rm, strlen(rm), 0);

  g_present = 0;                                             /* the drive is gone: said at once, nothing made below its mount point */
  st = run("PPSA00001", "exfatfs", 0, 0);
  CHECK(st == DJ_FAILED && strstr(g_job.error, "Zielordner"), "drive gone: state %d, \"%s\"", st, g_job.error);
  CHECK(!exists(DRIVE "/Dumps"), "drive gone: the folder for the dumps was made");
  g_present = 1;

  /* a dump that goes through: the folder is there in time, with all its levels */
  st = run("PPSA00001", "exfatfs", 0, 0);
  CHECK(st == DJ_DONE, "dump: state %d, \"%s\"", st, g_job.error);
  CHECK(exists(DEST "/PPSA00001-app0/eboot.bin"), "dump: eboot.bin is missing");
  CHECK(exists(DEST "/PPSA00001-app0/sce_sys/param.json"), "dump: param.json is missing");
  char ist[16] = "";
  info_state(DEST, "PPSA00001-app0", ist, sizeof(ist));
  CHECK(!strcmp(ist, "done"), "dump: info state \"%s\"", ist);
  char *got = read_small(DEST "/PPSA00001-app0/eboot.bin", 64);
  CHECK(got && !strcmp(got, "klein"), "dump: eboot.bin reads \"%s\"", got ? got : "(nichts)");
  free(got);

  /* a refused dump takes nothing away that was there: the folder of the dumps and the finished dump stay */
  st = run("PPSA00002", "msdosfs", 0, 0);
  CHECK(st == DJ_FAILED, "FAT32 beside a dump: state %d", st);
  CHECK(exists(DEST "/PPSA00001-app0/eboot.bin") && !exists(DEST "/PPSA00002-app0"), "FAT32 beside a dump: the place changed");

  /* the finished dump is in the way without \"overwrite\": refused as before, and it stays */
  st = run("PPSA00001", "exfatfs", 0, 0);
  CHECK(st == DJ_FAILED && strstr(g_job.error, "fertiger Dump"), "in the way: state %d, \"%s\"", st, g_job.error);
  CHECK(exists(DEST "/PPSA00001-app0/eboot.bin"), "in the way: the finished dump is gone");

  /* the room on the drive (08.12.2026): each file in whole clusters, each folder at least one */
  {
    put(DD_ROOT "/tree/a/one", "x", 0);                                    /* 1 byte */
    put(DD_ROOT "/tree/a/two", NULL, 4097);                                /* a byte over 4 KiB */
    put(DD_ROOT "/tree/b/three", NULL, 131072);                            /* exactly 128 KiB */
    const tree_t t = measure(DD_ROOT "/tree", NULL);
    CHECK(t.files == 3 && t.dirs == 2 && t.bytes == 1 + 4097 + 131072, "room: measured %u files, %u folders, %llu bytes", t.files, t.dirs,
          (unsigned long long)t.bytes);
    CHECK(tree_room(&t, 4096) == 4096 + 8192 + 131072 + 2 * 4096, "room 4 KiB: %llu", (unsigned long long)tree_room(&t, 4096));
    CHECK(tree_room(&t, 131072) == 3 * 131072 + 2 * 131072, "room 128 KiB: %llu", (unsigned long long)tree_room(&t, 131072));
    CHECK(tree_room(&t, 512) == 4096 + 8192 + 131072 + 2 * 512, "room 512 B (files in 4 KiB): %llu", (unsigned long long)tree_room(&t, 512));
    CHECK(tree_room(&t, 3u << 20) == t.bytes + 3ull * (3u << 20) + 2ull * (3u << 20), "room 3 MiB (upper bound): %llu",
          (unsigned long long)tree_room(&t, 3u << 20));
    CHECK(tree_room(&t, 0) == t.bytes, "room unknown cluster: %llu", (unsigned long long)tree_room(&t, 0));
  }

  /* a dump laid aside comes back; a name from the drive that is no dump folder is never followed (review 19.12.2026) */
  {
#define AR DD_ROOT "/aside/in"
    put(DD_ROOT "/aside/neighbour.txt", "bleibt", 0);
    put(AR "/keep.txt", "bleibt", 0);
    /* the honest case: the old dump aside, the new try unfinished */
    put(AR "/" DJ_ASIDE_PREFIX "PPSA00003-app0/eboot.bin", "alt", 0);
    put(AR "/" DJ_ASIDE_PREFIX "PPSA00003-app0" DJ_INFO_SUFFIX, "{\"state\":\"done\"}", 0);
    put(AR "/PPSA00003-app0/eboot.bin", "halb", 0);
    put(AR "/PPSA00003-app0" DJ_INFO_SUFFIX, "{\"state\":\"failed\"}", 0);
    /* hostile: ".." and "." as the former name, each with an info file that calls it an unfinished try */
    mkdir_p(AR "/" DJ_ASIDE_PREFIX "..");
    put(AR "/.." DJ_INFO_SUFFIX, "{\"state\":\"failed\"}", 0);
    mkdir_p(AR "/" DJ_ASIDE_PREFIX ".");
    put(AR "/." DJ_INFO_SUFFIX, "{\"state\":\"failed\"}", 0);
    /* hostile: a name that is no title's */
    mkdir_p(AR "/" DJ_ASIDE_PREFIX "Fotos");
    put(AR "/Fotos/bild.jpg", "bleibt", 0);
    put(AR "/Fotos" DJ_INFO_SUFFIX, "{\"state\":\"failed\"}", 0);
    /* hostile: the former name is a link out of the folder */
    put(DD_ROOT "/aside/outside/wichtig.txt", "bleibt", 0);
    mkdir_p(AR "/" DJ_ASIDE_PREFIX "PPSA00004-app0");
    CHECK(symlink(DD_ROOT "/aside/outside", AR "/PPSA00004-app0") == 0, "aside: the link could not be made");
    put(AR "/PPSA00004-app0" DJ_INFO_SUFFIX, "{\"state\":\"failed\"}", 0);
    /* hostile: the dump aside is itself a link, its successor finished */
    put(DD_ROOT "/aside/outside2/wichtig.txt", "bleibt", 0);
    CHECK(symlink(DD_ROOT "/aside/outside2", AR "/" DJ_ASIDE_PREFIX "PPSA00005-app0") == 0, "aside: the second link could not be made");
    put(AR "/PPSA00005-app0/eboot.bin", "neu", 0);
    put(AR "/PPSA00005-app0" DJ_INFO_SUFFIX, "{\"state\":\"done\"}", 0);
    /* the power went while a dump laid aside was being removed (its successor was finished and has gone since): its rest is not brought back */
    put(AR "/" DJ_ASIDE_PREFIX "PPSA00006-app0/rest.bin", "rest", 0);
    put(AR "/" DJ_ASIDE_PREFIX "PPSA00006-app0" DJ_INFO_SUFFIX, "{\"state\":\"aborted\"}", 0);
    aside_recover(AR);
    CHECK(!exists(AR "/PPSA00006-app0") && !exists(AR "/" DJ_ASIDE_PREFIX "PPSA00006-app0") && !exists(AR "/" DJ_ASIDE_PREFIX "PPSA00006-app0" DJ_INFO_SUFFIX),
          "aside: the rest of a half removed dump came back as a dump");
    /* a removal that breaks off leaves an info file that no longer says "done" (review 30.12.2026); the other fields stay */
    if(geteuid() != 0) {
      put(AR "/PPSA00007-app0/zu/datei.bin", "bleibt", 0);
      put(AR "/PPSA00007-app0" DJ_INFO_SUFFIX, "{\"state\":\"done\",\"title\":\"Probe\"}", 0);
      CHECK(chmod(AR "/PPSA00007-app0/zu", 0555) == 0, "going: chmod failed");
      CHECK(remove_dump_folder(AR, "PPSA00007-app0") != 0, "going: the removal should have failed");
      char ws[16];
      info_state(AR, "PPSA00007-app0", ws, sizeof(ws));
      CHECK(!strcmp(ws, "aborted"), "going: the half removed dump still says \"%s\"", ws);
      char *ib = read_small(AR "/PPSA00007-app0" DJ_INFO_SUFFIX, 4096);
      CHECK(ib && strstr(ib, "Probe"), "going: the info file lost its other fields");
      free(ib);
      CHECK(chmod(AR "/PPSA00007-app0/zu", 0755) == 0 && remove_dump_folder(AR, "PPSA00007-app0") == 0 && !exists(AR "/PPSA00007-app0" DJ_INFO_SUFFIX),
            "going: the rest could not be removed afterwards");
    }
    /* an info file left alone under the hidden name (its folder was deleted by hand) does not become that of the next dump laid aside, which would
       then be deleted as a rest (second look 30.12.2026); the same for the checksum file, and on the way back */
    put(AR "/PPSA00008-app0/eboot.bin", "ganz", 0);
    put(AR "/PPSA00008-app0" DJ_INFO_SUFFIX, "{\"state\":\"done\"}", 0);
    put(AR "/" DJ_ASIDE_PREFIX "PPSA00008-app0" DJ_INFO_SUFFIX, "{\"state\":\"aborted\"}", 0);
    put(AR "/" DJ_ASIDE_PREFIX "PPSA00008-app0" PS5TM_SUMS_EXT, "fremd", 0);
    CHECK(rename_dump(AR, "PPSA00008-app0", DJ_ASIDE_PREFIX "PPSA00008-app0") == 0, "stale: the dump could not be laid aside");
    {
      char ws[16] = "";
      info_state(AR, DJ_ASIDE_PREFIX "PPSA00008-app0", ws, sizeof(ws));
      CHECK(!strcmp(ws, "done"), "stale: the dump laid aside says \"%s\"", ws);
    }
    CHECK(!exists(AR "/" DJ_ASIDE_PREFIX "PPSA00008-app0" PS5TM_SUMS_EXT), "stale: a checksum file that belongs to nothing stayed with the dump");
    aside_recover(AR);
    CHECK(exists(AR "/PPSA00008-app0/eboot.bin") && exists(AR "/PPSA00008-app0" DJ_INFO_SUFFIX), "stale: a whole dump was deleted as a rest");
    CHECK(rename_dump(AR, "PPSA00003-app0", "PPSA00008-app0") == EEXIST && exists(AR "/PPSA00003-app0/eboot.bin"), "stale: a dump was put over another");
    char *got = read_small(AR "/PPSA00003-app0/eboot.bin", 64);
    CHECK(got && !strcmp(got, "alt"), "aside: the old dump is not back (\"%s\")", got ? got : "(nichts)");
    free(got);
    CHECK(!exists(AR "/" DJ_ASIDE_PREFIX "PPSA00003-app0"), "aside: the folder aside is still there");
    CHECK(exists(AR "/keep.txt") && exists(DD_ROOT "/aside/neighbour.txt"), "aside: \"..\" or \".\" was followed, files beside the dumps are gone");
    CHECK(exists(AR "/Fotos/bild.jpg"), "aside: a folder that is no dump was removed");
    CHECK(exists(DD_ROOT "/aside/outside/wichtig.txt"), "aside: a link was followed out of the folder");
    CHECK(exists(DD_ROOT "/aside/outside2/wichtig.txt"), "aside: a link aside was followed out of the folder");
    CHECK(remove_dump_folder(AR, "..") == EINVAL && remove_dump_folder(AR, ".") == EINVAL && remove_dump_folder(AR, "a/b") == EINVAL &&
          remove_dump_folder(AR, "") == EINVAL, "aside: remove_dump_folder takes a name that is no single folder");
    CHECK(remove_dump_folder(AR, DJ_ASIDE_PREFIX "PPSA00005-app0") == ENOTDIR && exists(DD_ROOT "/aside/outside2/wichtig.txt"),
          "aside: remove_dump_folder went through a link");
#undef AR
  }

  /* The trophy file of a PS4 game (24.12.2026): the console's copy of the first set is added only when the game brought none. With several sets
     the files are trophy01.trp, trophy02.trp ...; a trophy00.trp beside them made packages the console refuses. */
  {
    static const struct { const char *name, *have[3]; int added; const char *game; } k[] = {
      { "none",     { NULL },                                                              1, NULL },
      { "one",      { "trophy/trophy00.trp" },                                             0, NULL },
      { "several",  { "trophy/trophy01.trp", "trophy/trophy02.trp", "trophy/trophy03.trp" }, 0, NULL },
      { "capitals", { "TROPHY/TROPHY00.TRP" },                                             0, NULL },
      { "others",   { "trophy/readme.txt", "trophy2/trophy01.trp", "trophy/trophy1.trp" }, 1, NULL },
      { "update",   { NULL },                                                              0, "several" },   /* the update in a folder of its own */
      { "update2",  { NULL },                                                              1, "bare" },      /* ... of a game that has none */
    };
    g_npwr = "NPWR01234_00";
    put(DJ_TROPHY_CONF "/NPWR01234_00/TROPHY.TRP", "von der Konsole", 0);
    char *buf = malloc(DJ_BUF);
    CHECK(buf != NULL, "trophy: no buffer");
    for(size_t i = 0; buf && i < sizeof(k) / sizeof(k[0]); i++) {
      static ps4_part_t pt;
      static dj_args_t a;
      static cp_ctx_t cx;
      memset(&pt, 0, sizeof(pt)); memset(&a, 0, sizeof(a)); memset(&cx, 0, sizeof(cx));
      snprintf(a.title_id, sizeof(a.title_id), "CUSA00001");
      pt.kind = "app";
      snprintf(pt.folder, sizeof(pt.folder), "%s", k[i].name);
      snprintf(pt.dpath, sizeof(pt.dpath), "%s/trophy/%s", DD_ROOT, k[i].name);
      char p[PATH_MAX], where[PATH_MAX] = "";
      snprintf(p, sizeof(p), "%s/sce_sys/npbind.dat", pt.dpath);
      put(p, "npbind", 0);
      for(int j = 0; j < 3 && k[i].have[j]; j++) { snprintf(p, sizeof(p), "%s/sce_sys/%s", pt.dpath, k[i].have[j]); put(p, "vom Spiel", 0); }
      int rc = 0;
      char game[PATH_MAX];
      snprintf(game, sizeof(game), "%s/trophy/%s", DD_ROOT, k[i].game ? k[i].game : "");
      ps4_extras(&a, &pt, 0, k[i].game ? game : NULL, buf, &cx, &rc, where, sizeof(where));
      CHECK(rc == 0, "trophy %s: %d at %s", k[i].name, rc, where);
      snprintf(p, sizeof(p), "%s/sce_sys/trophy/trophy00.trp", pt.dpath);
      char *got = exists(p) ? read_small(p, 64) : NULL;
      const int added = got && !strcmp(got, "von der Konsole");
      CHECK(added == k[i].added, "trophy %s: the console's file was %s", k[i].name, added ? "added" : "not added");
      free(got);
    }
    free(buf);
    g_npwr = NULL;
  }

  if(g_fail) { printf("%d of %d failed\n", g_fail, g_checks); return 1; }
  printf("dumpdest: %d checks passed\n", g_checks);
  return 0;
}
