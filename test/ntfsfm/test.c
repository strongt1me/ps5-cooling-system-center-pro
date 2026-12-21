/* Host test of NTFS sticks in the file manager (23.11.2026): the real src/filemgr.c (with fm_ntfs.inc), src/ntfsvol.c and the driver of
 * PS5-NTFS-BROWSER (src/third_party/ntfsb) on NTFS images made by mkntfs; the console's side is a folder of its own (FM_ROOT). It asks
 * the file manager what the pages ask: places, listing, a new folder, uploads with taken names, download and view, copy and move in both
 * directions, delete with its plan, the refusals (rename, edit, replace), eject, and a drive that cannot be written. run.sh then reads
 * the image with ntfs-3g's own tools (ntfsls, ntfscat, ntfsresize --check), which must find exactly what this test wrote. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cJSON.h"
#include "ntfsvol.h"
#include "ps5tm.h"

/* ---- what filemgr.c asks of the rest of the app */
int ps5tm_ampr_busy(void) { return 0; }
int ps5tm_disc_busy(void) { return 0; }
int ps5tm_usbeject_busy(void) { return 0; }
int ps5tm_usbeject_blocked(void) { return 0; }
int ps5tm_usbeject_path_ok(const char *mount) { return mount && !strncmp(mount, "/mnt/usb", 8); }
int ps5tm_usbeject_covers(const char *path) { (void)path; return 0; }
int ps5tm_usbeject_settling(const char *path) { (void)path; return 0; }
/* the titles of games (gamestate.c): on NTFS only the system's records are asked; the stub knows one game */
static int g_param_reads;
int ps5tm_title_from_param(const char *path, char *name, size_t name_len) { (void)path; (void)name_len; name[0] = 0; g_param_reads++; return -1; }
int ps5tm_title_installed(const char *title_id, char *name, size_t name_len) {
  snprintf(name, name_len, "%s", strcmp(title_id, "PPSA01325") ? "" : "Lantern Pass");
  return name[0] ? 0 : -1;
}
int ps5tm_drive_enter(const char *path) { (void)path; return -1; }
void ps5tm_drive_leave(int token) { (void)token; }
/* imgundo.c (tested itself in test/imgjournal): the .undo beside a .ffpfs is the whole image, taking the change back puts it in place */
int ps5tm_image_undo_there(const char *path) {
  char u[1200];
  struct stat st;
  const size_t n = strlen(path);
  snprintf(u, sizeof(u), "%s.undo", path);
  return n > 6 && !strcmp(path + n - 6, ".ffpfs") && lstat(u, &st) == 0;
}
/* the console's save list after a delete (savebackup.c): no saves on an NTFS drive */
int ps5tm_saves_title_of(const char *path, char *key, size_t n) { (void)path; (void)key; (void)n; return 0; }
int ps5tm_saves_rows_follow(const char *path, char *note, size_t n) { (void)path; if(n) note[0] = 0; return 0; }
int ps5tm_image_settle(const char *path, char *why, size_t n) {
  char u[1200];
  if(n) why[0] = 0;
  snprintf(u, sizeof(u), "%s.undo", path);
  return ps5tm_image_undo_there(path) ? rename(u, path) : 0;
}
int ps5tm_path_drive_present(const char *path);   /* sysinfo.c in the app: the test's drives are always there */
int ps5tm_path_drive_present(const char *path) { (void)path; return 1; }
int ps5tm_jobs_busy_except(int self, int flags, char *why, size_t n) { (void)self; (void)flags; (void)why; (void)n; return 0; }
unsigned ps5tm_pkg_drives(ps5tm_pkgdrive_t *out, unsigned max) { (void)out; (void)max; return 0; }
/* what a file is for (fm_open.inc, 21.12.2026): the work behind it is tested in test/paycopy and test/pkgadd; here only that the right file arrives */
static char g_open_call[1400];
static int g_open_status = 200;
int ps5tm_payload_start_file(const char *dir, const char *name, ps5tm_payload_result_t *r) {
  memset(r, 0, sizeof(*r)); snprintf(g_open_call, sizeof(g_open_call), "start|%s|%s", dir, name); r->bytes = 5; snprintf(r->code, sizeof(r->code), "busy"); return g_open_status;
}
int ps5tm_payload_copy_file(const char *dir, const char *name, int replace, ps5tm_payload_result_t *r) {
  memset(r, 0, sizeof(*r)); snprintf(g_open_call, sizeof(g_open_call), "add|%s|%s|%d", dir, name, replace); r->bytes = 5; snprintf(r->code, sizeof(r->code), "exists"); return g_open_status;
}
int ps5tm_pkgscan_add(const char *path, char id[17], char *err, size_t n) { (void)err; (void)n; snprintf(g_open_call, sizeof(g_open_call), "pkg|%s", path); snprintf(id, 17, "0123456789abcdef"); return 0; }
int ps5tm_pkgscan_find(const char *id, ps5tm_pkg_t *out) { (void)id; memset(out, 0, sizeof(*out)); out->icon_size = 9; return 0; }
/* a job's thread calls this right after it pinned its drives (filemgr.c job_thread): the test holds a job there with g_gate, to hand the drives
   over at that very moment (19.12.2026) */
static int g_gate;
void ps5tm_powerguard_hold(void) { while(__atomic_load_n(&g_gate, __ATOMIC_ACQUIRE)) usleep(1000); }
void ps5tm_powerguard_release(void) {}
void ps5tm_hist_add(const char *k, const char *t, const char *d, const char *r, const char *e, uint64_t b, uint64_t ms) {
  (void)k; (void)t; (void)d; (void)r; (void)e; (void)b; (void)ms;
}
/* the history line with the fields of the file manager's "Ergebnisse", its QR code for the browser (20.12.2026): not looked at here */
void ps5tm_hist_add_more(const char *k, const char *t, const char *d, const char *r, const char *e, uint64_t b, uint64_t ms, struct cJSON *more) {
  (void)k; (void)t; (void)d; (void)r; (void)e; (void)b; (void)ms;
  cJSON_Delete(more);
}
int ps5tm_web_url(char *out, size_t n) { snprintf(out, n, "http://192.0.2.7:8086/"); return 0; }
int ps5tm_qr_svg(const char *text, char *out, size_t n) { snprintf(out, n, "<svg data-text=\"%s\"/>", text); return 0; }
static int g_verbose;
void ps5tm_log(const char *level, const char *code, const char *fmt, ...) {
  if(!g_verbose) return;
  va_list ap;
  va_start(ap, fmt);
  printf("  [%s %s] ", level, code);
  vprintf(fmt, ap);
  printf("\n");
  va_end(ap);
}
uint64_t ps5tm_mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}
int ps5tm_thread_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *x) { return pthread_create(t, a, f, x); }

static int g_status;
static char g_body[65536];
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
#define CHECK(c, ...) do { if(c) g_ok++; else { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n   answer %d: %.400s\n", g_status, g_body); } } while(0)

static const char *ROOT = FM_ROOT;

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

/* A GET whose answer goes straight to the socket (download, view): what came out, in out. */
static size_t
fetch(const char *path, const char *query, char *out, size_t n) {
  int sv[2];
  if(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) exit(2);
  ps5tm_request_t req;
  memset(&req, 0, sizeof(req));
  snprintf(req.method, sizeof(req.method), "GET");
  snprintf(req.path, sizeof(req.path), "%s", path);
  snprintf(req.query, sizeof(req.query), "%s", query);
  g_status = 0;
  g_body[0] = 0;
  ps5tm_filemgr_api(sv[1], &req);
  close(sv[1]);
  size_t got = 0;
  ssize_t r;
  while(got + 1 < n && (r = read(sv[0], out + got, n - 1 - got)) > 0) got += (size_t)r;
  out[got] = 0;
  close(sv[0]);
  return got;
}

static int
upload(const char *query, const char *body) {
  size_t len = strlen(body);
  g_status = 0;
  g_body[0] = 0;
  ps5tm_filemgr_receive_upload(-1, query, body, len, len);   /* all of the body came with the headers */
  return g_status;
}

static void
wait_job(void) {
  for(int i = 0; i < 3000 && ps5tm_filemgr_busy(); i++) usleep(10000);
  callq("/api/v1/files/job", "");
}

static int
transfer(const char *what, const char *src, const char *dest, const char *conflict) {
  char body[1024];
  if(conflict) snprintf(body, sizeof(body), "{\"paths\":[\"%s\"],\"dest\":\"%s\",\"conflict\":\"%s\"}", src, dest, conflict);
  else snprintf(body, sizeof(body), "{\"paths\":[\"%s\"],\"dest\":\"%s\"}", src, dest);
  call("POST", what, body);
  int st = g_status;
  if(st == 200) wait_job();
  return st;
}

/* delete with its plan, as the page does it: the plan's token goes back with the same list */
static int
delete_path(const char *p) {
  char body[512];
  snprintf(body, sizeof(body), "{\"paths\":[\"%s\"]}", p);
  call("POST", "/api/v1/files/delete/plan", body);
  if(g_status != 200) return g_status;
  const char *c = strstr(g_body, "\"confirm\":\"");
  if(!c) return -1;
  char tok[40];
  snprintf(tok, sizeof(tok), "%.32s", c + 11);
  snprintf(body, sizeof(body), "{\"paths\":[\"%s\"],\"confirm\":\"%s\"}", p, tok);
  call("POST", "/api/v1/files/delete", body);
  int st = g_status;
  if(st == 200) wait_job();
  return st;
}

static void
put_file(const char *rel, const char *data, size_t len) {
  char p[512], cmd[700];
  snprintf(p, sizeof(p), "%s%s", ROOT, rel);
  snprintf(cmd, sizeof(cmd), "mkdir -p \"$(dirname '%s')\"", p);
  if(system(cmd) != 0) exit(2);
  FILE *f = fopen(p, "wb");
  if(!f || fwrite(data, 1, len, f) != len) exit(2);
  fclose(f);
}

static char *
read_file(const char *rel, size_t *len) {
  char p[512];
  snprintf(p, sizeof(p), "%s%s", ROOT, rel);
  FILE *f = fopen(p, "rb");
  if(!f) return NULL;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  char *b = malloc((size_t)n + 1);
  if(!b || fread(b, 1, (size_t)n, f) != (size_t)n) exit(2);
  fclose(f);
  b[n] = 0;
  *len = (size_t)n;
  return b;
}

static int
exists(const char *rel) {
  char p[512];
  struct stat st;
  snprintf(p, sizeof(p), "%s%s", ROOT, rel);
  return lstat(p, &st) == 0;
}

static int has(const char *s) { return strstr(g_body, s) != NULL; }
#include "unpack.inc"

/* an upload of 1 MB onto the stick that reads its body from a connection (the hand-over test below) */
static void *
upload_thread(void *arg) {
  const int fd = *(const int *)arg;
  ps5tm_filemgr_receive_upload(fd, "path=%2Fntfs0&name=halb.bin", "u", 1, 1024 * 1024);
  return NULL;
}

int
main(int argc, char **argv) {
  if(argc < 4) { fprintf(stderr, "usage: test <writable image> <read-only image> <disk with an MBR partition>\n"); return 2; }
  g_verbose = getenv("NTFS_TEST_VERBOSE") != NULL;
  char cmd[700];
  snprintf(cmd, sizeof(cmd), "rm -rf '%s' && mkdir -p '%s/data'", ROOT, ROOT);
  if(system(cmd) != 0) return 2;
  ps5tm_ntfs_add_source(argv[1]);
  ps5tm_ntfs_add_source(argv[2]);
  ps5tm_ntfs_add_source(argv[3]);

  /* a big file over several 1-MB steps of a copy, and one with a name NTFS cannot hold */
  size_t big_len = 3 * 1024 * 1024 + 12345;
  char *big = malloc(big_len);
  for(size_t i = 0; i < big_len; i++) big[i] = (char)(i * 131 + (i >> 9));
  put_file("/data/src/big.bin", big, big_len);
  put_file("/data/src/sub/klein.txt", "klein", 5);
  put_file("/data/src/weird:name?.txt", "w", 1);

  /* places */
  callq("/api/v1/files/places", "");
  CHECK(g_status == 200 && has("\"path\":\"/ntfs0\"") && has("ntfs0 (NTFS · PS5TEST)") && has("\"fs\":\"ntfs\""), "places: ntfs0");
  CHECK(has("\"path\":\"/ntfs1\""), "places: ntfs1 (the read-only image)");
  CHECK(has("ntfs2 (NTFS · MITMBR)"), "places: ntfs2, found through the MBR partition table of a whole disk");

  /* the partitioned disk, as Windows formats a stick: writable like the others */
  call("POST", "/api/v1/files/mkdir", "{\"path\":\"/ntfs2\",\"name\":\"Partition\"}");
  CHECK(g_status == 200, "mkdir on the partition");
  CHECK(upload("path=%2Fntfs2%2FPartition&name=p.txt", "auf der Partition") == 200, "upload onto the partition");

  /* listing the empty root */
  callq("/api/v1/files/list", "path=%2Fntfs0");
  CHECK(g_status == 200 && has("\"fs\":\"ntfs\"") && has("\"renamable\":false") && has("\"writable\":true") && has("\"parent\":\"\""),
        "list of the root");

  /* a new folder, taken, and one with a name NTFS cannot hold */
  call("POST", "/api/v1/files/mkdir", "{\"path\":\"/ntfs0\",\"name\":\"Spiele\"}");
  CHECK(g_status == 200 && has("\"path\":\"/ntfs0/Spiele\""), "mkdir");
  call("POST", "/api/v1/files/mkdir", "{\"path\":\"/ntfs0\",\"name\":\"SPIELE\"}");
  CHECK(g_status == 409, "mkdir of a taken name (NTFS ignores case)");
  call("POST", "/api/v1/files/mkdir", "{\"path\":\"/ntfs0\",\"name\":\"a:b\"}");
  CHECK(g_status == 200 && has("\"path\":\"/ntfs0/a_b\""), "mkdir with an adjusted name");
  /* device names Windows refuses, also COM0/LPT0 and the superscript ones (24.11.2026, upstream PR #20) */
  call("POST", "/api/v1/files/mkdir", "{\"path\":\"/ntfs0\",\"name\":\"COM0\"}");
  CHECK(g_status == 200 && has("\"path\":\"/ntfs0/_COM0\""), "mkdir COM0 becomes _COM0: %s", g_body);
  call("POST", "/api/v1/files/mkdir", "{\"path\":\"/ntfs0\",\"name\":\"lpt\xC2\xB9.txt\"}");
  CHECK(g_status == 200 && has("\"path\":\"/ntfs0/_lpt\xC2\xB9.txt\""), "mkdir LPT¹.txt becomes _LPT¹.txt: %s", g_body);
  /* a NUL in the JSON body never cuts a path short (24.11.2026, upstream PR #14) */
  call("POST", "/api/v1/files/mkdir", "{\"path\":\"/ntfs0/Spiele\\u0000/x\",\"name\":\"neu\"}");
  CHECK(g_status == 400, "a \\u0000 in the body is refused: %d", g_status);

  /* uploads and taken names */
  CHECK(upload("path=%2Fntfs0%2FSpiele&name=notiz.txt", "Hallo NTFS") == 200, "upload");
  CHECK(upload("path=%2Fntfs0%2FSpiele&name=notiz.txt", "zweite") == 409 && has("\"code\":\"exists\""), "upload of a taken name asks");
  CHECK(upload("path=%2Fntfs0%2FSpiele&name=notiz.txt&conflict=replace", "zweite") == 409 && has("no_replace"), "upload: no replacing on NTFS");
  CHECK(upload("path=%2Fntfs0%2FSpiele&name=notiz.txt&conflict=keep", "zweite") == 200 && has("notiz (2).txt"), "upload: keep both");
  CHECK(upload("path=%2Fntfs0%2FSpiele&name=notiz.txt&conflict=skip", "dritte") == 200 && has("\"skipped\":true"), "upload: skip");

  /* the search on the stick (25.11.2026): from the root, below folders, case ignored */
  call("POST", "/api/v1/files/search", "{\"path\":\"/ntfs0\",\"q\":\"NOTIZ\"}");
  CHECK(g_status == 200, "search on NTFS starts: %d %s", g_status, g_body);
  for(int k = 0; k < 300; k++) {
    call("GET", "/api/v1/files/search", NULL);
    if(!has("\"state\":\"running\"")) break;
    usleep(10000);
  }
  CHECK(has("\"state\":\"done\"") && has("\"path\":\"/ntfs0/Spiele/notiz.txt\"") && has("\"path\":\"/ntfs0/Spiele/notiz (2).txt\""),
        "search on NTFS finds both files: %s", g_body);
  CHECK(!ps5tm_filemgr_reading(), "search on NTFS: no reader count left");

  /* the game of a folder named after a title ID (25.11.2026): on NTFS from the system's records only, nothing on the stick read for it */
  call("POST", "/api/v1/files/mkdir", "{\"path\":\"/ntfs0\",\"name\":\"PPSA01325\"}");
  CHECK(g_status == 200, "mkdir PPSA01325: %s", g_body);
  callq("/api/v1/files/list", "path=%2Fntfs0");
  CHECK(has("\"title\":\"Lantern Pass\"") && g_param_reads == 0, "an NTFS folder names its game (%d param reads): %s", g_param_reads, g_body);

  /* download, view, size */
  char out[8192];
  fetch("/api/v1/files/download", "path=%2Fntfs0%2FSpiele%2Fnotiz.txt", out, sizeof(out));
  CHECK(strstr(out, "Content-Length: 10\r\n") && strstr(out, "\r\n\r\nHallo NTFS"), "download: %.200s", out);
  fetch("/api/v1/files/view", "path=%2Fntfs0%2FSpiele%2Fnotiz%20(2).txt", out, sizeof(out));
  CHECK(strstr(out, "text/plain") && strstr(out, "\r\n\r\nzweite"), "view: %.200s", out);
  callq("/api/v1/files/size", "path=%2Fntfs0%2FSpiele");
  CHECK(g_status == 200 && has("\"files\":2") && has("\"bytes\":16"), "size");

  /* copy console -> NTFS: names adjusted, bytes the same (read back over NTFS below) */
  CHECK(transfer("/api/v1/files/copy", "/data/src", "/ntfs0/Spiele", NULL) == 200, "copy to NTFS starts");
  CHECK(has("\"state\":\"done\""), "copy to NTFS done");
  callq("/api/v1/files/list", "path=%2Fntfs0%2FSpiele%2Fsrc");
  CHECK(has("\"name\":\"big.bin\"") && has("\"name\":\"sub\"") && has("\"name\":\"weird_name_.txt\""), "copied tree on NTFS");

  /* copy NTFS -> console: the same bytes come back */
  CHECK(transfer("/api/v1/files/copy", "/ntfs0/Spiele/src", "/data/back", NULL) == 403, "no copy into a folder that is not there");
  call("POST", "/api/v1/files/mkdir", "{\"path\":\"/data\",\"name\":\"back\"}");
  CHECK(transfer("/api/v1/files/copy", "/ntfs0/Spiele/src", "/data/back", NULL) == 200 && has("\"state\":\"done\""), "copy from NTFS");
  size_t l = 0;
  char *b = read_file("/data/back/src/big.bin", &l);
  CHECK(b && l == big_len && !memcmp(b, big, big_len), "big.bin read back from NTFS is the same (%zu bytes)", l);
  free(b);
  b = read_file("/data/back/src/sub/klein.txt", &l);
  CHECK(b && l == 5 && !memcmp(b, "klein", 5), "klein.txt read back");
  free(b);

  /* taken names when copying onto NTFS */
  CHECK(transfer("/api/v1/files/copy", "/data/src", "/ntfs0/Spiele", NULL) == 409 && has("\"code\":\"exists\""), "copy of a taken name asks");
  CHECK(transfer("/api/v1/files/copy", "/data/src", "/ntfs0/Spiele", "replace") == 409 && has("ersetzt die App nichts"), "no replace on NTFS");
  /* entries of one name in the selection (review 16.12.2026): onto the drive each gets a name of its own, and a move from it to the console with
     "Ersetzen" never replaces one with the other */
  put_file("/data/tw/a/s.dat", "AAA", 3);
  put_file("/data/tw/b/S.dat", "BBB", 3);
  put_file("/data/tw/z/s.dat", "ZZZ", 3);
  call("POST", "/api/v1/files/mkdir", "{\"path\":\"/ntfs0/Spiele\",\"name\":\"tw\"}");
  CHECK(transfer("/api/v1/files/copy", "/data/tw/a/s.dat\",\"/data/tw/b/S.dat", "/ntfs0/Spiele/tw", NULL) == 200 && has("\"state\":\"done\""), "two of one name onto NTFS: %s", g_body);
  CHECK(transfer("/api/v1/files/move", "/ntfs0/Spiele/tw/s.dat\",\"/data/tw/a/s.dat", "/data/tw/z", "replace") == 200 && has("\"state\":\"done\"") &&
          has("1 Eintrag heißt wie ein anderer der Auswahl; er liegt"), "moved together with \"Ersetzen\": %s", g_body);
  {
    char p1[600], c1[8] = "", c2[8] = "";
    snprintf(p1, sizeof(p1), "%s/data/tw/z/s.dat", ROOT);
    FILE *f1 = fopen(p1, "rb");
    if(f1) { (void)!fread(c1, 1, 3, f1); fclose(f1); }
    snprintf(p1, sizeof(p1), "%s/data/tw/z/s (2).dat", ROOT);
    f1 = fopen(p1, "rb");
    if(f1) { (void)!fread(c2, 1, 3, f1); fclose(f1); }
    CHECK(!strcmp(c1, "AAA") && !strcmp(c2, "AAA"), "both are there: '%s' '%s'", c1, c2);
  }
  CHECK(delete_path("/ntfs0/Spiele/tw"), "tidied up");
  CHECK(transfer("/api/v1/files/copy", "/data/src", "/ntfs0/Spiele", "keep") == 200 && has("\"state\":\"done\""), "keep both");
  callq("/api/v1/files/list", "path=%2Fntfs0%2FSpiele");
  CHECK(has("\"name\":\"src (2)\""), "src (2) made");
  CHECK(transfer("/api/v1/files/copy", "/data/src", "/ntfs0/Spiele", "skip") == 200 && has("blieben unverändert"), "skip");

  /* an image with a change that broke off goes back first, also on the way to an NTFS drive (17.12.2026: the half-written one went there, the original
     was deleted and its .undo stayed behind alone) */
  put_file("/data/im/g.ffpfs", "HALF", 4);
  put_file("/data/im/g.ffpfs.undo", "WHOLE", 5);
  CHECK(transfer("/api/v1/files/move", "/data/im/g.ffpfs", "/ntfs0", NULL) == 200 && has("\"state\":\"done\""), "image to NTFS: %s", g_body);
  CHECK(!exists("/data/im/g.ffpfs") && !exists("/data/im/g.ffpfs.undo"), "nothing of the image stays behind");
  CHECK(transfer("/api/v1/files/move", "/ntfs0/g.ffpfs", "/data/im", NULL) == 200 && has("\"state\":\"done\""), "image back: %s", g_body);
  b = read_file("/data/im/g.ffpfs", &l);
  CHECK(b && l == 5 && !memcmp(b, "WHOLE", 5), "the image went whole onto the NTFS drive");
  free(b);

  /* move console -> NTFS -> console */
  put_file("/data/mv/m.txt", "move me", 7);
  CHECK(transfer("/api/v1/files/move", "/data/mv", "/ntfs0", NULL) == 200 && has("\"state\":\"done\""), "move to NTFS");
  CHECK(!exists("/data/mv"), "the original went after the move");
  callq("/api/v1/files/list", "path=%2Fntfs0%2Fmv");
  CHECK(g_status == 200 && has("\"name\":\"m.txt\""), "moved folder on NTFS");
  CHECK(transfer("/api/v1/files/move", "/ntfs0/mv", "/data", NULL) == 200 && has("\"state\":\"done\""), "move from NTFS");
  b = read_file("/data/mv/m.txt", &l);
  CHECK(b && l == 7 && !memcmp(b, "move me", 7), "m.txt back on the console");
  free(b);
  callq("/api/v1/files/list", "path=%2Fntfs0%2Fmv");
  CHECK(g_status == 404, "the NTFS original went after the move");

  /* refusals */
  call("POST", "/api/v1/files/rename", "{\"path\":\"/ntfs0/Spiele/notiz.txt\",\"name\":\"x.txt\"}");
  CHECK(g_status == 403 && has("ntfs_no_rename"), "no rename on NTFS");
  {
    ps5tm_request_t req;
    memset(&req, 0, sizeof(req));
    snprintf(req.method, sizeof(req.method), "POST");
    snprintf(req.path, sizeof(req.path), "/api/v1/files/write");
    snprintf(req.query, sizeof(req.query), "path=%%2Fntfs0%%2FSpiele%%2Fnotiz.txt");
    req.body = (char *)"neu";
    req.body_len = 3;
    ps5tm_filemgr_api(0, &req);
    CHECK(g_status == 403 && has("ntfs_no_change"), "no editing on NTFS");
  }
  call("POST", "/api/v1/files/delete/plan", "{\"paths\":[\"/ntfs0\"]}");
  CHECK(g_status == 403, "the drive itself is not deleted");

  /* delete with its plan */
  CHECK(delete_path("/ntfs0/Spiele/src (2)") == 200 && has("\"state\":\"done\""), "delete a folder on NTFS");
  callq("/api/v1/files/list", "path=%2Fntfs0%2FSpiele");
  CHECK(!has("src (2)") && has("\"name\":\"src\""), "deleted, the rest stays");
  CHECK(delete_path("/ntfs0/a_b") == 200, "delete an empty folder");

  /* the read-only drive: the first write finds it cannot be opened for writing, and says so afterwards (skipped as root) */
  if(geteuid() != 0) {
    call("POST", "/api/v1/files/mkdir", "{\"path\":\"/ntfs1\",\"name\":\"neu\"}");
    CHECK(g_status >= 400 && g_status != 404, "mkdir on a drive that cannot be written is refused");
    callq("/api/v1/files/list", "path=%2Fntfs1");
    CHECK(g_status == 200 && has("\"writable\":false") && has("nicht zum Schreiben"), "the drive says why it is read-only");
    CHECK(transfer("/api/v1/files/copy", "/data/src/sub", "/ntfs1", NULL) == 403, "no copy onto it");
  }

  /* a Kraken Mount sent by hand that mounts NTFS sticks itself (19.12.2026, src/kraken.c ntfs_foreign_look): the drives are let go, one in use
     at a later call; meanwhile no place, no new step and no look takes one up, and the places say why; afterwards the next look takes them up */
  {
    const char *rest = NULL;
    ps5tm_ntfsvol_t *held = ps5tm_ntfs_get("/ntfs2/Partition", &rest);
    CHECK(held != NULL, "yield: a step holds ntfs2");
    ps5tm_ntfs_yield(1);
    CHECK(ps5tm_ntfs_yielding(), "yield: on");
    callq("/api/v1/files/places", "");
    CHECK(g_status == 200 && has("\"ntfs_kraken\":true") && !has("\"path\":\"/ntfs"), "yield: no NTFS place, and the reason");
    callq("/api/v1/files/list", "path=%2Fntfs0%2FSpiele");
    CHECK(g_status >= 400 && has("Kraken Mount"), "yield: a new step on NTFS is refused with the reason");
    ps5tm_ntfs_scan(1);
    callq("/api/v1/files/places", "");
    CHECK(!has("\"path\":\"/ntfs"), "yield: a look takes no drive up");
    CHECK(held && ps5tm_ntfs_handle(held) != NULL, "yield: the step keeps its drive until it ends");
    ps5tm_ntfs_put(held);
    ps5tm_ntfs_yield(1);                               /* the next call of the watcher: now ntfs2 goes too */
    ps5tm_ntfs_yield(0);
    CHECK(!ps5tm_ntfs_yielding(), "yield: off");
    ps5tm_ntfs_scan(1);
    callq("/api/v1/files/places", "");
    CHECK(has("\"path\":\"/ntfs0\"") && has("\"path\":\"/ntfs2\"") && !has("ntfs_kraken"), "after the yield the drives are back");
    callq("/api/v1/files/list", "path=%2Fntfs0%2FSpiele");
    CHECK(g_status == 200 && has("notiz.txt"), "after the yield what was written before is there");
    callq("/api/v1/files/list", "path=%2Fntfs2%2FPartition");
    CHECK(g_status == 200 && has("p.txt"), "after the yield the drive that was in use is back with its files");
  }

  /* A job that began before the hand-over (Slim 19.12.2026). Reading off a stick: it keeps its drive to the end (a copy of two entries lost the
     second one, "ist nicht mehr da"), and the drive goes to the Kraken Mount as soon as it ends. Writing onto one: it stops at once, as with
     "Abbrechen", and says why. The job is held right after it pinned its drives (g_gate), and the watcher's two calls (kraken.c) come then. */
  {
    CHECK(ps5tm_filemgr_ntfs_taken() == 0, "taken: nothing runs, nothing to stop");
    call("POST", "/api/v1/files/mkdir", "{\"path\":\"/data\",\"name\":\"vomstick\"}");
    __atomic_store_n(&g_gate, 1, __ATOMIC_RELEASE);
    call("POST", "/api/v1/files/copy", "{\"paths\":[\"/ntfs0/Spiele/notiz.txt\",\"/ntfs0/Spiele/src\"],\"dest\":\"/data/vomstick\"}");
    CHECK(g_status == 200, "a copy of two entries off the stick starts: %d", g_status);
    CHECK(ps5tm_filemgr_ntfs_taken() == 0, "taken: a copy off the stick reads on");
    ps5tm_ntfs_yield(1);
    __atomic_store_n(&g_gate, 0, __ATOMIC_RELEASE);
    wait_job();
    CHECK(has("\"state\":\"done\""), "the copy off the stick ends with all entries during the hand-over");
    size_t l1 = 0, l2 = 0;
    char *n1 = read_file("/data/vomstick/notiz.txt", &l1), *n2 = read_file("/data/vomstick/src/big.bin", &l2);
    CHECK(n1 && l1 == 10 && !memcmp(n1, "Hallo NTFS", 10), "the first entry came over");
    CHECK(n2 && l2 == big_len && !memcmp(n2, big, big_len), "the second entry came over whole (before: \"ist nicht mehr da\")");
    free(n1);
    free(n2);
    callq("/api/v1/files/places", "");
    CHECK(!has("\"path\":\"/ntfs"), "the drive went to the Kraken Mount as soon as the job ended");
    const char *rest = NULL;
    CHECK(ps5tm_ntfs_get("/ntfs0/Spiele", &rest) == NULL, "after the job no step gets the drive");

    /* a copy onto the stick is stopped before it writes, and says why; the target stays as it was */
    ps5tm_ntfs_yield(0);
    ps5tm_ntfs_scan(1);
    __atomic_store_n(&g_gate, 1, __ATOMIC_RELEASE);
    call("POST", "/api/v1/files/copy", "{\"paths\":[\"/data/src/sub\"],\"dest\":\"/ntfs0/Spiele\"}");
    CHECK(g_status == 200, "a copy onto the stick starts: %d", g_status);
    CHECK(ps5tm_filemgr_ntfs_taken() == 1, "taken: a copy onto the stick is stopped");
    CHECK(ps5tm_filemgr_ntfs_taken() == 0, "taken: only once");
    ps5tm_ntfs_yield(1);
    __atomic_store_n(&g_gate, 0, __ATOMIC_RELEASE);
    wait_job();
    CHECK(has("\"state\":\"cancelled\"") && has("hat die NTFS-Laufwerke übernommen") && has("Abgebrochen"), "the stopped copy says why");
    ps5tm_ntfs_yield(0);
    ps5tm_ntfs_scan(1);
    callq("/api/v1/files/list", "path=%2Fntfs0%2FSpiele");
    CHECK(g_status == 200 && !has("\"name\":\"sub\""), "nothing of the stopped copy is on the stick");

    /* a delete on the stick is stopped too; the file stays */
    CHECK(upload("path=%2Fntfs0&name=weg.txt", "bleibt erst") == 200, "a file to delete");
    call("POST", "/api/v1/files/delete/plan", "{\"paths\":[\"/ntfs0/weg.txt\"]}");
    const char *c = strstr(g_body, "\"confirm\":\"");
    char body[256];
    snprintf(body, sizeof(body), "{\"paths\":[\"/ntfs0/weg.txt\"],\"confirm\":\"%.32s\"}", c ? c + 11 : "");
    __atomic_store_n(&g_gate, 1, __ATOMIC_RELEASE);
    call("POST", "/api/v1/files/delete", body);
    CHECK(g_status == 200, "a delete on the stick starts: %d", g_status);
    CHECK(ps5tm_filemgr_ntfs_taken() == 1, "taken: a delete on the stick is stopped");
    ps5tm_ntfs_yield(1);
    __atomic_store_n(&g_gate, 0, __ATOMIC_RELEASE);
    wait_job();
    CHECK(has("\"state\":\"cancelled\"") && has("hat die NTFS-Laufwerke übernommen"), "the stopped delete says why");
    ps5tm_ntfs_yield(0);
    ps5tm_ntfs_scan(1);
    callq("/api/v1/files/list", "path=%2Fntfs0");
    CHECK(g_status == 200 && has("\"name\":\"weg.txt\""), "the file of the stopped delete is still there");
    CHECK(delete_path("/ntfs0/weg.txt") == 200, "and goes afterwards");

    /* an upload onto the stick that is under way stops at its next block, says why, and leaves nothing: the hand-over comes while it waits for
       the next piece of the body (64 KB each, below what a socket holds, so the test never waits on a full one) */
    int sv[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0, "a connection for the upload");
    static char piece[65536];
    memset(piece, 'u', sizeof(piece));
    pthread_t th;
    CHECK(pthread_create(&th, NULL, upload_thread, &sv[0]) == 0, "the upload starts");
    CHECK(write(sv[1], piece, sizeof(piece)) == (ssize_t)sizeof(piece), "its first piece");
    usleep(200 * 1000);                                /* it waits for the second one */
    ps5tm_ntfs_yield(1);
    CHECK(write(sv[1], piece, sizeof(piece)) == (ssize_t)sizeof(piece), "its second piece");
    usleep(200 * 1000);
    close(sv[1]);                                      /* whatever it still reads: the end */
    pthread_join(th, NULL);
    close(sv[0]);
    CHECK(g_status >= 400 && has("hat die NTFS-Laufwerke übernommen") && has("nichts von dieser Datei wurde gespeichert"),
          "the stopped upload says why");
    ps5tm_ntfs_yield(0);
    ps5tm_ntfs_scan(1);
    callq("/api/v1/files/list", "path=%2Fntfs0");
    CHECK(g_status == 200 && !has("halb.bin"), "nothing of the stopped upload is on the stick");
  }

  /* "Als NTFS-Abbild öffnen (nur lesen)" (21.12.2026): the written disk image as a file on the console */
  {
    char cmd[2600], img[1200];
    snprintf(img, sizeof(img), "%s/data/platte.img", ROOT);
    ps5tm_ntfs_sync_idle();
    snprintf(cmd, sizeof(cmd), "cp '%s' '%s' && chmod 644 '%s'", argv[3], img, img);
    CHECK(system(cmd) == 0, "the image is there");
    call("POST", "/api/v1/files/image", "{\"path\":\"/data/platte.img\",\"action\":\"open\"}");
    CHECK(g_status == 200 && has("\"path\":\"/ntfs7\""), "the image opens as the highest free name");
    call("POST", "/api/v1/files/image", "{\"path\":\"/data/platte.img\",\"action\":\"open\"}");
    CHECK(g_status == 200 && has("\"path\":\"/ntfs7\""), "a second time: the same place");
    callq("/api/v1/files/places", "");
    CHECK(has("\"label\":\"Abbild: platte.img\"") && has("\"image\":true") && has("Ein Abbild wird nur gelesen."), "it is among the places, read-only");
    CHECK(strstr(g_body, "Abbild: platte.img") && strstr(strstr(g_body, "Abbild: platte.img"), "\"ejectable\":false"), "it has no eject button");
    callq("/api/v1/files/list", "path=%2Fntfs7%2FPartition");
    CHECK(g_status == 200 && has("p.txt") && has("\"writable\":false"), "its folder is listed, not writable");
    char got[600];
    size_t n = fetch("/api/v1/files/download", "path=%2Fntfs7%2FPartition%2Fp.txt", got, sizeof(got) - 1);
    got[n] = 0;
    CHECK(strstr(got, "auf der Partition") != NULL, "a file of it is read");
    call("POST", "/api/v1/files/mkdir", "{\"path\":\"/ntfs7\",\"name\":\"neu\"}");
    CHECK(g_status == 403, "no folder is made in it");
    call("POST", "/api/v1/files/delete/plan", "{\"paths\":[\"/ntfs7/Partition/p.txt\"]}");
    CHECK(g_status == 403 || has("\"confirm\":\"\"") || g_status == 409, "nothing is deleted in it");
    call("POST", "/api/v1/files/copy", "{\"paths\":[\"/ntfs7/Partition/p.txt\"],\"dest\":\"/ntfs0\"}");
    CHECK(g_status == 200, "a copy from it to a stick starts");
    for(int i = 0; i < 300 && ps5tm_filemgr_busy(); i++) usleep(10 * 1000);
    callq("/api/v1/files/list", "path=%2Fntfs0");
    CHECK(has("p.txt"), "and arrives there");
    call("POST", "/api/v1/files/eject", "{\"path\":\"/ntfs7\"}");
    CHECK(g_status == 404, "an image is not ejected");
    ps5tm_ntfs_yield(1);
    callq("/api/v1/files/places", "");
    CHECK(has("\"path\":\"/ntfs7\"") && !has("\"path\":\"/ntfs0\""), "a Kraken Mount sent by hand takes the sticks, not the image");
    callq("/api/v1/files/list", "path=%2Fntfs7");
    CHECK(g_status == 200, "the image stays readable meanwhile");
    ps5tm_ntfs_yield(0);
    ps5tm_ntfs_scan(1);
    call("POST", "/api/v1/files/image", "{\"path\":\"/ntfs0\",\"action\":\"close\"}");
    CHECK(g_status == 404, "a stick is not closed as an image");
    call("POST", "/api/v1/files/image", "{\"path\":\"/ntfs7\",\"action\":\"close\"}");
    CHECK(g_status == 200, "closed");
    callq("/api/v1/files/list", "path=%2Fntfs7");
    CHECK(g_status == 404, "closed: its place is gone");
    call("POST", "/api/v1/files/image", "{\"path\":\"/ntfs7\",\"action\":\"close\"}");
    CHECK(g_status == 404, "closed twice: 404");
    call("POST", "/api/v1/files/image", "{\"path\":\"/data/src/big.bin\",\"action\":\"open\"}");
    CHECK(g_status == 400 && has("kein NTFS-Laufwerk"), "a file that is no NTFS image: 400");
    call("POST", "/api/v1/files/image", "{\"path\":\"/data/src\",\"action\":\"open\"}");
    CHECK(g_status == 400, "a folder: 400");
    call("POST", "/api/v1/files/image", "{\"path\":\"/data/platte.img\",\"action\":\"open\"}");
    CHECK(g_status == 200, "opened again");
    unlink(img);
    ps5tm_ntfs_scan(1);
    callq("/api/v1/files/places", "");
    CHECK(!has("Abbild: platte.img"), "its file deleted: it goes from the places");
    /* a payload and a package: the right file arrives, none from an NTFS stick */
    call("POST", "/api/v1/files/payload", "{\"path\":\"/data/src/big.bin\",\"action\":\"start\"}");
    snprintf(cmd, sizeof(cmd), "start|%s/data/src|big.bin", ROOT);
    CHECK(g_status == 200 && !strcmp(g_open_call, cmd), "start: %s", g_open_call);
    call("POST", "/api/v1/files/payload", "{\"path\":\"/data/src/big.bin\",\"action\":\"add\",\"replace\":true}");
    snprintf(cmd, sizeof(cmd), "add|%s/data/src|big.bin|1", ROOT);
    CHECK(g_status == 200 && !strcmp(g_open_call, cmd), "add: %s", g_open_call);
    g_open_status = 409;
    call("POST", "/api/v1/files/payload", "{\"path\":\"/data/src/big.bin\",\"action\":\"add\"}");
    CHECK(g_status == 409 && has("exists"), "a refusal comes through");
    g_open_status = 200;
    call("POST", "/api/v1/files/payload", "{\"path\":\"/data/src/big.bin\",\"action\":\"weg\"}");
    CHECK(g_status == 400, "an unknown action: 400");
    call("POST", "/api/v1/files/payload", "{\"path\":\"/data/../etc/x.elf\",\"action\":\"start\"}");
    CHECK(g_status == 400, "a path with ..: 400");
    call("POST", "/api/v1/files/payload", "{\"action\":\"start\"}");
    CHECK(g_status == 400, "no path: 400");
    call("POST", "/api/v1/files/package", "{\"path\":\"/data/src/big.bin\"}");
    CHECK(g_status == 200 && has("0123456789abcdef") && has("\"has_icon\":true"), "package: its id");
    g_open_call[0] = 0;
    call("POST", "/api/v1/files/package", "{\"path\":\"/ntfs0/p.txt\"}");
    CHECK(g_status == 409 && has("ntfs_copy_first") && !g_open_call[0], "a package on a stick with NTFS: copy it first");
    call("POST", "/api/v1/files/payload", "{\"path\":\"/ntfs0/p.txt\",\"action\":\"start\"}");
    CHECK(g_status == 409 && !g_open_call[0], "a payload there too");
  }

  test_unpack();

  /* eject: gone from the list and the places, not taken up again */
  call("POST", "/api/v1/files/eject", "{\"path\":\"/ntfs0\"}");
  CHECK(g_status == 200 && has("kann jetzt abgezogen werden"), "eject");
  callq("/api/v1/files/list", "path=%2Fntfs0");
  CHECK(g_status == 404, "ejected drive is gone");
  ps5tm_ntfs_scan(1);
  callq("/api/v1/files/places", "");
  CHECK(!has("\"path\":\"/ntfs0\""), "ejected drive is not taken up again");
  call("POST", "/api/v1/files/eject", "{\"path\":\"/data\"}");
  CHECK(g_status == 400, "eject refuses what is no NTFS drive");

  free(big);
  ps5tm_ntfs_shutdown();
  printf("%d checks, %d failed\n", g_ok + g_fail, g_fail);
  return g_fail ? 1 : 0;
}
