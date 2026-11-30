/* Host test of the loader connection in src/payloads.c (29.11.2026): sending elfldr replaces the running loader, and port 9021
   refuses connections for 1-1.5 s until the new one listens. loader_connect retries a refusal until its deadline and fails at
   once on anything else. A fake loader on PS5TM_LOADER_PORT (set by run.sh) comes up late, or not at all. */
#include <arpa/inet.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "payloads.c"                                   /* the unit itself: loader_connect is static */

static int fails, checks;
#define CHECK(c, ...) do { checks++; if(!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

/* ------------------------------------------------------------ stubs */
uint64_t
ps5tm_mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}
static int retry_logged;
void
ps5tm_log(const char *level, const char *code, const char *fmt, ...) {
  (void)level;
  (void)fmt;
  if(!strcmp(code, "payload_loader_retry")) retry_logged++;
}
int ps5tm_drive_enter(const char *path) { (void)path; return -1; }
void ps5tm_drive_leave(int gate) { (void)gate; }
int ps5tm_usbeject_settling(const char *path) { (void)path; return 0; }
void ps5tm_sysinfo_get(ps5tm_sysinfo_t *out) { memset(out, 0, sizeof(*out)); }
int ps4m_running(void) { return 0; }
int ps4m_standalone_active(char *why, size_t n) { (void)why; (void)n; return 0; }
#undef pthread_create                                   /* ps5tm.h routes it through ps5tm_thread_create (crash handler per thread) */
int
ps5tm_thread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start)(void *), void *arg) {
  return pthread_create(thread, attr, start, arg);
}

/* ------------------------------------------------------------ the fake loader */
static int
listen_on_port(void) {
  int s = socket(AF_INET, SOCK_STREAM, 0);
  int one = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  struct sockaddr_in sa;
  memset(&sa, 0, sizeof(sa));
  sa.sin_family = AF_INET;
  sa.sin_port = htons(PS5TM_LOADER_PORT);
  sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if(bind(s, (struct sockaddr *)&sa, sizeof(sa)) != 0 || listen(s, 4) != 0) { close(s); return -1; }
  return s;
}
static void *
late_loader(void *arg) {
  usleep((useconds_t)(intptr_t)arg * 1000);            /* the new elfldr starting */
  int s = listen_on_port();
  if(s >= 0) {
    int c = accept(s, NULL, NULL);
    if(c >= 0) close(c);
    close(s);
  }
  return NULL;
}

int
main(void) {
  /* 1. Nothing listens at all: refused every time, retried, and given up exactly at the deadline (not at once, not later). */
  uint64_t t0 = ps5tm_mono_ms();
  int fd = loader_connect(t0 + 900);
  uint64_t took = ps5tm_mono_ms() - t0;
  CHECK(fd < 0 && errno == ECONNREFUSED, "no loader: -1 with ECONNREFUSED (fd %d, errno %d)", fd, errno);
  CHECK(took >= 600 && took <= 1400, "no loader: retried until the deadline, took %llu ms", (unsigned long long)took);

  /* 2. The loader comes back after 700 ms (elfldr replaced itself): the connection succeeds and the retry is logged. */
  pthread_t th;
  pthread_create(&th, NULL, late_loader, (void *)(intptr_t)700);
  t0 = ps5tm_mono_ms();
  fd = loader_connect(t0 + 5000);
  took = ps5tm_mono_ms() - t0;
  CHECK(fd >= 0, "late loader: connected (errno %d)", errno);
  CHECK(took >= 600 && took < 2500, "late loader: connected after it came up, took %llu ms", (unsigned long long)took);
  CHECK(retry_logged == 1, "late loader: one log line about the retry, got %d", retry_logged);
  if(fd >= 0) close(fd);
  pthread_join(th, NULL);

  /* 3. A loader that is already there: first attempt, no retry line. */
  retry_logged = 0;
  pthread_create(&th, NULL, late_loader, (void *)(intptr_t)0);
  usleep(150 * 1000);
  fd = loader_connect(ps5tm_mono_ms() + 3000);
  CHECK(fd >= 0, "loader up: connected (errno %d)", errno);
  CHECK(retry_logged == 0, "loader up: no retry line, got %d", retry_logged);
  if(fd >= 0) close(fd);
  pthread_join(th, NULL);

  /* 4. The loader comes too late for the deadline: refused, given up at the deadline. */
  pthread_create(&th, NULL, late_loader, (void *)(intptr_t)1500);
  t0 = ps5tm_mono_ms();
  fd = loader_connect(t0 + 500);
  took = ps5tm_mono_ms() - t0;
  CHECK(fd < 0 && took < 1200, "too late: gave up at the deadline (fd %d, %llu ms)", fd, (unsigned long long)took);
  int poke = loader_connect(ps5tm_mono_ms() + 3000);       /* let the thread's accept return */
  if(poke >= 0) close(poke);
  pthread_join(th, NULL);

  printf("loaderretry: %d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
