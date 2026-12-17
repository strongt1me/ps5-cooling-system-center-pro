/* Host test of src/fpkgdup.c: a game that lies at Kraken Mount and ShadowMountPlus is unmounted at ShadowMountPlus after it ended;
   nothing else is touched. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ps5tm.h"
#include "third_party/cJSON.h"

static int g_fail, g_n;
#define CHECK(c) do { g_n++; if(!(c)) { g_fail++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while(0)

void ps5tm_fpkgdup_step(char playing[12]);

/* ---- stubs of what fpkgdup.c links against */
static char g_title[12], g_state[24] = "kein Spiel";
static int g_measured = 1;
static uint64_t g_age;
static int g_conflict, g_mounted = 1, g_unmounts, g_notices, g_warns, g_pkg;
static char g_conflict_id[12] = "PPSA02664", g_last[12];
static int g_refuse;                                /* so many asks are refused ("Device busy") */

void ps5tm_log(const char *level, const char *code, const char *fmt, ...) {
  (void)level; (void)fmt;
  if(code && !strcmp(code, "fpkg_dup_unmount_failed")) g_warns++;
}
void ps5tm_notify_plain(const char *fmt, ...) { (void)fmt; g_notices++; }
#undef pthread_create
int ps5tm_thread_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *x) { return pthread_create(t, a, f, x); }
int ps5tm_gamestate_measured(void) { return g_measured; }
uint64_t ps5tm_gamestate_age_ms(void) { return g_age; }
void ps5tm_gamestate_get(ps5tm_gamestate_t *o) {
  memset(o, 0, sizeof(*o));
  snprintf(o->title_id, sizeof(o->title_id), "%s", g_title);
  o->state = g_state;
}
cJSON *ps5tm_mounters_conflicts(void) {
  cJSON *arr = cJSON_CreateArray();
  if(g_conflict) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "title_id", g_conflict_id);
    cJSON *w = cJSON_AddObjectToObject(o, "other");
    cJSON_AddStringToObject(w, "by", "smp");
    cJSON_AddItemToArray(arr, o);
  }
  return arr;
}
int ps5tm_smp_find(const char *id, ps5tm_smp_game_t *out) {
  memset(out, 0, sizeof(*out));
  snprintf(out->title_id, sizeof(out->title_id), "%s", id);
  snprintf(out->source_type, sizeof(out->source_type), "%s", g_pkg ? "pkg" : "image");
  out->mounted = g_mounted;
  return 0;
}
int ps5tm_smpremount(const char *id, const char *a, char *msg, size_t n) {
  (void)msg; (void)n;
  CHECK(!strcmp(a, "unmount"));
  snprintf(g_last, sizeof(g_last), "%s", id);
  g_unmounts++;
  return g_unmounts <= g_refuse ? 502 : 200;
}
int ps5tm_library_launch_info(const char *id, char *name, size_t nn, char *link, size_t ln) {
  (void)link; (void)ln;
  snprintf(name, nn, "Spiel %s", id);
  return 0;
}
static int g_title_running;                        /* what the kernel says about the title: 0 no, 1 yes, -1 not to be known */
int ps5tm_procmgr_title_running(const char *id) { (void)id; return g_title_running; }

static void reset(void) {
  g_title[0] = 0;
  snprintf(g_state, sizeof(g_state), "kein Spiel");
  g_measured = 1; g_age = 0; g_conflict = 1; g_mounted = 1; g_pkg = 0;
  g_unmounts = g_notices = g_warns = 0;
  g_title_running = 0; g_refuse = 0; g_last[0] = 0;
  snprintf(g_conflict_id, sizeof(g_conflict_id), "PPSA02664");
}
static void play(char *playing, const char *id) {
  snprintf(g_title, sizeof(g_title), "%s", id);
  snprintf(g_state, sizeof(g_state), "%s", "läuft");
  ps5tm_fpkgdup_step(playing);
}
static void looks(char *playing, int n) { while(n-- > 0) ps5tm_fpkgdup_step(playing); }
static void quit_only(char *playing) {
  g_title[0] = 0;
  snprintf(g_state, sizeof(g_state), "kein Spiel");
  ps5tm_fpkgdup_step(playing);
}
/* the end, and the looks until ShadowMountPlus is asked */
static void quit_game(char *playing) { quit_only(playing); looks(playing, 4); }

int main(void) {
  char playing[12] = "";

  /* nothing played before: nothing happens */
  reset(); ps5tm_fpkgdup_step(playing);
  CHECK(g_unmounts == 0 && !playing[0]);

  /* a game at both mounters ends: unmounted once, the person is told */
  reset(); playing[0] = 0;
  play(playing, "PPSA02664"); CHECK(!strcmp(playing, "PPSA02664") && g_unmounts == 0);
  quit_game(playing);
  CHECK(g_unmounts == 1 && g_notices == 1 && !playing[0]);
  quit_game(playing); CHECK(g_unmounts == 1);                       /* not a second time */

  /* no conflict: nothing */
  reset(); playing[0] = 0; g_conflict = 0;
  play(playing, "PPSA02664"); quit_game(playing);
  CHECK(g_unmounts == 0);

  /* a conflict with another title: nothing */
  reset(); playing[0] = 0; snprintf(g_conflict_id, sizeof(g_conflict_id), "PPSA00001");
  play(playing, "PPSA02664"); quit_game(playing);
  CHECK(g_unmounts == 0);

  /* ShadowMountPlus does not hold it mounted: nothing to unmount */
  reset(); playing[0] = 0; g_mounted = 0;
  play(playing, "PPSA02664"); quit_game(playing);
  CHECK(g_unmounts == 0);

  /* an installed package at ShadowMountPlus is not its mount */
  reset(); playing[0] = 0; g_pkg = 1;
  play(playing, "PPSA02664"); quit_game(playing);
  CHECK(g_unmounts == 0);

  /* the app's own tile is never touched */
  reset(); playing[0] = 0; snprintf(g_conflict_id, sizeof(g_conflict_id), "FAKE86921");
  play(playing, "FAKE86921"); quit_game(playing);
  CHECK(g_unmounts == 0);

  /* a state that cannot be told, or an old reading, is no end */
  reset(); playing[0] = 0;
  play(playing, "PPSA02664");
  g_title[0] = 0; snprintf(g_state, sizeof(g_state), "nicht ermittelbar");
  ps5tm_fpkgdup_step(playing);
  CHECK(g_unmounts == 0 && !strcmp(playing, "PPSA02664"));
  snprintf(g_state, sizeof(g_state), "kein Spiel"); g_age = 60000;
  ps5tm_fpkgdup_step(playing);
  CHECK(g_unmounts == 0 && !strcmp(playing, "PPSA02664"));
  g_age = 0; g_measured = 0;
  ps5tm_fpkgdup_step(playing);
  CHECK(g_unmounts == 0);
  g_measured = 1;
  ps5tm_fpkgdup_step(playing); looks(playing, 4);
  CHECK(g_unmounts == 1);

  /* still playing: nothing */
  reset(); playing[0] = 0;
  play(playing, "PPSA02664"); play(playing, "PPSA02664");
  CHECK(g_unmounts == 0);

  /* the title runs again at once (the state, measured a few seconds ago, still said "no game"): it stays mounted (audit F-258) */
  reset(); playing[0] = 0;
  play(playing, "PPSA02664");
  g_title_running = 1; quit_game(playing);
  CHECK(g_unmounts == 0 && !playing[0]);

  /* the kernel cannot say (-1): as before, it is unmounted */
  reset(); playing[0] = 0;
  play(playing, "PPSA02664");
  g_title_running = -1; quit_game(playing);
  CHECK(g_unmounts == 1);

  /* ShadowMountPlus is not asked right after the end: it would refuse (Slim, 17.12.2026) */
  reset(); playing[0] = 0;
  play(playing, "PPSA02664"); quit_only(playing);
  CHECK(g_unmounts == 0 && !playing[0]);
  looks(playing, 3); CHECK(g_unmounts == 0);
  looks(playing, 1); CHECK(g_unmounts == 1 && g_notices == 1);
  looks(playing, 9); CHECK(g_unmounts == 1);

  /* it let go by itself meanwhile: nothing to ask, no warning */
  reset(); playing[0] = 0;
  play(playing, "PPSA02664"); quit_only(playing);
  g_mounted = 0; looks(playing, 9);
  CHECK(g_unmounts == 0 && g_warns == 0 && g_notices == 0);

  /* refused twice, then done: one notice, no warning */
  reset(); playing[0] = 0; g_refuse = 2;
  play(playing, "PPSA02664"); quit_only(playing); looks(playing, 9);
  CHECK(g_unmounts == 3 && g_warns == 0 && g_notices == 1);

  /* refused every time: four tries, one warning, then it is left alone */
  reset(); playing[0] = 0; g_refuse = 99;
  play(playing, "PPSA02664"); quit_only(playing); looks(playing, 20);
  CHECK(g_unmounts == 4 && g_warns == 1 && g_notices == 0);

  /* the same game again before it was asked: left mounted, its next end counts */
  reset(); playing[0] = 0;
  play(playing, "PPSA02664"); quit_only(playing); play(playing, "PPSA02664");
  for(int i = 0; i < 9; i++) play(playing, "PPSA02664");
  CHECK(g_unmounts == 0);
  quit_game(playing); CHECK(g_unmounts == 1);

  /* another game starts and plays on: the one before is unmounted all the same */
  reset(); playing[0] = 0;
  play(playing, "PPSA02664"); quit_only(playing);
  for(int i = 0; i < 9; i++) play(playing, "PPSA07029");
  CHECK(g_unmounts == 1 && !strcmp(g_last, "PPSA02664") && !strcmp(playing, "PPSA07029"));

  /* a second one ends while the first is still to be unmounted: the first gets its turn at once */
  reset(); playing[0] = 0;
  play(playing, "PPSA02664"); quit_only(playing);
  play(playing, "PPSA07029"); quit_only(playing);
  CHECK(g_unmounts == 1 && !strcmp(g_last, "PPSA02664"));

  printf("%d Prüfungen, %d Fehler\n", g_n, g_fail);
  return g_fail ? 1 : 0;
}
