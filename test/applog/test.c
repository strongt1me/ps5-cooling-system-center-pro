/* Host test of src/log.c (25.12.2026): what a tester saw on firmware 14.23 and 14.42.
 *   - the first lines of app.log stood in UTC, the rest in local time: the zone was read only after the first batch was written;
 *   - the loader hanging up after the start, which is normal, read like a fault ("Fehler 32: Broken pipe").
 * stdout is a real socket here, as on the console. */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "ps5tm.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if(!(c)) { fails++; fprintf(stderr, "FAIL line %d: ", __LINE__); fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while(0)

/* ------------------------------------------------------------ stubs: the zone is known only after a refresh, UTC+60 */
static volatile int g_refreshed;
void ps5tm_regstats_refresh(void) { g_refreshed = 1; }
void
ps5tm_regstats_get(ps5tm_regstats_t *out) {
  memset(out, 0, sizeof(*out));
  out->local_offset_valid = g_refreshed;
  out->local_offset_min   = g_refreshed ? 60 : 0;
}

#undef pthread_create
int ps5tm_thread_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *x) { return pthread_create(t, a, f, x); }

static int
entries(const char *code, char *level, size_t n) {
  static ps5tm_log_entry_t e[PS5TM_LOG_CAPACITY];
  unsigned got = ps5tm_log_snapshot(e, PS5TM_LOG_CAPACITY);
  int hits = 0;
  for(unsigned i = 0; i < got; i++)
    if(!strcmp(e[i].code, code)) { hits++; snprintf(level, n, "%s", e[i].level); }
  return hits;
}

int
main(void) {
  char level[16] = "";
  int  sv[2];
  signal(SIGPIPE, SIG_IGN);                       /* as main.c does */

  /* 1. the sender hangs up right after the start */
  if(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) || dup2(sv[0], STDOUT_FILENO) < 0) return 2;
  close(sv[0]);
  close(sv[1]);
  ps5tm_log_init();
  PS5TM_INFO("boot", "Start");
  PS5TM_INFO("firmware", "Zeile %d", 2);
  CHECK(entries("stdout_closed", level, sizeof(level)) == 1, "the closed connection is noted once");
  CHECK(!strcmp(level, "INFO"), "a closed connection is no warning: %s", level);
  CHECK(entries("stdout_stalled", level, sizeof(level)) == 0, "a closed connection is not called stalled");

  /* 2. every line of the file in one clock, also those logged before the zone was known */
  ps5tm_log_file_start();
  char   text[8192];
  size_t n = 0;
  for(int i = 0; i < 100 && !strstr(n ? text : "", "Zeile 2"); i++) {
    usleep(50000);
    ps5tm_log_file_flush();
    int fd = open(PS5TM_APPLOG_PATH, O_RDONLY);
    if(fd < 0) continue;
    ssize_t r = read(fd, text, sizeof(text) - 1);
    close(fd);
    n = r > 0 ? (size_t)r : 0;
    text[n] = 0;
  }
  CHECK(n && strstr(text, "gestartet =====") && strstr(text, "Start") && strstr(text, "Zeile 2"), "the file has the start line and both entries");
  int lines = 0, utc = 0;
  for(char *l = strtok(text, "\n"); l; l = strtok(NULL, "\n")) {
    const char *t = strstr(l, ":");               /* hh:mm:ss, then a Z only in UTC */
    if(!t || strlen(t) < 7) continue;
    lines++;
    if(t[6] == 'Z') utc++;
  }
  CHECK(lines >= 4, "lines with a time: %d", lines);
  CHECK(utc == 0, "%d of %d lines still in UTC", utc, lines);

  /* 3. after the end line the writer waits like before: with a new entry in the ring it turned without a pause until the process was gone
     (review 30.12.2026) */
  ps5tm_log_file_end("Test");
  PS5TM_INFO("after_end", "Zeile nach dem Ende");
  struct timespec c0, c1;
  clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c0);
  usleep(700000);
  clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c1);
  const long used = (c1.tv_sec - c0.tv_sec) * 1000 + (c1.tv_nsec - c0.tv_nsec) / 1000000;
  CHECK(used < 200, "the writer used %ld ms of 700 ms after the end line", used);

  fprintf(stderr, "applog: %d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
