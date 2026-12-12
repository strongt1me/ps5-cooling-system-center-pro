/* Counts of the app's own HTTP routes and of the places that make the games list be read again (12.12.2026).
 *
 * A tool for finding faults, nothing more: the app does not log its requests, so whether the fullscreen app really asks a route
 * every 5 s could only be seen on the television, and why the list's mark changed without a job could only be guessed.
 * GET /api/v1/diag/requests shows both: per route and client how often it was asked in the last minute and in all, and per
 * source line how often ps5tm_library_forget() ran in the last ten minutes.
 *
 * Kept in memory only (a few dozen KB, fixed size, global - never on a thread's stack): a restart of the app starts at zero.
 * A table that is full gives the entry asked longest ago to the new one. */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ps5tm.h"
#include "third_party/cJSON.h"

#define RS_ROUTES   128
#define RS_TIMES    64            /* times kept per route: "last minute" is exact up to about one request a second */
#define RS_SOURCES  48
#define RS_STIMES   32            /* times kept per source: "last ten minutes" is exact up to 32 */

typedef struct {
  char     method[8];
  char     path[64];
  char     peer[16];
  char     agent[40];
  uint64_t total;
  uint64_t last_ms;
  uint64_t times[RS_TIMES];
  unsigned next;
} rs_route_t;

typedef struct {
  char     where[64];
  uint64_t total;
  uint64_t last_ms;
  uint64_t times[RS_STIMES];
  unsigned next;
} rs_source_t;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static rs_route_t  g_routes[RS_ROUTES];
static int         g_nroutes;
static rs_source_t g_sources[RS_SOURCES];
static int         g_nsources;

static void
copy(char *dst, size_t n, const char *src) {
  snprintf(dst, n, "%s", src ? src : "");
}

static int
oldest_route(void) {
  int o = 0;
  for(int i = 1; i < g_nroutes; i++)
    if(g_routes[i].last_ms < g_routes[o].last_ms) o = i;
  return o;
}

void
ps5tm_reqstats_note(const char *method, const char *path, const char *peer, const char *agent) {
  if(!method || !path) return;
  char m[8], p[64], pe[16], ag[40];
  copy(m, sizeof m, method);
  copy(p, sizeof p, path);
  copy(pe, sizeof pe, peer);
  copy(ag, sizeof ag, agent);
  const uint64_t now = ps5tm_mono_ms();
  pthread_mutex_lock(&g_lock);
  int at = -1;
  for(int i = 0; i < g_nroutes && at < 0; i++)
    if(!strcmp(g_routes[i].path, p) && !strcmp(g_routes[i].method, m) && !strcmp(g_routes[i].peer, pe) && !strcmp(g_routes[i].agent, ag))
      at = i;
  if(at < 0) {
    at = g_nroutes < RS_ROUTES ? g_nroutes++ : oldest_route();
    rs_route_t *r = &g_routes[at];
    memset(r, 0, sizeof *r);
    memcpy(r->method, m, sizeof m);
    memcpy(r->path, p, sizeof p);
    memcpy(r->peer, pe, sizeof pe);
    memcpy(r->agent, ag, sizeof ag);
  }
  rs_route_t *r = &g_routes[at];
  r->total++;
  r->last_ms = now;
  r->times[r->next++ % RS_TIMES] = now;
  pthread_mutex_unlock(&g_lock);
}

void
ps5tm_reqstats_forget(const char *where) {
  char w[64];
  const char *base = where ? strrchr(where, '/') : NULL;      /* "src/gamedelete.c:809" -> "gamedelete.c:809" */
  copy(w, sizeof w, base ? base + 1 : where);
  const uint64_t now = ps5tm_mono_ms();
  pthread_mutex_lock(&g_lock);
  int at = -1;
  for(int i = 0; i < g_nsources && at < 0; i++)
    if(!strcmp(g_sources[i].where, w)) at = i;
  if(at < 0) {
    if(g_nsources < RS_SOURCES) at = g_nsources++;
    else {
      at = 0;
      for(int i = 1; i < g_nsources; i++)
        if(g_sources[i].last_ms < g_sources[at].last_ms) at = i;
    }
    memset(&g_sources[at], 0, sizeof g_sources[at]);
    memcpy(g_sources[at].where, w, sizeof w);
  }
  rs_source_t *s = &g_sources[at];
  s->total++;
  s->last_ms = now;
  s->times[s->next++ % RS_STIMES] = now;
  pthread_mutex_unlock(&g_lock);
}

static int
within(const uint64_t *times, unsigned kept, unsigned next, uint64_t now, uint64_t span_ms) {
  int n = 0;
  const unsigned have = next < kept ? next : kept;
  for(unsigned i = 0; i < have; i++)
    if(times[i] && now - times[i] <= span_ms) n++;
  return n;
}

static int
by_recent(const void *a, const void *b) {
  const cJSON *x = *(cJSON *const *)a, *y = *(cJSON *const *)b;
  const double dx = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(x, "n_60s"));
  const double dy = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(y, "n_60s"));
  if(dx != dy) return dx < dy ? 1 : -1;
  const double lx = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(x, "last_ago_ms"));
  const double ly = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(y, "last_ago_ms"));
  return lx < ly ? -1 : lx > ly;
}

/* {ok, routes:[{method, path, peer, agent, n_60s, total, last_ago_ms}], library_forget:[{where, n_10min, total, last_ago_s}]};
   routes asked most in the last minute first, sources last run first. NULL without memory. */
cJSON *
ps5tm_reqstats_json(void) {
  rs_route_t  *r = malloc(sizeof g_routes);
  rs_source_t *s = malloc(sizeof g_sources);
  if(!r || !s) { free(r); free(s); return NULL; }
  pthread_mutex_lock(&g_lock);
  const int nr = g_nroutes, ns = g_nsources;
  memcpy(r, g_routes, sizeof g_routes);
  memcpy(s, g_sources, sizeof g_sources);
  pthread_mutex_unlock(&g_lock);
  const uint64_t now = ps5tm_mono_ms();

  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON *items[RS_ROUTES];
  int ni = 0;
  for(int i = 0; i < nr; i++) {
    cJSON *e = cJSON_CreateObject();
    cJSON_AddStringToObject(e, "method", r[i].method);
    cJSON_AddStringToObject(e, "path", r[i].path);
    cJSON_AddStringToObject(e, "peer", r[i].peer);
    cJSON_AddStringToObject(e, "agent", r[i].agent);
    cJSON_AddNumberToObject(e, "n_60s", within(r[i].times, RS_TIMES, r[i].next, now, 60000));
    cJSON_AddNumberToObject(e, "total", (double)r[i].total);
    cJSON_AddNumberToObject(e, "last_ago_ms", (double)(now - r[i].last_ms));
    items[ni++] = e;
  }
  qsort(items, (size_t)ni, sizeof items[0], by_recent);
  cJSON *ra = cJSON_AddArrayToObject(o, "routes");
  for(int i = 0; i < ni; i++) cJSON_AddItemToArray(ra, items[i]);

  cJSON *sa = cJSON_AddArrayToObject(o, "library_forget");
  int order[RS_SOURCES];
  for(int i = 0; i < ns; i++) order[i] = i;
  for(int i = 1; i < ns; i++)                                  /* last run first; a few dozen entries at most */
    for(int j = i; j > 0 && s[order[j]].last_ms > s[order[j - 1]].last_ms; j--) {
      const int t = order[j]; order[j] = order[j - 1]; order[j - 1] = t;
    }
  for(int k = 0; k < ns; k++) {
    const rs_source_t *x = &s[order[k]];
    cJSON *e = cJSON_CreateObject();
    cJSON_AddStringToObject(e, "where", x->where);
    cJSON_AddNumberToObject(e, "n_10min", within(x->times, RS_STIMES, x->next, now, 600000));
    cJSON_AddNumberToObject(e, "total", (double)x->total);
    cJSON_AddNumberToObject(e, "last_ago_s", (double)((now - x->last_ms) / 1000));
    cJSON_AddItemToArray(sa, e);
  }
  free(r);
  free(s);
  return o;
}
