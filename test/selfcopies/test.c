/* Host test of src/selfcopies.c: the version mark, the new file name, the line of autoload.txt and its rewrite, the search and the
   replacement in test folders (the drive gate as a stub that can say "being ejected") and the Payload Manager (its answers faked). */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>

#include "lhttp.h"
#include "ps5tm.h"
#include "selfcopies.h"
#include "selfupdate.h"
#include "upd_http.h"

/* ---- stubs (selfupdate.c is linked for the version order) */
#undef pthread_create
int ps5tm_thread_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *x) { return pthread_create(t, a, f, x); }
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
int upd_http_fetch(const upd_req_t *r, size_t m, char **o, size_t *l, upd_res_t *res) { (void)r; (void)m; *o = NULL; *l = 0; memset(res, 0, sizeof *res); return -1; }
uint32_t libdeflate_crc32(uint32_t crc, const void *buf, size_t len) { (void)buf; (void)len; return crc; }

static int g_eject;                                    /* 1: every drive is being ejected */
static int g_enters, g_leaves;
int ps5tm_drive_enter(const char *p) { (void)p; if(g_eject) return 0; g_enters++; return 7; }
void ps5tm_drive_leave(int t) { if(t > 0) g_leaves++; }

/* the Payload Manager */
static const char *g_pm_status, *g_pm_answer;
static int g_pm_answer_http = 200, g_pm_refreshes;
static char g_pm_path[1024], g_pm_headers[128];
/* its own page's requests (a copy added by hand); the install and the source change what the lists answer */
static const char *g_pm_list, *g_pm_list2, *g_pm_cfg, *g_pm_cfg2, *g_pm_sources, *g_pm_add, *g_pm_inst;
static char g_pm_add_path[1024], g_pm_inst_path[1024];
static int g_pm_adds, g_pm_insts;
int
ps5tm_lhttp_h(int port, const char *method, const char *path, const char *ct, const char *headers, const char *body, size_t bl, int to,
              unsigned char **out, size_t *on) {
  (void)ct; (void)body; (void)bl; (void)to;
  *out = NULL;
  *on = 0;
  if(port != 8084) return -1;
  const char *a;
  int http = 200;
  if(!strcmp(method, "GET")) {
    if(!strcmp(path, "/list_payloads")) a = g_pm_insts && g_pm_list2 ? g_pm_list2 : g_pm_list;
    else if(!strcmp(path, "/get_config")) a = g_pm_insts && g_pm_cfg2 ? g_pm_cfg2 : g_pm_cfg;
    else if(!strcmp(path, "/sources_list")) a = g_pm_sources;
    else a = NULL;
    if(strncmp(path, "/api/", 5)) {
      if(!a) return 404;
      goto answer;
    }
    if(!g_pm_status) return -1;
    if(strstr(path, "refresh=1")) g_pm_refreshes++;
    a = g_pm_status;
  } else {
    snprintf(g_pm_headers, sizeof g_pm_headers, "%s", headers ? headers : "");
    if(!strncmp(path, "/sources_add?", 13)) {
      g_pm_adds++;
      snprintf(g_pm_add_path, sizeof g_pm_add_path, "%s", path);
      a = g_pm_add;
      goto answer;
    }
    if(!strncmp(path, "/repository_install?", 20)) {
      snprintf(g_pm_inst_path, sizeof g_pm_inst_path, "%s", path);
      if(!g_pm_inst) return LHTTP_NO_ANSWER;
      g_pm_insts++;
      a = g_pm_inst;
      goto answer;
    }
    snprintf(g_pm_path, sizeof g_pm_path, "%s", path);
    if(!g_pm_answer) return LHTTP_NO_ANSWER;
    a = g_pm_answer;
    http = g_pm_answer_http;
  }
answer:
  *out = (unsigned char *)strdup(a);
  *on = strlen(a);
  return http;
}
int ps5tm_lhttp(int port, const char *m, const char *p, const char *ct, const char *b, size_t bl, int to, unsigned char **o, size_t *on) {
  return ps5tm_lhttp_h(port, m, p, ct, NULL, b, bl, to, o, on);
}

static int fails;
#define CHECK(c, ...) do { if(!(c)) { fails++; printf("FEHLER %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

static int exists(const char *p) { struct stat st; return stat(p, &st) == 0; }

static char *
slurp(const char *p, size_t *n) {
  FILE *f = fopen(p, "rb");
  if(!f) { *n = 0; return NULL; }
  fseek(f, 0, SEEK_END);
  long l = ftell(f);
  fseek(f, 0, SEEK_SET);
  char *b = malloc((size_t)l + 1);
  *n = fread(b, 1, (size_t)l, f);
  b[*n] = 0;
  fclose(f);
  return b;
}

static void
put(const char *p, const char *s) {
  FILE *f = fopen(p, "wb");
  fputs(s, f);
  fclose(f);
}

/* an ELF of size bytes with the mark at off ("" none) */
static void
fake_elf(const char *p, size_t size, size_t off, const char *mark, int fill) {
  char *b = malloc(size);
  memset(b, fill, size);
  memcpy(b, "\x7f" "ELF", 4);
  if(mark[0]) memcpy(b + off, mark, strlen(mark));
  FILE *f = fopen(p, "wb");
  fwrite(b, 1, size, f);
  fclose(f);
  free(b);
}

int
main(int argc, char **argv) {
  if(argc < 2) return 2;
  const char *root = argv[1];
  char p[600], q[600], v[24], name[160];

  /* ---- the version mark */
  {
    static const unsigned char a[] = "xxPS5CC-VERSION:2.15.2:yy";
    CHECK(ps5tm_sc_mark_version(a, sizeof a - 1, v, sizeof v) == 0 && !strcmp(v, "2.15.2"), "Marke 2.15.2: %s", v);
    static const unsigned char b[] = "PS5CC-VERSION:2.x:PS5CC-VERSION:1.77.1:";
    CHECK(ps5tm_sc_mark_version(b, sizeof b - 1, v, sizeof v) == 0 && !strcmp(v, "1.77.1"), "erst ungültig, dann 1.77.1: %s", v);
    static const unsigned char c[] = "PS5CC-VERSION:2.15.2";
    CHECK(ps5tm_sc_mark_version(c, sizeof c - 1, v, sizeof v) != 0, "Marke ohne Doppelpunkt am Ende des Puffers");
    static const unsigned char d[] = "PS5CC-VERSION:2:";
    CHECK(ps5tm_sc_mark_version(d, sizeof d - 1, v, sizeof v) != 0, "Version ohne Punkt");
    static const unsigned char e[] = "PS5CC-VERSION:";
    CHECK(ps5tm_sc_mark_version(e, sizeof e - 1, v, sizeof v) != 0, "nur der Anfang der Marke");
  }

  /* ---- the new name */
  {
    CHECK(ps5tm_sc_new_name("PS5_Cooling_System_Center_v2.15.2.elf", "2.15.2", "2.16.0", name, sizeof name) == 1 &&
          !strcmp(name, "PS5_Cooling_System_Center_v2.16.0.elf"), "Release-Name: %s", name);
    CHECK(ps5tm_sc_new_name("cooling.elf", "2.15.2", "2.16.0", name, sizeof name) == 0 && !strcmp(name, "cooling.elf"), "fester Name: %s", name);
    CHECK(ps5tm_sc_new_name("app-12.15.2.elf", "2.15.2", "2.16.0", name, sizeof name) == 0, "12.15.2 ist nicht 2.15.2: %s", name);
    CHECK(ps5tm_sc_new_name("app-2.15.21.elf", "2.15.2", "2.16.0", name, sizeof name) == 0, "2.15.21 ist nicht 2.15.2: %s", name);
    CHECK(ps5tm_sc_new_name("app-2.15.2.1.elf", "2.15.2", "2.16.0", name, sizeof name) == 0, "2.15.2.1 ist nicht 2.15.2: %s", name);
    CHECK(ps5tm_sc_new_name("cc-2.15.2-2.15.2.elf", "2.15.2", "2.16.0", name, sizeof name) == 1 && !strcmp(name, "cc-2.16.0-2.15.2.elf"),
          "nur die erste Stelle: %s", name);
    CHECK(ps5tm_sc_new_name("2.15.2.elf", "2.15.2", "2.16.0", name, sizeof name) == 1 && !strcmp(name, "2.16.0.elf"), "am Anfang: %s", name);
    char small[12];
    CHECK(ps5tm_sc_new_name("cooling_v2.15.2.elf", "2.15.2", "2.16.10", small, sizeof small) == -1, "zu lang muss -1 sein");
  }

  /* ---- autoload.txt */
  {
    const char t[] = "\xEF\xBB\xBF" "!5000\r\n  pldmgr.elf \r\nPS5_Cooling_System_Center_v2.15.2.elf\r\ncooling.elf.bak\n!1000\ncooling.elf";
    CHECK(ps5tm_sc_autoload_line(t, sizeof t - 1, "pldmgr.elf", 0) == 2, "pldmgr.elf in Zeile 2 (Leerraum, CR)");
    CHECK(ps5tm_sc_autoload_line(t, sizeof t - 1, "PS5_Cooling_System_Center_v2.15.2.elf", 0) == 3, "Release-Name in Zeile 3");
    CHECK(ps5tm_sc_autoload_line(t, sizeof t - 1, "cooling.elf", 0) == 6, "cooling.elf in Zeile 6 (nicht .bak)");
    CHECK(ps5tm_sc_autoload_line(t, sizeof t - 1, "!5000", 0) == 1, "die erste Zeile ohne BOM");
    CHECK(ps5tm_sc_autoload_line(t, sizeof t - 1, "fehlt.elf", 0) == 0, "nicht genannt: 0");
    CHECK(ps5tm_sc_autoload_line(NULL, 0, "x.elf", 0) == 0, "ohne Datei: 0");

    char *o = NULL;
    size_t on = 0;
    int r = ps5tm_sc_autoload_rewrite(t, sizeof t - 1, "PS5_Cooling_System_Center_v2.15.2.elf", "PS5_Cooling_System_Center_v2.16.0.elf", 0, &o, &on);
    const char want[] = "\xEF\xBB\xBF" "!5000\r\n  pldmgr.elf \r\nPS5_Cooling_System_Center_v2.16.0.elf\r\ncooling.elf.bak\n!1000\ncooling.elf";
    CHECK(r == 1 && on == sizeof want - 1 && !memcmp(o, want, on), "Umschreiben mit CRLF, BOM und ohne Zeilenende am Schluss: %d [%.*s]", r, (int)on, o);
    free(o);
    const char t2[] = "cooling.elf\n!5000\n cooling.elf\n";
    r = ps5tm_sc_autoload_rewrite(t2, sizeof t2 - 1, "cooling.elf", "cooling_v2.16.0.elf", 0, &o, &on);
    CHECK(r == 2 && !strcmp(o, "cooling_v2.16.0.elf\n!5000\n cooling_v2.16.0.elf\n"), "zwei Zeilen, Einrückung bleibt: %d [%s]", r, o);
    free(o);
    r = ps5tm_sc_autoload_rewrite(t2, sizeof t2 - 1, "andere.elf", "x.elf", 0, &o, &on);
    CHECK(r == 0 && on == sizeof t2 - 1 && !memcmp(o, t2, on), "nicht genannt: unverändert");
    free(o);
    r = ps5tm_sc_autoload_rewrite("", 0, "a.elf", "b.elf", 0, &o, &on);
    CHECK(r == 0 && on == 0, "leere Datei");
    free(o);
    /* a stick does not tell capitals from small letters: the autoloader loads App.elf for "app.elf" */
    const char t3[] = "!3000\r\nps5_cooling_system_center_v2.15.2.elf\r\n";
    CHECK(ps5tm_sc_autoload_line(t3, sizeof t3 - 1, "PS5_Cooling_System_Center_v2.15.2.elf", 0) == 0, "Groß/klein zählt ohne nocase");
    CHECK(ps5tm_sc_autoload_line(t3, sizeof t3 - 1, "PS5_Cooling_System_Center_v2.15.2.elf", 1) == 2, "nocase: Zeile 2");
    r = ps5tm_sc_autoload_rewrite(t3, sizeof t3 - 1, "PS5_Cooling_System_Center_v2.15.2.elf", "PS5_Cooling_System_Center_v2.16.0.elf", 1, &o, &on);
    CHECK(r == 1 && !strcmp(o, "!3000\r\nPS5_Cooling_System_Center_v2.16.0.elf\r\n"), "nocase: umgeschrieben [%s]", o);
    free(o);
  }

  /* ---- search and replacement in two test folders */
  char d1[512], d2[512], src[512];
  snprintf(d1, sizeof d1, "%s/usbtest/ps5_autoloader", root);
  snprintf(d2, sizeof d2, "%s/datatest/ps5_autoloader", root);
  const char *const roots[] = { d1, d2, "/nicht/da/ps5_autoloader" };
  ps5tm_sc_set_roots(roots, 3);
  snprintf(p, sizeof p, "%s/PS5_Cooling_System_Center_v2.14.0.elf", d1);
  fake_elf(p, (1 << 20) + 4096, (1 << 20) - 6, "PS5CC-VERSION:2.14.0:", 'a');             /* the mark across two stretches */
  snprintf(p, sizeof p, "%s/fremd.elf", d1);
  fake_elf(p, 300 << 10, 1000, "", 'f');                                                   /* not the app */
  snprintf(p, sizeof p, "%s/neuer.elf", d1);
  fake_elf(p, 300 << 10, 1000, "PS5CC-VERSION:2.99.0:", 'n');                              /* newer: stays */
  snprintf(p, sizeof p, "%s/klein.elf", d1);
  fake_elf(p, 1000, 100, "PS5CC-VERSION:2.10.0:", 'k');                                    /* too small for the app */
  snprintf(p, sizeof p, "%s/.ps5cc-alt.part", d1);
  put(p, "rest");
  {
    struct utimbuf old_t = { time(NULL) - 3600, time(NULL) - 3600 };   /* an hour old: cut off, not being written */
    utime(p, &old_t);
  }
  snprintf(p, sizeof p, "%s/.ps5cc-jung.part", d1);
  put(p, "wird gerade geschrieben");
  snprintf(p, sizeof p, "%s/x.elf.ps5cc-old", d1);
  put(p, "zur Seite getreten, ihre Datei fehlt");
  snprintf(p, sizeof p, "%s/y.elf.ps5cc-old", d1);
  put(p, "zur Seite getreten, ihre Datei ist da");
  snprintf(p, sizeof p, "%s/y.elf", d1);
  put(p, "neu");
  snprintf(p, sizeof p, "%s/autoload.txt", d1);
  put(p, "!5000\r\nPS5_Cooling_System_Center_v2.14.0.elf\r\nfremd.elf\r\n");
  snprintf(p, sizeof p, "%s/cooling.elf", d2);
  fake_elf(p, 400 << 10, 5000, "PS5CC-VERSION:2.15.1:", 'c');
  snprintf(p, sizeof p, "%s/autoload.txt", d2);
  put(p, "!5000\ncooling.elf");
  snprintf(src, sizeof src, "%s/neu.elf", root);
  fake_elf(src, 500 << 10, 7000, "PS5CC-VERSION:2.15.2:", 'N');

  ps5tm_sc_copy_t *c = calloc(PS5TM_SC_MAX, sizeof *c);
  g_pm_status = NULL;
  int n = ps5tm_sc_scan("2.15.2", c, PS5TM_SC_MAX);
  CHECK(n == 2, "zwei ältere Kopien erwartet, gefunden %d", n);
  snprintf(p, sizeof p, "%s/.ps5cc-alt.part", d1);
  CHECK(!exists(p), "der Rest eines abgebrochenen Ersetzens blieb liegen");
  snprintf(p, sizeof p, "%s/.ps5cc-jung.part", d1);
  CHECK(exists(p), "eine junge .part (vielleicht in Arbeit) wurde gelöscht");
  unlink(p);
  snprintf(p, sizeof p, "%s/x.elf", d1);
  CHECK(exists(p), "die zur Seite getretene Datei kam nicht zurück");
  unlink(p);
  snprintf(p, sizeof p, "%s/x.elf.ps5cc-old", d1);
  CHECK(!exists(p), "x.elf.ps5cc-old blieb liegen");
  snprintf(p, sizeof p, "%s/y.elf.ps5cc-old", d1);
  CHECK(!exists(p), "y.elf.ps5cc-old blieb liegen, obwohl y.elf da ist");
  snprintf(p, sizeof p, "%s/y.elf", d1);
  unlink(p);
  CHECK(g_enters > 0 && g_enters == g_leaves, "Laufwerks-Tor: %d mal betreten, %d mal verlassen", g_enters, g_leaves);
  int i1 = -1, i2 = -1;
  for(int i = 0; i < n; i++) {
    if(!strcmp(c[i].name, "PS5_Cooling_System_Center_v2.14.0.elf")) i1 = i;
    if(!strcmp(c[i].name, "cooling.elf")) i2 = i;
  }
  CHECK(i1 >= 0 && i2 >= 0, "beide Kopien gefunden");
  if(i1 >= 0 && i2 >= 0) {
    CHECK(!strcmp(c[i1].version, "2.14.0") && c[i1].line == 2 && c[i1].rename && !strcmp(c[i1].new_name, "PS5_Cooling_System_Center_v2.15.2.elf") &&
          !strcmp(c[i1].place, "Testordner") && c[i1].kind == PS5TM_SC_AUTOLOADER, "Kopie 1: %s v%s Zeile %d %s", c[i1].name, c[i1].version, c[i1].line, c[i1].new_name);
    CHECK(!strcmp(c[i2].version, "2.15.1") && c[i2].line == 2 && !c[i2].rename && !strcmp(c[i2].new_name, "cooling.elf"), "Kopie 2: v%s Zeile %d", c[i2].version, c[i2].line);
    snprintf(p, sizeof p, "%s/PS5_Cooling_System_Center_v2.14.0.elf", d1);
    CHECK(!strcmp(c[i1].id, p), "die Kennung ist der Pfad: %s", c[i1].id);

    char why[300];
    /* a drive that is being ejected is not touched */
    g_eject = 1;
    CHECK(ps5tm_sc_replace(&c[i1], src, "2.15.2", why, sizeof why) != 0 && strstr(why, "ausgeworfen"), "Auswurf: %s", why);
    CHECK(ps5tm_sc_scan("2.15.2", c + 8, 4) == 0, "beim Auswurf findet die Suche nichts");
    g_eject = 0;

    /* the new name is taken: nothing changes */
    snprintf(q, sizeof q, "%s/PS5_Cooling_System_Center_v2.15.2.elf", d1);
    put(q, "belegt");
    CHECK(ps5tm_sc_replace(&c[i1], src, "2.15.2", why, sizeof why) != 0 && strstr(why, "schon"), "Name belegt: %s", why);
    size_t ln;
    char *t = slurp(q, &ln);
    CHECK(t && !strcmp(t, "belegt"), "die fremde Datei mit dem neuen Namen blieb nicht");
    free(t);
    unlink(q);

    /* a copy that changed since the search is left alone */
    ps5tm_sc_copy_t ch = c[i2];
    ch.size++;
    CHECK(ps5tm_sc_replace(&ch, src, "2.15.2", why, sizeof why) != 0 && strstr(why, "geändert"), "geändert: %s", why);

    /* the replacement */
    g_enters = g_leaves = 0;
    CHECK(ps5tm_sc_replace(&c[i1], src, "2.15.2", why, sizeof why) == 0, "Kopie 1 ersetzen: %s", why);
    CHECK(ps5tm_sc_replace(&c[i2], src, "2.15.2", why, sizeof why) == 0, "Kopie 2 ersetzen: %s", why);
    CHECK(g_enters == g_leaves, "Laufwerks-Tor nach dem Ersetzen: %d/%d", g_enters, g_leaves);
    size_t a, b;
    char *x = slurp(src, &a), *y = slurp(q, &b);
    CHECK(x && y && a == b && !memcmp(x, y, a), "Kopie 1 hat nicht den Inhalt der neuen Datei");
    free(y);
    snprintf(p, sizeof p, "%s/PS5_Cooling_System_Center_v2.14.0.elf", d1);
    CHECK(!exists(p), "die alte Datei mit altem Namen blieb");
    snprintf(p, sizeof p, "%s/cooling.elf", d2);
    y = slurp(p, &b);
    CHECK(x && y && a == b && !memcmp(x, y, a), "Kopie 2 hat nicht den Inhalt der neuen Datei");
    free(y);
    free(x);
    snprintf(p, sizeof p, "%s/autoload.txt", d1);
    t = slurp(p, &ln);
    CHECK(t && !strcmp(t, "!5000\r\nPS5_Cooling_System_Center_v2.15.2.elf\r\nfremd.elf\r\n"), "autoload.txt 1: [%s]", t ? t : "");
    free(t);
    snprintf(p, sizeof p, "%s/autoload.txt", d2);
    t = slurp(p, &ln);
    CHECK(t && !strcmp(t, "!5000\ncooling.elf"), "autoload.txt 2 blieb nicht: [%s]", t ? t : "");
    free(t);
    snprintf(p, sizeof p, "%s/fremd.elf", d1);
    CHECK(exists(p), "fremd.elf fehlt");
    snprintf(p, sizeof p, "%s/neuer.elf", d1);
    CHECK(exists(p), "neuer.elf fehlt");
    CHECK(ps5tm_sc_scan("2.15.2", c, PS5TM_SC_MAX) == 0, "nach dem Ersetzen ist keine ältere Kopie mehr da");

    /* a run cut off after the new file was in place: the next one uses it, changes autoload.txt and removes the old file */
    snprintf(p, sizeof p, "%s/PS5_Cooling_System_Center_v2.13.0.elf", d1);
    fake_elf(p, 300 << 10, 2000, "PS5CC-VERSION:2.13.0:", 'z');
    snprintf(q, sizeof q, "%s/autoload.txt", d1);
    put(q, "PS5_Cooling_System_Center_v2.13.0.elf\nfremd.elf\n");
    n = ps5tm_sc_scan("2.15.2", c, PS5TM_SC_MAX);
    CHECK(n == 1 && c[0].rename && !strcmp(c[0].new_name, "PS5_Cooling_System_Center_v2.15.2.elf"), "abgebrochen: %d", n);
    if(n == 1) {
      CHECK(ps5tm_sc_replace(&c[0], src, "2.15.2", why, sizeof why) == 0, "abgebrochen, zu Ende geführt: %s", why);
      CHECK(!exists(p), "die alte Datei blieb");
      t = slurp(q, &ln);
      CHECK(t && !strcmp(t, "PS5_Cooling_System_Center_v2.15.2.elf\nfremd.elf\n"), "autoload.txt: [%s]", t ? t : "");
      free(t);
    }

    /* autoload.txt that cannot be read whole: the old file and its line stay, the new file goes again */
    snprintf(p, sizeof p, "%s/cool_v2.12.0.elf", d2);
    fake_elf(p, 300 << 10, 2000, "PS5CC-VERSION:2.12.0:", 'w');
    snprintf(q, sizeof q, "%s/autoload.txt", d2);
    unlink(q);
    mkdir(q, 0755);                                                                        /* a folder: open works, reading does not */
    n = ps5tm_sc_scan("2.15.2", c, PS5TM_SC_MAX);
    CHECK(n == 1 && c[0].rename, "unlesbar: %d", n);
    if(n == 1) {
      CHECK(ps5tm_sc_replace(&c[0], src, "2.15.2", why, sizeof why) != 0 && strstr(why, "ganz lesen"), "unlesbare autoload.txt: %s", why);
      CHECK(exists(p), "die alte Datei ging trotz unlesbarer autoload.txt");
      snprintf(p, sizeof p, "%s/cool_v2.15.2.elf", d2);
      CHECK(!exists(p), "die neue Datei blieb, obwohl autoload.txt sie nicht nennt");
    }
    rmdir(q);
    put(q, "!5000\ncooling.elf");
    snprintf(p, sizeof p, "%s/cool_v2.12.0.elf", d2);
    unlink(p);
  }

  /* ---- the Payload Manager */
  ps5tm_sc_set_roots(roots + 2, 1);
  g_pm_status = "{\"ok\":true,\"id\":\"ps5-cooling-system-center-pro\",\"installed\":true,\"slots\":["
                "{\"slot\":\"repo/ps5-cooling-system-center-pro@1a2b\",\"kind\":\"repo\",\"installed_version\":\"v2.14.0\",\"latest_version\":\"v2.15.2\","
                "\"update_available\":true,\"updatable\":true},"
                "{\"slot\":\"local/ps5_cooling_system_center\",\"kind\":\"local\",\"installed_version\":\"\",\"updatable\":false,\"reason\":\"local_slot\"},"
                "{\"slot\":\"repo/zwei@9f\",\"kind\":\"repo\",\"installed_version\":\"2.99.0\"},"
                "{\"slot\":\"repo/fremd@77\",\"kind\":\"repo\",\"installed_version\":\"2.1.0\"},"
                "{\"slot\":\"repo/a b\",\"kind\":\"repo\",\"installed_version\":\"2.1.0\"},"
                "{\"slot\":\"repo/weg@1\",\"kind\":\"repo\",\"installed_version\":\"2.1.0\",\"reason\":\"source_removed\"}]}";
  n = ps5tm_sc_scan("2.15.2", c, PS5TM_SC_MAX);
  CHECK(n == 1 && c[0].kind == PS5TM_SC_PLDMGR && !strcmp(c[0].id, "pldmgr:repo/ps5-cooling-system-center-pro@1a2b") && !strcmp(c[0].version, "2.14.0") &&
        !strcmp(c[0].place, "Payload Manager"), "Payload Manager: %d %s", n, n ? c[0].id : "");
  if(n == 1) {
    char why[300];
    g_pm_answer = "{\"ok\":true,\"updated\":true,\"slot\":\"repo/ps5-cooling-system-center-pro@1a2b\",\"previous_version\":\"v2.14.0\",\"version\":\"v2.15.2\"}";
    g_pm_refreshes = 0;
    CHECK(ps5tm_sc_pm_update(&c[0], "2.15.2", why, sizeof why) == 0, "Payload Manager aktualisieren: %s", why);
    CHECK(g_pm_refreshes == 1, "erst die Liste der Quelle frisch: %d", g_pm_refreshes);
    CHECK(!strcmp(g_pm_path, "/api/v1/update?slot=repo/ps5-cooling-system-center-pro@1a2b"), "Pfad: %s", g_pm_path);
    CHECK(!strcmp(g_pm_headers, "X-PLDMGR-Request: 1\r\n"), "Kopfzeile: %s", g_pm_headers);
    g_pm_answer = "{\"ok\":false,\"error\":\"busy\",\"message\":\"x\"}";
    g_pm_answer_http = 409;
    CHECK(ps5tm_sc_pm_update(&c[0], "2.15.2", why, sizeof why) != 0 && strstr(why, "beschäftigt"), "busy: %s", why);
    g_pm_answer = "{\"ok\":true,\"updated\":false,\"slot\":\"x\",\"version\":\"v2.14.0\"}";
    g_pm_answer_http = 200;
    CHECK(ps5tm_sc_pm_update(&c[0], "2.15.2", why, sizeof why) != 0 && strstr(why, "keine neuere"), "nichts Neueres: %s", why);
    CHECK(ps5tm_sc_pm_update(&c[0], "2.16.0", why, sizeof why) != 0 && strstr(why, "nennt erst"), "Quelle zu alt: %s", why);
    g_pm_answer = NULL;
    CHECK(ps5tm_sc_pm_update(&c[0], "2.15.2", why, sizeof why) != 0 && strstr(why, "zeigt er selbst"), "keine Antwort: %s", why);
    ps5tm_sc_copy_t bad = c[0];
    snprintf(bad.slot, sizeof bad.slot, "repo/x?y=1");
    CHECK(ps5tm_sc_pm_update(&bad, "2.15.2", why, sizeof why) != 0, "ein fremder Platz-Name geht nicht in die Anfrage");
  }
  /* ---- a copy added to the Payload Manager by hand */
  {
#define SRC "https%3A%2F%2Fgithub.com%2Fstrongt1me%2Fps5-cooling-system-center-pro%2Freleases%2Flatest%2Fdownload%2Fpayload-manager.json"
#define NEWSLOT "repo/ps5-cooling-system-center-pro@1a2b"
    char why[300], v[24];
    CHECK(ps5tm_sc_pm_file_version("PS5_Cooling_System_Center_v2.10.0.elf", v, sizeof v) == 0 && !strcmp(v, "2.10.0"), "Dateiname");
    CHECK(ps5tm_sc_pm_file_version("PS5_Cooling_System_Center_v2.10.0 (1).elf", v, sizeof v) == 0 && !strcmp(v, "2.10.0"), "Dateiname mit (1)");
    CHECK(ps5tm_sc_pm_file_version("PS5_Cooling_System_Center_v2.10.0-fremd.elf", v, sizeof v) != 0, "anderer Bau");
    CHECK(ps5tm_sc_pm_file_version("PS5_Cooling_System_Center_v2.elf", v, sizeof v) != 0, "keine ganze Version");
    CHECK(ps5tm_sc_pm_file_version("PS5_Cooling_System_Center_v2.10.0.bin", v, sizeof v) != 0, "keine ELF");
    CHECK(ps5tm_sc_pm_file_version("cooling_v2.10.0.elf", v, sizeof v) != 0, "fremder Name");

    g_pm_status = "{\"ok\":true,\"installed\":false,\"slots\":[]}";
    g_pm_answer = NULL;
    g_pm_list = "{\"items\":[{\"slot\":\"repo/elfldr@e8\",\"kind\":\"repo\",\"filename\":\"elfldr_v0.28.elf\"},"
                "{\"slot\":\"local/ps5_cooling_system_center\",\"kind\":\"local\",\"filename\":\"PS5_Cooling_System_Center_v2.10.0.elf\"},"
                "{\"slot\":\"local/ps5_cooling_system_center-1\",\"kind\":\"local\",\"filename\":\"PS5_Cooling_System_Center_v2.15.2.elf\"},"
                "{\"slot\":\"local/x&y\",\"kind\":\"local\",\"filename\":\"PS5_Cooling_System_Center_v2.9.0.elf\"}]}";
    CHECK(ps5tm_sc_scan("2.15.2", c, PS5TM_SC_MAX) == 0, "ohne Autoloader-Liste wird nichts angeboten");
    g_pm_cfg = "{\"AUTOLOAD_LIST\":\"repo/elfldr@e8,!3000,local/ps5_cooling_system_center\"}";
    n = ps5tm_sc_scan("2.15.2", c, PS5TM_SC_MAX);
    CHECK(n == 1 && ps5tm_sc_pm_local(&c[0]) && !strcmp(c[0].id, "pldmgr:local/ps5_cooling_system_center") && !strcmp(c[0].version, "2.10.0") &&
          c[0].line == 3 && !strcmp(c[0].name, "PS5_Cooling_System_Center_v2.10.0.elf"), "von Hand hinzugefügt: %d", n);
    g_pm_status = NULL;
    CHECK(ps5tm_sc_scan("2.15.2", c + 1, PS5TM_SC_MAX - 1) == 0, "Schnittstelle aus: nichts");
    CHECK(ps5tm_sc_pm_update(&c[0], "2.15.2", why, sizeof why) != 0 && !g_pm_adds && !g_pm_insts, "Schnittstelle aus: nichts geändert (%s)", why);
    g_pm_status = "{\"ok\":true,\"installed\":false,\"slots\":[]}";

    /* refused: the source */
    g_pm_sources = "{\"sources\":[{\"id\":\"default\",\"url\":\"https://x/y.json\"}]}";
    g_pm_add = "{\"ok\":false,\"message\":\"URL unreachable\"}";
    CHECK(ps5tm_sc_pm_update(&c[0], "2.15.2", why, sizeof why) != 0 && strstr(why, "Quelle der App nicht an") && !g_pm_insts, "Quelle abgelehnt: %s", why);
    CHECK(!strcmp(g_pm_add_path, "/sources_add?url=" SRC), "Quelle: %s", g_pm_add_path);
    CHECK(!strcmp(g_pm_headers, "X-PLDMGR-Request: 1\r\n"), "Kopfzeile");
    /* refused: the install; no answer */
    g_pm_add = "{\"ok\":true,\"name\":\"x\"}";
    CHECK(ps5tm_sc_pm_update(&c[0], "2.15.2", why, sizeof why) != 0 && strstr(why, "zeigt er selbst"), "Installation ohne Antwort: %s", why);
    g_pm_inst = "{\"ok\":false,\"message\":\"Download or integrity verification failed\"}";
    CHECK(ps5tm_sc_pm_update(&c[0], "2.15.2", why, sizeof why) != 0 && strstr(why, "nicht aus der Quelle"), "Installation abgelehnt: %s", why);
    /* it works, the source is new */
    g_pm_adds = g_pm_insts = 0;
    g_pm_inst = "{\"ok\":true,\"slot\":\"" NEWSLOT "\",\"version\":\"v2.15.2\"}";
    g_pm_list2 = "{\"items\":[{\"slot\":\"" NEWSLOT "\",\"kind\":\"repo\"}]}";
    g_pm_cfg2 = "{\"AUTOLOAD_LIST\":\"repo/elfldr@e8,!3000," NEWSLOT "\"}";
    CHECK(ps5tm_sc_pm_update(&c[0], "2.15.2", why, sizeof why) == 0 && g_pm_adds == 1 && g_pm_insts == 1, "ersetzen: %s", why);
    CHECK(!strcmp(g_pm_inst_path, "/repository_install?id=ps5-cooling-system-center-pro&source_url=" SRC
                  "&mode=replace&replace_slot=local%2Fps5_cooling_system_center"), "Installation: %s", g_pm_inst_path);
    /* the source is there already: not entered twice; its list was old, so the interface updates the copy */
    g_pm_adds = g_pm_insts = 0;
    g_pm_sources = "{\"sources\":[{\"url\":\"https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json\"}]}";
    g_pm_inst = "{\"ok\":true,\"slot\":\"" NEWSLOT "\",\"version\":\"v2.15.1\"}";
    g_pm_answer = "{\"ok\":true,\"updated\":true,\"version\":\"v2.15.2\"}";
    g_pm_path[0] = 0;
    CHECK(ps5tm_sc_pm_update(&c[0], "2.15.2", why, sizeof why) == 0 && !g_pm_adds, "Quelle schon da: %s", why);
    CHECK(!strcmp(g_pm_path, "/api/v1/update?slot=" NEWSLOT), "danach Update: %s", g_pm_path);
    /* success reported, but the place in the autoloader is lost; the old one still there */
    g_pm_insts = 0;
    g_pm_cfg2 = "{\"AUTOLOAD_LIST\":\"repo/elfldr@e8,!3000\"}";
    CHECK(ps5tm_sc_pm_update(&c[0], "2.15.2", why, sizeof why) != 0 && strstr(why, "nicht an ihrem Platz"), "Platz fehlt: %s", why);
    g_pm_insts = 0;
    g_pm_cfg2 = "{\"AUTOLOAD_LIST\":\"repo/elfldr@e8,!3000," NEWSLOT "\"}";
    g_pm_list2 = "{\"items\":[{\"slot\":\"" NEWSLOT "\"},{\"slot\":\"local/ps5_cooling_system_center\"}]}";
    CHECK(ps5tm_sc_pm_update(&c[0], "2.15.2", why, sizeof why) != 0 && strstr(why, "nicht löschen"), "alte noch da: %s", why);
    /* two copies in its autoloader: the replacement would list one twice */
    g_pm_insts = 0;
    g_pm_cfg = "{\"AUTOLOAD_LIST\":\"" NEWSLOT ",local/ps5_cooling_system_center\"}";
    CHECK(ps5tm_sc_pm_update(&c[0], "2.15.2", why, sizeof why) != 0 && strstr(why, "zwei Kopien") && !g_pm_insts, "zwei Kopien: %s", why);
    g_pm_list = g_pm_cfg = NULL;
  }
  g_pm_status = "kein json";
  CHECK(ps5tm_sc_scan("2.15.2", c, PS5TM_SC_MAX) == 0, "unlesbare Antwort: nichts");
  free(c);

  printf("%s (%d Fehler)\n", fails ? "FEHLER" : "ok", fails);
  return fails ? 1 : 0;
}
