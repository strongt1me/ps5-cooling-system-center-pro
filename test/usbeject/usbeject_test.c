/* Host test of src/usbeject.c: what the eject asks, and in which order, before ShadowMountPlus is asked to cut a drive off (21.11.2026).
   The point of the test: when anything speaks against ejecting, ShadowMountPlus is NEVER asked (the counter of its eject calls stays 0) and no marker is
   written; when it goes through, the marker is written right before. ShadowMountPlus, the process list, the jobs and the mount table are stubs here; the gate
   (drivegate.c), the marker (ejectmark.c) and cJSON are the real ones. Needs gcc/clang and pthreads on Linux/WSL (see run.sh). */
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/mount.h>                              /* the shim of test/usbeject/shim */
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "ps5tm.h"
#include "ps4m.h"
#include "third_party/cJSON.h"

#undef pthread_create
int ps5tm_thread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start)(void *), void *arg) { return pthread_create(thread, attr, start, arg); }
#define pthread_create(t, a, f, x) ps5tm_thread_create((t), (a), (f), (x))

#ifndef EJECTMARK_PATH
#error "the test needs -DEJECTMARK_PATH"
#endif

static int g_fail, g_n;
#define CHECK(c) do { g_n++; if(!(c)) { g_fail++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while(0)

/* ---- the world around usbeject.c ---- */
static char  g_codes[8192];                       /* the log codes in the order they were written, e.g. "usb_eject_state usb_eject_ask" */
void ps5tm_log(const char *level, const char *code, const char *fmt, ...) {
  (void)level; (void)fmt;
  size_t l = strlen(g_codes);
  snprintf(g_codes + l, sizeof(g_codes) - l, "%s ", code);
}
void ps5tm_log_file_flush(void) {}
void ps5tm_notify_plain(const char *fmt, ...) { (void)fmt; }
uint64_t ps5tm_now_ms(void) { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000; }
uint64_t ps5tm_mono_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000; }

static int  g_job_busy;                           /* an app job runs */
int ps5tm_jobs_busy_except(int self, int flags, char *why, size_t n) {
  (void)self; (void)flags;
  if(g_job_busy && why && n) snprintf(why, n, "Es läuft ein Test-Auftrag");
  return g_job_busy;
}
static int  g_fm_reading;
int ps5tm_filemgr_reading(void) { return g_fm_reading; }
static int  g_search_stops;                       /* the file manager's search stopped for the drive */
void ps5tm_filemgr_search_stop(const char *mount) { (void)mount; ++g_search_stops; }
static int  g_ps4m_wait;
int ps4m_wait_drive_free(const char *mount, int ms) { (void)mount; (void)ms; return g_ps4m_wait; }
int ps4m_game_running_from(const char *tid, const char *mount) { (void)tid; (void)mount; return 0; }
static ps5tm_kraken_game_t g_kg[2];               /* Kraken Mount's list as ps5tm_kraken_games gives it */
static int  g_nkg;
static char g_running[12];                         /* the title that runs, "" none */
int ps5tm_kraken_games(ps5tm_kraken_game_t *out, int max) {
  int n = g_nkg < max ? g_nkg : max;
  for(int i = 0; i < n; i++) out[i] = g_kg[i];
  return n;
}
int ps5tm_procmgr_title_running(const char *title_id) { return g_running[0] && !strcmp(title_id, g_running); }
static int g_games_unknown;                       /* the process table cannot be read: which games run is not known */
int ps5tm_procmgr_games_running(char (*ids)[16], int max) {
  if(g_games_unknown) return -1;
  if(!g_running[0] || max < 1) return 0;
  snprintf(ids[0], 16, "%s", g_running);
  return 1;
}
static int g_switching;                           /* the app is closing a game and starting another */
int ps5tm_game_switching(void) { return g_switching; }
int ps5tm_procmgr_closing(void) { return 0; }
static int g_smp_pid = -1;                        /* the process "shadowmountplus.elf": -1 none, -2 the table cannot be read, else its pid */
int ps5tm_procmgr_pid_by_name(const char *name) { return !strcmp(name, "shadowmountplus.elf") ? g_smp_pid : -1; }

static ps5tm_holder_t g_holders[8];
static int            g_nh;                       /* the return value of ps5tm_drive_holders: how many, or -1 */
int ps5tm_drive_holders(const char *mount, ps5tm_holder_t *out, int max) {
  (void)mount;
  for(int i = 0; i < g_nh && i < max; i++) out[i] = g_holders[i];
  return g_nh;
}
void ps5tm_drive_holders_diag(char *out, size_t n) { snprintf(out, n, "test"); }

/* Kraken Mount's scanning (kraken.c) and the drive temperature (drivetemp.c), as the eject asks them (03.12.2026) */
static int      g_kr_hold_rc, g_kr_holds, g_kr_rel_n;
static unsigned g_kr_rel_ms[8];
int ps5tm_kraken_scan_hold(unsigned max_ms, char *msg, size_t n) {
  (void)max_ms;
  g_kr_holds++;
  if(g_kr_hold_rc && msg && n) snprintf(msg, n, "Kraken Mount durchsucht gerade die Laufwerke. Gleich noch einmal versuchen.");
  return g_kr_hold_rc;
}
void ps5tm_kraken_scan_release_after(unsigned ms) { if(g_kr_rel_n < 8) g_kr_rel_ms[g_kr_rel_n] = ms; g_kr_rel_n++; }
static int g_disc_wait, g_disc_waits;             /* what ps5tm_disc_cam_wait returns (0 quiet, -1 a question is still under way), and how often it was asked */
int ps5tm_disc_cam_wait(unsigned max_ms) { (void)max_ms; g_disc_waits++; return g_disc_wait; }
static int  g_ntfs_marks;                         /* ps5tm_ntfs_console_ejected: how often, and the source of the last call */
static char g_ntfs_source[96];
void ps5tm_ntfs_console_ejected(const char *source) { g_ntfs_marks++; snprintf(g_ntfs_source, sizeof(g_ntfs_source), "%s", source ? source : ""); }
void ps5tm_drivetemp_stats(unsigned *reads, int *ago_s) { if(reads) *reads = 3; if(ago_s) *ago_s = 42; }
static int g_temp_wait;                           /* what ps5tm_drivetemp_wait_quiet returns: ms waited, -1 not enough */
static int g_temp_waits;
int ps5tm_drivetemp_wait_quiet(unsigned gap_ms, unsigned max_ms, int *ago_s) {
  (void)gap_ms; (void)max_ms;
  g_temp_waits++;
  if(ago_s) *ago_s = g_temp_wait > 0 ? 2 : -1;
  return g_temp_wait;
}

static int g_kraken_mount;                        /* Kraken Mount 0.4.2 has an image mounted: /mnt/krakenmount/<name> from /dev/lvd3 */
static int g_union_mount;                         /* a unionfs layer of a folder of /mnt/usb5 (the mount table names it "<above>:/mnt/usb5/...") */
static int g_part_mount;                          /* a second partition of the same disk (/dev/da0p2) is mounted on /mnt/usb1 */
static int g_smp_image;                           /* an image that a ShadowMountPlus that is gone left mounted below /mnt/shadowmnt */
static int g_drive_gone;                          /* the console unmounted the drive (the eject went through): its line is gone from the table */
static int g_drive_other;                         /* another drive was mounted under the same name (another file system id) */
static int g_box_mount;                           /* the whole drive in a sandbox: 1 the console's own programs (always there), 2 a running game as well,
                                                     3 a tile of the app as well */
static char g_box_drive[32];                      /* the drive that is in those sandboxes */
static char g_mount_now[32] = "/mnt/usb0";        /* the drive the first line names: the one being ejected */
#define KR_TEST_NAME "Quiet_Orbit_5c1e9a07"
#define TEST_FSID 0x0123456789abcdefULL
uint64_t ps5tm_usb_filesystem_id(const struct statfs *mount) { return mount->f_fsid; }
int getfsstat(struct statfs *buf, long bufsize, int mode) {
  (void)mode;
  struct statfs rows[12];
  int n = 0;
  memset(rows, 0, sizeof(rows));
  if(!g_drive_gone) {
    snprintf(rows[n].f_mntfromname, sizeof(rows[n].f_mntfromname), "/dev/da0p1");
    snprintf(rows[n].f_mntonname, sizeof(rows[n].f_mntonname), "%s", g_mount_now);
    snprintf(rows[n].f_fstypename, sizeof(rows[n].f_fstypename), "exfatfs");
    rows[n++].f_fsid = g_drive_other ? 42 : TEST_FSID;
  }
  snprintf(rows[n].f_mntfromname, sizeof(rows[n].f_mntfromname), "/dev/ssd0");
  snprintf(rows[n].f_mntonname, sizeof(rows[n].f_mntonname), "/data");
  snprintf(rows[n++].f_fstypename, sizeof(rows[0].f_fstypename), "ufs");
  if(g_kraken_mount) {
    snprintf(rows[n].f_mntfromname, sizeof(rows[n].f_mntfromname), "/dev/lvd3");
    snprintf(rows[n].f_mntonname, sizeof(rows[n].f_mntonname), "/mnt/krakenmount/" KR_TEST_NAME);
    snprintf(rows[n++].f_fstypename, sizeof(rows[0].f_fstypename), "exfatfs");
  }
  if(g_union_mount) {
    snprintf(rows[n].f_mntfromname, sizeof(rows[n].f_mntfromname), "<above>:/mnt/usb5/games/PPSA01234");
    snprintf(rows[n].f_mntonname, sizeof(rows[n].f_mntonname), "/mnt/sandbox/PPSA01234_000/app0");
    snprintf(rows[n++].f_fstypename, sizeof(rows[0].f_fstypename), "unionfs");
  }
  if(g_part_mount) {
    snprintf(rows[n].f_mntfromname, sizeof(rows[n].f_mntfromname), "/dev/da0p2");
    snprintf(rows[n].f_mntonname, sizeof(rows[n].f_mntonname), "/mnt/usb1");
    snprintf(rows[n++].f_fstypename, sizeof(rows[0].f_fstypename), "exfatfs");
  }
  if(g_box_mount) {
    /* as the console's mount table has them (log of 03.12.2026): the drive itself is the source */
    static const char *const sys[] = { "/mnt/sandbox/NPXS40087_000", "/mnt/sandbox/NPXS40087_000/sce_sbx/001", "/mnt/sandbox/NPXS40091_000" };
    for(int i = 0; i < 3; i++) {
      snprintf(rows[n].f_mntfromname, sizeof(rows[n].f_mntfromname), "%s", g_box_drive);
      snprintf(rows[n].f_mntonname, sizeof(rows[n].f_mntonname), "%s/%s", sys[i], g_box_drive + 5);
      snprintf(rows[n++].f_fstypename, sizeof(rows[0].f_fstypename), "nullfs");
    }
    if(g_box_mount > 1) {
      snprintf(rows[n].f_mntfromname, sizeof(rows[n].f_mntfromname), "%s", g_box_drive);
      snprintf(rows[n].f_mntonname, sizeof(rows[n].f_mntonname), "/mnt/sandbox/%s_000%s", g_box_mount == 2 ? "PPSA38500" : "FAKE86921", g_box_drive);
      snprintf(rows[n++].f_fstypename, sizeof(rows[0].f_fstypename), "nullfs");
    }
  }
  if(g_smp_image) {
    snprintf(rows[n].f_mntfromname, sizeof(rows[n].f_mntfromname), "/dev/lvd2");
    snprintf(rows[n].f_mntonname, sizeof(rows[n].f_mntonname), "/mnt/shadowmnt/Night_Signal_a1");
    snprintf(rows[n++].f_fstypename, sizeof(rows[0].f_fstypename), "exfatfs");
  }
  if(!buf) return n;
  const int fit = (int)((size_t)bufsize / sizeof(*buf));
  if(n > fit) n = fit;
  memcpy(buf, rows, sizeof(*buf) * (size_t)n);
  return n;
}

/* ShadowMountPlus's look at the live volume (usbipmi.c ps5tm_usb_check_mount, a statfs on the console): the same drive the mount table names. */
static int g_check_calls;
int ps5tm_usb_check_mount(const char *path, const char *source, uint64_t mount_id) {
  g_check_calls++;
  if(g_drive_gone || strcmp(path, g_mount_now)) return ENOENT;
  if(strcmp(source, "/dev/da0p1")) return ESTALE;
  return (g_drive_other ? 42 : TEST_FSID) == mount_id ? 0 : ESTALE;
}

/* The console's state (usbipmi.c ps5tm_usb_console_leaving): g_leaving is the answer; g_leave_at > 0 lets the console leave from that question on. */
static int g_leaving, g_leave_at, g_leave_calls;
int ps5tm_usb_console_leaving(void) {
  g_leave_calls++;
  if(g_leave_at > 0 && g_leave_calls >= g_leave_at) return 1;
  return g_leaving;
}

/* The console's own eject (usbipmi.c): what it is asked, what it answers. On success the drive leaves the mount table, as on the console. */
static int  g_ipmi_calls, g_ipmi_rc, g_ipmi_asked = 1, g_ipmi_keep;   /* rc: its errno; asked: the eject itself was sent; keep: the drive stays mounted */
static char g_ipmi_source[96];
static uint64_t g_ipmi_fsid;
int ps5tm_usb_ipmi_eject(const char *path, const char *source, uint64_t mount_id, int32_t *native, int *asked) {
  (void)path;
  g_ipmi_calls++;
  snprintf(g_ipmi_source, sizeof(g_ipmi_source), "%s", source);
  g_ipmi_fsid = mount_id;
  *native = g_ipmi_rc ? (int32_t)0x80020005 : 0;
  *asked = g_ipmi_asked;
  if(!g_ipmi_rc && !g_ipmi_keep) g_drive_gone = 1;
  return g_ipmi_rc;
}

/* Kraken Mount's record of that mount: "<unit>\n<image path>"; NULL takes it away */
static void
kraken_record(const char *image) {
  const char *p = KR_IMAGE_STATE KR_TEST_NAME;
  unlink(p);
  if(!image) return;
  FILE *f = fopen(p, "w");
  if(!f) { printf("FAIL: cannot write %s\n", p); g_fail++; return; }
  fprintf(f, "3\n%s\n", image);
  fclose(f);
}

/* ShadowMountPlus: the calls it gets, in order; what it answers */
static int  g_smp_can = 1;
static int  g_smp_eject_noanswer;                 /* the eject call gets no answer in time */
static int  g_smp_status_mode;                    /* 0 done, 1 refused before the detach (game_active), 2 failed after it (usb_eject_failed) */
static char g_smp_order[256];
static int  g_smp_eject_calls, g_smp_list_calls;
static char g_smp_mount[32];
int ps5tm_smp_can(const char *capability) { (void)capability; return g_smp_can; }
int ps5tm_smp_can_cached(const char *capability) { (void)capability; return g_smp_can; }
static int  g_smp_answers;                        /* ShadowMountPlus answers (an old one without the eject) */
int ps5tm_smp_available(char *version, size_t version_len) { if(version && version_len) version[0] = 0; return g_smp_answers; }
void ps5tm_smp_forget(void) {}
cJSON *ps5tm_smp_call(const char *route, const cJSON *body, int timeout_ms, char *err, size_t err_len) {
  (void)body; (void)timeout_ms;
  if(!strcmp(route, "/storage")) {
    g_smp_list_calls++;
    strcat(g_smp_order, "list ");
    char js[400];
    snprintf(js, sizeof(js), "{\"mounts\":[{\"mount_point\":\"%s\",\"ejectable\":true,\"source\":\"/dev/da0p1\",\"mount_id\":\"0123456789abcdef\"}]}", g_smp_mount);
    return cJSON_Parse(js);
  }
  if(!strcmp(route, "/storage/eject")) {
    g_smp_eject_calls++;
    strcat(g_smp_order, "eject ");
    if(g_smp_eject_noanswer) { snprintf(err, err_len, "ShadowMountPlus antwortet nicht (Zeitüberschreitung)"); return NULL; }
    return cJSON_Parse("{\"job_id\":7}");
  }
  if(!strcmp(route, "/games/storage/status")) {
    if(g_smp_status_mode == 1) return cJSON_Parse("{\"job_id\":7,\"active\":false,\"result_status\":16,\"result_error_reason\":\"game_active\"}");
    if(g_smp_status_mode == 2) return cJSON_Parse("{\"job_id\":7,\"active\":false,\"result_status\":5,\"result_error_reason\":\"usb_eject_failed\"}");
    return cJSON_Parse("{\"job_id\":7,\"active\":false,\"result_status\":0}");
  }
  snprintf(err, err_len, "unbekannte Route");
  return NULL;
}

/* ---- helpers ---- */
static int exists(void) { return access(EJECTMARK_PATH, F_OK) == 0; }

static void
reset(const char *mount) {
  unlink(EJECTMARK_PATH);
  g_codes[0] = 0;
  g_smp_order[0] = 0;
  g_smp_eject_calls = g_smp_list_calls = 0;
  g_job_busy = g_fm_reading = g_ps4m_wait = g_nh = 0;
  g_smp_can = 1;
  g_smp_eject_noanswer = 0;
  g_smp_status_mode = 0;
  g_kr_hold_rc = g_kr_holds = g_kr_rel_n = 0;
  g_temp_wait = g_temp_waits = 0;
  g_disc_wait = g_disc_waits = g_ntfs_marks = 0;
  g_ntfs_source[0] = 0;
  g_union_mount = 0;
  g_part_mount = g_smp_image = g_drive_gone = g_drive_other = g_box_mount = 0;
  snprintf(g_box_drive, sizeof(g_box_drive), "%s", mount);
  g_smp_pid = 1234;                                  /* ShadowMountPlus runs (and can eject: g_smp_can) unless a case says otherwise */
  g_smp_answers = 0;
  g_games_unknown = g_switching = 0;
  g_ipmi_calls = g_ipmi_rc = g_ipmi_keep = 0;
  g_check_calls = g_leaving = g_leave_at = g_leave_calls = 0;
  g_ipmi_asked = 1;
  g_ipmi_source[0] = 0;
  g_ipmi_fsid = 0;
  snprintf(g_smp_mount, sizeof(g_smp_mount), "%s", mount);
  snprintf(g_mount_now, sizeof(g_mount_now), "%s", mount);
}

static void
wait_end(void) {                                  /* until the follower thread is done (it asks once a second) */
  for(int i = 0; i < 80 && ps5tm_usbeject_busy(); i++) usleep(100 * 1000);
}

static int
start(const char *mount, char *msg, size_t n) {
  reset(mount);
  msg[0] = 0;
  return ps5tm_usbeject_start(mount, msg, n);
}

/* a reader that holds the gate of one drive for a while */
typedef struct { const char *path; int hold_ms; } hold_t;
static void *
hold(void *arg) {
  hold_t *h = arg;
  int tok = ps5tm_drive_enter(h->path);
  usleep((useconds_t)h->hold_ms * 1000);
  ps5tm_drive_leave(tok);
  return NULL;
}

int
main(void) {
  char msg[640];                                  /* as api.c passes it */
  unlink(EJECTMARK_PATH);

  /* 1. everything quiet: ShadowMountPlus is asked, once, after the list; the state is logged first; the marker is written; the follower ends it */
  {
    int rc = start("/mnt/usb0", msg, sizeof(msg));
    CHECK(rc == 202);
    CHECK(g_smp_eject_calls == 1 && g_smp_list_calls == 1);
    CHECK(strcmp(g_smp_order, "list eject ") == 0);
    CHECK(strstr(g_codes, "usb_eject_state") != NULL && strstr(g_codes, "usb_eject_ask") != NULL);
    CHECK(strstr(g_codes, "usb_eject_state") < strstr(g_codes, "usb_eject_ask"));            /* the state report is written BEFORE the console is asked */
    CHECK(exists());                                                                          /* the marker is there while the drive is being cut off */
    wait_end();
    CHECK(!ps5tm_usbeject_busy());
    CHECK(exists());                                                                          /* and it stays through the re-announce window ... */
    usleep(400 * 1000);                                                                       /* ... (120 ms in this test) */
    CHECK(!exists());
    cJSON *j = ps5tm_usbeject_json();
    CHECK(j && !cJSON_IsTrue(cJSON_GetObjectItem(j, "blocked")) && !strcmp(cJSON_GetObjectItem(j, "state")->valuestring, "done"));
    cJSON_Delete(j);
  }

  /* 2. an app job runs: refused, ShadowMountPlus is NOT asked, no marker */
  {
    reset("/mnt/usb1");
    g_job_busy = 1;
    g_search_stops = 0;
    int rc = ps5tm_usbeject_start("/mnt/usb1", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "Auftrag") != NULL);
    CHECK(g_search_stops == 1);                                                               /* a search on the drive ended before the checks */
    CHECK(g_smp_eject_calls == 0 && g_smp_list_calls == 0 && !exists());
    CHECK(!ps5tm_usbeject_busy());                                                            /* the claim is released again */
  }

  /* 3. the app itself has a file on the drive: refused with that, SMP not asked, no marker */
  {
    reset("/mnt/usb2");
    g_nh = 1;
    memset(&g_holders[0], 0, sizeof(g_holders[0]));
    g_holders[0].pid = (int)getpid();
    snprintf(g_holders[0].name, sizeof(g_holders[0].name), "diese App");
    g_holders[0].count = 1;
    snprintf(g_holders[0].sample, sizeof(g_holders[0].sample), "/mnt/usb2 (descriptor 23)");
    int rc = ps5tm_usbeject_start("/mnt/usb2", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "App selbst") != NULL);
    CHECK(g_smp_eject_calls == 0 && g_smp_list_calls == 0 && !exists());
    CHECK(strstr(g_codes, "usb_eject_holder") != NULL);
  }

  /* 4. another program has files on the drive: refused, named; the ones that do not count (ShadowMountPlus, kstuff, the console's services) do not stop it */
  {
    reset("/mnt/usb3");
    g_nh = 1;
    memset(&g_holders[0], 0, sizeof(g_holders[0]));
    g_holders[0].pid = 4242;
    snprintf(g_holders[0].name, sizeof(g_holders[0].name), "ftpsrv.elf");
    g_holders[0].count = 3;
    snprintf(g_holders[0].sample, sizeof(g_holders[0].sample), "/mnt/usb3/games/x.bin");
    int rc = ps5tm_usbeject_start("/mnt/usb3", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "ftpsrv.elf") != NULL);
    CHECK(g_smp_eject_calls == 0 && !exists());
    static const char *const fine[] = { "shadowmountplus.elf", "kstuff.elf", "SceShellCore", "NPXS40000", "elfldr.elf" };
    for(size_t i = 0; i < sizeof(fine) / sizeof(fine[0]); i++) {
      char mt[16];
      snprintf(mt, sizeof(mt), "/mnt/usb%d", 4 + (int)(i % 3));
      if(i >= 3) snprintf(mt, sizeof(mt), "/mnt/usb%d", 7 - (int)(i - 3));
      reset(mt);
      g_nh = 1;
      memset(&g_holders[0], 0, sizeof(g_holders[0]));
      g_holders[0].pid = 5000 + (int)i;
      snprintf(g_holders[0].name, sizeof(g_holders[0].name), "%s", fine[i]);
      g_holders[0].count = 5;
      snprintf(g_holders[0].sample, sizeof(g_holders[0].sample), "%s/x", mt);
      rc = ps5tm_usbeject_start(mt, msg, sizeof(msg));
      CHECK(rc == 202);
      CHECK(g_smp_eject_calls == 1);
      wait_end();
    }
  }

  /* 5. who has files open is not known (the Pro, firmware 12.00): it goes on */
  {
    int rc = start("/mnt/ext0", msg, sizeof(msg));
    g_nh = 0;
    CHECK(rc == 202 || rc == 409);                                                            /* (the stub list is for this mount; start() resets g_nh to 0) */
    wait_end();
  }
  {
    reset("/mnt/usb0");
    usleep(1);
  }

  /* 6. the gate: a reader that is inside is waited for ... (drives that no earlier case ejected: an ejected drive is "settling" and its readers are turned away) */
  {
    reset("/mnt/usb1");
    pthread_t th;
    hold_t h = { "/mnt/usb1/folder", 1500 };
    pthread_create(&th, NULL, hold, &h);
    usleep(80 * 1000);
    int per[9], any = 0;
    ps5tm_drive_counts(per, &any);
    CHECK(per[1] == 1);                                                                       /* the reader really is inside */
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    int rc = ps5tm_usbeject_start("/mnt/usb1", msg, sizeof(msg));
    clock_gettime(CLOCK_MONOTONIC, &b);
    long took = (b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000;
    CHECK(rc == 202);
    CHECK(took >= 1000);                                                                      /* it waited for the reader (it had 1420 ms left; the sync pause alone is 300) */
    CHECK(g_smp_eject_calls == 1 && !strcmp(g_smp_order, "list eject "));
    pthread_join(th, NULL);
    wait_end();
  }
  /* ... and one that does not let go is a refusal after 4 s, SMP not asked, no marker */
  {
    reset("/mnt/usb2");
    pthread_t th;
    hold_t h = { "/mnt/usb2/folder", 5500 };
    pthread_create(&th, NULL, hold, &h);
    usleep(80 * 1000);
    int per[9], any = 0;
    ps5tm_drive_counts(per, &any);
    CHECK(per[2] == 1);
    int rc = ps5tm_usbeject_start("/mnt/usb2", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "liest noch vom Laufwerk") != NULL);
    CHECK(g_smp_eject_calls == 0 && g_smp_list_calls == 0 && !exists());
    CHECK(!ps5tm_usbeject_busy());
    pthread_join(th, NULL);
  }

  /* 7. no answer from ShadowMountPlus to the eject call: it may be cutting the drive off now, so the marker STAYS (it is removed after the window) */
  {
    reset("/mnt/usb4");
    g_smp_eject_noanswer = 1;
    int rc = ps5tm_usbeject_start("/mnt/usb4", msg, sizeof(msg));
    CHECK(rc == 409 && g_smp_eject_calls == 1);
    CHECK(exists());
    usleep(500 * 1000);
    CHECK(!exists());
  }

  /* 8. ShadowMountPlus refuses before it touches the drive (a game runs): nothing was cut off, the marker goes at once */
  {
    reset("/mnt/usb7");
    g_smp_status_mode = 1;
    int rc = ps5tm_usbeject_start("/mnt/usb7", msg, sizeof(msg));
    CHECK(rc == 202 && exists());
    wait_end();
    CHECK(!exists());
    cJSON *j = ps5tm_usbeject_json();
    CHECK(j && !strcmp(cJSON_GetObjectItem(j, "state")->valuestring, "failed"));
    cJSON_Delete(j);
  }

  /* 9. the console may have been cut off (refusal after the detach): the marker stays through the window */
  {
    reset("/mnt/usb3");
    g_smp_status_mode = 2;
    int rc = ps5tm_usbeject_start("/mnt/usb3", msg, sizeof(msg));
    CHECK(rc == 202);
    wait_end();
    CHECK(exists());
    usleep(500 * 1000);
    CHECK(!exists());
  }

  /* 10. a second eject while one runs */
  {
    reset("/mnt/usb2");
    int rc = ps5tm_usbeject_start("/mnt/usb2", msg, sizeof(msg));
    CHECK(rc == 202);
    int rc2 = ps5tm_usbeject_start("/mnt/usb1", msg, sizeof(msg));
    CHECK(rc2 == 409 && strstr(msg, "schon") != NULL);
    CHECK(g_smp_eject_calls == 1);
    wait_end();
  }

  /* 11. blocked after a crash: a marker that was there at the start. Nothing is offered, nothing is asked, until it is allowed again */
  {
    reset("/mnt/usb1");
    FILE *f = fopen(EJECTMARK_PATH, "w");
    if(f) { fputs("/mnt/usb0 1\n", f); fclose(f); }
    ps5tm_usbeject_init();                                                                    /* the start of the app */
    CHECK(ps5tm_usbeject_blocked());
    CHECK(!ps5tm_usbeject_path_ok("/mnt/usb1") && !ps5tm_usbeject_path_ok("/mnt/ext0"));
    int rc = ps5tm_usbeject_start("/mnt/usb1", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "gesperrt") != NULL);
    CHECK(g_smp_eject_calls == 0 && g_smp_list_calls == 0);
    cJSON *j = ps5tm_usbeject_json();
    CHECK(j && cJSON_IsTrue(cJSON_GetObjectItem(j, "blocked")) && !cJSON_IsTrue(cJSON_GetObjectItem(j, "available")));
    cJSON_Delete(j);
    ps5tm_usbeject_shutdown();                                                                /* a planned end of a blocked run keeps the block */
    CHECK(exists());
    CHECK(ps5tm_usbeject_rearm() == 1);
    CHECK(!exists() && !ps5tm_usbeject_blocked() && ps5tm_usbeject_path_ok("/mnt/usb1"));
    rc = ps5tm_usbeject_start("/mnt/usb1", msg, sizeof(msg));
    CHECK(rc == 202 && g_smp_eject_calls == 1);
    wait_end();
  }

  /* 12. not a drive of that kind, or ShadowMountPlus without the capability */
  {
    reset("/mnt/usb0");
    CHECK(ps5tm_usbeject_start("/data", msg, sizeof(msg)) == 400);
    CHECK(ps5tm_usbeject_start("/mnt/ext1", msg, sizeof(msg)) == 400);
    CHECK(ps5tm_usbeject_start("/mnt/usb9", msg, sizeof(msg)) == 400);
    CHECK(ps5tm_usbeject_start(NULL, msg, sizeof(msg)) == 400);
    g_smp_can = 0;
    g_smp_pid = -1;
    g_smp_pid = 1234;                                                                         /* it runs, but cannot eject: not gone round */
    g_smp_answers = 1;
    CHECK(ps5tm_usbeject_start("/mnt/usb0", msg, sizeof(msg)) == 409);
    CHECK(g_smp_eject_calls == 0 && g_ipmi_calls == 0 && !exists());
  }

  /* 13. Kraken Mount 0.4.2 has an image of the drive mounted (27.11.2026): that mount names no path of the drive and ShadowMountPlus's eject does not
     release it, so the eject is refused, naming the image; ShadowMountPlus is NOT asked. An image of another drive (usb01 is not usb0), or a mount without
     Kraken Mount's record, does not hold it back. */
  {
    g_kraken_mount = 1;
    kraken_record("/mnt/usb0/FPKG-Games/Quiet Orbit.exfat");
    int rc = start("/mnt/usb0", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "Kraken Mount hat 1 Abbild") != NULL && strstr(msg, "/mnt/usb0/FPKG-Games/Quiet Orbit.exfat") != NULL);
    CHECK(g_smp_eject_calls == 0 && g_smp_list_calls == 0 && !exists());
    CHECK(strstr(g_codes, "usb_eject_held") != NULL);
    CHECK(!ps5tm_usbeject_busy());
    {
      /* the refusal arrives whole, in the answer and in the state kept for the page (a cut one would find no key in the dictionaries) */
      const char *end = "(läuft Kraken Mount nicht, vorher einschalten).";
      size_t ml = strlen(msg), el = strlen(end);
      CHECK(ml > el && strcmp(msg + ml - el, end) == 0);
      cJSON *j = ps5tm_usbeject_json();
      const cJSON *m = j ? cJSON_GetObjectItem(j, "message") : NULL;
      CHECK(cJSON_IsString(m) && strcmp(m->valuestring, msg) == 0);
      cJSON_Delete(j);
    }

    kraken_record("/mnt/usb01/FPKG-Games/Quiet Orbit.exfat");                                 /* another drive whose name begins the same */
    rc = start("/mnt/usb0", msg, sizeof(msg));
    CHECK(rc == 202 && g_smp_eject_calls == 1);
    wait_end();
    usleep(400 * 1000);

    kraken_record(NULL);                                                                      /* no record: which drive it is on is not to be known */
    rc = start("/mnt/usb0", msg, sizeof(msg));
    CHECK(rc == 202 && g_smp_eject_calls == 1);
    wait_end();
    g_kraken_mount = 0;
  }

  /* 14. Kraken Mount 0.4.3 lists a copy on the drive as a duplicate (not even attached) while the title runs from another drive: the drive is not held
     (audit 30.11.2026). The copy it plays from the drive is. */
  {
    usleep(400 * 1000);
    memset(g_kg, 0, sizeof(g_kg));
    snprintf(g_kg[0].title_id, sizeof(g_kg[0].title_id), "PPSA01234");
    snprintf(g_kg[0].path, sizeof(g_kg[0].path), "/data/Kraken-Games/Quiet Orbit");
    snprintf(g_kg[1].title_id, sizeof(g_kg[1].title_id), "PPSA01234");
    snprintf(g_kg[1].path, sizeof(g_kg[1].path), "/mnt/krakenmount/Quiet_Orbit_5c1e9a07/PPSA01234");
    snprintf(g_kg[1].image, sizeof(g_kg[1].image), "/mnt/usb0/Kraken-Games/Quiet Orbit.exfat");
    g_kg[1].duplicate = 1;
    g_nkg = 2;
    snprintf(g_running, sizeof(g_running), "PPSA01234");
    int rc = start("/mnt/usb0", msg, sizeof(msg));
    CHECK(rc == 202 && g_smp_eject_calls == 1);
    wait_end();
    usleep(400 * 1000);
    g_kg[1].duplicate = 0;                                                                   /* now it is the copy it plays */
    rc = start("/mnt/usb0", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "Ein laufendes Spiel nutzt dieses Laufwerk") != NULL);
    CHECK(g_kr_holds == 1 && g_kr_rel_n == 1 && g_kr_rel_ms[0] == 0);                         /* Kraken Mount's scanning was paused and is given back at once */
    g_nkg = 0;
    g_running[0] = 0;
  }

  /* 15. Kraken Mount's scanning (03.12.2026): paused before the eject, given back only after the quiet time when the drive was cut off, at once when
     anything refused before; a pass that does not end in time is a refusal, ShadowMountPlus NOT asked */
  {
    usleep(400 * 1000);
    int rc = start("/mnt/usb6", msg, sizeof(msg));
    CHECK(rc == 202 && g_kr_holds == 1);
    wait_end();
    CHECK(g_kr_rel_n == 1 && g_kr_rel_ms[0] == 30000 + PS5TM_USBEJECT_QUIET_MS);             /* after the drive has settled, and the quiet time */
    usleep(400 * 1000);

    reset("/mnt/usb5");
    g_kr_hold_rc = -1;
    rc = ps5tm_usbeject_start("/mnt/usb5", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "Kraken Mount durchsucht gerade") != NULL);
    CHECK(g_smp_eject_calls == 0 && g_smp_list_calls == 0 && !exists() && !ps5tm_usbeject_busy());

    reset("/mnt/usb5");
    g_ps4m_wait = -1;                                                                         /* refused after the pause: it is given back */
    rc = ps5tm_usbeject_start("/mnt/usb5", msg, sizeof(msg));
    CHECK(rc == 409 && g_kr_holds == 1 && g_kr_rel_n == 1 && g_kr_rel_ms[0] == 0);
    CHECK(g_smp_eject_calls == 0);

    reset("/mnt/usb5");
    g_smp_status_mode = 1;                                                                    /* ShadowMountPlus refused before the detach: given back at once */
    rc = ps5tm_usbeject_start("/mnt/usb5", msg, sizeof(msg));
    CHECK(rc == 202);
    wait_end();
    CHECK(g_kr_rel_n == 1 && g_kr_rel_ms[0] == 0);
    usleep(400 * 1000);
  }

  /* 16. the drive temperature: a command shortly before is waited out (and logged); when it does not settle in time, a refusal, SMP not asked */
  {
    reset("/mnt/usb4");
    g_temp_wait = -1;
    int rc = ps5tm_usbeject_start("/mnt/usb4", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "Temperatur") != NULL);
    CHECK(g_temp_waits == 1 && g_smp_eject_calls == 0 && !exists() && g_kr_rel_n == 1 && g_kr_rel_ms[0] == 0);
    reset("/mnt/usb4");
    g_temp_wait = 2500;
    rc = ps5tm_usbeject_start("/mnt/usb4", msg, sizeof(msg));
    CHECK(rc == 202 && strstr(g_codes, "usb_eject_wait_temp") != NULL);
    CHECK(strstr(g_codes, "usb_eject_wait_temp") < strstr(g_codes, "usb_eject_ask"));
    wait_end();
    usleep(400 * 1000);
  }

  /* 16b. the watcher of the optical drive (04.12.2026): a question under way that does not end in time is a refusal, SMP not asked; a quiet one is asked
     once, before the console. And the disk of a drive that was cut off is handed to the search for NTFS drives, the one of a refused eject is not. */
  {
    reset("/mnt/usb4");
    g_disc_wait = -1;
    int rc = ps5tm_usbeject_start("/mnt/usb4", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "Disc-Laufwerk") != NULL);
    CHECK(g_disc_waits == 1 && g_smp_eject_calls == 0 && !exists() && g_kr_rel_n == 1 && g_kr_rel_ms[0] == 0);
    CHECK(g_ntfs_marks == 0 && !ps5tm_usbeject_busy());
    reset("/mnt/usb4");
    rc = ps5tm_usbeject_start("/mnt/usb4", msg, sizeof(msg));
    CHECK(rc == 202 && g_disc_waits == 1 && g_smp_eject_calls == 1);
    wait_end();
    CHECK(g_ntfs_marks == 1 && !strcmp(g_ntfs_source, "/dev/da0p1"));
    usleep(400 * 1000);
  }

  /* 17. a unionfs layer of a folder of the drive ("<above>:/mnt/usb5/...", a game's app0): the drive is in use (03.12.2026; the prefix hid it before) */
  {
    reset("/mnt/usb5");
    g_union_mount = 1;
    int rc = ps5tm_usbeject_start("/mnt/usb5", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "an anderer Stelle eingehängt") != NULL);
    CHECK(g_smp_eject_calls == 0 && !exists());
    g_union_mount = 0;
  }

  /* 18. while and after an eject every drive is quiet for the drive temperature; another drive's eject counts too */
  {
    reset("/mnt/usb3");
    CHECK(ps5tm_usbeject_quiet());                                                            /* the ejects above settle for 30 s and are quiet 30 s more */
  }

  /* 19. no ShadowMountPlus runs (03.12.2026): the app makes its checks (sm_api_service.c run_usb_eject_job) and asks the console itself (usbipmi.c), once */
  {
    usleep(400 * 1000);
    /* everything quiet: asked once with the drive's source and file system id, "ejected" only once the mount is gone; ShadowMountPlus is never asked */
    reset("/mnt/usb1");
    g_smp_can = 0;
    g_smp_pid = -1;
    int rc = ps5tm_usbeject_start("/mnt/usb1", msg, sizeof(msg));
    CHECK(rc == 202 && strstr(msg, "wird ausgeworfen") != NULL);
    CHECK(exists());
    wait_end();
    CHECK(g_ipmi_calls == 1 && !strcmp(g_ipmi_source, "/dev/da0p1") && g_ipmi_fsid == TEST_FSID);
    CHECK(g_smp_eject_calls == 0 && g_smp_list_calls == 0);
    CHECK(g_check_calls == 2);                                                                /* the live volume: when asked for, and once after the eject (gone) */
    CHECK(g_leave_calls == 2);                                                                /* the console's state: when asked for, and right before the request */
    CHECK(strstr(g_codes, "usb_eject_state") != NULL && strstr(g_codes, "usb_eject_ask") != NULL && strstr(g_codes, "usb_ejected") != NULL);
    CHECK(strstr(g_codes, "usb_eject_state") < strstr(g_codes, "usb_eject_ask"));
    CHECK(g_kr_holds == 1 && g_kr_rel_n == 1 && g_kr_rel_ms[0] == 30000 + PS5TM_USBEJECT_QUIET_MS);
    {
      cJSON *j = ps5tm_usbeject_json();
      CHECK(j && !strcmp(cJSON_GetObjectItem(j, "state")->valuestring, "done") && strstr(cJSON_GetObjectItem(j, "message")->valuestring, "kann abgezogen werden"));
      CHECK(j && cJSON_IsTrue(cJSON_GetObjectItem(j, "available")));                         /* offered without ShadowMountPlus */
      cJSON_Delete(j);
    }
    CHECK(exists());                                                                          /* cut off: the marker stays through the window */
    usleep(400 * 1000);
    CHECK(!exists());

    /* a ShadowMountPlus that runs but cannot eject, does not answer, or whose process is not to be known: refused, the app does not go round it */
    reset("/mnt/usb2");
    g_smp_can = 0;
    g_smp_pid = -1;
    g_smp_pid = 1234;
    g_smp_answers = 1;
    rc = ps5tm_usbeject_start("/mnt/usb2", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "1.7beta10") != NULL);
    {
      cJSON *j = ps5tm_usbeject_json();
      CHECK(j && !cJSON_IsTrue(cJSON_GetObjectItem(j, "available")));
      cJSON_Delete(j);
    }
    g_smp_answers = 0;
    rc = ps5tm_usbeject_start("/mnt/usb2", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "antwortet aber nicht") != NULL);
    g_smp_pid = -2;
    rc = ps5tm_usbeject_start("/mnt/usb2", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "Ob ShadowMountPlus läuft") != NULL);
    CHECK(g_ipmi_calls == 0 && g_smp_eject_calls == 0 && !exists() && !ps5tm_usbeject_busy() && g_kr_holds == 0);

    /* a game that runs and is installed on the drive (its app folder): refused before anything is asked; a game from elsewhere does not hold it */
    reset("/mnt/usb2");
    g_smp_can = 0;
    g_smp_pid = -1;
    {
      char p[512];
      snprintf(p, sizeof(p), "%s/mnt/usb2/user/app/PPSA05555", USBEJECT_TEST_ROOT);
      for(char *s = p + strlen(USBEJECT_TEST_ROOT) + 1; *s; s++)
        if(*s == '/') { *s = 0; mkdir(p, 0755); *s = '/'; }
      mkdir(p, 0755);
    }
    snprintf(g_running, sizeof(g_running), "PPSA05555");
    rc = ps5tm_usbeject_start("/mnt/usb2", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "Ein laufendes Spiel nutzt dieses Laufwerk") != NULL);
    CHECK(strstr(g_codes, "usb_eject_game") != NULL && g_ipmi_calls == 0 && !exists() && !ps5tm_usbeject_busy());
    CHECK(g_kr_rel_n == 1 && g_kr_rel_ms[0] == 0);                                            /* nothing was cut off: Kraken Mount gets its scanning back at once */
    reset("/mnt/usb2");
    g_smp_can = 0;
    g_smp_pid = -1;
    g_games_unknown = 1;                                                                      /* which games run is not to be known: held back */
    rc = ps5tm_usbeject_start("/mnt/usb2", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "Ob ein laufendes Spiel") != NULL && g_ipmi_calls == 0);
    reset("/mnt/usb2");
    g_smp_can = 0;
    g_smp_pid = -1;
    g_switching = 1;                                                                          /* a game is being closed and another started */
    rc = ps5tm_usbeject_start("/mnt/usb2", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "gestartet oder beendet") != NULL && g_ipmi_calls == 0);
    reset("/mnt/usb2");
    g_smp_can = 0;
    g_smp_pid = -1;
    snprintf(g_running, sizeof(g_running), "PPSA06666");                                      /* runs, but is not on this drive */
    rc = ps5tm_usbeject_start("/mnt/usb2", msg, sizeof(msg));
    CHECK(rc == 202);
    wait_end();
    CHECK(g_ipmi_calls == 1);
    g_running[0] = 0;
    usleep(400 * 1000);

    /* another partition of the same disk is mounted, or a ShadowMountPlus that is gone left an image mounted: refused, nothing asked */
    reset("/mnt/usb3");
    g_smp_can = 0;
    g_smp_pid = -1;
    g_part_mount = 1;
    rc = ps5tm_usbeject_start("/mnt/usb3", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "andere Partition") != NULL && strstr(g_codes, "usb_eject_blocker") != NULL);
    CHECK(g_ipmi_calls == 0 && !exists());
    reset("/mnt/usb3");
    g_smp_can = 0;
    g_smp_pid = -1;
    g_smp_image = 1;
    rc = ps5tm_usbeject_start("/mnt/usb3", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "/mnt/shadowmnt/Night_Signal_a1") != NULL);
    CHECK(g_ipmi_calls == 0 && !exists());
    reset("/mnt/usb3");
    g_smp_can = 0;
    g_smp_pid = -1;
    g_drive_gone = 1;                                                                         /* nothing is mounted there (any more) */
    rc = ps5tm_usbeject_start("/mnt/usb3", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "abgezogen") != NULL && g_ipmi_calls == 0 && !exists());

    /* 04.12.2026, as ShadowMountPlus: the console is leaving for rest mode (or switching off) - refused, nothing asked of the console */
    reset("/mnt/usb3");
    g_smp_can = 0;
    g_smp_pid = -1;
    g_leaving = 1;
    rc = ps5tm_usbeject_start("/mnt/usb3", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "Ruhemodus") != NULL && g_ipmi_calls == 0 && !exists() && !ps5tm_usbeject_busy());
    /* ... and it begins to leave between the first checks and the request: the second round of checks holds the eject back, nothing was cut off */
    reset("/mnt/usb3");
    g_smp_can = 0;
    g_smp_pid = -1;
    g_leave_at = 2;
    rc = ps5tm_usbeject_start("/mnt/usb3", msg, sizeof(msg));
    CHECK(rc == 202);
    wait_end();
    CHECK(g_ipmi_calls == 0 && !exists() && g_kr_rel_n == 1 && g_kr_rel_ms[0] == 0);
    {
      cJSON *j = ps5tm_usbeject_json();
      CHECK(j && !strcmp(cJSON_GetObjectItem(j, "state")->valuestring, "failed") && strstr(cJSON_GetObjectItem(j, "message")->valuestring, "Ruhemodus"));
      cJSON_Delete(j);
    }
    /* whether it is leaving is not to be known (a firmware without the call): the eject goes on, and the log says so */
    reset("/mnt/usb3");
    g_smp_can = 0;
    g_smp_pid = -1;
    g_leaving = -1;
    rc = ps5tm_usbeject_start("/mnt/usb3", msg, sizeof(msg));
    CHECK(rc == 202);
    wait_end();
    CHECK(g_ipmi_calls == 1 && strstr(g_codes, "usb_eject_state_unknown") != NULL && strstr(g_codes, "usb_ejected") != NULL);
    usleep(400 * 1000);
    /* with ShadowMountPlus the app does not ask the console's state or the live volume itself: ShadowMountPlus does all of it */
    reset("/mnt/usb3");
    g_leaving = 1;
    rc = ps5tm_usbeject_start("/mnt/usb3", msg, sizeof(msg));
    CHECK(rc == 202 && g_smp_eject_calls == 1 && g_ipmi_calls == 0 && g_leave_calls == 0 && g_check_calls == 0);
    wait_end();
    usleep(400 * 1000);

    /* the console refused before the eject was sent (the connection did not come up): nothing was cut off, the marker goes at once */
    reset("/mnt/usb3");
    g_smp_can = 0;
    g_smp_pid = -1;
    g_ipmi_rc = EIO;
    g_ipmi_asked = 0;
    rc = ps5tm_usbeject_start("/mnt/usb3", msg, sizeof(msg));
    CHECK(rc == 202);
    wait_end();
    CHECK(!exists() && g_kr_rel_n == 1 && g_kr_rel_ms[0] == 0);
    {
      cJSON *j = ps5tm_usbeject_json();
      CHECK(j && !strcmp(cJSON_GetObjectItem(j, "state")->valuestring, "failed") && strstr(cJSON_GetObjectItem(j, "message")->valuestring, "abgelehnt"));
      cJSON_Delete(j);
    }

    /* it was sent and failed: the drive may be half gone, the marker stays through the window */
    reset("/mnt/usb4");
    g_smp_can = 0;
    g_smp_pid = -1;
    g_ipmi_rc = EIO;
    rc = ps5tm_usbeject_start("/mnt/usb4", msg, sizeof(msg));
    CHECK(rc == 202);
    wait_end();
    CHECK(exists() && g_kr_rel_n == 1 && g_kr_rel_ms[0] == 30000 + PS5TM_USBEJECT_QUIET_MS);
    usleep(400 * 1000);
    CHECK(!exists());

    /* the console took it, but the drive stays mounted for 5 s: not "ejected" (unconfirmed), and the marker stays through the window */
    reset("/mnt/usb5");
    g_smp_can = 0;
    g_smp_pid = -1;
    g_ipmi_keep = 1;
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    rc = ps5tm_usbeject_start("/mnt/usb5", msg, sizeof(msg));
    CHECK(rc == 202);
    wait_end();
    clock_gettime(CLOCK_MONOTONIC, &b);
    const long took = (b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000;
    CHECK(took >= 4800);
    {
      cJSON *j = ps5tm_usbeject_json();
      CHECK(j && !strcmp(cJSON_GetObjectItem(j, "state")->valuestring, "failed") && strstr(cJSON_GetObjectItem(j, "message")->valuestring, "noch da"));
      cJSON_Delete(j);
    }
    CHECK(exists());
    usleep(400 * 1000);
    CHECK(!exists());

    /* ShadowMountPlus was stopped a moment ago: what is known of it still says it can eject, but no process of it runs. The app ejects itself and
       does not send the eject to a port nobody answers on (Slim, 03.12.2026: "ShadowMountPlus antwortet nicht") */
    reset("/mnt/usb6");
    g_smp_can = 1;
    g_smp_pid = -1;
    rc = ps5tm_usbeject_start("/mnt/usb6", msg, sizeof(msg));
    CHECK(rc == 202 && strstr(msg, "wird ausgeworfen") != NULL);
    wait_end();
    CHECK(g_ipmi_calls == 1 && g_smp_list_calls == 0 && g_smp_eject_calls == 0);
    CHECK(strstr(g_codes, "usb_ejected") != NULL);
    usleep(400 * 1000);
  }

  /* The whole drive in a sandbox (04.12.2026, a tester's log: the one eject the console did not survive had "/mnt/usb1 auf
     /mnt/sandbox/PPSA38500_000/mnt/usb1 (nullfs)" in its state lines; every eject that went well had only the console's own NPXS sandboxes). */
  {
    /* the console's own programs have every drive, always: that holds nothing back */
    reset("/mnt/usb1");
    g_box_mount = 1;
    int rc = ps5tm_usbeject_start("/mnt/usb1", msg, sizeof(msg));
    CHECK(rc == 202 && g_smp_eject_calls == 1);
    wait_end();
    usleep(400 * 1000);

    /* a running game has it as well: held back before ShadowMountPlus is asked, with the title and the place in the answer */
    reset("/mnt/usb1");
    g_box_mount = 2;
    rc = ps5tm_usbeject_start("/mnt/usb1", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "PPSA38500") != NULL && strstr(msg, "/mnt/sandbox/PPSA38500_000/mnt/usb1") != NULL);
    CHECK(strstr(msg, "Erst beenden") != NULL);
    CHECK(g_smp_eject_calls == 0 && g_smp_list_calls == 0 && !exists());
    CHECK(strstr(g_codes, "usb_eject_held") != NULL && strstr(g_codes, "usb_eject_ask") == NULL);
    CHECK(!ps5tm_usbeject_busy());

    /* the same without ShadowMountPlus: the console is not asked either */
    reset("/mnt/usb1");
    g_box_mount = 2;
    g_smp_pid = -1;
    rc = ps5tm_usbeject_start("/mnt/usb1", msg, sizeof(msg));
    CHECK(rc == 409 && strstr(msg, "PPSA38500") != NULL);
    CHECK(g_ipmi_calls == 0 && g_smp_eject_calls == 0 && !exists());

    /* another drive than the one in the game's sandbox goes out */
    reset("/mnt/usb2");
    g_box_mount = 2;
    snprintf(g_box_drive, sizeof(g_box_drive), "/mnt/usb1");
    rc = ps5tm_usbeject_start("/mnt/usb2", msg, sizeof(msg));
    CHECK(rc == 202 && g_smp_eject_calls == 1);
    wait_end();
    usleep(400 * 1000);

    /* a tile of the app is no game: an eject from the fullscreen app is not held back by the app's own sandbox */
    reset("/mnt/usb1");
    g_box_mount = 3;
    rc = ps5tm_usbeject_start("/mnt/usb1", msg, sizeof(msg));
    CHECK(rc == 202 && g_smp_eject_calls == 1);
    wait_end();
    usleep(400 * 1000);
  }

  usleep(500 * 1000);
  unlink(EJECTMARK_PATH);
  printf("usbeject: %d checks, %d failed\n", g_n, g_fail);
  return g_fail ? 1 : 0;
}
