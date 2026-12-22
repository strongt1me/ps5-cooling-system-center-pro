/* The rest of the app as the file manager's host tests need it (test/ntfsfm, test/smb): what filemgr.c asks of the other modules, and how the
 * tests ask it (call, callq, fetch, upload, transfer ...). Taken out of test/ntfsfm/test.c on 21.12.2026. */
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
int ps5tm_saves_title_name(const char *title_id, char *name, size_t name_len) {
  snprintf(name, name_len, "%s", strcmp(title_id, "PPSA25872") ? "" : "Nicht installiert");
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
__attribute__((unused)) static int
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
