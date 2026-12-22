/* Host test (21.12.2026): how long helper_install() of src/pkginstall.c waits for the console to accept a package. The function is cut out of the
 * source (run.sh); the clock, the helper and the package server are the test's own. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "pkginst.h"
#include "pkginst_ipc.h"

#define PI_INSTALL_SLICE_MS 1000
typedef struct { int unused; } helper_t;

static int64_t g_now, g_answer_at, g_reads_until, g_cancel_at;
static int g_send_rc, g_sent, g_lost_at_answer;

static int64_t now_ms(void) { return g_now; }

static int
helper_send(helper_t *h, pkgi_request_t *req, int honour_cancel) {
  (void)h; (void)req; (void)honour_cancel;
  g_sent++;
  return g_send_rc;
}

static int
helper_recv(helper_t *h, pkgi_response_t *rsp, int timeout_ms, int honour_cancel) {
  (void)h; (void)honour_cancel;
  if(g_now + timeout_ms >= g_cancel_at) { g_now = g_cancel_at; return PKGI_E_CANCELED; }
  if(g_now + timeout_ms >= g_answer_at) { g_now = g_answer_at; rsp->result = 7; return g_lost_at_answer ? PKGI_E_BADREPLY : 0; }
  g_now += timeout_ms;
  return PKGI_E_TIMEOUT;
}

/* 1 MB a second until g_reads_until */
void
ps5tm_pkgstream_stats(ps5tm_pkgstream_stats_t *st) {
  memset(st, 0, sizeof(*st));
  st->served = (uint64_t)(g_now < g_reads_until ? g_now : g_reads_until) * 1000u;
}

static uint64_t g_shown;
static void job_index(const ps5tm_pkgstream_stats_t *st) { g_shown = st->served; }

#include "helper_install.inc"

static int g_ok, g_fail;

static void
is(const char *what, int64_t answer, int64_t reads, int64_t cancel, int want, int64_t want_ms) {
  helper_t h = { 0 };
  pkgi_request_t req;
  static pkgi_response_t rsp;
  int64_t waited = -1;
  memset(&req, 0, sizeof(req));
  g_now = 0;
  g_answer_at = answer;
  g_reads_until = reads;
  g_cancel_at = cancel;
  g_sent = 0;
  const int rc = helper_install(&h, &req, &rsp, 120000, &waited);
  const int good = rc == want && waited == want_ms && g_sent == 1 && (rc != 0 || rsp.result == 7);
  if(good) g_ok++;
  else { g_fail++; printf("FAIL %s: %d after %lld ms\n", what, rc, (long long)waited); }
}

int
main(void) {
  const int64_t never = INT64_MAX / 2;
  is("a small package", 2500, 2000, never, 0, 2500);
  is("an index that takes longer than two minutes", 160000, 153000, never, 0, 160000);
  if(g_shown == 153000000u) g_ok++;
  else { g_fail++; printf("FAIL how far the reading is: %llu\n", (unsigned long long)g_shown); }
  is("one that takes an hour", 3600000, 3600000, never, 0, 3600000);
  is("the console works on after the last byte", 250000, 153000, never, 0, 250000);
  is("nothing is read at all", never, 0, never, PKGI_E_TIMEOUT, 120000);
  is("it stops reading on the way", never, 60000, never, PKGI_E_TIMEOUT, 180000);
  is("cancelled while it reads", never, never, 130500, PKGI_E_CANCELED, 130500);
  g_lost_at_answer = 1;
  is("the helper is lost", 140000, 140000, never, PKGI_E_BADREPLY, 140000);
  g_send_rc = PKGI_E_TIMEOUT;
  is("the question does not go out", 1000, 0, never, PKGI_E_TIMEOUT, 0);
  printf("pkgwait: %d ok, %d failed\n", g_ok, g_fail);
  return g_fail != 0;
}
