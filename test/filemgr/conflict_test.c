/* Host test of the file manager's answer to names that are taken in the target (04.11.2026): refused with the list
 * first, then replace, keep both and skip. It runs the real src/filemgr.c on a folder of its own (FM_ROOT) with
 * real files; see run.sh. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "ps5tm.h"
#include "cJSON.h"

/* ---- what filemgr.c asks of the rest of the app */
int ps5tm_ampr_busy(void) { return 0; }
int ps5tm_disc_busy(void) { return 0; }
int ps5tm_usbeject_busy(void) { return 0; }
int ps5tm_usbeject_blocked(void) { return 0; }
int ps5tm_usbeject_path_ok(const char *mount) { return mount && !strncmp(mount, "/mnt/usb", 8); }
/* the drive that is being ejected (usbeject.c): this stub follows its rule - the mount itself or a path below it */
static const char *g_eject_mount;
int ps5tm_usbeject_covers(const char *path) {
  if(!g_eject_mount || !path) return 0;
  size_t n = strlen(g_eject_mount);
  return !strncmp(path, g_eject_mount, n) && (path[n] == '/' || path[n] == 0);
}
/* the same drive for the 30 s after an eject, too (usbeject.c); here the eject is over when the test clears it, so it is the same rule */
int ps5tm_usbeject_settling(const char *path) { return ps5tm_usbeject_covers(path); }
/* the titles of games (gamestate.c): the stub takes a param file's whole text as the title, and knows one installed game */
int ps5tm_title_from_param(const char *path, char *name, size_t name_len) {
  name[0] = 0;
  FILE *f = fopen(path, "r");
  if(!f) return -1;
  size_t got = fread(name, 1, name_len - 1, f);
  fclose(f);
  name[got] = 0;
  return name[0] ? 0 : -1;
}
int ps5tm_title_installed(const char *title_id, char *name, size_t name_len) {
  snprintf(name, name_len, "%s", strcmp(title_id, "PPSA06240") ? "" : "Iron Tide");
  return name[0] ? 0 : -1;
}
int ps5tm_saves_title_name(const char *title_id, char *name, size_t name_len) {
  snprintf(name, name_len, "%s", strcmp(title_id, "PPSA25872") ? "" : "Nicht installiert");
  return name[0] ? 0 : -1;
}
/* the drive gate (drivegate.c): the places count their statvfs through it; here: refused for the drive that is being ejected, counted in g_gate_in otherwise */
static int g_gate_in, g_gate_out;
int ps5tm_drive_enter(const char *path) {
  if(ps5tm_usbeject_covers(path)) return 0;
  g_gate_in++;
  return strncmp(path, "/mnt/usb", 8) ? -1 : 1;
}
void ps5tm_drive_leave(int token) { if(token > 0) g_gate_out++; }
/* A change inside an image that broke off (imgundo.c, tested itself in test/imgjournal): here its .undo holds the old text of the image. Taken back, or
   refused while g_settle_no is set (the image is mounted). */
static int g_settle_no, g_settle_calls;
int ps5tm_image_undo_there(const char *path) {
  char u[1200];
  struct stat st;
  const size_t n = strlen(path);
  snprintf(u, sizeof(u), "%s.undo", path);
  return n > 6 && !strcmp(path + n - 6, ".ffpfs") && lstat(u, &st) == 0;
}
int ps5tm_image_settle(const char *path, char *why, size_t n) {
  if(n) why[0] = 0;
  if(!ps5tm_image_undo_there(path)) return 0;
  g_settle_calls++;
  if(g_settle_no) { snprintf(why, n, "eingehängt"); return -1; }
  char u[1200], old[64] = "";
  snprintf(u, sizeof(u), "%s.undo", path);
  FILE *f = fopen(u, "r");
  if(f) { if(!fgets(old, sizeof(old), f)) old[0] = 0; fclose(f); }
  f = fopen(path, "w");
  if(f) { fputs(old, f); fclose(f); }
  unlink(u);
  return 0;
}
/* filemgr.c calls this while a read is entered (-DFM_TEST_HOOK_READ, see run.sh): what the readers' count says at that moment */
static int g_probe_n, g_probe_reading;
int ps5tm_filemgr_reading(void);
void fm_read_probe(void) { g_probe_n++; g_probe_reading = ps5tm_filemgr_reading(); }
int ps5tm_jobs_busy_except(int self, int flags, char *why, size_t n) { (void)self; (void)flags; (void)why; (void)n; return 0; }
int ps5tm_gameconvert_busy(void) { return 0; }
int ps5tm_gamecopy_busy(void) { return 0; }
int ps5tm_gamedelete_busy(void) { return 0; }
int ps5tm_gamemove_busy(void) { return 0; }
int ps5tm_imgjob_busy(void) { return 0; }
int ps5tm_pkginst_busy(void) { return 0; }
int ps5tm_pkgsplit_busy(void) { return 0; }
int ps5tm_saves_busy(void) { return 0; }
/* the console's save list after a delete (savebackup.c): the test counts the calls and can let one fail */
static int g_follow_calls, g_follow_fail;
static char g_follow_last[1200];
/* every entry below .../sv/ counts as one title's saves, .../svb/ as another's */
int ps5tm_saves_title_of(const char *path, char *key, size_t n) {
  const char *a = strstr(path, "/data/sv/"), *b = strstr(path, "/data/svb/");
  if(!a && !b) return 0;
  snprintf(key, n, "%s", a ? "A" : "B");
  return 1;
}
int ps5tm_saves_rows_follow(const char *path, char *note, size_t n) {
  g_follow_calls++;
  snprintf(g_follow_last, sizeof(g_follow_last), "%s", path);
  if(n) note[0] = 0;
  if(g_follow_fail) { snprintf(note, n, "Eintrag blieb stehen (Test)."); return -1; }
  return 0;
}
unsigned ps5tm_pkg_drives(ps5tm_pkgdrive_t *out, unsigned max) { (void)out; (void)max; return 0; }
/* what a file is for (fm_open.inc, 21.12.2026): the work behind it is tested in test/paycopy and test/pkgadd; here only that the right file arrives */
__attribute__((unused)) static char g_open_call[1400];
static int g_open_status = 200;
int ps5tm_payload_start_file(const char *dir, const char *name, ps5tm_payload_result_t *r) {
  memset(r, 0, sizeof(*r)); snprintf(g_open_call, sizeof(g_open_call), "start|%s|%s", dir, name); r->bytes = 5; snprintf(r->code, sizeof(r->code), "busy"); return g_open_status;
}
int ps5tm_payload_copy_file(const char *dir, const char *name, int replace, ps5tm_payload_result_t *r) {
  memset(r, 0, sizeof(*r)); snprintf(g_open_call, sizeof(g_open_call), "add|%s|%s|%d", dir, name, replace); r->bytes = 5; snprintf(r->code, sizeof(r->code), "exists"); return g_open_status;
}
int ps5tm_pkgscan_add(const char *path, char id[17], char *err, size_t n) { (void)err; (void)n; snprintf(g_open_call, sizeof(g_open_call), "pkg|%s", path); snprintf(id, 17, "0123456789abcdef"); return 0; }
int ps5tm_pkgscan_find(const char *id, ps5tm_pkg_t *out) { (void)id; memset(out, 0, sizeof(*out)); out->icon_size = 9; return 0; }
void ps5tm_powerguard_hold(void) {}
void ps5tm_powerguard_release(void) {}
void ps5tm_hist_add(const char *k, const char *t, const char *d, const char *r, const char *e, uint64_t b, uint64_t ms) {
  (void)k; (void)t; (void)d; (void)r; (void)e; (void)b; (void)ms;
}
/* the history line of a file manager job (jobhist.c): the last one is kept, with its own fields, for test 40 */
static char g_hist_last[2048];
void ps5tm_hist_add_more(const char *k, const char *t, const char *d, const char *r, const char *e, uint64_t b, uint64_t ms, struct cJSON *more) {
  (void)b; (void)ms;
  char *m = more ? cJSON_PrintUnformatted(more) : NULL;
  snprintf(g_hist_last, sizeof(g_hist_last), "%s|%s|%s|%s|%s|%s", k, t, d ? d : "", r, e ? e : "", m ? m : "");
  free(m);
  cJSON_Delete(more);
}
/* the address of the web interface and its QR code (api.c, qr.c) */
int ps5tm_web_url(char *out, size_t n) { snprintf(out, n, "http://192.0.2.7:8086/"); return 0; }
int ps5tm_qr_svg(const char *text, char *out, size_t n) { snprintf(out, n, "<svg data-text=\"%s\"/>", text); return 0; }
void ps5tm_log(const char *level, const char *code, const char *fmt, ...) { (void)level; (void)code; (void)fmt; }
uint64_t ps5tm_mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}
int ps5tm_thread_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *x) { return pthread_create(t, a, f, x); }

static int g_status;
static char g_body[16384];
void ps5tm_http_send_json(int fd, int status, const char *json) { (void)fd; g_status = status; snprintf(g_body, sizeof(g_body), "%s", json); }
/* downloads write their body through http.c's rule (at least 64 KiB in every 30 s); here: plain writes */
int ps5tm_http_write_all(int fd, const void *buf, size_t len) {
  for(const char *p = buf; len;) {
    ssize_t n = write(fd, p, len);
    if(n <= 0) return -1;
    p += n;
    len -= (size_t)n;
  }
  return 0;
}
void ps5tm_http_drain(int fd, size_t already, size_t total) {
  char b[4096];
  while(already < total) { ssize_t r = read(fd, b, total - already < sizeof(b) ? total - already : sizeof(b)); if(r <= 0) return; already += (size_t)r; }
}
void ps5tm_http_send_error(int fd, int status, const char *code, const char *message) {
  (void)fd;
  g_status = status;
  snprintf(g_body, sizeof(g_body), "{\"ok\":false,\"code\":\"%s\",\"message\":\"%s\"}", code, message);
}

int ps5tm_filemgr_api(int fd, const ps5tm_request_t *req);

/* ---- helpers */
static int g_fail, g_ok;
#define CHECK(c, ...) do { if(c) g_ok++; else { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

static const char *ROOT = FM_ROOT;
void fm_test_undo_restart(void);
void fm_test_bm_restart(void);

/* filemgr.c calls this in every 1-MB step of a transfer (-DFM_TEST_HOOK, see run.sh): a test that needs a slow copy sets g_slow_ms. */
static int g_slow_ms;
void fm_slow(void) { if(g_slow_ms > 0) usleep((useconds_t)g_slow_ms * 1000); }
/* and in every 256 entries a copy or move counts before it starts (-DFM_TEST_HOOK_COUNT): a test that cancels while counting sets g_count_slow_ms */
static int g_count_slow_ms;
static int g_count_calls;                       /* how often counting reached a step of 256 entries (test 23) */
void fm_count_slow(void) { g_count_calls++; if(g_count_slow_ms > 0) usleep((useconds_t)g_count_slow_ms * 1000); }
/* how long the delete plan counts (8 s in the app): a test makes it short to see "more than" */
static unsigned g_delplan_ms = 8000;
unsigned fm_delplan_ms(void) { return g_delplan_ms; }
/* the plan's one-time word, from g_body */
static void plan_word(char *out, size_t n) {
  const char *c = strstr(g_body, "\"confirm\":\"");
  out[0] = 0;
  if(c) { c += 11; size_t i = 0; while(c[i] && c[i] != '"' && i + 1 < n) { out[i] = c[i]; i++; } out[i] = 0; }
}
/* filemgr.c asks this for the file system of an upload's folder (-DFM_TEST_FSTYPE, see run.sh): FAT32 while a test says so */
static int g_fat32;                              /* 1: FAT32; 2: a drive that may not be asked right now (around an eject, fskind.c) */
const char *fm_fstype(const char *dir) { (void)dir; return g_fat32 == 2 ? PS5TM_FS_UNSURE : g_fat32 ? "msdosfs" : "ufs"; }
/* filemgr.c asks this where an upload's part file is deleted (-DFM_TEST_GONE, see run.sh): 1 while the test's stick is pulled, 2 while it is back but
   read-only */
static int g_gone;
int fm_gone(void) { return g_gone; }
/* an upload of `total` bytes of which only `sent` arrive (the connection ends, or the write fails) */
static int
upload_short(const char *query, const char *body, size_t sent, size_t total) {
  int sv[2];
  if(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) exit(2);
  if(sent && write(sv[1], body, sent) != (ssize_t)sent) exit(2);
  close(sv[1]);
  g_status = 0;
  g_body[0] = 0;
  ps5tm_filemgr_receive_upload(sv[0], query, "", 0, total);
  close(sv[0]);
  return g_status;
}

static void
put(const char *rel, const char *text) {
  char p[512];
  snprintf(p, sizeof(p), "%s%s", ROOT, rel);
  char dir[512];
  snprintf(dir, sizeof(dir), "%s", p);
  char *s = strrchr(dir, '/');
  *s = 0;
  char cmd[1100];
  snprintf(cmd, sizeof(cmd), "mkdir -p '%s'", dir);
  if(system(cmd) != 0) exit(2);
  FILE *f = fopen(p, "w");
  if(!f) exit(2);
  fputs(text, f);
  fclose(f);
}

static int
get(const char *rel, char *out, size_t n) {
  char p[512];
  snprintf(p, sizeof(p), "%s%s", ROOT, rel);
  FILE *f = fopen(p, "r");
  if(!f) return 0;
  size_t k = fread(out, 1, n - 1, f);
  out[k] = 0;
  fclose(f);
  return 1;
}

static int
has(const char *rel) {
  char p[512];
  struct stat st;
  snprintf(p, sizeof(p), "%s%s", ROOT, rel);
  return lstat(p, &st) == 0;
}

static int
is(const char *rel, const char *text) {
  char buf[256];
  return get(rel, buf, sizeof(buf)) && !strcmp(buf, text);
}

static void
call(const char *method, const char *path, const char *body) {
  ps5tm_request_t req;
  memset(&req, 0, sizeof(req));
  snprintf(req.method, sizeof(req.method), "%s", method);
  snprintf(req.path, sizeof(req.path), "%s", path);
  req.body = (char *)body;
  req.body_len = body ? strlen(body) : 0;
  g_status = 0;
  g_body[0] = 0;
  ps5tm_filemgr_api(0, &req);
}

static void
callq(const char *path, const char *query) {
  ps5tm_request_t req;
  memset(&req, 0, sizeof(req));
  snprintf(req.method, sizeof(req.method), "GET");
  snprintf(req.path, sizeof(req.path), "%s", path);
  snprintf(req.query, sizeof(req.query), "%s", query);
  g_status = 0;
  g_body[0] = 0;
  ps5tm_filemgr_api(0, &req);
}

/* Saving in the text editor: the raw body under a path in the query. */
static void
write_text(const char *query, const char *body) {
  ps5tm_request_t req;
  memset(&req, 0, sizeof(req));
  snprintf(req.method, sizeof(req.method), "POST");
  snprintf(req.path, sizeof(req.path), "/api/v1/files/write");
  snprintf(req.query, sizeof(req.query), "%s", query);
  req.body = (char *)body;
  req.body_len = strlen(body);
  g_status = 0;
  g_body[0] = 0;
  ps5tm_filemgr_api(0, &req);
}

/* A copy or move; returns the HTTP status, and waits for the job. */
static int
transfer(const char *what, const char *src, const char *dest, const char *conflict) {
  char body[1024];
  if(conflict) snprintf(body, sizeof(body), "{\"paths\":[\"%s\"],\"dest\":\"%s\",\"conflict\":\"%s\"}", src, dest, conflict);
  else snprintf(body, sizeof(body), "{\"paths\":[\"%s\"],\"dest\":\"%s\"}", src, dest);
  call("POST", what, body);
  int st = g_status;
  if(st == 200)
    for(int i = 0; i < 500 && ps5tm_filemgr_busy(); i++) usleep(10000);
  return st;
}

static void
fresh(void) {
  char cmd[600];
  snprintf(cmd, sizeof(cmd), "rm -rf '%s' && mkdir -p '%s/data'", ROOT, ROOT);
  if(system(cmd) != 0) exit(2);
  put("/data/src/f.txt", "NEW");
  put("/data/src/d/x.txt", "NEWX");
  put("/data/src/d/y.txt", "NEWY");
  put("/data/dst/f.txt", "OLD");
  put("/data/dst/d/x.txt", "OLDX");
  put("/data/dst/d/z.txt", "OLDZ");
}

/* A raw upload (src/filemgr.c:receive_upload, called directly by http.c, not through ps5tm_filemgr_api): `prefix_len`
   of `body` is handed over as already read (as it would arrive together with the headers in one recv()), the rest
   is written to a socketpair for receive_upload's own reads to pick up — the same split real uploads have. */
static int
upload_once(const char *query, const char *body, size_t body_len, size_t prefix_len) {
  int sv[2];
  if(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) exit(2);
  size_t rest = body_len - prefix_len;
  if(rest && write(sv[1], body + prefix_len, rest) != (ssize_t)rest) exit(2);
  close(sv[1]);
  g_status = 0;
  g_body[0] = 0;
  ps5tm_filemgr_receive_upload(sv[0], query, body, prefix_len, body_len);
  close(sv[0]);
  return g_status;
}

/* A GET whose answer is a download: written into `file`, the head cut off into `head`. Returns the body's length, or -1 when nothing came. */
static long long
download_to(const char *query, const char *file, char *head, size_t hn) {
  char raw[600];
  snprintf(raw, sizeof(raw), "%s.raw", file);
  int fd = open(raw, O_RDWR | O_CREAT | O_TRUNC, 0644);
  if(fd < 0) exit(2);
  ps5tm_request_t req;
  memset(&req, 0, sizeof(req));
  snprintf(req.method, sizeof(req.method), "GET");
  snprintf(req.path, sizeof(req.path), "/api/v1/files/download");
  snprintf(req.query, sizeof(req.query), "%s", query);
  g_status = 0;
  g_body[0] = 0;
  ps5tm_filemgr_api(fd, &req);
  off_t len = lseek(fd, 0, SEEK_END);
  head[0] = 0;
  if(len <= 0) { close(fd); return -1; }
  char *all = malloc((size_t)len + 1);
  if(!all || pread(fd, all, (size_t)len, 0) != len) exit(2);
  close(fd);
  all[len] = 0;
  char *end = memmem(all, (size_t)len, "\r\n\r\n", 4);
  if(!end) { free(all); return -1; }
  size_t hl = (size_t)(end - all) + 4;
  snprintf(head, hn, "%.*s", (int)hl, all);
  FILE *f = fopen(file, "wb");
  if(!f) exit(2);
  fwrite(all + hl, 1, (size_t)len - hl, f);
  fclose(f);
  free(all);
  return (long long)len - (long long)hl;
}

static long long
json_num(const char *json, const char *key) {
  char k[64];
  snprintf(k, sizeof(k), "\"%s\":", key);
  const char *p = strstr(json, k);
  return p ? atoll(p + strlen(k)) : -1;
}

static void
json_str(const char *json, const char *key, char *out, size_t n) {
  char k[64];
  snprintf(k, sizeof(k), "\"%s\":\"", key);
  const char *p = strstr(json, k);
  out[0] = 0;
  if(!p) return;
  p += strlen(k);
  const char *e = strchr(p, '"');
  if(e) snprintf(out, n, "%.*s", (int)(e - p), p);
}

/* A folder the console hangs in at a second place (nullfs) shows the same inodes with another device number: below FM_ROOT "/data/alias" the
   names of this test are second names (hard links) of files elsewhere, and their device number differs (test 2n). */
int __real_lstat(const char *p, struct stat *st);
int __real_stat(const char *p, struct stat *st);
int __wrap_lstat(const char *p, struct stat *st);
int __wrap_stat(const char *p, struct stat *st);
int __wrap_lstat(const char *p, struct stat *st) {
  const int r = __real_lstat(p, st);
  if(!r && strstr(p, "/data/alias/")) st->st_dev ^= 0x5a5a00;
  return r;
}
int __wrap_stat(const char *p, struct stat *st) {
  const int r = __real_stat(p, st);
  if(!r && strstr(p, "/data/alias/")) st->st_dev ^= 0x5a5a00;
  return r;
}

int
main(void) {
  /* 1. nothing chosen: refused, with the list, nothing touched */
  fresh();
  CHECK(transfer("/api/v1/files/copy", "/data/src/f.txt", "/data/dst", NULL) == 409, "no choice: 409, got %d", g_status);
  CHECK(strstr(g_body, "\"conflicts\":[\"f.txt\"]") != NULL, "list of names: %s", g_body);
  CHECK(strstr(g_body, "\"code\":\"exists\"") != NULL, "code exists: %s", g_body);
  CHECK(is("/data/dst/f.txt", "OLD"), "target unchanged");

  /* 2. replace a file */
  CHECK(transfer("/api/v1/files/copy", "/data/src/f.txt", "/data/dst", "replace") == 200, "replace file: %d %s", g_status, g_body);
  CHECK(is("/data/dst/f.txt", "NEW"), "file replaced");
  CHECK(is("/data/src/f.txt", "NEW"), "copy keeps the original");
  CHECK(!has("/data/dst/f.txt.ps5cc-part"), "no temporary file left");

  /* 2n. moved with "Ersetzen" from one place of a hung in folder to the other: it is the same file, and nothing is deleted (review 30.12.2026) */
  {
    char c[1400];
    put("/data/dst/one.bin", "ONLY");
    snprintf(c, sizeof(c), "mkdir -p '%s/data/alias' && ln -f '%s/data/dst/one.bin' '%s/data/alias/one.bin'", FM_ROOT, FM_ROOT, FM_ROOT);
    CHECK(system(c) == 0, "alias: the second name");
    CHECK(transfer("/api/v1/files/move", "/data/alias/one.bin", "/data/dst", "replace") == 200, "alias: %d %s", g_status, g_body);
    CHECK(is("/data/dst/one.bin", "ONLY") && is("/data/alias/one.bin", "ONLY"), "alias: the only copy was deleted");
    /* a file that is really another one, alike in size, still goes */
    put("/data/alias/two.bin", "NEWT");
    put("/data/dst/two.bin", "OLDT");
    CHECK(transfer("/api/v1/files/move", "/data/alias/two.bin", "/data/dst", "replace") == 200, "alias, another file: %d %s", g_status, g_body);
    CHECK(is("/data/dst/two.bin", "NEWT") && !has("/data/alias/two.bin"), "alias: another file was not moved");
  }

  /* 2o. a folder replaced by one that lies in it and holds one of the same name again: refused, else a file would be gone (review 30.12.2026) */
  {
    char c[700];
    put("/data/N/N/f", "v1");
    put("/data/N/N/N/f", "v2");
    CHECK(transfer("/api/v1/files/copy", "/data/N/N", "/data", "replace") == 409 && strstr(g_body, "mit demselben Namen"), "nested: %d %s", g_status, g_body);
    CHECK(transfer("/api/v1/files/move", "/data/N/N", "/data", "replace") == 409, "nested move: %d %s", g_status, g_body);
    CHECK(is("/data/N/N/f", "v1") && is("/data/N/N/N/f", "v2"), "nested: something changed");
    /* the usual case, a folder unpacked into one of its own name, still works */
    snprintf(c, sizeof(c), "rm -rf '%s/data/N'", FM_ROOT);
    CHECK(system(c) == 0, "nested: clean up");
    put("/data/N/N/f", "v1");
    put("/data/N/g", "g1");
    CHECK(transfer("/api/v1/files/move", "/data/N/N", "/data", "replace") == 200, "nested twice: %d %s", g_status, g_body);
    CHECK(is("/data/N/f", "v1") && is("/data/N/g", "g1") && !has("/data/N/N"), "nested twice: not moved up");
    CHECK(system(c) == 0, "nested: clean up 2");
  }

  /* 2a. a file of the user's own under the copy's working name is never touched (audit 30.11.2026, D6d: `<name>.fm-tmp` was deleted);
     the copy takes the next name and leaves nothing behind. A plain copy (no name taken) goes the same way (D2). */
  put("/data/dst/f.txt.ps5cc-part", "MINE");
  CHECK(transfer("/api/v1/files/copy", "/data/src/f.txt", "/data/dst", "replace") == 200, "replace beside a foreign part: %d %s", g_status, g_body);
  CHECK(is("/data/dst/f.txt", "NEW"), "replaced beside a foreign part");
  CHECK(is("/data/dst/f.txt.ps5cc-part", "MINE"), "the user's own .ps5cc-part kept");
  CHECK(!has("/data/dst/f.txt.ps5cc-part2"), "no second working file left");
  /* a name at the limit has no room for ".ps5cc-part": the copy takes a short working name in the same folder and replaces all the same
     (second review 30.11.2026: it failed with "name too long") */
  {
    char lname[300], lsrc[320], ldst[320];
    memset(lname, 'L', 246);
    snprintf(lname + 246, sizeof(lname) - 246, ".txt");
    snprintf(lsrc, sizeof(lsrc), "/data/src/%s", lname);
    snprintf(ldst, sizeof(ldst), "/data/dst/%s", lname);
    put(lsrc, "LONGNEW");
    put(ldst, "LONGOLD");
    CHECK(transfer("/api/v1/files/copy", lsrc, "/data/dst", "replace") == 200, "replace a long name: %d %s", g_status, g_body);
    CHECK(is(ldst, "LONGNEW"), "long name replaced");
    CHECK(!has("/data/dst/.ps5cc-part-1"), "long name: no working file left");
  }
  put("/data/src/g.txt", "PLAIN");
  CHECK(transfer("/api/v1/files/copy", "/data/src/g.txt", "/data/dst", NULL) == 200, "plain copy: %d %s", g_status, g_body);
  CHECK(is("/data/dst/g.txt", "PLAIN") && !has("/data/dst/g.txt.ps5cc-part"), "plain copy in place, no working file left");

  /* 2b. replace, but the copy fails (the source cannot be read): the old file stays. The clean-up after a failed item took the
     name in the target for its own and deleted it, though the copy goes to a temporary file and the old one is still there (review
     24.11.2026). Not as root: root reads a file without read permission. */
  if(geteuid() != 0) {
    fresh();
    char p[700];
    snprintf(p, sizeof(p), "%s/data/src/f.txt", ROOT);
    chmod(p, 0);
    int st = transfer("/api/v1/files/copy", "/data/src/f.txt", "/data/dst", "replace");
    call("GET", "/api/v1/files/job", NULL);
    CHECK(is("/data/dst/f.txt", "OLD"), "failed replace keeps the old file (HTTP %d, job %s)", st, g_body);
    CHECK(!has("/data/dst/f.txt.ps5cc-part"), "failed replace: no temporary file left");
    chmod(p, 0644);
  }

  /* 3. keep both: f (2).txt, then f (3).txt */
  fresh();
  CHECK(transfer("/api/v1/files/copy", "/data/src/f.txt", "/data/dst", "keep") == 200, "keep: %d %s", g_status, g_body);
  CHECK(is("/data/dst/f.txt", "OLD") && is("/data/dst/f (2).txt", "NEW"), "both kept");
  CHECK(transfer("/api/v1/files/copy", "/data/src/f.txt", "/data/dst", "keep") == 200, "keep again");
  CHECK(is("/data/dst/f (3).txt", "NEW"), "third name");

  /* 4. a folder over a folder is merged, its files replaced, the rest stays */
  fresh();
  CHECK(transfer("/api/v1/files/copy", "/data/src/d", "/data/dst", "replace") == 200, "merge: %d %s", g_status, g_body);
  CHECK(is("/data/dst/d/x.txt", "NEWX") && is("/data/dst/d/y.txt", "NEWY") && is("/data/dst/d/z.txt", "OLDZ"), "merged");

  /* 5. skip leaves the target alone, and the job says so */
  fresh();
  CHECK(transfer("/api/v1/files/copy", "/data/src/f.txt", "/data/dst", "skip") == 200, "skip: %d %s", g_status, g_body);
  CHECK(is("/data/dst/f.txt", "OLD"), "skip: unchanged");
  call("GET", "/api/v1/files/job", NULL);
  CHECK(strstr(g_body, "unverändert") != NULL && strstr(g_body, "\"state\":\"done\"") != NULL, "skip note: %s", g_body);

  /* 6. move with replace: the file is put over the old one, the original is gone */
  fresh();
  CHECK(transfer("/api/v1/files/move", "/data/src/f.txt", "/data/dst", "replace") == 200, "move replace: %d %s", g_status, g_body);
  CHECK(is("/data/dst/f.txt", "NEW") && !has("/data/src/f.txt"), "moved over");

  /* 6a. several entries of one name (hits of the search from different folders): "Ersetzen" replaces what was in the target, never an entry of the same
     selection (review 16.12.2026: only the last one was left) */
  for(int mv = 0; mv < 2; mv++) {
    const char *api = mv ? "/api/v1/files/move" : "/api/v1/files/copy";
    fresh();
    put("/data/a/s.dat", "AAA"); put("/data/b/s.dat", "BBB"); put("/data/c/s.dat", "CCC"); put("/data/z/s.dat", "ZZZ");
    CHECK(transfer(api, "/data/a/s.dat\",\"/data/b/s.dat\",\"/data/c/s.dat", "/data/z", "replace") == 200, "three of one name: %d %s", g_status, g_body);
    CHECK(is("/data/z/s.dat", "AAA") && is("/data/z/s (2).dat", "BBB") && is("/data/z/s (3).dat", "CCC"), "all three are there (move %d)", mv);
    CHECK(has("/data/a/s.dat") == !mv && has("/data/b/s.dat") == !mv && has("/data/c/s.dat") == !mv, "the sources (move %d)", mv);
    call("GET", "/api/v1/files/job", NULL);
    CHECK(strstr(g_body, "2 Einträge heißen wie ein anderer der Auswahl") != NULL, "said in the note: %s", g_body);
    /* nothing of that name in the target: no question is asked, and the second one no longer stops the job */
    fresh();
    put("/data/a/s.dat", "AAA"); put("/data/b/s.dat", "BBB"); put("/data/z/other", "Z");
    CHECK(transfer(api, "/data/a/s.dat\",\"/data/b/s.dat", "/data/z", NULL) == 200, "two of one name: %d %s", g_status, g_body);
    CHECK(is("/data/z/s.dat", "AAA") && is("/data/z/s (2).dat", "BBB"), "both are there (move %d)", mv);
    /* one of them lies in the target itself, behind or before the other */
    for(int first = 0; first < 2; first++) {
      fresh();
      put("/data/a/s.dat", "AAA"); put("/data/z/s.dat", "ZZZ");
      CHECK(transfer(api, first ? "/data/z/s.dat\",\"/data/a/s.dat" : "/data/a/s.dat\",\"/data/z/s.dat", "/data/z", "replace") == 200, "own name: %d %s", g_status,
            g_body);
      CHECK(is("/data/z/s.dat", "ZZZ") && is("/data/z/s (2).dat", "AAA"), "the entry in the target stays (move %d, first %d)", mv, first);
    }
    /* folders: not merged into each other */
    fresh();
    put("/data/a/d/x", "AX"); put("/data/b/d/x", "BX"); put("/data/z/d/x", "ZX"); put("/data/z/d/y", "ZY");
    CHECK(transfer(api, "/data/a/d\",\"/data/b/d", "/data/z", "replace") == 200, "two folders of one name: %d %s", g_status, g_body);
    CHECK(is("/data/z/d/x", "AX") && is("/data/z/d/y", "ZY") && is("/data/z/d (2)/x", "BX") && !has("/data/z/d (2)/y"), "the folders (move %d)", mv);
  }

  /* 6b. saving a text keeps the rights of the file (the umask cut 0777 to 0755, review 16.12.2026) */
  {
    fresh();
    char p[600];
    struct stat st;
    snprintf(p, sizeof(p), "%s/data/src/f.txt", ROOT);
    (void)umask(022);
    CHECK(chmod(p, 0777) == 0, "chmod");
    write_text("path=%2Fdata%2Fsrc%2Ff.txt", "EDITED");
    CHECK(g_status == 200 && is("/data/src/f.txt", "EDITED"), "text saved: %d %s", g_status, g_body);
    CHECK(stat(p, &st) == 0 && (st.st_mode & 0777) == 0777, "the rights stay 777: %o", (unsigned)(st.st_mode & 0777));
  }

  /* 7. move of a folder onto a folder: merged, then the source is cleaned */
  fresh();
  CHECK(transfer("/api/v1/files/move", "/data/src/d", "/data/dst", "replace") == 200, "move merge: %d %s", g_status, g_body);
  CHECK(is("/data/dst/d/x.txt", "NEWX") && is("/data/dst/d/z.txt", "OLDZ") && !has("/data/src/d"), "folder moved and merged");

  /* 8. a file over a folder (or the reverse) is refused for replace, nothing changes */
  fresh();
  put("/data/src/n", "FILE");
  put("/data/dst/n/inner.txt", "IN");
  CHECK(transfer("/api/v1/files/copy", "/data/src/n", "/data/dst", "replace") == 409, "type clash: %d", g_status);
  CHECK(is("/data/dst/n/inner.txt", "IN"), "folder untouched");
  CHECK(transfer("/api/v1/files/copy", "/data/src/n", "/data/dst", "keep") == 200, "keep both over type clash");
  CHECK(is("/data/dst/n (2)", "FILE"), "kept under a new name");

  /* 9. into its own folder: replace leaves the file alone, keep makes a copy */
  fresh();
  CHECK(transfer("/api/v1/files/copy", "/data/src/f.txt", "/data/src", "replace") == 200, "same folder replace: %d %s", g_status, g_body);
  CHECK(is("/data/src/f.txt", "NEW"), "file not damaged by copying onto itself");
  CHECK(transfer("/api/v1/files/copy", "/data/src/f.txt", "/data/src", "keep") == 200, "same folder keep");
  CHECK(is("/data/src/f (2).txt", "NEW"), "a copy beside it");

  /* 9a. into its own subfolder through a link to a folder (review of 03.12.2026, D-4): /data/L -> /data/src, source /data/L/d, target
     /data/src/d/sub. The names differ, the folders are the same: refused, nothing is made in the target. */
  fresh();
  put("/data/src/d/sub/s.txt", "S");
  {
    char lk[600], to[600];
    snprintf(lk, sizeof(lk), "%s/data/L", ROOT);
    snprintf(to, sizeof(to), "%s/data/src", ROOT);
    if(symlink(to, lk) != 0) exit(2);
  }
  CHECK(transfer("/api/v1/files/copy", "/data/L/d", "/data/src/d/sub", NULL) == 400, "copy into own subfolder through a link: %d %s", g_status, g_body);
  CHECK(strstr(g_body, "in sich selbst") != NULL, "says why: %s", g_body);
  CHECK(!has("/data/src/d/sub/d"), "nothing made in the target");
  CHECK(transfer("/api/v1/files/copy", "/data/L/d", "/data/src/d", NULL) == 400, "copy into itself through a link: %d %s", g_status, g_body);
  CHECK(transfer("/api/v1/files/copy", "/data/L/d/x.txt", "/data/src/d/sub", NULL) == 200, "a file through a link still copies: %d %s", g_status, g_body);
  CHECK(is("/data/src/d/sub/x.txt", "NEWX"), "file copied through the link");

  /* 10. a folder under keep: "d (2)"; a name without extension; a dot file */
  fresh();
  CHECK(transfer("/api/v1/files/copy", "/data/src/d", "/data/dst", "keep") == 200, "keep folder");
  CHECK(is("/data/dst/d (2)/y.txt", "NEWY") && is("/data/dst/d/x.txt", "OLDX"), "folder kept beside the old");
  put("/data/src/.hid", "H");
  put("/data/dst/.hid", "OLDH");
  CHECK(transfer("/api/v1/files/copy", "/data/src/.hid", "/data/dst", "keep") == 200, "keep dot file");
  CHECK(is("/data/dst/.hid (2)", "H"), "dot file: the whole name is the stem");

  /* 11. an unknown choice is refused */
  CHECK(transfer("/api/v1/files/copy", "/data/src/f.txt", "/data/dst", "overwrite") == 400, "unknown choice: %d", g_status);

  /* 12. nothing taken: the choice makes no difference */
  fresh();
  CHECK(transfer("/api/v1/files/copy", "/data/src/f.txt", "/data/src/d", "replace") == 200, "no clash with a choice");
  CHECK(is("/data/src/d/f.txt", "NEW"), "plain copy");

  /* 13. upload: free name, no conflict choice needed; body split between "already read" and "read from the fd" */
  fresh();
  CHECK(upload_once("path=%2Fdata%2Fsrc&name=u.txt&conflict=", "HELLOBODY", 9, 3) == 200, "plain upload: %d %s", g_status, g_body);
  CHECK(is("/data/src/u.txt", "HELLOBODY"), "plain upload content");

  /* 14. upload to a taken name, no choice: refused, old content kept, nothing left behind */
  CHECK(upload_once("path=%2Fdata%2Fsrc&name=f.txt&conflict=", "REPLACED", 8, 0) == 409, "upload no choice: %d", g_status);
  CHECK(strstr(g_body, "\"code\":\"exists\"") != NULL, "upload no choice code: %s", g_body);
  CHECK(is("/data/src/f.txt", "NEW"), "upload no choice: target unchanged");

  /* 15. upload with conflict=replace: overwrites */
  CHECK(upload_once("path=%2Fdata%2Fsrc&name=f.txt&conflict=replace", "REPLACED", 8, 0) == 200, "upload replace: %d %s", g_status, g_body);
  CHECK(is("/data/src/f.txt", "REPLACED"), "upload replace: content swapped");

  /* 16. upload with conflict=keep: saved beside it under a free name, extension kept */
  CHECK(upload_once("path=%2Fdata%2Fsrc&name=f.txt&conflict=keep", "AGAIN", 5, 5) == 200, "upload keep: %d %s", g_status, g_body);
  CHECK(strstr(g_body, "\"path\":\"/data/src/f (2).txt\"") != NULL, "upload keep reports the new name: %s", g_body);
  CHECK(is("/data/src/f.txt", "REPLACED") && is("/data/src/f (2).txt", "AGAIN"), "upload keep: both present");

  /* 17. upload with conflict=skip: nothing written, nothing left behind, the original stays */
  CHECK(upload_once("path=%2Fdata%2Fsrc&name=f.txt&conflict=skip", "IGNORED", 7, 0) == 200, "upload skip: %d %s", g_status, g_body);
  CHECK(strstr(g_body, "\"skipped\":true") != NULL, "upload skip reports skipped: %s", g_body);
  CHECK(is("/data/src/f.txt", "REPLACED"), "upload skip: target unchanged");
  CHECK(!has("/data/src/f.txt.ps5cc-hochladen"), "upload skip: no leftover temp file");

  /* 17a. a folder has the name (04.12.2026): the refusal says so, "replace" is refused before a byte is read and leaves nothing behind,
         "keep" saves the file beside the folder */
  fresh();
  CHECK(upload_once("path=%2Fdata%2Fsrc&name=d&conflict=", "FILE", 4, 0) == 409, "upload onto a folder's name: %d", g_status);
  CHECK(strstr(g_body, "\"code\":\"exists\"") != NULL && strstr(g_body, "\"is_dir\":true") != NULL, "... says that a folder has it: %s", g_body);
  CHECK(upload_once("path=%2Fdata%2Fsrc&name=f.txt&conflict=", "FILE", 4, 0) == 409 && strstr(g_body, "\"is_dir\":false") != NULL,
        "a file's name is said to be a file's: %s", g_body);
  CHECK(upload_once("path=%2Fdata%2Fsrc&name=d&conflict=replace", "FILE", 4, 0) == 409, "replace onto a folder: %d", g_status);
  CHECK(strstr(g_body, "\"code\":\"refused\"") != NULL, "replace onto a folder is refused: %s", g_body);
  CHECK(is("/data/src/d/y.txt", "NEWY") && !has("/data/src/d.ps5cc-hochladen"), "the folder stays, no part file beside it");
  callq("/api/v1/files/upload/ready", "path=%2Fdata%2Fsrc&name=d&size=4");
  CHECK(g_status == 409 && strstr(g_body, "\"is_dir\":true") != NULL, "the question before the upload says the same: %d %s", g_status, g_body);
  callq("/api/v1/files/upload/ready", "path=%2Fdata%2Fsrc&name=d&size=4&conflict=replace");
  CHECK(g_status == 409 && strstr(g_body, "\"code\":\"refused\"") != NULL, "... and refuses replace: %d %s", g_status, g_body);
  callq("/api/v1/files/upload/ready", "path=%2Fdata%2Fsrc&name=d&size=4&conflict=keep");
  CHECK(g_status == 200, "... and takes keep: %d %s", g_status, g_body);
  CHECK(upload_once("path=%2Fdata%2Fsrc&name=d&conflict=keep", "FILE", 4, 0) == 200 && is("/data/src/d (2)", "FILE"), "keep beside a folder: %d %s", g_status, g_body);

  /* 17b. a file of 4 GiB or more for a FAT32 drive (04.12.2026): refused with the reason before a byte is read, by the upload and by the
         question before it; a file just below the limit and any file on another file system are not */
  fresh();
  g_fat32 = 1;
  callq("/api/v1/files/upload/ready", "path=%2Fdata%2Fsrc&name=big.bin&size=4294967296");
  CHECK(g_status == 409 && strstr(g_body, "\"code\":\"too_big\"") != NULL && strstr(g_body, "FAT32") != NULL, "4 GiB for FAT32: %d %s", g_status, g_body);
  callq("/api/v1/files/upload/ready", "path=%2Fdata%2Fsrc&name=big.bin&size=4294967295");
  CHECK(strstr(g_body, "\"code\":\"too_big\"") == NULL, "one byte less is not too big: %d %s", g_status, g_body);
  {
    int sv[2];
    if(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) exit(2);
    close(sv[1]);
    g_status = 0;
    g_body[0] = 0;
    ps5tm_filemgr_receive_upload(sv[0], "path=%2Fdata%2Fsrc&name=big.bin&conflict=", "", 0, (size_t)5 << 30);
    close(sv[0]);
    CHECK(g_status == 409 && strstr(g_body, "\"code\":\"too_big\"") != NULL, "the upload itself refuses it: %d %s", g_status, g_body);
    CHECK(!has("/data/src/big.bin") && !has("/data/src/big.bin.ps5cc-hochladen"), "nothing was made for it");
  }
  CHECK(upload_once("path=%2Fdata%2Fsrc&name=small.bin&conflict=", "SMALL", 5, 0) == 200, "a small file goes to FAT32: %d %s", g_status, g_body);
  g_fat32 = 0;
  callq("/api/v1/files/upload/ready", "path=%2Fdata%2Fsrc&name=big.bin&size=4294967296");
  CHECK(strstr(g_body, "\"code\":\"too_big\"") == NULL, "no such limit on another file system: %d %s", g_status, g_body);

  /* 17c. the question before an upload and the upload give the same answers (review 04.12.2026: a broken name, or one an NTFS drive cannot hold,
         was "ok" for the question; with a bad name and a bad choice the two named different faults) */
  fresh();
  {
    static const char *const bad[] = { "path=%2Fdata%2Fsrc&name=%zz", "path=%2Fdata%2Fsrc&name=a%5Cb", "path=%2Fdata%2Fsrc&name=..",
                                       "path=%2Fdata%2Fsrc&name=", "path=%2Fdata%2Fsrc&name=%zz&conflict=bogus", "path=nonsense&name=a.txt" };
    for(unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
      callq("/api/v1/files/upload/ready", bad[i]);
      CHECK(g_status == 400 && strstr(g_body, "\"code\":\"bad_name\"") != NULL, "the question refuses \"%s\": %d %s", bad[i], g_status, g_body);
      CHECK(upload_once(bad[i], "X", 1, 0) == 400 && strstr(g_body, "\"code\":\"bad_name\"") != NULL, "the upload refuses \"%s\": %d %s", bad[i], g_status, g_body);
    }
    callq("/api/v1/files/upload/ready", "path=%2Fdata%2Fsrc&name=new.txt&conflict=bogus");
    CHECK(g_status == 400 && strstr(g_body, "\"code\":\"bad_conflict\"") != NULL, "an unknown choice: %d %s", g_status, g_body);
    callq("/api/v1/files/upload/ready", "path=%2Fdata%2Fsrc");
    CHECK(g_status == 200, "without a name only busy is asked: %d %s", g_status, g_body);
    callq("/api/v1/files/upload/ready", "path=%2Fdata%2Fsrc&name=f.txt&size=3&conflict=skip");
    CHECK(g_status == 200 && strstr(g_body, "\"skipped\":true") != NULL, "a taken name with skip: nothing to send: %d %s", g_status, g_body);
    callq("/api/v1/files/upload/ready", "path=%2Fdata%2Fsrc&name=f.txt&size=99999999999999&conflict=skip");
    CHECK(g_status == 200 && strstr(g_body, "\"skipped\":true") != NULL, "... whatever its size (no room is asked for): %d %s", g_status, g_body);
    callq("/api/v1/files/upload/ready", "path=%2Fdata%2Fsrc&name=new.txt&size=3&conflict=skip");
    CHECK(g_status == 200 && strstr(g_body, "\"skipped\"") == NULL, "a free name with skip is sent: %d %s", g_status, g_body);
  }

  /* 17d. a name near the drive's limit (255 bytes): the part file has no room for its ending, the list has to hold the whole name, and saving a
         text file needs its own temporary name (review 04.12.2026: 240 bytes and more failed to upload, 253 to 255 were cut in the list) */
  fresh();
  {
    char nm[256], q[400], rel[300], want[300];
    memset(nm, 'n', 251);
    memcpy(nm + 251, ".txt", 5);
    snprintf(q, sizeof(q), "path=%%2Fdata%%2Fsrc&name=%s&conflict=", nm);
    snprintf(rel, sizeof(rel), "/data/src/%s", nm);
    CHECK(upload_once(q, "LONGNAME", 8, 2) == 200, "upload under a name of 255 bytes: %d %s", g_status, g_body);
    CHECK(is(rel, "LONGNAME") && !has("/data/src/.ps5cc-hochladen-1"), "... saved, no part file left");
    snprintf(q, sizeof(q), "path=%%2Fdata%%2Fsrc&name=%s&conflict=replace", nm);
    CHECK(upload_once(q, "AGAIN", 5, 0) == 200 && is(rel, "AGAIN"), "... and replaced: %d %s", g_status, g_body);
    callq("/api/v1/files/list", "path=%2Fdata%2Fsrc");
    snprintf(want, sizeof(want), "\"name\":\"%s\"", nm);
    CHECK(g_status == 200 && strstr(g_body, want) != NULL, "the list holds the whole name");
    {
      ps5tm_request_t req;
      memset(&req, 0, sizeof(req));
      snprintf(req.method, sizeof(req.method), "POST");
      snprintf(req.path, sizeof(req.path), "/api/v1/files/write");
      snprintf(req.query, sizeof(req.query), "path=%%2Fdata%%2Fsrc%%2F%s", nm);
      req.body = (char *)"EDITED";
      req.body_len = 6;
      g_status = 0;
      g_body[0] = 0;
      ps5tm_filemgr_api(0, &req);
      CHECK(g_status == 200 && is(rel, "EDITED"), "a text file of that name is saved: %d %s", g_status, g_body);
    }
    DIR *d;
    char dp[512];
    snprintf(dp, sizeof(dp), "%s/data/src", ROOT);
    int left = 0;
    if((d = opendir(dp)) != NULL) {
      struct dirent *e;
      while((e = readdir(d)) != NULL) if(!strncmp(e->d_name, ".ps5cc-", 7)) left++;
      closedir(d);
    }
    CHECK(left == 0, "no working file left in the folder (%d)", left);
  }

  /* 17e. an upload that ends with a write error while its body is still coming: the reason is kept for the question the page asks after a broken
         connection (broke=1), once (review 04.12.2026: the question said "ok", and the page sent the whole file again) */
  fresh();
  {
    static char big[3 * 4096];
    memset(big, 'B', sizeof(big));
    struct rlimit was, lim;
    getrlimit(RLIMIT_FSIZE, &was);
    signal(SIGXFSZ, SIG_IGN);
    lim = was;
    lim.rlim_cur = 4096;                                   /* a file may not grow beyond 4 KB: the write fails with EFBIG, as FAT32 at 4 GiB */
    setrlimit(RLIMIT_FSIZE, &lim);
    /* 12 KB of a megabyte have come when the write fails: the rest of the body is still on its way, as with a big file */
    int sv[2];
    if(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) exit(2);
    if(write(sv[1], big, sizeof(big)) != (ssize_t)sizeof(big)) exit(2);
    close(sv[1]);
    g_status = 0;
    g_body[0] = 0;
    ps5tm_filemgr_receive_upload(sv[0], "path=%2Fdata%2Fsrc&name=grow.bin&conflict=", "", 0, (size_t)1 << 20);
    close(sv[0]);
    int st = g_status;
    setrlimit(RLIMIT_FSIZE, &was);
    CHECK(st == 500 && strstr(g_body, "\"code\":\"upload_incomplete\"") != NULL, "the write fails mid-way: %d %s", st, g_body);
    CHECK(!has("/data/src/grow.bin") && !has("/data/src/grow.bin.ps5cc-hochladen"), "nothing is left of it");
    callq("/api/v1/files/upload/ready", "path=%2Fdata%2Fsrc&name=grow.bin&size=1048576");
    CHECK(g_status == 200, "a plain question is not answered with the old failure: %d %s", g_status, g_body);
    callq("/api/v1/files/upload/ready", "path=%2Fdata%2Fsrc&name=other.bin&size=1048576&broke=1");
    CHECK(g_status == 200, "nor one for another file: %d %s", g_status, g_body);
    callq("/api/v1/files/upload/ready", "path=%2Fdata%2Fsrc&name=grow.bin&size=1048576&broke=1");
    CHECK(g_status == 500 && strstr(g_body, "\"code\":\"upload_incomplete\"") != NULL && strstr(g_body, "FAT32") != NULL,
          "after a broken connection the reason is told: %d %s", g_status, g_body);
    callq("/api/v1/files/upload/ready", "path=%2Fdata%2Fsrc&name=grow.bin&size=1048576&broke=1");
    CHECK(g_status == 200, "... once: %d %s", g_status, g_body);
  }

  /* 17e2. a drive that may not be asked whether it is FAT32 (around an eject, up to a minute; 05.12.2026): a file of 4 GiB or more is not let
          through on a guess, the page is told to wait (files_busy, the code it waits on); smaller files go as ever */
  fresh();
  g_fat32 = 2;
  callq("/api/v1/files/upload/ready", "path=%2Fdata%2Fsrc&name=big.bin&size=4294967296");
  CHECK(g_status == 409 && strstr(g_body, "\"code\":\"files_busy\"") != NULL && strstr(g_body, "in einer Minute") != NULL, "4 GiB for a drive not asked yet: %d %s", g_status, g_body);
  callq("/api/v1/files/upload/ready", "path=%2Fdata%2Fsrc&name=big.bin&size=4294967295");
  CHECK(g_status == 200, "one byte less goes: %d %s", g_status, g_body);
  CHECK(upload_short("path=%2Fdata%2Fsrc&name=big.bin&conflict=", "", 0, (size_t)5 << 30) == 409 && strstr(g_body, "\"code\":\"files_busy\"") != NULL,
        "the upload itself says the same: %d %s", g_status, g_body);
  CHECK(!has("/data/src/big.bin") && !has("/data/src/big.bin.ps5cc-hochladen"), "nothing was made for it");
  CHECK(upload_once("path=%2Fdata%2Fsrc&name=small.bin&conflict=", "SMALL", 5, 0) == 200, "a small file goes: %d %s", g_status, g_body);
  g_fat32 = 0;
  callq("/api/v1/files/upload/ready", "path=%2Fdata%2Fsrc&name=big.bin&size=4294967296");
  CHECK(g_status == 200, "once the drive is known as exFAT the big file goes: %d %s", g_status, g_body);

  /* 17e3. the stick is pulled while an upload writes to it (tried on a console 05.12.2026): the part file cannot be deleted then, and it lay on the
          stick afterwards. Now the app remembers it and removes it when the drive is back and the file manager asks for its places or lists a folder:
          only that very file, not bigger than what was written, not while the drive is away or being ejected. */
  fresh();
  {
    static char part[64 * 1024];
    memset(part, 'P', sizeof(part));
    /* a replacing upload of 1 MB breaks off after 64 KB, the drive gone at that moment */
    g_gone = 1;
    CHECK(upload_short("path=%2Fdata%2Fsrc&name=f.txt&conflict=replace", part, sizeof(part), (size_t)1 << 20) == 400 &&
          strstr(g_body, "\"code\":\"upload_incomplete\"") != NULL, "the upload breaks off: %d %s", g_status, g_body);
    CHECK(is("/data/src/f.txt", "NEW") && has("/data/src/f.txt.ps5cc-hochladen"), "the old file is whole, the part file could not go");
    call("GET", "/api/v1/files/places", NULL);
    callq("/api/v1/files/list", "path=%2Fdata%2Fsrc");
    CHECK(has("/data/src/f.txt.ps5cc-hochladen"), "while the drive is away nothing is tried");
    g_gone = 0;
    /* back, but that drive is being ejected: not through the gate */
    static char mount[600];
    snprintf(mount, sizeof(mount), "%s/data/src", ROOT);
    g_eject_mount = mount;
    call("GET", "/api/v1/files/places", NULL);
    CHECK(has("/data/src/f.txt.ps5cc-hochladen"), "a drive that is being ejected is left alone");
    g_eject_mount = NULL;
    callq("/api/v1/files/list", "path=%2Fdata%2Fsrc");
    CHECK(g_status == 200 && !has("/data/src/f.txt.ps5cc-hochladen") && strstr(g_body, "ps5cc-hochladen") == NULL && is("/data/src/f.txt", "NEW"),
          "the drive is back: the part file is gone before the folder is listed: %d %s", g_status, g_body);
    put("/data/src/f.txt.ps5cc-hochladen", "MINE");
    call("GET", "/api/v1/files/places", NULL);
    CHECK(is("/data/src/f.txt.ps5cc-hochladen", "MINE"), "it is forgotten then: a file of that name made later stays");
    char rp[700];
    snprintf(rp, sizeof(rp), "%s/data/src/f.txt.ps5cc-hochladen", ROOT);
    unlink(rp);

    /* what lies there is bigger than what the upload wrote: not the upload's, never touched, and forgotten */
    g_gone = 1;
    upload_short("path=%2Fdata%2Fsrc&name=g.bin&conflict=", part, 4096, (size_t)1 << 20);
    g_gone = 0;
    snprintf(rp, sizeof(rp), "%s/data/src/g.bin.ps5cc-hochladen", ROOT);
    FILE *f = fopen(rp, "w");
    fwrite(part, 1, 8192, f);
    fclose(f);
    call("GET", "/api/v1/files/places", NULL);
    struct stat st;
    CHECK(lstat(rp, &st) == 0 && st.st_size == 8192, "a bigger file of that name stays");
    f = fopen(rp, "w");
    fwrite(part, 1, 100, f);
    fclose(f);
    call("GET", "/api/v1/files/places", NULL);
    CHECK(lstat(rp, &st) == 0, "... and stays when it shrinks later: the path was forgotten");
    unlink(rp);

    /* the same name is uploaded again before the file manager looked: the upload removes the leftover itself, and its own part file is not swept */
    g_gone = 1;
    upload_short("path=%2Fdata%2Fsrc&name=h.bin&conflict=", part, 4096, (size_t)1 << 20);
    g_gone = 0;
    CHECK(has("/data/src/h.bin.ps5cc-hochladen"), "a third part file is left");
    CHECK(upload_once("path=%2Fdata%2Fsrc&name=h.bin&conflict=", "WHOLE", 5, 0) == 200 && is("/data/src/h.bin", "WHOLE") && !has("/data/src/h.bin.ps5cc-hochladen"),
          "the next upload of the name goes through: %d %s", g_status, g_body);
    put("/data/src/h.bin.ps5cc-hochladen", "x");
    call("GET", "/api/v1/files/places", NULL);
    CHECK(has("/data/src/h.bin.ps5cc-hochladen"), "... and the path is forgotten with it");

    /* the drive comes back read-only (a drive the console mounts that way, or one with its write protection on): the part file cannot go yet and
       stays remembered; every later look tries again, and once the drive can be written the file goes. Nothing else on the drive is touched. */
    g_gone = 1;
    upload_short("path=%2Fdata%2Fsrc&name=j.bin&conflict=", part, 4096, (size_t)1 << 20);
    CHECK(has("/data/src/j.bin.ps5cc-hochladen"), "a part file is left on the pulled drive");
    g_gone = 2;
    call("GET", "/api/v1/files/places", NULL);
    callq("/api/v1/files/list", "path=%2Fdata%2Fsrc");
    CHECK(g_status == 200 && has("/data/src/j.bin.ps5cc-hochladen") && is("/data/src/f.txt", "NEW"), "back but read-only: the part file stays, the folder lists: %d", g_status);
    call("GET", "/api/v1/files/places", NULL);
    CHECK(has("/data/src/j.bin.ps5cc-hochladen"), "... and stays on the next look");
    g_gone = 0;
    call("GET", "/api/v1/files/places", NULL);
    CHECK(!has("/data/src/j.bin.ps5cc-hochladen"), "writable again: the part file goes, it was still remembered");
    put("/data/src/j.bin.ps5cc-hochladen", "MINE");
    call("GET", "/api/v1/files/places", NULL);
    CHECK(is("/data/src/j.bin.ps5cc-hochladen", "MINE"), "... and is forgotten after that");
    snprintf(rp, sizeof(rp), "%s/data/src/j.bin.ps5cc-hochladen", ROOT);
    unlink(rp);

    /* a part file that goes in the ordinary way (the drive is there) is not remembered */
    CHECK(upload_short("path=%2Fdata%2Fsrc&name=i.bin&conflict=", part, 4096, (size_t)1 << 20) == 400 && !has("/data/src/i.bin.ps5cc-hochladen"), "an ordinary break leaves nothing");
    put("/data/src/i.bin.ps5cc-hochladen", "x");
    call("GET", "/api/v1/files/places", NULL);
    CHECK(has("/data/src/i.bin.ps5cc-hochladen"), "... and nothing is swept for it");
  }

  /* 17f. a move that copies (a folder merged into one that is there, as between two drives) and a source dated ahead of the clock (written at a PC
         whose clock is ahead): the original goes like any other, and the copy carries its time (review 04.12.2026: it looked "changed meanwhile",
         stayed where it was, and the note said so) */
  fresh();
  {
    char sp[512], tp[512];
    snprintf(sp, sizeof(sp), "%s/data/src/d/x.txt", ROOT);
    snprintf(tp, sizeof(tp), "%s/data/dst/d/x.txt", ROOT);
    const time_t ahead = time(NULL) + 7200;
    struct timeval tv[2] = { { ahead, 0 }, { ahead, 0 } };
    CHECK(utimes(sp, tv) == 0, "the source's time is set ahead");
    CHECK(transfer("/api/v1/files/move", "/data/src/d", "/data/dst", "replace") == 200, "move merge, source ahead: %d %s", g_status, g_body);
    struct stat ts;
    CHECK(is("/data/dst/d/x.txt", "NEWX") && is("/data/dst/d/y.txt", "NEWY") && !has("/data/src/d"), "the original is gone, all of it");
    CHECK(stat(tp, &ts) == 0 && ts.st_mtime == ahead, "the copy carries the source's time");
    call("GET", "/api/v1/files/job", NULL);
    CHECK(strstr(g_body, "neu entstanden") == NULL, "no note about changed entries: %s", g_body);
  }

  /* 18. speed and time left: a copy of 80 MB at about 25 MB/s reports a speed in the right range, and a time left that
        does not grow; nothing of it once the job is over */
  fresh();
  if(system("dd if=/dev/zero of='" FM_ROOT "/data/src/big.bin' bs=1M count=80 2>/dev/null") != 0) exit(2);
  g_slow_ms = 40;
  call("POST", "/api/v1/files/copy", "{\"paths\":[\"/data/src/big.bin\"],\"dest\":\"/data/dst\"}");
  CHECK(g_status == 200, "slow copy started: %d %s", g_status, g_body);
  long long rate = 0, eta = 0, eta_first = 0;
  int seen = 0, from_bad = 0;
  for(int i = 0; i < 80 && ps5tm_filemgr_busy(); i++) {
    usleep(100000);
    call("GET", "/api/v1/files/job", NULL);
    char *r = strstr(g_body, "\"rate_bps\":"), *e = strstr(g_body, "\"eta_s\":");
    if(r && e && atoll(r + 11) > 0) {
      seen++;
      if(!strstr(g_body, "\"from\":\"/data/src\"") || !strstr(g_body, "\"items\":1,")) from_bad = 1;
      rate = atoll(r + 11);
      eta = atoll(e + 8);
      if(!eta_first) eta_first = eta;
    }
  }
  g_slow_ms = 0;
  CHECK(seen > 0 && !from_bad, "the job names its source folder and its entries (%d answers)", seen);
  CHECK(rate > 8 * 1048576LL && rate < 80 * 1048576LL, "speed in a sane range: %lld B/s", rate);
  CHECK(eta_first > 0 && eta_first <= 4, "time left at the first sample: %lld s", eta_first);
  CHECK(eta <= eta_first, "time left does not grow: %lld after %lld", eta, eta_first);
  call("GET", "/api/v1/files/job", NULL);
  CHECK(strstr(g_body, "\"rate_bps\":0,") != NULL && strstr(g_body, "\"eta_s\":0,") != NULL, "no speed once done: %s", g_body);

  /* 19. reads of a drive (21.11.2026): a folder list, view, size and download are counted while they run, and refused while the drive they read is
        being ejected. The eject button of the file manager used to start with the page standing in a folder of the drive and a size count or a
        download still reading from it; ShadowMountPlus then cut the drive off under it. */
  fresh();
  g_eject_mount = NULL;
  g_probe_n = 0;
  CHECK(!ps5tm_filemgr_reading(), "nothing is reading at the start");
  callq("/api/v1/files/list", "path=%2Fdata%2Fsrc");
  CHECK(g_status == 200 && strstr(g_body, "f.txt") != NULL, "list without an eject: %d %s", g_status, g_body);
  CHECK(g_probe_n == 1 && g_probe_reading == 1, "the list counts as a read while it runs (%d, %d)", g_probe_n, g_probe_reading);
  CHECK(!ps5tm_filemgr_reading(), "the count is back to 0 after the list");
  callq("/api/v1/files/size", "path=%2Fdata%2Fsrc");
  CHECK(g_status == 200 && g_probe_n == 2 && g_probe_reading == 1 && !ps5tm_filemgr_reading(), "a size counts and ends: %d %s", g_status, g_body);
  callq("/api/v1/files/list", "path=%2Fdata%2Fnope");               /* a folder that is not there: the handler's own refusal, the count still ends */
  CHECK(g_status >= 400 && g_status != 409 && !ps5tm_filemgr_reading(), "a refused list does not leave the count up: %d", g_status);
  callq("/api/v1/files/list", "path=nonsense");                     /* a bad path goes on to the handler */
  CHECK(g_status == 400 && !ps5tm_filemgr_reading(), "a bad path: 400 and no count left: %d", g_status);

  /* the drive is being ejected: its list, view, size and download are refused (409) and leave nothing counted */
  g_eject_mount = "/data/src";
  g_probe_n = 0;
  static const char *const reads[] = { "/api/v1/files/list", "/api/v1/files/size", "/api/v1/files/view", "/api/v1/files/download" };
  for(size_t i = 0; i < sizeof(reads) / sizeof(reads[0]); i++) {
    callq(reads[i], "path=%2Fdata%2Fsrc");
    CHECK(g_status == 409 && strstr(g_body, "\"code\":\"drive_ejecting\"") != NULL, "%s on the drive: 409 drive_ejecting, got %d %s", reads[i], g_status, g_body);
    callq(reads[i], "path=%2Fdata%2Fsrc%2Fd");
    CHECK(g_status == 409, "%s below the drive: 409, got %d", reads[i], g_status);
    CHECK(!ps5tm_filemgr_reading(), "%s refused: no count left", reads[i]);
  }
  CHECK(g_probe_n == 0, "a refused read never reaches its handler (%d)", g_probe_n);
  /* another folder is still readable, also one whose name only starts like the drive's */
  callq("/api/v1/files/list", "path=%2Fdata%2Fdst");
  CHECK(g_status == 200, "another folder is read as before: %d %s", g_status, g_body);
  put("/data/srcx/a.txt", "A");
  callq("/api/v1/files/list", "path=%2Fdata%2Fsrcx");
  CHECK(g_status == 200, "a name that only starts like the drive is no part of it: %d %s", g_status, g_body);
  /* the places do not fail while an eject runs (there is no drive list in this test, so only the call is made) */
  call("GET", "/api/v1/files/places", NULL);
  CHECK(g_status == 200, "places while an eject runs: %d", g_status);
  /* the eject is over: the drive reads again */
  g_eject_mount = NULL;
  callq("/api/v1/files/list", "path=%2Fdata%2Fsrc");
  CHECK(g_status == 200, "after the eject the list works again: %d", g_status);
  CHECK(!ps5tm_filemgr_reading(), "no count is left at the end");

  /* the search (25.11.2026): a part of the name, upper and lower case the same, * and ?, below the folder, links not followed */
  {
    char cmd[900];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s/data/s' && mkdir -p '%s/data/s/a/b/c' '%s/data/s/Spiele/PPSA04933' && ln -s '%s/data/s/a' '%s/data/s/link'",
             ROOT, ROOT, ROOT, ROOT, ROOT);
    if(system(cmd) != 0) exit(2);
    put("/data/s/notiz.txt", "1");
    put("/data/s/a/NOTIZEN.TXT", "2");
    put("/data/s/a/b/c/tief-notiz.md", "3");
    put("/data/s/Spiele/PPSA04933/param.json", "4");
    put("/data/s/Spiele/spiel.pkg", "5");
    put("/data/s/Spiele/spiel.pkg.bak", "6");
    put("/data/s/Äpfel-Übersicht.txt", "7");
    put("/data/s/Spiele/PPSA04933/sce_sys/param.json", "Lantern Pass");   /* a dump: its own param.json names the game */
    put("/data/s/Spiele/PPSA06240.exfat", "8");                           /* an image: only the installed game names it */
    put("/data/s/Spiele/PPSA012345.txt", "9");                            /* ten digits: no title ID */
    /* audit 26.11.2026: a star in a name (possible on the console's own drives) used up the pattern's star as a character */
    put("/data/s/Spiele/*x.pkg", "10");
    /* ... and a folder named after a game that has no sce_sys (a save backup), walked first, hid the dump of the same game beside it for a minute */
    put("/data/s/Spiele/0leer/PPSA07777/liesmich.txt", "11");
    put("/data/s/Spiele/zdump/PPSA07777/sce_sys/param.json", "Second Folder Game");
    /* the folder without sce_sys is asked for its game first (its list): "not known" is remembered for the title ID. The search must still read the dump's
       own param.json (it finds the dump; the other folder of the same ID may or may not be a hit, by the order of the walk) */
    callq("/api/v1/files/list", "path=%2Fdata%2Fs%2FSpiele%2F0leer");
    CHECK(g_status == 200 && strstr(g_body, "PPSA07777") != NULL && strstr(g_body, "\"title\"") == NULL, "a folder without sce_sys has no title: %s", g_body);
    call("POST", "/api/v1/files/search", "{\"path\":\"/data/s\",\"q\":\"second\"}");
    for(int k = 0; k < 300; k++) { call("GET", "/api/v1/files/search", NULL); if(!strstr(g_body, "\"state\":\"running\"")) break; usleep(10000); }
    CHECK(strstr(g_body, "\"path\":\"/data/s/Spiele/zdump/PPSA07777\"") != NULL, "the dump is found by its own title after a miss for the same ID: %s", g_body);
    struct { const char *q; int hits; const char *must; } cases[] = {
      { "notiz", 3, "/data/s/a/b/c/tief-notiz.md" },          /* part of the name, all levels, case ignored; the link to a is not followed */
      { "*.pkg", 2, "/data/s/Spiele/*x.pkg" },                 /* a wildcard matches the whole name: not spiel.pkg.bak; a name with a star in it too */
      { "PPSA?????", 3, "/data/s/Spiele/PPSA04933" },          /* a folder is a hit too */
      { "äpfel", 1, "/data/s/Äpfel-Übersicht.txt" },           /* umlauts without case */
      { "lantern", 1, "/data/s/Spiele/PPSA04933" },            /* found by its game (25.11.2026) */
      { "IRON", 1, "/data/s/Spiele/PPSA06240.exfat" },         /* an image by the installed game's title */
      { "gibtesnicht", 0, NULL },
    };
    for(size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
      char body[300];
      snprintf(body, sizeof(body), "{\"path\":\"/data/s\",\"q\":\"%s\"}", cases[i].q);
      call("POST", "/api/v1/files/search", body);
      CHECK(g_status == 200, "search %s starts: %d %s", cases[i].q, g_status, g_body);
      for(int k = 0; k < 300; k++) {
        call("GET", "/api/v1/files/search", NULL);
        if(!strstr(g_body, "\"state\":\"running\"")) break;
        usleep(10000);
      }
      CHECK(strstr(g_body, "\"state\":\"done\"") != NULL, "search %s ends done: %s", cases[i].q, g_body);
      int n = 0;
      for(const char *s = g_body; (s = strstr(s, "\"path\":\"/data/s/")) != NULL; s++) n++;
      CHECK(n == cases[i].hits, "search %s: %d hits, want %d: %s", cases[i].q, n, cases[i].hits, g_body);
      if(cases[i].must) {
        char want[300];
        snprintf(want, sizeof(want), "\"path\":\"%s\"", cases[i].must);
        CHECK(strstr(g_body, want) != NULL, "search %s finds %s: %s", cases[i].q, cases[i].must, g_body);
      }
      CHECK(!ps5tm_filemgr_reading(), "search %s: no reader count left", cases[i].q);
    }
    /* the titles in the folder list and in the hits */
    callq("/api/v1/files/list", "path=%2Fdata%2Fs%2FSpiele");
    CHECK(g_status == 200 && strstr(g_body, "\"name\":\"PPSA04933\",\"type\":\"dir\"") != NULL, "list of the games: %s", g_body);
    CHECK(strstr(g_body, "\"title\":\"Lantern Pass\"") != NULL, "a dump folder names its game: %s", g_body);
    CHECK(strstr(g_body, "\"title\":\"Iron Tide\"") != NULL, "an image names the installed game: %s", g_body);
    /* a folder of a save backup of a game that is not installed: the name the saves remember (22.12.2026) */
    put("/data/t/PPSA25872/sdimg_SLOT0", "13");
    callq("/api/v1/files/list", "path=%2Fdata%2Ft");
    CHECK(g_status == 200 && strstr(g_body, "\"title\":\"Nicht installiert\"") != NULL, "a game that is not installed is named by its saves: %s", g_body);
    callq("/api/v1/files/list", "path=%2Fdata%2Fs%2FSpiele");
    { const char *x = strstr(g_body, "PPSA012345.txt"); const char *e = x ? strchr(x, '}') : NULL;
      CHECK(x && e && !memmem(x, (size_t)(e - x), "title", 5), "no title ID, no title: %s", g_body); }
    call("POST", "/api/v1/files/search", "{\"path\":\"/data/s\",\"q\":\"PPSA?????\"}");
    for(int k = 0; k < 300; k++) { call("GET", "/api/v1/files/search", NULL); if(!strstr(g_body, "\"state\":\"running\"")) break; usleep(10000); }
    CHECK(strstr(g_body, "\"title\":\"Lantern Pass\"") != NULL, "a hit names its game: %s", g_body);
    call("POST", "/api/v1/files/search", "{\"path\":\"/\",\"q\":\"a\"}");
    CHECK(g_status == 400, "the whole system is not searched: %d", g_status);
    call("POST", "/api/v1/files/search", "{\"path\":\"/data/s\",\"q\":\"**\"}");
    CHECK(g_status == 400, "a term of stars only is refused: %d", g_status);
    call("POST", "/api/v1/files/search", "{\"path\":\"/data/s\",\"q\":\"\"}");
    CHECK(g_status == 400, "an empty term is refused: %d", g_status);
    call("POST", "/api/v1/files/search/cancel", NULL);
    CHECK(g_status == 409, "cancel with nothing running: 409, got %d", g_status);
    /* the drive is being ejected: no search starts there */
    g_eject_mount = "/data/s";
    call("POST", "/api/v1/files/search", "{\"path\":\"/data/s\",\"q\":\"notiz\"}");
    CHECK(g_status == 409, "no search on a drive being ejected: %d", g_status);
    CHECK(!ps5tm_filemgr_reading(), "the refused search left no reader count");
    g_eject_mount = NULL;
    /* audit 26.11.2026: a hit below a folder whose name is no UTF-8 cannot be addressed by the page, so it is not offered for changing */
    put("/data/s/caf\xE9/notiz3.txt", "12");
    call("POST", "/api/v1/files/search", "{\"path\":\"/data/s\",\"q\":\"notiz\"}");
    for(int k = 0; k < 300; k++) { call("GET", "/api/v1/files/search", NULL); if(!strstr(g_body, "\"state\":\"running\"")) break; usleep(10000); }
    CHECK(strstr(g_body, "notiz3.txt\",\"type\":\"file\",\"writable\":false") != NULL, "a hit below a folder with a broken name is read-only: %s", g_body);
    CHECK(strstr(g_body, "tief-notiz.md\",\"type\":\"file\",\"writable\":true") != NULL, "a hit with a clean path stays writable: %s", g_body);
    /* ... and a folder that cannot be read is named in the search's last word instead of being passed over silently (root reads everything: not as root) */
    if(geteuid() != 0) {
      snprintf(cmd, sizeof(cmd), "mkdir -p '%s/data/s/zu' && chmod 000 '%s/data/s/zu'", ROOT, ROOT);
      if(system(cmd) != 0) exit(2);
      call("POST", "/api/v1/files/search", "{\"path\":\"/data/s\",\"q\":\"notiz\"}");
      for(int k = 0; k < 300; k++) { call("GET", "/api/v1/files/search", NULL); if(!strstr(g_body, "\"state\":\"running\"")) break; usleep(10000); }
      CHECK(strstr(g_body, "\"state\":\"done\"") != NULL && strstr(g_body, "Nicht lesbare Ordner: 1.") != NULL, "an unreadable folder is counted and said: %s", g_body);
      snprintf(cmd, sizeof(cmd), "chmod 755 '%s/data/s/zu'", ROOT);
      if(system(cmd) != 0) exit(2);
    }
  }

  /* access rights (11.12.2026): one entry, everything below, folders keep "open" where reading is allowed, no link is followed, bad input refused */
  {
    fresh();
    char p[600], cmd[1300];
    struct stat st;
    put("/data/r/app/user/save.dat", "S");
    put("/data/r/outside.txt", "O");
    snprintf(cmd, sizeof(cmd), "chmod 700 '%s/data/r/app/user' && chmod 600 '%s/data/r/app/user/save.dat' && chmod 600 '%s/data/r/outside.txt' && "
             "ln -s '%s/data/r/outside.txt' '%s/data/r/app/link'", ROOT, ROOT, ROOT, ROOT, ROOT);
    if(system(cmd) != 0) exit(2);
    callq("/api/v1/files/list", "path=%2Fdata%2Fr%2Fapp");
    CHECK(g_status == 200 && strstr(g_body, "\"mode\":448") != NULL, "the list names the access bits (700 = 448): %s", g_body);
    call("POST", "/api/v1/files/chmod", "{\"path\":\"/data/r/app/user/save.dat\",\"mode\":\"666\"}");
    snprintf(p, sizeof(p), "%s/data/r/app/user/save.dat", ROOT);
    CHECK(g_status == 200 && stat(p, &st) == 0 && (st.st_mode & 0777) == 0666, "one file to 666: %d %s", g_status, g_body);
    call("POST", "/api/v1/files/chmod", "{\"path\":\"/data/r/app\",\"mode\":\"644\",\"recursive\":true}");
    CHECK(g_status == 200 && strstr(g_body, "\"changed\":2") != NULL, "all in the folder (user, save.dat; not the link): %s", g_body);
    snprintf(p, sizeof(p), "%s/data/r/app/user", ROOT);
    CHECK(stat(p, &st) == 0 && (st.st_mode & 0777) == 0755, "a folder keeps \"open\" where reading is allowed: %o", (unsigned)(st.st_mode & 0777));
    snprintf(p, sizeof(p), "%s/data/r/app/user/save.dat", ROOT);
    CHECK(stat(p, &st) == 0 && (st.st_mode & 0777) == 0644, "the file below: %o", (unsigned)(st.st_mode & 0777));
    snprintf(p, sizeof(p), "%s/data/r/outside.txt", ROOT);
    CHECK(stat(p, &st) == 0 && (st.st_mode & 0777) == 0600, "the link's target outside is not touched: %o", (unsigned)(st.st_mode & 0777));
    call("POST", "/api/v1/files/chmod", "{\"path\":\"/data/r/app\",\"mode\":\"7777\"}");
    CHECK(g_status == 400, "no set-ID or sticky bits: %d", g_status);
    call("POST", "/api/v1/files/chmod", "{\"path\":\"/data/r/app\",\"mode\":\"89\"}");
    CHECK(g_status == 400, "no octal digits: %d", g_status);
    call("POST", "/api/v1/files/chmod", "{\"path\":\"/dev/null\",\"mode\":\"777\"}");
    CHECK(g_status == 403, "/dev stays: %d", g_status);
    call("POST", "/api/v1/files/chmod", "{\"path\":\"/\",\"mode\":\"777\"}");
    CHECK(g_status == 403, "\"/\" itself stays: %d", g_status);
    call("POST", "/api/v1/files/chmod", "{\"path\":\"/data/r/app/link\",\"mode\":\"777\"}");
    CHECK(g_status == 403, "a link is refused: %d", g_status);
    call("POST", "/api/v1/files/chmod", "{\"path\":\"/data/r/nichts\",\"mode\":\"777\"}");
    CHECK(g_status == 404, "missing: %d", g_status);

    /* "Rückgängig" (11.12.2026): the old rights of the last change (the 644 for all of /data/r/app; refused calls keep the record) */
    callq("/api/v1/files/chmod/undo", "");
    CHECK(g_status == 200 && strstr(g_body, "\"available\":true") && strstr(g_body, "\"path\":\"/data/r/app\"") &&
          strstr(g_body, "\"entries\":2"), "the record of the last change: %s", g_body);
    snprintf(p, sizeof(p), "%s/data/PS5-Cooling-Center/files-chmod-undo.bin", ROOT);
    CHECK(stat(p, &st) == 0 && st.st_size > 0, "the record is in a file too");
    fm_test_undo_restart();
    callq("/api/v1/files/chmod/undo", "");
    CHECK(g_status == 200 && strstr(g_body, "\"available\":true") && strstr(g_body, "\"entries\":2"), "read back after a restart: %s", g_body);
    call("POST", "/api/v1/files/chmod/undo", "{\"path\":\"/data/r/outside.txt\"}");
    CHECK(g_status == 404, "another path has no undo: %d %s", g_status, g_body);
    call("POST", "/api/v1/files/chmod/undo", "{\"path\":\"/data/r/app\"}");
    CHECK(g_status == 200 && strstr(g_body, "\"failed\":0"), "undone: %d %s", g_status, g_body);
    snprintf(p, sizeof(p), "%s/data/r/app/user", ROOT);
    CHECK(stat(p, &st) == 0 && (st.st_mode & 0777) == 0700, "the folder below has 700 again: %o", (unsigned)(st.st_mode & 0777));
    snprintf(p, sizeof(p), "%s/data/r/app/user/save.dat", ROOT);
    CHECK(stat(p, &st) == 0 && (st.st_mode & 0777) == 0666, "the file below has 666 again: %o", (unsigned)(st.st_mode & 0777));
    snprintf(p, sizeof(p), "%s/data/PS5-Cooling-Center/files-chmod-undo.bin", ROOT);
    CHECK(stat(p, &st) != 0, "the file goes with the step");
    call("POST", "/api/v1/files/chmod/undo", "{\"path\":\"/data/r/app\"}");
    CHECK(g_status == 404, "one step only: %d", g_status);
    callq("/api/v1/files/chmod/undo", "");
    CHECK(strstr(g_body, "\"available\":false") != NULL, "nothing left: %s", g_body);
    call("POST", "/api/v1/files/chmod", "{\"path\":\"/data/r/app/user/save.dat\",\"mode\":\"666\"}");
    callq("/api/v1/files/chmod/undo", "");
    CHECK(strstr(g_body, "\"available\":false") != NULL, "the same rights again: nothing to undo: %s", g_body);
    call("POST", "/api/v1/files/chmod", "{\"path\":\"/data/r/app\",\"mode\":\"700\"}");
    callq("/api/v1/files/list", "path=%2Fdata%2Fr");
    CHECK(strstr(g_body, "\"chmod_undo\":{\"name\":\"app\",\"old_mode\":\"") != NULL, "the folder list names the entry with an undo: %s", g_body);
    callq("/api/v1/files/list", "path=%2Fdata%2Fr%2Fapp");
    CHECK(strstr(g_body, "\"chmod_undo\"") == NULL, "not in another folder: %s", g_body);
    /* more entries than the record holds (-DFM_UNDO_MAX, run.sh): no undo for this change, and the step before it is gone, too (review 16.12.2026) */
    for(int i = 0; i < 25; i++) { char n[64]; snprintf(n, sizeof(n), "/data/r/app/viele/%d", i); put(n, "x"); }
    call("POST", "/api/v1/files/chmod", "{\"path\":\"/data/r/app\",\"mode\":\"750\",\"recursive\":true}");
    CHECK(g_status == 200 && strstr(g_body, "\"undo_full\":true") != NULL, "too many for an undo: %d %s", g_status, g_body);
    callq("/api/v1/files/chmod/undo", "");
    CHECK(strstr(g_body, "\"available\":false") != NULL, "the older step is not offered any more: %s", g_body);
    fm_test_undo_restart();
    callq("/api/v1/files/chmod/undo", "");
    CHECK(strstr(g_body, "\"available\":false") != NULL, "nor after a restart: %s", g_body);
    call("POST", "/api/v1/files/chmod", "{\"path\":\"/data/r/app\",\"mode\":\"700\"}");
    call("POST", "/api/v1/files/rename", "{\"path\":\"/data/r/app\",\"name\":\"app2\"}");
    call("POST", "/api/v1/files/chmod/undo", "{\"path\":\"/data/r/app\"}");
    CHECK(g_status == 409, "a folder renamed meanwhile is not touched: %d %s", g_status, g_body);
  }

  /* "wirklich alles" (11.12.2026): the folders right below "/" and a drive's own folder may be changed, the system area is marked for the pages'
     warning; "/" itself, /dev and /proc stay */
  {
    fresh();
    callq("/api/v1/files/list", "path=%2F");
    CHECK(g_status == 200 && strstr(g_body, "\"writable\":true,\"system\":true") != NULL, "\"/\" may be changed and is the system area: %s", g_body);
    CHECK(strstr(g_body, "\"name\":\"data\",\"type\":\"dir\"") != NULL && strstr(g_body, "\"mode\":") != NULL, "lists /data");
    callq("/api/v1/files/list", "path=%2Fdata%2Fsrc");
    CHECK(g_status == 200 && strstr(g_body, "\"system\":false") != NULL, "/data is no system area: %s", g_body);
    call("POST", "/api/v1/files/mkdir", "{\"path\":\"/\",\"name\":\"sysneu\"}");
    CHECK(g_status == 200 && has("/sysneu"), "a folder made right in \"/\": %d %s", g_status, g_body);
    call("POST", "/api/v1/files/rename", "{\"path\":\"/sysneu\",\"name\":\"sysalt\"}");
    CHECK(g_status == 200 && has("/sysalt") && !has("/sysneu"), "a folder right below \"/\" renamed: %d %s", g_status, g_body);
    call("POST", "/api/v1/files/chmod", "{\"path\":\"/data\",\"mode\":\"755\"}");
    CHECK(g_status == 200, "the rights of /data itself: %d %s", g_status, g_body);
    call("POST", "/api/v1/files/rename", "{\"path\":\"/\",\"name\":\"x\"}");
    CHECK(g_status == 403 || g_status == 400, "\"/\" itself is never renamed: %d", g_status);
    call("POST", "/api/v1/files/mkdir", "{\"path\":\"/dev\",\"name\":\"x\"}");
    CHECK(g_status == 403, "nothing is made in /dev: %d", g_status);
    call("POST", "/api/v1/files/delete/plan", "{\"paths\":[\"/sysalt\"]}");
    CHECK(g_status == 200, "a folder right below \"/\" may be deleted (asked first): %d %s", g_status, g_body);
  }

  /* 20. copy and move count in the job, not in the request (12.12.2026: 205,000 files on a USB stick took the request past the two minutes
     the pages wait). The request answers at once; the job says "counting" with what it has so far, then copies; "Abbrechen" while it
     counts copies nothing. */
  {
    fresh();
    char rel[96];
    for(int i = 0; i < 700; i++) { snprintf(rel, sizeof(rel), "/data/big/s%02d/f%03d.txt", i % 7, i); put(rel, "x"); }
    g_count_slow_ms = 40;                         /* each 256 entries counted take 40 ms more */
    uint64_t t0 = ps5tm_mono_ms();
    call("POST", "/api/v1/files/copy", "{\"paths\":[\"/data/big\"],\"dest\":\"/data/dst\"}");
    uint64_t took = ps5tm_mono_ms() - t0;
    CHECK(g_status == 200 && took < 60, "the request does not count: %d after %llu ms %s", g_status, (unsigned long long)took, g_body);
    int seen_counting = 0;
    for(int i = 0; i < 60000 && ps5tm_filemgr_busy(); i++) {  /* the copy itself writes each file safely: some seconds (more under load) */
      call("GET", "/api/v1/files/job", NULL);
      if(strstr(g_body, "\"state\":\"counting\"")) seen_counting = 1;
      usleep(5000);
    }
    call("GET", "/api/v1/files/job", NULL);
    CHECK(seen_counting, "the job showed \"counting\"");
    CHECK(strstr(g_body, "\"state\":\"done\"") && strstr(g_body, "\"files_total\":700") && strstr(g_body, "\"files_done\":700"),
          "counted 700, copied 700: %s", g_body);
    CHECK(is("/data/dst/big/s06/f699.txt", "x"), "the last file arrived");

    g_count_slow_ms = 300;                        /* cancelled while counting: nothing is copied */
    call("POST", "/api/v1/files/copy", "{\"paths\":[\"/data/big\"],\"dest\":\"/data/src\"}");
    CHECK(g_status == 200, "second copy: %d %s", g_status, g_body);
    usleep(50000);
    call("POST", "/api/v1/files/job/cancel", "{}");
    for(int i = 0; i < 3000 && ps5tm_filemgr_busy(); i++) usleep(10000);
    call("GET", "/api/v1/files/job", NULL);
    CHECK(strstr(g_body, "\"state\":\"cancelled\"") && strstr(g_body, "bevor etwas kopiert wurde"), "cancelled while counting: %s", g_body);
    CHECK(!has("/data/src/big"), "nothing was copied");
    g_count_slow_ms = 0;
  }

  /* 21. the delete plan counts at most FM_DELPLAN_BUDGET_MS (12.12.2026: the same 205,000 files would have kept it busy past the pages'
     wait); then "partial" and the delete job counts first, with "Abbrechen" while it counts. A plan counted in time starts deleting at
     once, with the plan's numbers. */
  {
    fresh();
    char rel[96], body[256], word[40];
    for(int i = 0; i < 700; i++) { snprintf(rel, sizeof(rel), "/data/big/s%02d/f%03d.txt", i % 7, i); put(rel, "x"); }
    call("POST", "/api/v1/files/delete/plan", "{\"paths\":[\"/data/big\"]}");
    CHECK(g_status == 200 && strstr(g_body, "\"partial\":false") && strstr(g_body, "\"files\":700"), "a plan in time: %s", g_body);

    g_delplan_ms = 150;
    g_count_slow_ms = 300;                        /* every 256 entries: past the plan's time after the first */
    uint64_t t0 = ps5tm_mono_ms();
    call("POST", "/api/v1/files/delete/plan", "{\"paths\":[\"/data/big\"]}");
    uint64_t took = ps5tm_mono_ms() - t0;
    CHECK(g_status == 200 && strstr(g_body, "\"partial\":true") && !strstr(g_body, "\"files\":700"),
          "the plan stops after its time (%llu ms): %s", (unsigned long long)took, g_body);
    CHECK(took < 2000, "the plan answered in %llu ms", (unsigned long long)took);
    plan_word(word, sizeof(word));
    snprintf(body, sizeof(body), "{\"paths\":[\"/data/big\"],\"confirm\":\"%s\"}", word);
    t0 = ps5tm_mono_ms();
    call("POST", "/api/v1/files/delete", body);
    took = ps5tm_mono_ms() - t0;
    CHECK(g_status == 200 && took < 100, "the delete does not count in the request: %d after %llu ms %s", g_status, (unsigned long long)took, g_body);
    usleep(50000);
    call("GET", "/api/v1/files/job", NULL);
    CHECK(strstr(g_body, "\"state\":\"counting\"") && strstr(g_body, "\"kind\":\"delete\""), "the delete counts first: %s", g_body);
    call("POST", "/api/v1/files/job/cancel", "{}");
    for(int i = 0; i < 3000 && ps5tm_filemgr_busy(); i++) usleep(10000);
    call("GET", "/api/v1/files/job", NULL);
    CHECK(strstr(g_body, "\"state\":\"cancelled\"") && strstr(g_body, "bevor etwas gelöscht wurde"), "cancelled while counting: %s", g_body);
    CHECK(is("/data/big/s00/f000.txt", "x") && is("/data/big/s06/f699.txt", "x"), "nothing was deleted");

    call("POST", "/api/v1/files/delete/plan", "{\"paths\":[\"/data/big\"]}");
    CHECK(strstr(g_body, "\"partial\":true"), "partial again: %s", g_body);
    g_count_slow_ms = 0;
    plan_word(word, sizeof(word));
    snprintf(body, sizeof(body), "{\"paths\":[\"/data/big\"],\"confirm\":\"%s\"}", word);
    call("POST", "/api/v1/files/delete", body);
    CHECK(g_status == 200, "the delete starts: %d %s", g_status, g_body);
    for(int i = 0; i < 6000 && ps5tm_filemgr_busy(); i++) usleep(5000);
    call("GET", "/api/v1/files/job", NULL);
    CHECK(strstr(g_body, "\"state\":\"done\"") && strstr(g_body, "\"files_total\":700") && strstr(g_body, "\"files_done\":700"),
          "counted 700, deleted 700: %s", g_body);
    /* the folders too (test 13.12.2026: a delete of only empty folders stood on "0 von 0 Dateien"): big and s00 to s06 */
    CHECK(strstr(g_body, "\"folders_total\":8") && strstr(g_body, "\"folders_done\":8"), "counted 8 folders, deleted 8: %s", g_body);
    CHECK(!has("/data/big"), "the folder is gone");
    g_delplan_ms = 8000;
  }

  /* 22. a delete of only empty folders, its plan counted in time (13.12.2026: 200,000 of them stood on "0 von 0 Dateien · 0 %"): the plan
     hands its folders to the job, which counts them off and goes by them for its percent */
  {
    fresh();
    char rel[96], body[256], word[40];
    for(int i = 0; i < 40; i++) { snprintf(rel, sizeof(rel), "/data/leer/a%02d/b", i); put(rel, "x"); }
    for(int i = 0; i < 40; i++) { snprintf(rel, sizeof(rel), "%s/data/leer/a%02d/b", ROOT, i); unlink(rel); }
    call("POST", "/api/v1/files/delete/plan", "{\"paths\":[\"/data/leer\"]}");
    CHECK(g_status == 200 && strstr(g_body, "\"partial\":false") && strstr(g_body, "\"files\":0"), "a plan of only folders: %s", g_body);
    plan_word(word, sizeof(word));
    snprintf(body, sizeof(body), "{\"paths\":[\"/data/leer\"],\"confirm\":\"%s\"}", word);
    call("POST", "/api/v1/files/delete", body);
    CHECK(g_status == 200, "the delete starts: %d %s", g_status, g_body);
    call("GET", "/api/v1/files/job", NULL);
    CHECK(strstr(g_body, "\"folders_total\":41"), "the job knows the plan's 41 folders: %s", g_body);
    for(int i = 0; i < 6000 && ps5tm_filemgr_busy(); i++) usleep(5000);
    call("GET", "/api/v1/files/job", NULL);
    CHECK(strstr(g_body, "\"state\":\"done\"") && strstr(g_body, "\"folders_done\":41") && strstr(g_body, "\"percent\":100"),
          "41 folders gone: %s", g_body);
    CHECK(!has("/data/leer"), "the folder is gone");
  }

  /* 23. a move on one drive (14.12.2026): it counts once, in the job, and not again after its rename (that count had no end and no "Abbrechen");
     and a rename takes no room, so the room check leaves it out (a 4-TB sparse file moves on a drive with far less free) */
  {
    fresh();
    char rel[96];
    for(int i = 0; i < 700; i++) { snprintf(rel, sizeof(rel), "/data/big/s%02d/f%03d.txt", i % 7, i); put(rel, "x"); }
    put("/data/mv/keep", "y");
    g_count_calls = 0;
    call("POST", "/api/v1/files/copy", "{\"paths\":[\"/data/big\"],\"dest\":\"/data/dst\"}");
    CHECK(g_status == 200, "copy starts: %d %s", g_status, g_body);
    for(int i = 0; i < 60000 && ps5tm_filemgr_busy(); i++) usleep(5000);   /* up to 5 min: each file is written safely */
    const int one = g_count_calls;
    CHECK(one >= 2, "the copy counted (%d steps)", one);
    g_count_calls = 0;
    call("POST", "/api/v1/files/move", "{\"paths\":[\"/data/big\"],\"dest\":\"/data/mv\"}");
    CHECK(g_status == 200, "move starts: %d %s", g_status, g_body);
    for(int i = 0; i < 60000 && ps5tm_filemgr_busy(); i++) usleep(5000);
    call("GET", "/api/v1/files/job", NULL);
    CHECK(strstr(g_body, "\"state\":\"done\"") && strstr(g_body, "\"files_total\":700") && strstr(g_body, "\"files_done\":700"),
          "moved 700, counted 700: %s", g_body);
    CHECK(g_count_calls == one, "counted once, not again after the rename: %d steps against %d", g_count_calls, one);
    CHECK(is("/data/mv/big/s06/f699.txt", "x") && !has("/data/big"), "the folder moved");

    char huge[1200];
    snprintf(huge, sizeof(huge), "%s/data/huge.bin", ROOT);
    int fd = open(huge, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    int sparse = fd >= 0 && ftruncate(fd, (off_t)4 << 40) == 0;
    if(fd >= 0) close(fd);
    if(sparse) {
      call("POST", "/api/v1/files/move", "{\"paths\":[\"/data/huge.bin\"],\"dest\":\"/data/mv\"}");
      CHECK(g_status == 200, "move of the sparse file starts: %d %s", g_status, g_body);
      for(int i = 0; i < 60000 && ps5tm_filemgr_busy(); i++) usleep(5000);
      call("GET", "/api/v1/files/job", NULL);
      CHECK(strstr(g_body, "\"state\":\"done\"") && !strstr(g_body, "nicht genug Platz"), "a rename needs no room: %s", g_body);
      CHECK(has("/data/mv/huge.bin") && !has("/data/huge.bin"), "the big file moved");
      snprintf(huge, sizeof(huge), "%s/data/mv/huge.bin", ROOT);
      unlink(huge);
    } else printf("(no sparse file of 4 TB here: the room part of test 23 is left out)\n");
  }

  /* 24. an image with a broken-off change (its .undo beside it) is taken back before it is copied, moved or renamed; while it is mounted nothing
     happens to it; a .undo that is selected too leaves the selection (17.12.2026: the copy was half written and the .undo stayed behind) */
  for(int mv = 0; mv < 2; mv++) {
    const char *api = mv ? "/api/v1/files/move" : "/api/v1/files/copy";
    fresh(); g_settle_no = 0; g_settle_calls = 0;
    put("/data/a/g.ffpfs", "HALF"); put("/data/a/g.ffpfs.undo", "WHOLE"); put("/data/z/other", "Z");
    CHECK(transfer(api, "/data/a/g.ffpfs", "/data/z", NULL) == 200, "image: %d %s", g_status, g_body);
    CHECK(is("/data/z/g.ffpfs", "WHOLE") && !has("/data/a/g.ffpfs.undo") && !has("/data/z/g.ffpfs.undo"), "taken back first (move %d)", mv);
    CHECK(has("/data/a/g.ffpfs") == !mv && (mv || is("/data/a/g.ffpfs", "WHOLE")), "the source (move %d)", mv);

    fresh(); g_settle_no = 1;
    put("/data/a/g.ffpfs", "HALF"); put("/data/a/g.ffpfs.undo", "WHOLE"); put("/data/z/other", "Z");
    CHECK(transfer(api, "/data/a/g.ffpfs", "/data/z", NULL) == 200, "mounted: %d %s", g_status, g_body);
    call("GET", "/api/v1/files/job", NULL);
    CHECK(strstr(g_body, "\"state\":\"failed\"") && strstr(g_body, "eingehängt"), "refused with the reason: %s", g_body);
    CHECK(!has("/data/z/g.ffpfs") && is("/data/a/g.ffpfs", "HALF") && is("/data/a/g.ffpfs.undo", "WHOLE"), "nothing happened (move %d)", mv);

    fresh(); g_settle_no = 0; g_settle_calls = 0;
    put("/data/a/g.ffpfs", "HALF"); put("/data/a/g.ffpfs.undo", "WHOLE"); put("/data/z/other", "Z");
    CHECK(transfer(api, "/data/a/g.ffpfs.undo\",\"/data/a/g.ffpfs", "/data/z", NULL) == 200, "both: %d %s", g_status, g_body);
    CHECK(g_settle_calls == 1 && is("/data/z/g.ffpfs", "WHOLE") && !has("/data/z/g.ffpfs.undo") && !has("/data/a/g.ffpfs.undo"), "taken back, the .undo left out (move %d)", mv);
    call("GET", "/api/v1/files/job", NULL);
    CHECK(strstr(g_body, "\"state\":\"done\"") && strstr(g_body, "\"items\":1"), "one entry: %s", g_body);

    /* the other way round, with entries after it, and the name taken in the target ("Beide behalten") */
    fresh(); g_settle_calls = 0;
    put("/data/a/g.ffpfs", "HALF"); put("/data/a/g.ffpfs.undo", "WHOLE"); put("/data/a/t1", "1"); put("/data/a/t2", "2"); put("/data/z/g.ffpfs", "OTHER");
    CHECK(transfer(api, "/data/a/t1\",\"/data/a/g.ffpfs\",\"/data/a/g.ffpfs.undo\",\"/data/a/t2", "/data/z", "keep") == 200, "keep: %d %s", g_status, g_body);
    CHECK(is("/data/z/g (2).ffpfs", "WHOLE") && is("/data/z/g.ffpfs", "OTHER") && is("/data/z/t1", "1") && is("/data/z/t2", "2") &&
          !has("/data/z/g.ffpfs.undo") && !has("/data/a/g.ffpfs.undo"), "keep both (move %d)", mv);
  }
  fresh(); g_settle_no = 1;
  put("/data/a/g.ffpfs", "HALF"); put("/data/a/g.ffpfs.undo", "WHOLE");
  call("POST", "/api/v1/files/rename", "{\"path\":\"/data/a/g.ffpfs\",\"name\":\"h.ffpfs\"}");
  CHECK(g_status == 409 && strstr(g_body, "image_unfinished") && has("/data/a/g.ffpfs") && !has("/data/a/h.ffpfs"), "rename refused: %d %s", g_status, g_body);
  g_settle_no = 0;
  call("POST", "/api/v1/files/rename", "{\"path\":\"/data/a/g.ffpfs\",\"name\":\"h.ffpfs\"}");
  CHECK(g_status == 200 && is("/data/a/h.ffpfs", "WHOLE") && !has("/data/a/g.ffpfs.undo"), "renamed after taking back: %d %s", g_status, g_body);

  /* A delete tells the console's save list what went (19.12.2026): once per chosen entry, with the real path; when the list could not follow, the
     job still ends "done" and its note says so. A rename and a move do not call it (the files still exist). */
  {
    fresh();
    char body[256], word[40];
    put("/data/sv/sdimg_A", "x"); put("/data/sv/sdimg_B", "y"); put("/data/sv2/f", "z");
    g_follow_calls = 0; g_follow_fail = 0; g_follow_last[0] = 0;
    call("POST", "/api/v1/files/rename", "{\"path\":\"/data/sv2/f\",\"name\":\"g\"}");
    CHECK(g_status == 200 && g_follow_calls == 0, "a rename leaves the save list alone: %d, %d calls", g_status, g_follow_calls);
    CHECK(transfer("/api/v1/files/move", "/data/sv2/g", "/data/sv", NULL) == 200 && g_follow_calls == 0, "a move leaves the save list alone: %d, %d calls",
          g_status, g_follow_calls);
    call("POST", "/api/v1/files/delete/plan", "{\"paths\":[\"/data/sv/sdimg_A\",\"/data/sv/sdimg_B\"]}");
    plan_word(word, sizeof(word));
    snprintf(body, sizeof(body), "{\"paths\":[\"/data/sv/sdimg_A\",\"/data/sv/sdimg_B\"],\"confirm\":\"%s\"}", word);
    call("POST", "/api/v1/files/delete", body);
    CHECK(g_status == 200, "the delete starts: %d %s", g_status, g_body);
    for(int i = 0; i < 6000 && ps5tm_filemgr_busy(); i++) usleep(5000);
    call("GET", "/api/v1/files/job", NULL);
    CHECK(strstr(g_body, "\"state\":\"done\"") && !has("/data/sv/sdimg_A") && !has("/data/sv/sdimg_B"), "both deleted: %s", g_body);
    CHECK(g_follow_calls == 1 && strstr(g_follow_last, "/data/sv/sdimg_B") && !strncmp(g_follow_last, ROOT, strlen(ROOT)),
          "the save list was told once for the title, after its last entry, with the real path: %d, %s", g_follow_calls, g_follow_last);
    /* entries of two titles: once each; an entry that is no save: not at all */
    put("/data/sv/sdimg_D", "x"); put("/data/svb/sdimg_E", "x"); put("/data/other/f", "x");
    g_follow_calls = 0;
    call("POST", "/api/v1/files/delete/plan", "{\"paths\":[\"/data/sv/sdimg_D\",\"/data/svb/sdimg_E\",\"/data/other/f\"]}");
    plan_word(word, sizeof(word));
    snprintf(body, sizeof(body), "{\"paths\":[\"/data/sv/sdimg_D\",\"/data/svb/sdimg_E\",\"/data/other/f\"],\"confirm\":\"%s\"}", word);
    call("POST", "/api/v1/files/delete", body);
    for(int i = 0; i < 6000 && ps5tm_filemgr_busy(); i++) usleep(5000);
    call("GET", "/api/v1/files/job", NULL);
    CHECK(strstr(g_body, "\"state\":\"done\"") && g_follow_calls == 2 && !has("/data/other/f"), "two titles, one call each: %d %s", g_follow_calls, g_body);
    CHECK(strstr(g_body, "Eintrag blieb stehen") == NULL, "no note when the list followed: %s", g_body);
    put("/data/sv/sdimg_C", "x");
    g_follow_fail = 1;
    call("POST", "/api/v1/files/delete/plan", "{\"paths\":[\"/data/sv/sdimg_C\"]}");
    plan_word(word, sizeof(word));
    snprintf(body, sizeof(body), "{\"paths\":[\"/data/sv/sdimg_C\"],\"confirm\":\"%s\"}", word);
    call("POST", "/api/v1/files/delete", body);
    for(int i = 0; i < 6000 && ps5tm_filemgr_busy(); i++) usleep(5000);
    call("GET", "/api/v1/files/job", NULL);
    CHECK(strstr(g_body, "\"state\":\"done\"") && strstr(g_body, "Eintrag blieb stehen (Test).") && !has("/data/sv/sdimg_C"),
          "the list could not follow: done, and said: %s", g_body);
    g_follow_fail = 0;
    /* An entry of the selection that is gone when its turn comes ends that turn early ("gone already"). run_delete therefore keeps the
       title that still waits and settles it on every way out, instead of waiting for "the next entry of the same title" (second review of
       19.12.2026). From outside the case needs the entry to vanish while the job runs: a selection that changed after the plan is refused,
       and so is a folder together with a file of its own. Both refusals are what keeps the case that rare, so they are checked here. */
    put("/data/sv/sdimg_F", "x"); put("/data/sv/sdimg_G", "x");
    g_follow_calls = 0;
    call("POST", "/api/v1/files/delete/plan", "{\"paths\":[\"/data/sv/sdimg_F\",\"/data/sv/sdimg_G\"]}");
    plan_word(word, sizeof(word));
    { char gone[512]; snprintf(gone, sizeof(gone), "%s/data/sv/sdimg_G", ROOT); unlink(gone); }
    snprintf(body, sizeof(body), "{\"paths\":[\"/data/sv/sdimg_F\",\"/data/sv/sdimg_G\"],\"confirm\":\"%s\"}", word);
    call("POST", "/api/v1/files/delete", body);
    CHECK(g_status == 409 && has("/data/sv/sdimg_F") && g_follow_calls == 0, "a selection that changed after the plan is refused: %d %s", g_status, g_body);
    put("/data/sv/sub/f", "x");
    call("POST", "/api/v1/files/delete/plan", "{\"paths\":[\"/data/sv/sub\",\"/data/sv/sub/f\"]}");
    CHECK(g_status == 400 && has("/data/sv/sub/f"), "a folder with a file of its own is no selection: %d %s", g_status, g_body);
  }

  /* 21. a new, empty text file and the bookmarks (20.12.2026, taken over from BFpilot) */
  {
    fresh();
    call("POST", "/api/v1/files/newfile", "{\"path\":\"/data/src\",\"name\":\"Notiz.txt\"}");
    CHECK(g_status == 200 && is("/data/src/Notiz.txt", "") && strstr(g_body, "\"path\":\"/data/src/Notiz.txt\""), "an empty file made: %d %s", g_status, g_body);
    call("POST", "/api/v1/files/newfile", "{\"path\":\"/data/src\",\"name\":\"Notiz.txt\"}");
    CHECK(g_status == 409 && strstr(g_body, "\"code\":\"exists\"") && strstr(g_body, "\"is_dir\":false"), "a taken name is not overwritten: %d %s", g_status, g_body);
    call("POST", "/api/v1/files/newfile", "{\"path\":\"/data/src\",\"name\":\"d\"}");
    CHECK(g_status == 409 && strstr(g_body, "\"is_dir\":true"), "a folder's name says so: %d %s", g_status, g_body);
    put("/data/src/f.txt", "NEW");
    call("POST", "/api/v1/files/newfile", "{\"path\":\"/data/src\",\"name\":\"f.txt\"}");
    CHECK(g_status == 409 && is("/data/src/f.txt", "NEW"), "an existing file keeps its text: %d", g_status);
    call("POST", "/api/v1/files/newfile", "{\"path\":\"/data/src\",\"name\":\"a/b\"}");
    CHECK(g_status == 400, "a name with a slash: %d", g_status);
    call("POST", "/api/v1/files/newfile", "{\"path\":\"/dev\",\"name\":\"x\"}");
    CHECK(g_status == 403, "nothing is made in /dev: %d", g_status);
    call("POST", "/api/v1/files/newfile", "{\"path\":\"/ntfs0/a\",\"name\":\"x.txt\"}");
    CHECK(g_status == 403 && strstr(g_body, "ntfs_no_change"), "not on NTFS: %d %s", g_status, g_body);
    call("GET", "/api/v1/files/newfile", NULL);
    CHECK(g_status == 405, "POST only: %d", g_status);

    char cmd[600];
    snprintf(cmd, sizeof(cmd), "mkdir -p '%s/data/PS5-Cooling-Center'", ROOT);
    if(system(cmd) != 0) exit(2);
    call("GET", "/api/v1/files/places", NULL);
    CHECK(g_status == 200 && strstr(g_body, "\"bookmarks\":[]"), "no bookmarks at first: %s", g_body);
    int gate_before = g_gate_in;
    call("POST", "/api/v1/files/bookmark", "{\"action\":\"add\",\"path\":\"/mnt/usb0/Spiele\"}");
    CHECK(g_status == 200 && strstr(g_body, "{\"label\":\"Spiele\",\"path\":\"/mnt/usb0/Spiele\"}"), "added with the folder's name: %d %s", g_status, g_body);
    CHECK(g_gate_in == gate_before, "a bookmark asks no drive: %d %d", gate_before, g_gate_in);
    call("POST", "/api/v1/files/bookmark", "{\"action\":\"add\",\"path\":\"/data/src\",\"label\":\"  Quelle  \"}");
    CHECK(g_status == 200 && strstr(g_body, "{\"label\":\"Quelle\",\"path\":\"/data/src\"}"), "added with its own name, trimmed: %s", g_body);
    call("POST", "/api/v1/files/bookmark", "{\"action\":\"add\",\"path\":\"/data/src\",\"label\":\"Zweimal\"}");
    CHECK(g_status == 200 && !strstr(g_body, "Zweimal") && strstr(g_body, "Quelle"), "the same path is not added twice: %s", g_body);
    call("POST", "/api/v1/files/bookmark", "{\"action\":\"add\",\"path\":\"/\"}");
    CHECK(g_status == 200 && strstr(g_body, "{\"label\":\"/\",\"path\":\"/\"}"), "the root is \"/\": %s", g_body);
    call("POST", "/api/v1/files/bookmark", "{\"action\":\"rename\",\"path\":\"/data/src\",\"label\":\"Übungen ä\"}");
    CHECK(g_status == 200 && strstr(g_body, "{\"label\":\"Übungen ä\",\"path\":\"/data/src\"}"), "renamed: %s", g_body);
    call("POST", "/api/v1/files/bookmark", "{\"action\":\"rename\",\"path\":\"/data/nicht\",\"label\":\"x\"}");
    CHECK(g_status == 404, "renaming one that is not there: %d", g_status);
    call("POST", "/api/v1/files/bookmark", "{\"action\":\"rename\",\"path\":\"/data/src\",\"label\":\"   \"}");
    CHECK(g_status == 400, "an empty name: %d", g_status);
    call("POST", "/api/v1/files/bookmark", "{\"action\":\"rename\",\"path\":\"/data/src\",\"label\":\"12345678901234567890123456789012345678901\"}");
    CHECK(g_status == 400, "41 characters: %d", g_status);
    call("POST", "/api/v1/files/bookmark", "{\"action\":\"rename\",\"path\":\"/data/src\",\"label\":\"ÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄÄ\"}");
    CHECK(g_status == 200, "40 characters of two bytes each: %d %s", g_status, g_body);
    call("POST", "/api/v1/files/bookmark", "{\"action\":\"rename\",\"path\":\"/data/src\",\"label\":\"a\\nb\"}");
    CHECK(g_status == 400, "a control character: %d", g_status);
    call("POST", "/api/v1/files/bookmark", "{\"action\":\"add\",\"path\":\"/data//x\"}");
    CHECK(g_status == 400, "a path that is not plain: %d", g_status);
    call("POST", "/api/v1/files/bookmark", "{\"action\":\"add\",\"path\":\"/data/\xff\"}");
    CHECK(g_status == 400, "a path that is no UTF-8: %d", g_status);
    call("POST", "/api/v1/files/bookmark", "{\"action\":\"move\",\"path\":\"/data\"}");
    CHECK(g_status == 400, "an unknown action: %d", g_status);
    call("GET", "/api/v1/files/bookmark", NULL);
    CHECK(g_status == 405, "POST only: %d", g_status);
    /* a folder name longer than 40 characters is cut for the label */
    call("POST", "/api/v1/files/bookmark", "{\"action\":\"add\",\"path\":\"/data/ÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖ\"}");
    CHECK(g_status == 200 && strstr(g_body, "{\"label\":\"ÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖ\",\"path\""), "a long name is cut after 40 characters: %s", g_body);
    call("POST", "/api/v1/files/bookmark", "{\"action\":\"remove\",\"path\":\"/data/ÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖÖ\"}");
    CHECK(g_status == 200 && !strstr(g_body, "Ö"), "removed: %s", g_body);
    call("POST", "/api/v1/files/bookmark", "{\"action\":\"remove\",\"path\":\"/data/gibt-es-nicht\"}");
    CHECK(g_status == 200, "removing one that is not there is no error: %d", g_status);
    /* kept over a restart, in the order they were added */
    fm_test_bm_restart();
    call("GET", "/api/v1/files/places", NULL);
    const char *a = strstr(g_body, "/mnt/usb0/Spiele"), *bq = strstr(g_body, "\"path\":\"/data/src\""), *c = strstr(g_body, "{\"label\":\"/\"");
    CHECK(a && bq && c && a < bq && bq < c, "after a restart, in order: %s", g_body);
    /* a file that is there and cannot be read now (review 22.12.2026): that is not "no bookmarks" - nothing is written over it, and it
       is read again at the next look */
    {
      char sh[1200];
      snprintf(sh, sizeof(sh), "mv '%s/data/PS5-Cooling-Center/files-bookmarks.json' '%s/data/bm.keep' && mkdir '%s/data/PS5-Cooling-Center/files-bookmarks.json'", ROOT, ROOT, ROOT);
      if(system(sh) != 0) exit(2);
      fm_test_bm_restart();
      call("POST", "/api/v1/files/bookmark", "{\"action\":\"add\",\"path\":\"/data/neu\"}");
      CHECK(g_status == 500 && strstr(g_body, "bookmark_failed") && strstr(g_body, "nicht lesen"), "a list that cannot be read is not added to: %d %s", g_status, g_body);
      call("GET", "/api/v1/files/places", NULL);
      CHECK(g_status == 200 && !strstr(g_body, "/mnt/usb0/Spiele"), "the places come without bookmarks meanwhile: %d", g_status);
      snprintf(sh, sizeof(sh), "rmdir '%s/data/PS5-Cooling-Center/files-bookmarks.json' && mv '%s/data/bm.keep' '%s/data/PS5-Cooling-Center/files-bookmarks.json'", ROOT, ROOT, ROOT);
      if(system(sh) != 0) exit(2);
      call("GET", "/api/v1/files/places", NULL);
      CHECK(strstr(g_body, "/mnt/usb0/Spiele") && strstr(g_body, "\"path\":\"/data/src\"") && !strstr(g_body, "/data/neu"), "and they are back, all of them, once the file can be read: %s", g_body);
    }
    /* at most 32 */
    char req[200];
    for(int i = 0; i < 40; i++) {
      snprintf(req, sizeof(req), "{\"action\":\"add\",\"path\":\"/data/b%d\"}", i);
      call("POST", "/api/v1/files/bookmark", req);
      if(g_status != 200) break;
    }
    CHECK(g_status == 409 && strstr(g_body, "bookmarks_full"), "full at 32: %d %s", g_status, g_body);
    /* a file that cannot be written: refused, the list in memory stays as it was */
    snprintf(cmd, sizeof(cmd), "rm -rf '%s/data/PS5-Cooling-Center'", ROOT);
    if(system(cmd) != 0) exit(2);
    call("POST", "/api/v1/files/bookmark", "{\"action\":\"remove\",\"path\":\"/data/src\"}");
    CHECK(g_status == 500 && strstr(g_body, "bookmark_failed"), "not stored: %d %s", g_status, g_body);
    call("GET", "/api/v1/files/places", NULL);
    CHECK(strstr(g_body, "\"path\":\"/data/src\"") != NULL, "and still in the list: %s", g_body);
  }

  /* 25. Stufe 2 of the file manager (20.12.2026): the largest files and folders, several entries as one TAR file, the QR code of the Vollbild-App, and the
     history line of a job with its own fields */
  {
    char cmd[2400];
    /* 25a. the largest: files sorted, folders with everything below them, a link not followed, "/" refused */
    snprintf(cmd, sizeof(cmd), "rm -rf '%s/data/lg' && mkdir -p '%s/data/lg/a/b' '%s/data/lg/c' '%s/data/lg/leer' && "
             "truncate -s 5000 '%s/data/lg/a/b/gross.bin' && truncate -s 3000 '%s/data/lg/a/mittel.bin' && truncate -s 100 '%s/data/lg/c/klein.txt' && "
             "truncate -s 4000 '%s/data/lg/oben.img' && truncate -s 900000 '%s/data/aussen.bin' && ln -s '%s/data/aussen.bin' '%s/data/lg/link.bin'",
             ROOT, ROOT, ROOT, ROOT, ROOT, ROOT, ROOT, ROOT, ROOT, ROOT, ROOT);
    if(system(cmd) != 0) exit(2);
    call("POST", "/api/v1/files/largest", "{\"path\":\"/data/lg\"}");
    CHECK(g_status == 200, "largest starts: %d %s", g_status, g_body);
    for(int k = 0; k < 300; k++) { call("GET", "/api/v1/files/largest", NULL); if(!strstr(g_body, "\"state\":\"running\"")) break; usleep(10000); }
    CHECK(strstr(g_body, "\"state\":\"done\"") != NULL, "largest ends done: %s", g_body);
    const char *f1 = strstr(g_body, "\"path\":\"/data/lg/a/b/gross.bin\",\"size\":5000"), *f2 = strstr(g_body, "\"path\":\"/data/lg/oben.img\",\"size\":4000"),
               *f3 = strstr(g_body, "\"path\":\"/data/lg/a/mittel.bin\",\"size\":3000"), *f4 = strstr(g_body, "\"path\":\"/data/lg/c/klein.txt\",\"size\":100");
    CHECK(f1 && f2 && f3 && f4 && f1 < f2 && f2 < f3 && f3 < f4, "the files, largest first: %s", g_body);
    CHECK(!strstr(g_body, "aussen.bin") && !strstr(g_body, "link.bin"), "the link is not followed: %s", g_body);
    const char *d1 = strstr(g_body, "{\"path\":\"/data/lg/a\",\"size\":8000,\"files\":2}"), *d2 = strstr(g_body, "{\"path\":\"/data/lg/a/b\",\"size\":5000,\"files\":1}"),
               *d3 = strstr(g_body, "{\"path\":\"/data/lg/c\",\"size\":100,\"files\":1}");
    CHECK(d1 && d2 && d3 && d1 < d2 && d2 < d3, "the folders count all below them, largest first: %s", g_body);
    CHECK(strstr(g_body, "\"path\":\"/data/lg/leer\",\"size\":0") != NULL && !strstr(g_body, "{\"path\":\"/data/lg\",\"size\""), "an empty folder is there, the folder walked is not: %s", g_body);
    CHECK(json_num(g_body, "files") == 4 && json_num(g_body, "bytes") == 12100 && json_num(g_body, "done_at") > 0, "the sums: %s", g_body);
    CHECK(!ps5tm_filemgr_reading(), "largest: no reader count left");
    call("POST", "/api/v1/files/largest", "{\"path\":\"/\"}");
    CHECK(g_status == 400, "the whole system is not walked: %d", g_status);
    call("POST", "/api/v1/files/largest/cancel", NULL);
    CHECK(g_status == 409, "cancel with nothing running: %d", g_status);
    g_eject_mount = "/data/lg";
    call("POST", "/api/v1/files/largest", "{\"path\":\"/data/lg\"}");
    CHECK(g_status == 409 && !ps5tm_filemgr_reading(), "no walk on a drive being ejected: %d", g_status);
    g_eject_mount = NULL;
    call("GET", "/api/v1/files/largest", NULL);
    CHECK(strstr(g_body, "gross.bin") != NULL, "a refused start leaves the last list: %s", g_body);
    /* an eject stops a running walk (ps5tm_filemgr_search_stop): slowed by a folder of many entries */
    snprintf(cmd, sizeof(cmd), "mkdir -p '%s/data/lg/viele' && cd '%s/data/lg/viele' && for i in $(seq 1 300); do mkdir d$i && : > d$i/x; done", ROOT, ROOT);
    if(system(cmd) != 0) exit(2);
    call("POST", "/api/v1/files/largest", "{\"path\":\"/data/lg\"}");
    char rootlg[600];
    snprintf(rootlg, sizeof(rootlg), "%s/data/lg", ROOT);
    g_eject_mount = "/data/lg";
    ps5tm_filemgr_search_stop("/data/lg");
    g_eject_mount = NULL;
    call("GET", "/api/v1/files/largest", NULL);
    CHECK(!strstr(g_body, "\"state\":\"running\"") && !ps5tm_filemgr_reading(), "an eject ends the walk: %s", g_body);
    (void)rootlg;

    /* 25b. a TAR file: files, a folder with an empty folder, a long name, umlauts, a link left out, two entries of the same name */
    snprintf(cmd, sizeof(cmd), "rm -rf '%s/data/tr' '%s/tarout' && mkdir -p '%s/data/tr/Ordner/leer' '%s/data/tr/zwei' '%s/tarout'", ROOT, ROOT, ROOT, ROOT, ROOT);
    if(system(cmd) != 0) exit(2);
    put("/data/tr/a.txt", "Inhalt A");
    put("/data/tr/Ordner/b.txt", "Inhalt B im Ordner");
    put("/data/tr/Äpfel & Birnen.txt", "Umlaute");
    put("/data/tr/zwei/a.txt", "das zweite a");
    char longname[200];
    memset(longname, 'n', 150);
    snprintf(longname + 150, sizeof(longname) - 150, ".txt");
    char rel[300];
    snprintf(rel, sizeof(rel), "/data/tr/Ordner/%s", longname);
    put(rel, "langer Name");
    snprintf(cmd, sizeof(cmd), "ln -s '%s/data/tr/a.txt' '%s/data/tr/Ordner/verweis'", ROOT, ROOT);
    if(system(cmd) != 0) exit(2);
    call("POST", "/api/v1/files/download/prepare", "{\"paths\":[\"/data/tr/a.txt\",\"/data/tr/Ordner\",\"/data/tr/Äpfel & Birnen.txt\",\"/data/tr/zwei/a.txt\"]}");
    CHECK(g_status == 200, "prepare: %d %s", g_status, g_body);
    char id[40], name[80];
    json_str(g_body, "id", id, sizeof(id));
    json_str(g_body, "name", name, sizeof(name));
    const long long size = json_num(g_body, "size");
    CHECK(strlen(id) == 16 && !strcmp(name, "Auswahl.tar"), "an id, and the name of entries from two folders: %s", g_body);
    CHECK(json_num(g_body, "files") == 5 && json_num(g_body, "folders") == 2 && json_num(g_body, "skipped") == 1, "counted: %s", g_body);
    CHECK(size > 0 && size % 512 == 0, "the size is whole blocks: %lld", size);
    char q[80], head[1024], tarf[600];
    snprintf(q, sizeof(q), "id=%s", id);
    snprintf(tarf, sizeof(tarf), "%s/t1.tar", ROOT);
    long long got = download_to(q, tarf, head, sizeof(head));
    char cl[64];
    snprintf(cl, sizeof(cl), "Content-Length: %lld\r\n", size);
    CHECK(got == size && strstr(head, cl) != NULL, "the file is as long as counted and said: %lld of %lld, %s", got, size, head);
    CHECK(strstr(head, "filename=\"Auswahl.tar\"") != NULL, "named: %s", head);
    snprintf(cmd, sizeof(cmd), "tar -xf '%s' -C '%s/tarout' 2>&1", tarf, ROOT);
    CHECK(system(cmd) == 0, "GNU tar reads it");
    char buf[256], tpath[700];
    struct { const char *rel, *text; } want[] = {
      { "/tarout/a.txt", "Inhalt A" }, { "/tarout/a (2).txt", "das zweite a" }, { "/tarout/Ordner/b.txt", "Inhalt B im Ordner" },
      { "/tarout/Äpfel & Birnen.txt", "Umlaute" },
    };
    for(size_t i = 0; i < sizeof(want) / sizeof(want[0]); i++) CHECK(is(want[i].rel, want[i].text), "in the TAR file: %s", want[i].rel);
    snprintf(tpath, sizeof(tpath), "/tarout/Ordner/%s", longname);
    CHECK(get(tpath, buf, sizeof(buf)) && !strcmp(buf, "langer Name"), "a name of 154 characters (pax)");
    CHECK(has("/tarout/Ordner/leer") && !has("/tarout/Ordner/verweis"), "the empty folder is there, the link is not");
    snprintf(q, sizeof(q), "id=%s", id);
    callq("/api/v1/files/download/state", q);
    CHECK(strstr(g_body, "\"state\":\"done\"") && json_num(g_body, "sent") == size && json_num(g_body, "files_done") == 5, "state done: %s", g_body);
    CHECK(!ps5tm_filemgr_reading(), "tar: no reader count left");
    /* once more: the same id sends again; a file that is shorter now is in it as it is now, and the end is filled up to the length said */
    put("/data/tr/Ordner/b.txt", "kurz");
    got = download_to(q, tarf, head, sizeof(head));
    callq("/api/v1/files/download/state", q);
    CHECK(got == size && strstr(g_body, "\"state\":\"done\""), "shorter: the length stays: %lld %s", got, g_body);
    snprintf(cmd, sizeof(cmd), "rm -rf '%s/tarout' && mkdir -p '%s/tarout' && tar -xf '%s' -C '%s/tarout'", ROOT, ROOT, tarf, ROOT);
    CHECK(system(cmd) == 0 && is("/tarout/Ordner/b.txt", "kurz") && is("/tarout/a (2).txt", "das zweite a"), "and the file reads as it is now");
    /* one that grew past the counted length: the sending ends, failed */
    put("/data/tr/Ordner/b.txt", "jetzt deutlich länger als beim Zählen, über einen Block hinaus .......................................................................................................................................................................................................................................................................................................................................................................................................................................................................................");
    got = download_to(q, tarf, head, sizeof(head));
    callq("/api/v1/files/download/state", q);
    CHECK(got < size && strstr(g_body, "\"state\":\"failed\"") && strstr(g_body, "dazugekommen oder größer"), "grown: ended: %lld %s", got, g_body);
    CHECK(!ps5tm_filemgr_reading(), "a failed tar leaves no reader count");
    /* one folder alone: named after it; a folder of 8 GiB and more: pax size, counted */
    snprintf(cmd, sizeof(cmd), "mkdir -p '%s/data/tr/gross' && truncate -s 8589934593 '%s/data/tr/gross/riesig.img'", ROOT, ROOT);
    if(system(cmd) == 0) {
      call("POST", "/api/v1/files/download/prepare", "{\"paths\":[\"/data/tr/gross\"]}");
      json_str(g_body, "name", name, sizeof(name));
      /* the folder 512; the pax header 512 + its record ("19 size=8589934593\\n", 19 bytes) in one block; the file's header 512 and its data; the end 1024 */
      const long long want_size = 512 + 512 + 512 + 512 + 8589934593LL + 511 - (8589934593LL + 511) % 512 + 1024;
      CHECK(g_status == 200 && !strcmp(name, "gross.tar") && json_num(g_body, "size") == want_size, "8 GiB and more: %s (want %lld)", g_body, want_size);
    }
    call("POST", "/api/v1/files/download/prepare", "{\"paths\":[\"/data/tr/gibtsnicht\"]}");
    CHECK(g_status == 404, "a missing entry: %d %s", g_status, g_body);
    call("POST", "/api/v1/files/download/prepare", "{\"paths\":[\"/\"]}");
    CHECK(g_status == 400, "not the whole system: %d", g_status);
    call("POST", "/api/v1/files/download/prepare", "{\"paths\":[\"/data/tr/a.txt\",\"/data/tr/a.txt\"]}");
    CHECK(g_status == 400, "not one entry twice: %d", g_status);
    call("POST", "/api/v1/files/download/prepare", "{\"paths\":[\"/data/tr/Ordner/verweis\"]}");
    CHECK(g_status == 400, "only a link: nothing to send: %d %s", g_status, g_body);
    got = download_to("id=0000000000000000", tarf, head, sizeof(head));
    CHECK(g_status == 404 && got < 0, "an unknown id: %d", g_status);
    call("POST", "/api/v1/files/download/cancel", "{\"id\":\"0000000000000000\"}");
    CHECK(g_status == 409, "cancel of one not running: %d", g_status);
    g_eject_mount = "/data/tr";
    call("POST", "/api/v1/files/download/prepare", "{\"paths\":[\"/data/tr/a.txt\"]}");
    CHECK(g_status == 409 && !ps5tm_filemgr_reading(), "no prepare on a drive being ejected: %d", g_status);
    got = download_to(q, tarf, head, sizeof(head));
    CHECK(g_status == 409 && got < 0 && !ps5tm_filemgr_reading(), "nor a sending: %d", g_status);
    g_eject_mount = NULL;

    /* 25c. the QR code of the Vollbild-App: a key, the address with it, and back */
    call("POST", "/api/v1/files/handoff", "{\"path\":\"/data/tr\",\"names\":[\"a.txt\",\"Äpfel & Birnen.txt\"]}");
    char key[40], url[200];
    json_str(g_body, "key", key, sizeof(key));
    json_str(g_body, "url", url, sizeof(url));
    char wurl[120];
    snprintf(wurl, sizeof(wurl), "http://192.0.2.7:8086/#fm=%s", key);
    CHECK(g_status == 200 && strlen(key) == 10 && !strcmp(url, wurl) && strstr(g_body, "\"svg\":\"<svg"), "handoff: %d %s", g_status, g_body);
    snprintf(q, sizeof(q), "key=%s", key);
    callq("/api/v1/files/handoff", q);
    CHECK(g_status == 200 && strstr(g_body, "\"path\":\"/data/tr\"") && strstr(g_body, "\"names\":[\"a.txt\",\"Äpfel & Birnen.txt\"]"), "and back: %s", g_body);
    callq("/api/v1/files/handoff", "key=abcdefghij");
    CHECK(g_status == 404, "an unknown key: %d", g_status);
    call("POST", "/api/v1/files/handoff", "{\"path\":\"/data/tr\",\"names\":[\"a/b\"]}");
    CHECK(g_status == 400, "a name with a slash: %d", g_status);
    call("POST", "/api/v1/files/handoff", "{\"path\":\"data\"}");
    CHECK(g_status == 400, "a path that is not one: %d", g_status);

    /* 25d. the history line of a copy: the first entry, where from, where to */
    g_hist_last[0] = 0;
    snprintf(cmd, sizeof(cmd), "rm -rf '%s/data/hz' && mkdir -p '%s/data/hz'", ROOT, ROOT);
    if(system(cmd) != 0) exit(2);
    call("POST", "/api/v1/files/copy", "{\"paths\":[\"/data/tr/a.txt\",\"/data/tr/zwei\"],\"dest\":\"/data/hz\"}");
    for(int i = 0; i < 500 && ps5tm_filemgr_busy(); i++) usleep(10000);
    for(int i = 0; i < 100 && !g_hist_last[0]; i++) usleep(10000);
    CHECK(strstr(g_hist_last, "files_copy|2 Einträge|nach /data/hz|done||") == g_hist_last, "the line: %s", g_hist_last);
    CHECK(strstr(g_hist_last, "\"first\":\"a.txt\"") && strstr(g_hist_last, "\"items\":2") && strstr(g_hist_last, "\"dest\":\"/data/hz\""), "its fields: %s", g_hist_last);
  }

  /* 26. the saved passwords of the network connections: neither shown nor handed out nor carried off, by no name (review 30.12.2026) */
  {
    char cmd[1200], q[300];
    snprintf(cmd, sizeof(cmd), "mkdir -p '%s/data/PS5-Cooling-Center' '%s/data/away' && printf '{\"password\":\"geheim\"}' > '%s/data/PS5-Cooling-Center/files-network.json'"
             " && echo ok > '%s/data/PS5-Cooling-Center/config.json'", ROOT, ROOT, ROOT, ROOT);
    if(system(cmd) != 0) exit(2);
    snprintf(cmd, sizeof(cmd), "ln '%s/data/PS5-Cooling-Center/files-network.json' '%s/data/away/other-name.json'", ROOT, ROOT);
    if(system(cmd) != 0) exit(2);
    static const char *const k_route[] = { "/api/v1/files/view", "/api/v1/files/download" };
    static const char *const k_name[] = { "path=/data/PS5-Cooling-Center/files-network.json", "path=/data/away/other-name.json" };
    for(int r = 0; r < 2; r++)
      for(int k = 0; k < 2; k++) {
        snprintf(q, sizeof(q), "%s", k_name[k]);
        callq(k_route[r], q);
        CHECK(g_status == 403 && !strstr(g_body, "geheim"), "%s %s: %d %s", k_route[r], q, g_status, g_body);
      }
    callq("/api/v1/files/view", "path=/data/PS5-Cooling-Center/config.json");
    CHECK(g_status != 403, "its neighbour is shown: %d %s", g_status, g_body);
    call("POST", "/api/v1/files/copy", "{\"paths\":[\"/data/PS5-Cooling-Center/files-network.json\"],\"dest\":\"/data/away\"}");
    CHECK(g_status == 403, "a copy of the file: %d", g_status);
    call("POST", "/api/v1/files/move", "{\"paths\":[\"/data/PS5-Cooling-Center\"],\"dest\":\"/data/away\"}");
    CHECK(g_status == 403, "a move of its folder: %d", g_status);
    call("POST", "/api/v1/files/rename", "{\"path\":\"/data/PS5-Cooling-Center\",\"name\":\"x\"}");
    CHECK(g_status == 403, "a new name for its folder: %d", g_status);
    call("POST", "/api/v1/files/rename", "{\"path\":\"/data/PS5-Cooling-Center/files-network.json\",\"name\":\"x\"}");
    CHECK(g_status == 403, "a new name for the file: %d", g_status);
    call("POST", "/api/v1/files/copy", "{\"paths\":[\"/data/PS5-Cooling-Center\"],\"dest\":\"/data/away\"}");
    for(int i = 0; i < 500 && ps5tm_filemgr_busy(); i++) usleep(10000);
    callq("/api/v1/files/job", "");
    CHECK(strstr(g_body, "nicht mitkopiert") && !strstr(g_body, "Einträge wurden ausgelassen"), "said at the end: %s", g_body);
    char p[400];
    snprintf(p, sizeof(p), "%s/data/away/PS5-Cooling-Center/config.json", ROOT);
    CHECK(access(p, F_OK) == 0, "the rest of the folder is copied");
    snprintf(p, sizeof(p), "%s/data/away/PS5-Cooling-Center/files-network.json", ROOT);
    CHECK(access(p, F_OK) != 0, "without the passwords");
  }

  printf("%d checks passed, %d failed\n", g_ok, g_fail);
  return g_fail ? 1 : 0;
}
