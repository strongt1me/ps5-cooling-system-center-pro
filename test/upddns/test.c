/* Host test of src/upd_dns.c: the DNS servers of the console's network settings as the step after the public servers (after
 * Payload Manager 0.6.6, itsPLK; 08.12.2026). A small DNS server on 127.0.0.1 answers like a router would; the "public servers"
 * are addresses where nothing listens. Run: sh test/upddns/run.sh */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "upd_dns.h"
#include "upd_http.h"

static int g_fail;
#define CHECK(c, ...) do { if(!(c)) { g_fail++; printf("FEHLER %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

/* DoH is off in the tests; the symbol is still linked */
int
upd_http_fetch(const upd_req_t *req, size_t max, char **out, size_t *len, upd_res_t *res) {
  (void)req; (void)max; (void)out; (void)len; (void)res;
  return -1;
}

int
upd_random(void *buf, size_t n) {
  static unsigned x = 12345;
  for(size_t i = 0; i < n; i++) ((uint8_t *)buf)[i] = (uint8_t)((x = x * 1103515245u + 12345u) >> 16);
  return 0;
}

/* the answer the fake server gives: the address, 0 = NXDOMAIN */
static uint8_t g_answer[4];
static int g_nx, g_port, g_queries;

static void *
server(void *arg) {
  int fd = *(int *)arg;
  for(;;) {
    uint8_t q[512], r[600];
    struct sockaddr_in from;
    socklen_t fl = sizeof from;
    ssize_t n = recvfrom(fd, q, sizeof q, 0, (struct sockaddr *)&from, &fl);
    if(n < 12) continue;
    __atomic_add_fetch(&g_queries, 1, __ATOMIC_SEQ_CST);
    memcpy(r, q, (size_t)n);
    r[2] = 0x81;                      /* response, RD */
    r[3] = g_nx ? 0x83 : 0x80;        /* RA, rcode */
    r[6] = 0; r[7] = g_nx ? 0 : 1;    /* one answer */
    size_t pos = (size_t)n;
    if(!g_nx) {
      const uint8_t rr[] = { 0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4 };
      memcpy(r + pos, rr, sizeof rr);
      pos += sizeof rr;
      memcpy(r + pos, g_answer, 4);
      pos += 4;
    }
    sendto(fd, r, pos, 0, (struct sockaddr *)&from, fl);
  }
  return NULL;
}

int
main(void) {
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  struct sockaddr_in sa = { 0 };
  sa.sin_family = AF_INET;
  sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if(fd < 0 || bind(fd, (struct sockaddr *)&sa, sizeof sa)) { perror("bind"); return 2; }
  socklen_t sl = sizeof sa;
  getsockname(fd, (struct sockaddr *)&sa, &sl);
  g_port = ntohs(sa.sin_port);
  pthread_t th;
  pthread_create(&th, NULL, server, &fd);

  /* nothing listens on 127.0.0.2/.3 at that port: the "public servers" fail at once (refused) or time out */
  static const char *const pub[] = { "127.0.0.2", "127.0.0.3", NULL };
  static const char *const none[] = { NULL };
  static const char *const cons[] = { "127.0.0.1", NULL };
  static const char *const cons_dup[] = { "127.0.0.2", NULL };
  upd_dns_test_servers(pub, none, g_port, 0);

  /* 1: the console's DNS server answers with a public address -> used, source names it */
  upd_dns_answer_t a;
  memset(&a, 0, sizeof a);
  upd_dns_test_console(cons);
  memcpy(g_answer, (uint8_t[]){ 140, 82, 121, 4 }, 4);
  int rc = upd_dns_lookup("github.com", &a);
  CHECK(rc == 0 && a.n >= 1 && !strcmp(a.ip[0], "140.82.121.4"), "Konsolen-DNS: rc %d n %d ip %s", rc, a.n, a.n ? a.ip[0] : "-");
  CHECK(!strcmp(a.source, "console 127.0.0.1"), "Quelle: %s", a.source);

  /* 2: a sinkhole answer from the console's server does not count (a filtering DNS) */
  memset(&a, 0, sizeof a);
  memcpy(g_answer, (uint8_t[]){ 0, 0, 0, 0 }, 4);
  rc = upd_dns_lookup("blocked.example.org", &a);
  CHECK(rc != 0 && a.n == 0, "Sinkhole zählte: rc %d n %d src %s", rc, a.n, a.source);

  /* 3: NXDOMAIN from the console's server: no answer, no crash */
  memset(&a, 0, sizeof a);
  g_nx = 1;
  rc = upd_dns_lookup("nx.example.org", &a);
  CHECK(rc != 0, "NXDOMAIN zählte: rc %d", rc);
  g_nx = 0;

  /* 4: without console servers the chain is as before: nothing answers */
  memset(&a, 0, sizeof a);
  upd_dns_test_console(none);
  memcpy(g_answer, (uint8_t[]){ 140, 82, 121, 5 }, 4);
  int before = __atomic_load_n(&g_queries, __ATOMIC_SEQ_CST);
  rc = upd_dns_lookup("api.github.com", &a);
  CHECK(rc != 0 && __atomic_load_n(&g_queries, __ATOMIC_SEQ_CST) == before, "ohne Konsolen-DNS gefragt: rc %d", rc);

  /* 5: a console server that is one of the public ones is not asked twice */
  memset(&a, 0, sizeof a);
  upd_dns_test_console(cons_dup);
  rc = upd_dns_lookup("raw.githubusercontent.com", &a);
  CHECK(rc != 0 && __atomic_load_n(&g_queries, __ATOMIC_SEQ_CST) == before, "doppelt gefragt: rc %d", rc);

  printf("%s (%d Fehler)\n", g_fail ? "FEHLGESCHLAGEN" : "ok", g_fail);
  return g_fail ? 1 : 0;
}
