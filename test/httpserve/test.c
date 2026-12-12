/* Host test of src/http.c (included as a whole, so its static parts can be reached) with the handlers as stubs:
 *   - a changed bind address takes effect without a restart, a connection already accepted runs on (audit 03.12.2026, H-1)
 *   - a refusal over the connection limit does not hold the accept loop (H-2)
 *   - a chunked body is refused with 411, a GET without a body goes on unchanged (H-3)
 *   - error messages keep 640 bytes and are never cut inside a UTF-8 character (H-4)
 * Linux/WSL, gcc:  sh test/httpserve/run.sh   (needs 127.0.0.2, which Linux answers on the loopback by itself) */
#include <signal.h>
#include <stdarg.h>
#include <time.h>
#include "../../src/http.c"

#undef pthread_create
int ps5tm_thread_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *x) { return pthread_create(t, a, f, x); }

ps5tm_config_t g_config;
static pthread_mutex_t g_cfg = PTHREAD_MUTEX_INITIALIZER;
void ps5tm_config_lock(void) { pthread_mutex_lock(&g_cfg); }
void ps5tm_config_unlock(void) { pthread_mutex_unlock(&g_cfg); }
void ps5tm_config_tick(void) {}
uint64_t ps5tm_mono_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000; }
void ps5tm_log(const char *level, const char *code, const char *fmt, ...) {
  char b[2048]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
  if(getenv("HLOG")) fprintf(stderr, "[%s %s] %s\n", level, code, b);
}
void ps5tm_reqstats_note(const char *m, const char *p, const char *pe, const char *ag) { (void)m; (void)p; (void)pe; (void)ag; }
void ps5tm_api_handle(int fd, ps5tm_request_t *req) {
  char out[512];
  int n = snprintf(out, sizeof out, "HANDLED M=%s P=%s BL=%zu", req->method, req->path, req->body_len);
  (void)!write(fd, out, (size_t)n);
}
void ps5tm_api_receive_upload(int fd, const char *b, size_t h, size_t w) { (void)b; dprintf(fd, "UPLOAD h=%zu w=%zu", h, w); }
void ps5tm_api_receive_avatar_file(int fd, const char *q, const char *b, size_t h, size_t w) { (void)q; (void)b; dprintf(fd, "AV h=%zu w=%zu", h, w); }
void ps5tm_api_receive_klog_save(int fd, const char *q, const char *b, size_t h, size_t w) { (void)q; (void)b; dprintf(fd, "KS h=%zu w=%zu", h, w); }
void ps5tm_api_receive_backdrop(int fd, const char *q, const char *b, size_t h, size_t w) { (void)q; (void)b; dprintf(fd, "BD h=%zu w=%zu", h, w); }
void ps5tm_pkglive_receive(int fd, const char *q, const char *b, size_t h, size_t w) { (void)q; (void)b; dprintf(fd, "PL h=%zu w=%zu", h, w); }
void ps5tm_filemgr_receive_upload(int fd, const char *q, const char *b, size_t h, size_t w) { (void)q; (void)b; dprintf(fd, "FM h=%zu w=%zu", h, w); }

static int fails;
#define CHECK(c, ...) do { if(!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

static int
utf8_valid(const unsigned char *s, size_t n) {
  for(size_t i = 0; i < n; ) {
    unsigned char c = s[i];
    size_t k = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
    if(!k || i + k > n) return 0;
    for(size_t j = 1; j < k; j++) if((s[i + j] & 0xC0) != 0x80) return 0;
    i += k;
  }
  return 1;
}

/* one request through serve_connection over a socketpair; the answer into ans */
static void *serve_thread(void *a) { serve_connection(a); return NULL; }
static void
roundtrip(const char *in, char *ans, size_t cap) {
  int sv[2];
  socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
  pthread_t t;
  pthread_create(&t, NULL, serve_thread, (void *)(intptr_t)sv[0]);
  (void)!write(sv[1], in, strlen(in));
  shutdown(sv[1], SHUT_WR);
  size_t got = 0; ssize_t r;
  while(got + 1 < cap && (r = read(sv[1], ans + got, cap - 1 - got)) > 0) got += (size_t)r;
  ans[got] = 0;
  close(sv[1]);
  pthread_join(t, NULL);
}

static void
test_escape(void) {
  /* every cut position over a text of two- three- and four-byte characters */
  const char *txt = "Spiel „Größe“ – äöü 🙂 ß Ende";
  for(size_t room = 8; room < 64; room++) {
    char out[64];
    json_escape(txt, out, room);
    CHECK(strlen(out) < room, "escape overran %zu", room);
    CHECK(utf8_valid((const unsigned char *)out, strlen(out)), "escape cut a character at room %zu: %s", room, out);
  }
  for(size_t max = 0; max < 40; max++) {
    int n = utf8_prefix(txt, max);
    CHECK((size_t)n <= max && utf8_valid((const unsigned char *)txt, (size_t)n), "utf8_prefix %zu -> %d", max, n);
  }
  /* 640 bytes of a refusal arrive whole */
  char msg[641];
  size_t o = 0;
  while(o + 2 <= 640) { memcpy(msg + o, "ä", 2); o += 2; }
  msg[o] = 0;
  msg[0] = '"'; msg[1] = 'x';                   /* one byte that is escaped */
  int sv[2];
  socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
  ps5tm_http_send_error(sv[0], 409, "busy", msg);
  close(sv[0]);
  static char ans[8192]; size_t got = 0; ssize_t r;
  while((r = read(sv[1], ans + got, sizeof(ans) - 1 - got)) > 0) got += (size_t)r;
  ans[got] = 0;
  close(sv[1]);
  const char *body = strstr(ans, "\r\n\r\n");
  CHECK(body && strstr(body, msg + 2) && strstr(body, "\"}"), "640-byte message cut: %zu bytes answer", got);
  CHECK(body && utf8_valid((const unsigned char *)body, strlen(body)), "answer is not valid UTF-8");
}

static void
test_chunked(void) {
  static char ans[8192];
  roundtrip("POST /api/v1/config HTTP/1.1\r\nHost: 1.2.3.4\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nabcde\r\n0\r\n\r\n", ans, sizeof ans);
  CHECK(!strncmp(ans, "HTTP/1.1 411 ", 13) && strstr(ans, "length_required"), "chunked POST: %.60s", ans);
  roundtrip("POST /api/v1/files/upload?path=/data/x HTTP/1.1\r\nHost: 1.2.3.4\r\ntransfer-encoding: chunked\r\n\r\n5\r\nabcde\r\n0\r\n\r\n", ans, sizeof ans);
  CHECK(!strncmp(ans, "HTTP/1.1 411 ", 13) && !strstr(ans, "FM h="), "chunked upload reached the receiver: %.60s", ans);
  roundtrip("GET /api/v1/status HTTP/1.1\r\nHost: 1.2.3.4\r\n\r\n", ans, sizeof ans);
  CHECK(!strcmp(ans, "HANDLED M=GET P=/api/v1/status BL=0"), "plain GET: %.60s", ans);
  roundtrip("HEAD /api/v1/status HTTP/1.1\r\nHost: 1.2.3.4\r\n\r\n", ans, sizeof ans);
  CHECK(!strcmp(ans, "HANDLED M=HEAD P=/api/v1/status BL=0"), "plain HEAD: %.60s", ans);
  roundtrip("POST /api/v1/config HTTP/1.1\r\nHost: 1.2.3.4\r\nContent-Length: 2\r\n\r\n{}", ans, sizeof ans);
  CHECK(!strcmp(ans, "HANDLED M=POST P=/api/v1/config BL=2"), "POST with length: %.60s", ans);
}

/* ------------------------------------------------------------- the listener */

static unsigned g_port;

static void *
server_loop(void *a) {             /* the bind loop of main.c, without its notices */
  (void)a;
  for(;;) {
    ps5tm_config_lock();
    unsigned port = g_config.http_port;
    ps5tm_config_unlock();
    int srv = ps5tm_http_bind(port);
    if(srv < 0) { usleep(100 * 1000); continue; }
    ps5tm_http_run(srv, port);
  }
  return NULL;
}

static int
dial(const char *ip) {
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in sa = { .sin_family = AF_INET, .sin_port = htons((uint16_t)g_port) };
  inet_pton(AF_INET, ip, &sa.sin_addr);
  if(connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) { close(fd); return -1; }
  struct timeval tv = { 5, 0 };
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  return fd;
}

static int
ask(const char *ip, char *ans, size_t cap) {
  int fd = dial(ip);
  if(fd < 0) return -1;
  const char *rq = "GET /api/v1/status HTTP/1.1\r\nHost: 1.2.3.4\r\n\r\n";
  (void)!write(fd, rq, strlen(rq));
  size_t got = 0; ssize_t r;
  while(got + 1 < cap && (r = read(fd, ans + got, cap - 1 - got)) > 0) got += (size_t)r;
  ans[got] = 0;
  close(fd);
  return 0;
}

static void
set_bind(const char *a) {
  ps5tm_config_lock();
  snprintf(g_config.bind_address, sizeof(g_config.bind_address), "%s", a);
  ps5tm_config_unlock();
}

static void
test_rebind(void) {
  char ans[512];
  g_port = 20000 + (unsigned)(getpid() % 20000);
  g_config.http_port = g_port;
  set_bind("0.0.0.0");
  pthread_t t;
  pthread_create(&t, NULL, server_loop, NULL);
  CHECK(ps5tm_http_wait_bind("0.0.0.0", 3000) == 1, "first bind");
  CHECK(ask("127.0.0.2", ans, sizeof ans) == 0 && strstr(ans, "HANDLED"), "0.0.0.0: 127.0.0.2 not served");

  /* a connection that is accepted before the change and finishes after it */
  int pending = dial("127.0.0.2");
  CHECK(pending >= 0, "dial before change");
  const char *half = "PUT /api/v1/config HTTP/1.1\r\nHost: 1.2.3.4\r\n";
  (void)!write(pending, half, strlen(half));
  usleep(200 * 1000);

  set_bind("127.0.0.1");
  uint64_t t0 = ps5tm_mono_ms();
  CHECK(ps5tm_http_wait_bind("127.0.0.1", 3000) == 1, "rebind to 127.0.0.1 not taken over");
  printf("rebind took %llu ms\n", (unsigned long long)(ps5tm_mono_ms() - t0));
  usleep(300 * 1000);                     /* on Linux the bind loop opens the new listener after the old one closed */
  CHECK(ask("127.0.0.2", ans, sizeof ans) < 0, "127.0.0.1: 127.0.0.2 still served: %.40s", ans);
  CHECK(ask("127.0.0.1", ans, sizeof ans) == 0 && strstr(ans, "HANDLED"), "127.0.0.1 not served");

  (void)!write(pending, "Content-Length: 2\r\n\r\n{}", 24);
  size_t got = 0; ssize_t r;
  while(got + 1 < sizeof ans && (r = read(pending, ans + got, sizeof ans - 1 - got)) > 0) got += (size_t)r;
  ans[got] = 0;
  close(pending);
  CHECK(!strcmp(ans, "HANDLED M=PUT P=/api/v1/config BL=2"), "accepted connection broke on rebind: %.60s", ans);

  set_bind("0.0.0.0");
  CHECK(ps5tm_http_wait_bind("0.0.0.0", 3000) == 1, "back to 0.0.0.0");
  usleep(300 * 1000);
  CHECK(ask("127.0.0.2", ans, sizeof ans) == 0 && strstr(ans, "HANDLED"), "0.0.0.0 again: 127.0.0.2 not served");
}

/* Over the limit: each refusal costs the loop no waiting. 40 silent connections used to cost 100 ms each. */
static void
test_refusal_speed(void) {
  /* The previous step's last connection is answered before its handler thread counts down g_connections; a late
     count-down after the store below would let one of the 40 through as a normal (silent) connection. */
  for(int i = 0; i < 300 && atomic_load(&g_connections) != 0; i++) usleep(10 * 1000);
  CHECK(atomic_load(&g_connections) == 0, "connections still open before the limit test: %d", atomic_load(&g_connections));
  atomic_store(&g_connections, MAX_CONNECTIONS + LOOPBACK_RESERVE);
  enum { N = 40 };
  int fds[N];
  uint64_t t0 = ps5tm_mono_ms();
  for(int i = 0; i < N; i++) fds[i] = dial("127.0.0.1");
  int refused = 0;
  for(int i = 0; i < N; i++) {
    char ans[512];
    size_t got = 0; ssize_t r;
    if(fds[i] < 0) continue;
    while(got + 1 < sizeof ans && (r = read(fds[i], ans + got, sizeof ans - 1 - got)) > 0) got += (size_t)r;
    ans[got] = 0;
    if(strstr(ans, " 503 ") && strstr(ans, "too_many_connections")) refused++;
    close(fds[i]);
  }
  uint64_t took = ps5tm_mono_ms() - t0;
  printf("%d refusals in %llu ms\n", refused, (unsigned long long)took);
  CHECK(refused == N, "only %d of %d got the 503", refused, N);
  CHECK(took < 1500, "refusals held the loop: %llu ms for %d", (unsigned long long)took, N);
  atomic_store(&g_connections, 0);
  char ans[512];
  CHECK(ask("127.0.0.1", ans, sizeof ans) == 0 && strstr(ans, "HANDLED"), "served again after the limit");
}

int
main(void) {
  signal(SIGPIPE, SIG_IGN);
  test_escape();
  test_chunked();
  test_rebind();
  test_refusal_speed();
  if(fails) { printf("httpserve: %d FAILED\n", fails); return 1; }
  printf("httpserve: all passed\n");
  return 0;
}
