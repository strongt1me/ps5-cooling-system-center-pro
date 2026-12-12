/* Host test of src/reqstats.c: the counters behind GET /api/v1/diag/requests (12.12.2026). Needs gcc on Linux/WSL.
 *
 * The clock is the test's own (ps5tm_mono_ms below), so "the last minute" and "the last ten minutes" are checked without
 * waiting. The tables are global and never cleared: the cases run in order and each uses names of its own. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ps5tm.h"
#include "third_party/cJSON.h"

static uint64_t g_now = 5000000;                 /* not 0: a time of 0 marks an unused slot in reqstats.c */
uint64_t ps5tm_mono_ms(void) { return g_now; }

static int g_checks, g_failed;
#define CHECK(cond, ...) do { g_checks++; if(!(cond)) { g_failed++; printf("FEHLER %s:%d: ", __FILE__, __LINE__); \
                              printf(__VA_ARGS__); printf("\n"); } } while(0)

/* The JSON as a client sees it: printed and parsed again, so the test also proves it is valid. */
static cJSON *
snapshot(void) {
  cJSON *o = ps5tm_reqstats_json();
  if(!o) return NULL;
  char *txt = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  cJSON *back = txt ? cJSON_Parse(txt) : NULL;
  cJSON_free(txt);
  return back;
}

static const cJSON *
find_route(const cJSON *root, const char *method, const char *path, const char *peer, const char *agent) {
  const cJSON *e = NULL;
  cJSON_ArrayForEach(e, cJSON_GetObjectItemCaseSensitive(root, "routes")) {
    if(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(e, "method")), method) &&
       !strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(e, "path")), path) &&
       !strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(e, "peer")), peer) &&
       !strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(e, "agent")), agent))
      return e;
  }
  return NULL;
}

static const cJSON *
find_source(const cJSON *root, const char *where) {
  const cJSON *e = NULL;
  cJSON_ArrayForEach(e, cJSON_GetObjectItemCaseSensitive(root, "library_forget"))
    if(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(e, "where")), where)) return e;
  return NULL;
}

static double
num(const cJSON *e, const char *key) {
  return e ? cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(e, key)) : -1;
}

static int
count(const cJSON *root, const char *key) {
  return cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(root, key));
}

int
main(void) {
  /* 1. empty: both lists there, both empty */
  {
    cJSON *r = snapshot();
    CHECK(r != NULL, "JSON fehlt");
    CHECK(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(r, "ok")), "ok fehlt");
    CHECK(count(r, "routes") == 0 && count(r, "library_forget") == 0, "nicht leer am Anfang");
    cJSON_Delete(r);
  }

  /* 2. one route asked three times; a minute later it is still listed, with 0 in the last minute */
  {
    for(int i = 0; i < 3; i++) { ps5tm_reqstats_note("GET", "/api/v1/status", "192.168.1.37", "Mozilla/5.0"); g_now += 1000; }
    cJSON *r = snapshot();
    const cJSON *e = find_route(r, "GET", "/api/v1/status", "192.168.1.37", "Mozilla/5.0");
    CHECK(e != NULL, "Route fehlt");
    CHECK(num(e, "n_60s") == 3 && num(e, "total") == 3, "n_60s=%g total=%g", num(e, "n_60s"), num(e, "total"));
    CHECK(num(e, "last_ago_ms") == 1000, "last_ago_ms=%g", num(e, "last_ago_ms"));
    cJSON_Delete(r);
    g_now += 60000;
    r = snapshot();
    e = find_route(r, "GET", "/api/v1/status", "192.168.1.37", "Mozilla/5.0");
    CHECK(num(e, "n_60s") == 0 && num(e, "total") == 3, "nach 61 s: n_60s=%g total=%g", num(e, "n_60s"), num(e, "total"));
    cJSON_Delete(r);
  }

  /* 3. method, client and program each make an entry of their own */
  {
    ps5tm_reqstats_note("POST", "/api/v1/status", "192.168.1.37", "Mozilla/5.0");
    ps5tm_reqstats_note("GET", "/api/v1/status", "127.0.0.1", "Mozilla/5.0");
    ps5tm_reqstats_note("GET", "/api/v1/status", "192.168.1.37", "PS5CC-Vollbild");
    cJSON *r = snapshot();
    CHECK(count(r, "routes") == 4, "Einträge: %d statt 4", count(r, "routes"));
    CHECK(num(find_route(r, "POST", "/api/v1/status", "192.168.1.37", "Mozilla/5.0"), "total") == 1, "POST fehlt");
    CHECK(num(find_route(r, "GET", "/api/v1/status", "127.0.0.1", "Mozilla/5.0"), "total") == 1, "127.0.0.1 fehlt");
    CHECK(num(find_route(r, "GET", "/api/v1/status", "192.168.1.37", "PS5CC-Vollbild"), "total") == 1, "Programm fehlt");
    cJSON_Delete(r);
  }

  /* 4. missing client and program count as "", a missing method or path is not counted */
  {
    ps5tm_reqstats_note("GET", "/api/v1/nopeer", NULL, NULL);
    ps5tm_reqstats_note(NULL, "/api/v1/x", "1.2.3.4", "a");
    ps5tm_reqstats_note("GET", NULL, "1.2.3.4", "a");
    cJSON *r = snapshot();
    CHECK(find_route(r, "GET", "/api/v1/nopeer", "", "") != NULL, "Eintrag ohne Absender fehlt");
    CHECK(count(r, "routes") == 5, "Einträge: %d statt 5", count(r, "routes"));
    cJSON_Delete(r);
  }

  /* 5. long values are cut to their field (sanitizers watch the copies), and the cut ones still meet again */
  {
    char path[300], agent[300];
    memset(path, 'p', sizeof path - 1); path[sizeof path - 1] = 0; path[0] = '/';
    memset(agent, 'a', sizeof agent - 1); agent[sizeof agent - 1] = 0;
    ps5tm_reqstats_note("PROPFIND-LONG", path, "255.255.255.255-and-more", agent);
    ps5tm_reqstats_note("PROPFIND-LONG", path, "255.255.255.255-and-more", agent);
    cJSON *r = snapshot();
    const cJSON *e = NULL, *hit = NULL;
    cJSON_ArrayForEach(e, cJSON_GetObjectItemCaseSensitive(r, "routes"))
      if(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(e, "path"))[1] == 'p') hit = e;
    CHECK(hit != NULL, "langer Eintrag fehlt");
    CHECK(strlen(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(hit, "path"))) == 63, "Pfad nicht auf 63 gekürzt");
    CHECK(strlen(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(hit, "agent"))) == 39, "Programm nicht auf 39 gekürzt");
    CHECK(strlen(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(hit, "method"))) == 7, "Methode nicht auf 7 gekürzt");
    CHECK(strlen(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(hit, "peer"))) == 15, "Absender nicht auf 15 gekürzt");
    CHECK(num(hit, "total") == 2, "gekürzte Einträge treffen sich nicht: total=%g", num(hit, "total"));
    cJSON_Delete(r);
  }

  /* 6. "the last minute" keeps 64 times: up to about one request a second it is exact, past that it says 64 */
  {
    for(int i = 0; i < 100; i++) { ps5tm_reqstats_note("GET", "/api/v1/busy", "10.0.0.1", "t"); g_now += 100; }
    cJSON *r = snapshot();
    const cJSON *e = find_route(r, "GET", "/api/v1/busy", "10.0.0.1", "t");
    CHECK(num(e, "n_60s") == 64 && num(e, "total") == 100, "n_60s=%g total=%g", num(e, "n_60s"), num(e, "total"));
    /* most asked in the last minute comes first */
    const cJSON *first = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(r, "routes"), 0);
    CHECK(first != NULL && !strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(first, "path")), "/api/v1/busy"),
          "die meistgefragte Route steht nicht vorn");
    const cJSON *x = NULL;
    double prev = 1e9;
    int sorted = 1;
    cJSON_ArrayForEach(x, cJSON_GetObjectItemCaseSensitive(r, "routes")) { if(num(x, "n_60s") > prev) sorted = 0; prev = num(x, "n_60s"); }
    CHECK(sorted, "Routen nicht nach n_60s absteigend");
    cJSON_Delete(r);
  }

  /* 7. a full table (128) gives the entry asked longest ago to a new one */
  {
    g_now += 1000;
    ps5tm_reqstats_note("GET", "/api/v1/oldest", "10.0.0.2", "t");           /* asked first among the new ones */
    cJSON *r = snapshot();
    const int have = count(r, "routes");
    cJSON_Delete(r);
    /* the entries of cases 2-6 are older still: fill up, then push them all out */
    for(int i = 0; have + i < 128; i++) {
      char p[32];
      g_now += 10;
      snprintf(p, sizeof p, "/api/v1/fill/%d", i);
      ps5tm_reqstats_note("GET", p, "10.0.0.2", "t");
    }
    r = snapshot();
    CHECK(count(r, "routes") == 128, "Tabelle nicht voll: %d", count(r, "routes"));
    CHECK(find_route(r, "GET", "/api/v1/status", "192.168.1.37", "Mozilla/5.0") != NULL, "älteste Route fehlt zu früh");
    cJSON_Delete(r);
    g_now += 10;
    ps5tm_reqstats_note("GET", "/api/v1/newcomer", "10.0.0.2", "t");
    r = snapshot();
    CHECK(count(r, "routes") == 128, "Tabelle wächst über 128: %d", count(r, "routes"));
    CHECK(find_route(r, "GET", "/api/v1/newcomer", "10.0.0.2", "t") != NULL, "neue Route fehlt");
    /* the oldest was case 2's GET status (last asked before everything else) */
    CHECK(find_route(r, "GET", "/api/v1/status", "192.168.1.37", "Mozilla/5.0") == NULL, "älteste Route nicht verdrängt");
    CHECK(find_route(r, "GET", "/api/v1/oldest", "10.0.0.2", "t") != NULL, "eine jüngere Route wurde verdrängt");
    cJSON_Delete(r);
    /* a route asked again keeps its place: the next newcomer pushes out the next oldest, not it */
    g_now += 10;
    ps5tm_reqstats_note("GET", "/api/v1/oldest", "10.0.0.2", "t");
    for(int i = 0; i < 20; i++) { char p[32]; g_now += 10; snprintf(p, sizeof p, "/api/v1/late/%d", i); ps5tm_reqstats_note("GET", p, "10.0.0.2", "t"); }
    r = snapshot();
    const cJSON *o = find_route(r, "GET", "/api/v1/oldest", "10.0.0.2", "t");
    CHECK(o != NULL && num(o, "total") == 2, "wieder gefragte Route verdrängt oder neu gezählt");
    CHECK(count(r, "routes") == 128, "Tabelle nicht 128: %d", count(r, "routes"));
    /* all 20 newcomers stay (each took the place of an old entry, not of the newcomer before it) ... */
    int late = 0;
    for(int i = 0; i < 20; i++) { char p[32]; snprintf(p, sizeof p, "/api/v1/late/%d", i); late += find_route(r, "GET", p, "10.0.0.2", "t") != NULL; }
    CHECK(late == 20, "nur %d von 20 neuen Routen da", late);
    /* ... and the ones that went are the oldest: case 3's to case 6's, then the first fillers */
    CHECK(find_route(r, "POST", "/api/v1/status", "192.168.1.37", "Mozilla/5.0") == NULL, "zweitälteste Route nicht verdrängt");
    CHECK(find_route(r, "GET", "/api/v1/busy", "10.0.0.1", "t") == NULL, "alte Route aus Fall 6 nicht verdrängt");
    CHECK(find_route(r, "GET", "/api/v1/newcomer", "10.0.0.2", "t") != NULL, "jüngere Route verdrängt");
    cJSON_Delete(r);
  }

  /* 8. sources: the file name without its folder, ten minutes, last run first */
  {
    ps5tm_reqstats_forget("src/gamemove.c:826");
    g_now += 1000;
    ps5tm_reqstats_forget("src/gamemove.c:826");
    g_now += 1000;
    ps5tm_reqstats_forget("library.c:12");                                 /* no folder: kept as it is */
    g_now += 2000;
    cJSON *r = snapshot();
    const cJSON *g = find_source(r, "gamemove.c:826"), *l = find_source(r, "library.c:12");
    CHECK(g != NULL && find_source(r, "src/gamemove.c:826") == NULL, "Ordner nicht abgeschnitten");
    CHECK(num(g, "n_10min") == 2 && num(g, "total") == 2 && num(g, "last_ago_s") == 3, "gamemove: n=%g total=%g ago=%g",
          num(g, "n_10min"), num(g, "total"), num(g, "last_ago_s"));
    CHECK(num(l, "n_10min") == 1 && num(l, "last_ago_s") == 2, "library: n=%g ago=%g", num(l, "n_10min"), num(l, "last_ago_s"));
    const cJSON *first = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(r, "library_forget"), 0);
    CHECK(first == l, "zuletzt gelaufene Stelle steht nicht vorn");
    cJSON_Delete(r);
    ps5tm_reqstats_forget(NULL);                                           /* no place: counted under "" */
    g_now += 600001;
    r = snapshot();
    g = find_source(r, "gamemove.c:826");
    CHECK(num(g, "n_10min") == 0 && num(g, "total") == 2, "nach 10 min: n=%g total=%g", num(g, "n_10min"), num(g, "total"));
    CHECK(find_source(r, "") != NULL, "Stelle ohne Namen fehlt");
    cJSON_Delete(r);
  }

  /* 9. sources: 32 times in ten minutes at most, 48 places at most, the one run longest ago gives way */
  {
    for(int i = 0; i < 40; i++) { ps5tm_reqstats_forget("src/hot.c:1"); g_now += 100; }
    cJSON *r = snapshot();
    CHECK(num(find_source(r, "hot.c:1"), "n_10min") == 32, "n_10min=%g", num(find_source(r, "hot.c:1"), "n_10min"));
    const int have = count(r, "library_forget");
    cJSON_Delete(r);
    for(int i = 0; have + i < 48; i++) { char w[32]; g_now += 10; snprintf(w, sizeof w, "src/fill.c:%d", i); ps5tm_reqstats_forget(w); }
    g_now += 10;
    ps5tm_reqstats_forget("src/new.c:1");
    r = snapshot();
    CHECK(count(r, "library_forget") == 48, "Stellen: %d statt 48", count(r, "library_forget"));
    CHECK(find_source(r, "new.c:1") != NULL, "neue Stelle fehlt");
    CHECK(find_source(r, "gamemove.c:826") == NULL, "älteste Stelle nicht verdrängt");
    CHECK(find_source(r, "hot.c:1") != NULL, "jüngere Stelle verdrängt");
    cJSON_Delete(r);
    /* a second newcomer takes the next oldest place (library.c:12), not the first newcomer's */
    g_now += 10;
    ps5tm_reqstats_forget("src/new.c:2");
    r = snapshot();
    CHECK(find_source(r, "new.c:1") != NULL && find_source(r, "new.c:2") != NULL, "neue Stellen verdrängen einander");
    CHECK(find_source(r, "library.c:12") == NULL, "zweitälteste Stelle nicht verdrängt");
    cJSON_Delete(r);
  }

  printf("reqstats: %d checks, %d failed\n", g_checks, g_failed);
  return g_failed ? 1 : 0;
}
