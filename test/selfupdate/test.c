/* Host test of src/selfupdate.c: version order, the tile zip (only stored files of its own tile, CRC, no foreign path) and the replacement of a
   staged tile. Network, loader, jobs and processes are stubs. */
#include <errno.h>
#include <pthread.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ps5tm.h"
#include "selfupdate.h"
#include "upd_http.h"
#include "third_party/cJSON.h"

/* ---- stubs */
#undef pthread_create
int ps5tm_thread_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *x) { return pthread_create(t, a, f, x); }
void ps5tm_selfupdate_test_copies_job(const char *const *ids, int n);   /* selfupdate.c, host test only */
ps5tm_config_t g_config;
void ps5tm_config_lock(void) {}
void ps5tm_config_unlock(void) {}
void ps5tm_log(const char *level, const char *code, const char *fmt, ...) { (void)level; (void)code; (void)fmt; }
void ps5tm_notify_plain(const char *fmt, ...) { (void)fmt; }
uint64_t ps5tm_now_ms(void) { return 1765000000000ull; }
int ps5tm_jobs_busy_except(int self, int flags, char *why, size_t n) { (void)self; (void)flags; if(why && n) why[0] = 0; return 0; }
int ps5tm_convqueue_pending(void) { return 0; }
int ps5tm_pkgqueue_pending(void) { return 0; }
int ps5tm_procmgr_title_running(const char *t) { (void)t; return 0; }
int ps5tm_loader_inject_mem(const unsigned char *d, unsigned long n, const char **why) { (void)d; (void)n; (void)why; return -1; }
int upd_http(const upd_req_t *r, upd_res_t *res) { (void)r; memset(res, 0, sizeof *res); return -1; }
static int g_api_status;                         /* what GitHub's API says; 0: no answer at all */
int upd_http_fetch(const upd_req_t *r, size_t m, char **o, size_t *l, upd_res_t *res) {
  (void)r; (void)m; *o = NULL; *l = 0;
  memset(res, 0, sizeof *res);
  res->status = g_api_status;
  if(g_api_status) snprintf(res->step, sizeof res->step, "http_status");
  return -1;
}
/* the older copies (selfcopies.c): no drive, no Payload Manager */
int ps5tm_drive_enter(const char *p) { (void)p; return -1; }
void ps5tm_drive_leave(int t) { (void)t; }
int ps5tm_lhttp(int port, const char *m, const char *p, const char *ct, const char *b, size_t bl, int to, unsigned char **o, size_t *on) {
  (void)port; (void)m; (void)p; (void)ct; (void)b; (void)bl; (void)to; *o = NULL; *on = 0; return -1;
}
int ps5tm_lhttp_h(int port, const char *m, const char *p, const char *ct, const char *h, const char *b, size_t bl, int to, unsigned char **o, size_t *on) {
  (void)h; return ps5tm_lhttp(port, m, p, ct, b, bl, to, o, on);
}
uint32_t libdeflate_crc32(uint32_t crc, const void *buf, size_t len) {
  const unsigned char *p = buf;
  crc = ~crc;
  while(len--) { crc ^= *p++; for(int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1))); }
  return ~crc;
}

static int fails;
#define CHECK(c, ...) do { if(!(c)) { fails++; printf("FEHLER %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

static int exists(const char *p) { struct stat st; return stat(p, &st) == 0; }
static void slurp(const char *p, char *out, size_t n) {
  out[0] = 0;
  FILE *f = fopen(p, "r");
  if(!f) return;
  size_t r = fread(out, 1, n - 1, f);
  out[r] = 0;
  fclose(f);
}

static pthread_barrier_t g_bar;
static void *race(void *x) { pthread_barrier_wait(&g_bar); *(int *)x = ps5tm_selfupdate_apply("FAKE86921"); return NULL; }

int
main(int argc, char **argv) {
  if(argc < 2) return 2;
  const char *z = argv[1];                         /* folder with the zips made by run.sh */
  char p[512], why[300], buf[256];

  CHECK(ps5tm_selfupdate_newer("2.10.0", "2.9.9"), "2.10.0 > 2.9.9");
  CHECK(ps5tm_selfupdate_newer("v2.8.0", "2.7.0"), "v2.8.0 > 2.7.0");
  CHECK(!ps5tm_selfupdate_newer("2.7.0", "2.7.0"), "2.7.0 = 2.7.0");
  CHECK(!ps5tm_selfupdate_newer("2.7", "2.7.0"), "2.7 = 2.7.0");
  CHECK(!ps5tm_selfupdate_newer("2.6.9", "2.7.0"), "2.6.9 < 2.7.0");
  CHECK(ps5tm_selfupdate_newer("3.0.0", "2.99.99"), "3.0.0 > 2.99.99");
  /* opening the app: searches at once the first time, then at most every ten minutes, never with the search switched off or one running */
  CHECK(ps5tm_selfupdate_open_due(1, 0, 1000000, 0), "never searched: due");
  CHECK(!ps5tm_selfupdate_open_due(1, 0, 1000000, 999500), "500 s ago: not yet");
  CHECK(ps5tm_selfupdate_open_due(1, 0, 1000000, 999400), "600 s ago: due");
  CHECK(ps5tm_selfupdate_open_due(1, 0, 1000, 999999), "clock set back: due");
  CHECK(!ps5tm_selfupdate_open_due(0, 0, 1000000, 0), "switched off: never");
  CHECK(!ps5tm_selfupdate_open_due(1, 1, 1000000, 0), "one runs: not another");
  /* a new version is told once: a console notice only from the daily search, the open app counts as told */
  CHECK(ps5tm_selfupdate_tell(1, "2.11.0", "", PS5TM_SU_DAILY) == 2, "daily, new: notice");
  CHECK(ps5tm_selfupdate_tell(1, "2.11.0", "2.10.1", PS5TM_SU_DAILY) == 2, "daily, newer than the last told: notice");
  CHECK(ps5tm_selfupdate_tell(1, "2.11.0", "2.11.0", PS5TM_SU_DAILY) == 0, "daily, told already: nothing");
  CHECK(ps5tm_selfupdate_tell(1, "2.11.0", "", PS5TM_SU_OPENED) == 1, "opened: told, no notice");
  CHECK(ps5tm_selfupdate_tell(1, "2.11.0", "", PS5TM_SU_BUTTON) == 1, "button: told, no notice");
  CHECK(ps5tm_selfupdate_tell(0, "2.10.1", "", PS5TM_SU_DAILY) == 0, "nothing newer: nothing");
  CHECK(ps5tm_selfupdate_tell(1, "", "", PS5TM_SU_DAILY) == 0, "no version: nothing");

  /* "what is new": the points under "## Highlights", English before the folded German part */
  {
    static char hl[PS5TM_SU_HL_MAX][PS5TM_SU_HL_LEN];
    const char *body =
      "# Title v2.10.1\r\n\r\n## Highlights\r\n- **\"Update now\" is easy to find:** it sits at the bottom left.\r\n"
      "- **Opening the app looks** for a `new` version\r\n\r\n## New\r\n- not a highlight\r\n\r\n"
      "<details>\r\n<summary><b>Deutsch</b></summary>\r\n\r\n# Titel\r\n\r\n## Highlights\r\n- **Leicht zu finden:** links unten.\r\n"
      "- Zweiter Punkt\r\n- Dritter\r\n- Vierter\r\n- Fünfter\r\n\r\n## Neu\r\n- nein\r\n</details>\r\n";
    int n = ps5tm_selfupdate_highlights(body, 0, hl, PS5TM_SU_HL_MAX);
    CHECK(n == 2, "english: 2 points, got %d", n);
    CHECK(!strcmp(hl[0], "\"Update now\" is easy to find: it sits at the bottom left."), "english 1: %s", hl[0]);
    CHECK(!strcmp(hl[1], "Opening the app looks for a new version"), "english 2: %s", hl[1]);
    n = ps5tm_selfupdate_highlights(body, 1, hl, PS5TM_SU_HL_MAX);
    CHECK(n == 4, "german: at most 4 points, got %d", n);
    CHECK(!strcmp(hl[0], "Leicht zu finden: links unten."), "german 1: %s", hl[0]);
    CHECK(ps5tm_selfupdate_highlights("## Highlights\n- only english\n", 1, hl, 4) == 0, "no German part: none");
    CHECK(ps5tm_selfupdate_highlights("## New\n- x\n", 0, hl, 4) == 0, "no highlights: none");
    CHECK(ps5tm_selfupdate_highlights(NULL, 0, hl, 4) == 0, "no body: none");
    char longb[1200] = "## Highlights\n- ";
    for(int i = 0; i < 150; i++) strcat(longb, "\xC3\xA4");   /* 300 bytes of "ä" */
    n = ps5tm_selfupdate_highlights(longb, 0, hl, 4);
    size_t l = strlen(hl[0]);
    CHECK(n == 1 && l < PS5TM_SU_HL_LEN && !strcmp(hl[0] + l - 3, "\xE2\x80\xA6") && (l - 3) % 2 == 0, "long point cut on a character with an ellipsis (%zu)", l);
  }

  /* a good zip */
  snprintf(p, sizeof p, "%s/good.zip", z);
  CHECK(ps5tm_selfupdate_unzip(p, "FAKE86921", SU_STAGE_TEST, why, sizeof why) == 0, "good.zip: %s", why);
  snprintf(p, sizeof p, "%s/FAKE86921/eboot.bin", SU_STAGE_TEST);
  slurp(p, buf, sizeof buf);
  CHECK(!strcmp(buf, "NEW-EBOOT PS5CC-VERSION:9.9.9:"), "eboot.bin: '%s'", buf);
  snprintf(p, sizeof p, "%s/FAKE86921/sce_sys/param.json", SU_STAGE_TEST);
  CHECK(exists(p), "sce_sys/param.json fehlt");

  /* refused: a foreign path, another tile, a packed file, a broken byte, no eboot.bin */
  static const char *const bad[] = { "evil.zip", "other.zip", "deflated.zip", "crc.zip", "noeboot.zip", "abs.zip" };
  for(size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
    snprintf(p, sizeof p, "%s/%s", z, bad[i]);
    why[0] = 0;
    CHECK(ps5tm_selfupdate_unzip(p, "FAKE86922", SU_STAGE_TEST, why, sizeof why) != 0, "%s wurde angenommen", bad[i]);
    snprintf(p, sizeof p, "%s/FAKE86922", SU_STAGE_TEST);
    CHECK(!exists(p), "%s: Reste in der Bühne", bad[i]);
    snprintf(p, sizeof p, "%s/../evil.txt", SU_STAGE_TEST);
    CHECK(!exists(p), "%s: Datei außerhalb geschrieben", bad[i]);
    printf("  abgelehnt %-13s %s\n", bad[i], why);
  }

  /* the replacement: new files over the old, files the zip does not have stay */
  snprintf(p, sizeof p, "%s/FAKE86921.ready", SU_STAGE_TEST);
  FILE *f = fopen(p, "w"); fputs("9.9.9", f); fclose(f);
  CHECK(ps5tm_selfupdate_apply("FAKE86921") == 1, "apply");
  snprintf(p, sizeof p, "%s/FAKE86921/eboot.bin", SU_HOMEBREW_TEST);
  slurp(p, buf, sizeof buf);
  CHECK(!strcmp(buf, "NEW-EBOOT PS5CC-VERSION:9.9.9:"), "eboot.bin nach dem Ersetzen: '%s'", buf);
  snprintf(p, sizeof p, "%s/FAKE86921/keep.txt", SU_HOMEBREW_TEST);
  CHECK(exists(p), "eine Datei, die die Release nicht hat, ist weg");
  snprintf(p, sizeof p, "%s/FAKE86921/sce_sys/param.json", SU_HOMEBREW_TEST);
  CHECK(exists(p), "param.json fehlt nach dem Ersetzen");
  snprintf(p, sizeof p, "%s/FAKE86921.ready", SU_STAGE_TEST);
  CHECK(!exists(p), ".ready blieb");
  snprintf(p, sizeof p, "%s/FAKE86921", SU_STAGE_TEST);
  CHECK(!exists(p), "die Bühne blieb");
  CHECK(ps5tm_selfupdate_apply("FAKE86921") == 1, "apply ohne .ready");

  /* two threads at the same tile (the install and the ten-second look): each says "replaced", none "failed" (review 16.12.2026) */
  {
    int failed = 0;
    for(int k = 0; k < 60; k++) {
      char cmd[900];
      snprintf(cmd, sizeof cmd, "mkdir -p %s/FAKE86921/a && for i in 1 2 3 4 5 6 7 8 9 10 11 12; do echo n > %s/FAKE86921/a/$i; echo n > %s/FAKE86921/$i; done; "
               "printf 9.9.9 > %s/FAKE86921.ready", SU_STAGE_TEST, SU_STAGE_TEST, SU_STAGE_TEST, SU_STAGE_TEST);
      CHECK(system(cmd) == 0, "Bühne");
      pthread_t a, b;
      int ra = 0, rb = 0;
      pthread_barrier_init(&g_bar, NULL, 2);
      pthread_create(&a, NULL, race, &ra);
      pthread_create(&b, NULL, race, &rb);
      pthread_join(a, NULL);
      pthread_join(b, NULL);
      pthread_barrier_destroy(&g_bar);
      failed += ra != 1 || rb != 1;
    }
    CHECK(failed == 0, "zwei Fäden an einer Kachel: %d von 60 Läufen meldeten einen Fehler", failed);
  }

  /* unpacking again takes the note of the earlier try away before the first file is touched */
  snprintf(p, sizeof p, "%s/FAKE86921.ready", SU_STAGE_TEST);
  f = fopen(p, "w"); fputs("9.9.8", f); fclose(f);
  {
    char zp[600];
    snprintf(zp, sizeof zp, "%s/good.zip", z);
    CHECK(ps5tm_selfupdate_unzip(zp, "FAKE86921", SU_STAGE_TEST, why, sizeof why) == 0, "good.zip noch einmal: %s", why);
    CHECK(!exists(p), "die alte .ready blieb beim Entpacken liegen");
  }

  /* the older copies of the app in the answer and the actions (selfcopies.c; nothing found on the host) */
  {
    cJSON *o = ps5tm_selfupdate_json();
    CHECK(o && cJSON_IsArray(cJSON_GetObjectItem(o, "copies")) && cJSON_IsFalse(cJSON_GetObjectItem(o, "copies_pending")) &&
          cJSON_IsObject(cJSON_GetObjectItem(o, "copies_job")) && cJSON_IsString(cJSON_GetObjectItem(o, "copies_target")) &&
          cJSON_IsNumber(cJSON_GetObjectItem(o, "self_size")) && cJSON_IsBool(cJSON_GetObjectItem(o, "self_kept")), "Felder der älteren Kopien fehlen");
    cJSON *job = cJSON_GetObjectItem(o, "copies_job");
    CHECK(job && !strcmp(cJSON_GetObjectItem(job, "state")->valuestring, "idle"), "Ersetzen läuft schon?");
    cJSON_Delete(o);
    char m[400];
    cJSON *b = cJSON_Parse("{\"action\":\"copies_replace\",\"copies\":[\"/data/ps5_autoloader/x.elf\"]}");
    CHECK(ps5tm_selfupdate_action(b, m, sizeof m) == 400, "eine Kennung, die die Suche nicht fand, ersetzt nichts: %s", m);
    cJSON_Delete(b);
    b = cJSON_Parse("{\"action\":\"copies_replace\"}");
    CHECK(ps5tm_selfupdate_action(b, m, sizeof m) == 400, "ohne Liste: %s", m);
    cJSON_Delete(b);
    b = cJSON_Parse("{\"action\":\"copies_skip\"}");
    CHECK(ps5tm_selfupdate_action(b, m, sizeof m) == 200, "Nicht ersetzen: %s", m);
    cJSON_Delete(b);
    b = cJSON_Parse("{\"action\":\"copies_skip\",\"copies\":[\"/data/ps5_autoloader/x.elf\"]}");
    CHECK(ps5tm_selfupdate_action(b, m, sizeof m) == 200, "Nicht ersetzen, nur die gezeigten: %s", m);
    cJSON_Delete(b);
    b = cJSON_Parse("{\"action\":\"install\",\"copies\":[]}");
    CHECK(ps5tm_selfupdate_action(b, m, sizeof m) == 409, "ohne neuere Version kein Update: %s", m);
    cJSON_Delete(b);
  }

  /* Chosen, and the search of the job does not find it (the stick is out): that is said, and the job does not end as done
     (review 22.12.2026: it was left out without a word, and "none is there any more" covered a Payload Manager that answered late) */
  {
    static const char *const ids[] = { "/mnt/usb0/ps5_autoloader/alt.elf", "pldmgr:cooling" };
    ps5tm_selfupdate_test_copies_job(ids, 2);
    cJSON *o = ps5tm_selfupdate_json();
    const cJSON *job = cJSON_GetObjectItem(o, "copies_job");
    const char *st = job ? cJSON_GetStringValue(cJSON_GetObjectItem(job, "state")) : NULL, *msg = job ? cJSON_GetStringValue(cJSON_GetObjectItem(job, "message")) : NULL;
    CHECK(st && !strcmp(st, "failed"), "nicht gefundene Kopien: der Auftrag endet nicht als fertig (%s)", st ? st : "-");
    CHECK(msg && strstr(msg, "Nicht ersetzt: /mnt/usb0/ps5_autoloader/alt.elf (nicht gefunden)") && strstr(msg, "Nicht ersetzt: Payload Manager (nicht gefunden)"), "und nennt beide: %s", msg ? msg : "-");
    CHECK(msg && !strstr(msg, "Ersetzt:") && !strstr(msg, "mehr da"), "ohne „Ersetzt“: %s", msg ? msg : "-");
    cJSON_Delete(o);
  }

  /* Chosen on a page that was opened before the last replacing: the file is of this version by now. Nothing failed there. */
  {
    static char at[700];
    snprintf(at, sizeof at, "%s/aktuell.elf", PS5TM_DATA_DIR);
    FILE *f = fopen(at, "wb");
    CHECK(f != NULL, "aktuell.elf ließ sich nicht anlegen");
    if(f) {
      static unsigned char blk[300 * 1024];
      memcpy(blk, "\x7f" "ELF", 4);
      snprintf((char *)blk + 1000, 64, "PS5CC-" "VERSION:%s:", PS5TM_VERSION);
      fwrite(blk, 1, sizeof blk, f);
      fclose(f);
    }
    const char *ids[] = { at };
    ps5tm_selfupdate_test_copies_job(ids, 1);
    cJSON *o = ps5tm_selfupdate_json();
    const cJSON *job = cJSON_GetObjectItem(o, "copies_job");
    const char *st = job ? cJSON_GetStringValue(cJSON_GetObjectItem(job, "state")) : NULL, *msg = job ? cJSON_GetStringValue(cJSON_GetObjectItem(job, "message")) : NULL;
    CHECK(st && !strcmp(st, "done") && msg && strstr(msg, "Schon aktuell: /") && !strstr(msg, "Nicht ersetzt"), "eine Kopie dieser Version ist kein Fehler: %s, %s", st ? st : "-", msg ? msg : "-");
    cJSON_Delete(o);
    unlink(at);
  }

  /* "Nicht ersetzen", and the choice cannot be stored: the copies stay, and the answer says that the app will ask again */
  {
    char cmd[1400], m[400];
    snprintf(cmd, sizeof cmd, "rm -rf '%s/update/check.json' && mkdir -p '%s/update/check.json/x'", PS5TM_DATA_DIR, PS5TM_DATA_DIR);
    CHECK(system(cmd) == 0, "check.json ließ sich nicht versperren");
    cJSON *b = cJSON_Parse("{\"action\":\"copies_skip\"}");
    CHECK(ps5tm_selfupdate_action(b, m, sizeof m) == 500 && strstr(m, "nicht speichern"), "Nicht ersetzen ohne Speichern: %s", m);
    cJSON_Delete(b);
    snprintf(cmd, sizeof cmd, "rm -rf '%s/update/check.json'", PS5TM_DATA_DIR);
    CHECK(system(cmd) == 0, "check.json ließ sich nicht freigeben");
    b = cJSON_Parse("{\"action\":\"copies_skip\"}");
    CHECK(ps5tm_selfupdate_action(b, m, sizeof m) == 200, "und danach wieder: %s", m);
    cJSON_Delete(b);
    char p2[700];
    snprintf(p2, sizeof p2, "%s/update/check.json", PS5TM_DATA_DIR);
    CHECK(exists(p2), "check.json ist wieder eine Datei");
  }

  /* GitHub takes only so many questions an hour from one internet connection: the answer says that, not just a number (23.12.2026) */
  {
    static const struct { int status; const char *say; } t[] = {
      { 403, "begrenzt gerade die Anfragen" }, { 429, "begrenzt gerade die Anfragen" }, { 500, "nicht wie erwartet (http_status 500)" }, { 0, "nicht erreichbar" } };
    for(size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
      char m[400];
      g_api_status = t[i].status;
      cJSON *b = cJSON_Parse("{\"action\":\"check\"}");
      CHECK(ps5tm_selfupdate_action(b, m, sizeof m) == 502 && strstr(m, t[i].say), "Antwort %d: %s", t[i].status, m);
      cJSON_Delete(b);
    }
    g_api_status = 0;
  }

  printf("%s (%d Fehler)\n", fails ? "FEHLER" : "ok", fails);
  return fails ? 1 : 0;
}
