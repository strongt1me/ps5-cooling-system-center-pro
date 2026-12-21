/* What the host tests of the file manager's network places share (test/smb, test/ftp): included after fm_app.inc, with g_fs and g_time set. */
#define NET "/api/v1/files/network"
#define PW  "geheim 42ü"
static const char *g_srv;

static int
net(const char *fmt, ...) {
  char b[1024];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(b, sizeof(b), fmt, ap);
  va_end(ap);
  call("POST", NET, b);
  return g_status;
}

static int list(const char *q) { callq("/api/v1/files/list", q); return g_status; }

/* the whole of a file of this test's folder: is s in it? */
static int
file_has(const char *path, const char *s) {
  static char b[65536];
  FILE *f = fopen(path, "rb");
  if(!f) return 0;
  size_t n = fread(b, 1, sizeof(b) - 1, f);
  b[n] = 0;
  fclose(f);
  return strstr(b, s) != NULL;
}

/* what every kind of server must give: listing, looking, downloading, copying */
static void
reading(const char *place) {
  char q[300], from[300], fs[40];
  snprintf(fs, sizeof(fs), "\"fs\":\"%s\"", g_fs);
  static char buf[8 << 20];
  snprintf(q, sizeof(q), "path=%s", place);
  CHECK(list(q) == 200 && has(fs) && has("\"writable\":false") && has("nur gelesen") && has("\"name\":\"Ordner\"") && has("\"name\":\"gross.bin\"") && has("5255225"),
        "the place is listed");
  CHECK(has(g_time), "the time of a file");
  snprintf(q, sizeof(q), "path=%s/Ordner", place);
  CHECK(list(q) == 200 && has("Übung ä #1.txt") && has("\"name\":\"tief\""), "a folder with an umlaut");
  snprintf(q, sizeof(q), "path=%s/fehlt", place);
  CHECK(list(q) == 404, "a folder that is not there");
  snprintf(q, sizeof(q), "path=%s/notiz.txt", place);
  size_t n = fetch("/api/v1/files/download", q, buf, sizeof(buf));
  char *body = strstr(buf, "\r\n\r\n");
  CHECK(n && body && !strcmp(body + 4, "Hallo Netz") && strstr(buf, "Content-Length: 10"), "a small download: %.300s", buf);
  snprintf(q, sizeof(q), "path=%s/leer.txt", place);
  fetch("/api/v1/files/download", q, buf, sizeof(buf));
  CHECK(strstr(buf, "Content-Length: 0"), "an empty file: %.300s", buf);
  snprintf(q, sizeof(q), "path=%s/notiz.txt", place);
  fetch("/api/v1/files/view", q, buf, sizeof(buf));
  CHECK(strstr(buf, "Hallo Netz") || has("Hallo Netz"), "looking at a file: %.300s", buf);
  snprintf(from, sizeof(from), "%s/gross.bin", place);
  CHECK(transfer("/api/v1/files/copy", from, "/data", NULL) == 200 && has("\"state\":\"done\""), "copying a file");
  size_t len = 0;
  char *big = read_file("/data/gross.bin", &len);
  int same = big && len == 5 * 1024 * 1024 + 12345;
  for(size_t i = 0; same && i < len; i++) same = big[i] == (char)(i * 131 + (i >> 9));
  CHECK(same, "the copy is the file, byte for byte (%zu)", len);
  free(big);
  snprintf(from, sizeof(from), "%s/Ordner", place);
  CHECK(transfer("/api/v1/files/copy", from, "/data", NULL) == 200 && has("\"state\":\"done\"") && exists("/data/Ordner/tief/ende.txt") && exists("/data/Ordner/Übung ä #1.txt"),
        "copying a folder");
}

/* nothing on a server is changed: every route that writes says so */
static void
refusals(const char *place) {
  static const char *const body[][2] = {
    { "/api/v1/files/mkdir", "{\"path\":\"%s\",\"name\":\"neu\"}" },          { "/api/v1/files/newfile", "{\"path\":\"%s\",\"name\":\"neu.txt\"}" },
    { "/api/v1/files/rename", "{\"path\":\"%s/notiz.txt\",\"name\":\"x\"}" }, { "/api/v1/files/chmod", "{\"path\":\"%s/notiz.txt\",\"mode\":\"0777\"}" },
    { "/api/v1/files/delete/plan", "{\"paths\":[\"%s/notiz.txt\"]}" },        { "/api/v1/files/move", "{\"paths\":[\"%s/notiz.txt\"],\"dest\":\"/data\"}" },
    { "/api/v1/files/copy", "{\"paths\":[\"/data/hier.txt\"],\"dest\":\"%s\"}" },
  };
  char b[600], q[300];
  put_file("/data/hier.txt", "h", 1);
  for(size_t i = 0; i < sizeof(body) / sizeof(body[0]); i++) {
    snprintf(b, sizeof(b), "%s", body[i][1]);
    char *at = strstr(b, "%s");
    char rest[300];
    snprintf(rest, sizeof(rest), "%s", at + 2);
    snprintf(at, sizeof(b) - (size_t)(at - b), "%s%s", place, rest);
    call("POST", body[i][0], b);
    CHECK(g_status == 403 && has("nur gelesen"), "%s is refused", body[i][0]);
  }
  snprintf(q, sizeof(q), "path=%s&name=a.txt", place);
  CHECK(upload(q, "abc") == 403 && has("nur gelesen"), "an upload is refused");
  snprintf(q, sizeof(q), "path=%s&name=a.txt&size=3", place);
  callq("/api/v1/files/upload/ready", q);
  CHECK(g_status == 403 && has("nur gelesen"), "the question before an upload");
  snprintf(b, sizeof(b), "{\"action\":\"start\",\"path\":\"%s/x.elf\"}", place);
  call("POST", "/api/v1/files/payload", b);
  CHECK(g_status == 409 && has("smb_copy_first"), "a payload has to be copied first");
  snprintf(b, sizeof(b), "{\"path\":\"%s/paket.pkg\"}", place);
  call("POST", "/api/v1/files/package", b);
  CHECK(g_status == 409 && has("smb_copy_first"), "a package has to be copied first");
  snprintf(q, sizeof(q), "path=%s/archiv.zip", place);
  callq("/api/v1/files/archive", q);
  CHECK(g_status == 409 && has("smb_copy_first"), "an archive has to be copied first");
}

static void
wait_for(const char *path) {
  for(int i = 0; i < 1500; i++) {
    callq(path, "");
    if(!has("\"state\":\"running\"")) return;
    usleep(10000);
  }
}

