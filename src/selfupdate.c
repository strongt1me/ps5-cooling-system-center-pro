/* PS5 Cooling & System Center - Pro - the app updates itself from its GitHub releases (08.12.2026).
 *
 * Decisions of the user (08.12.2026):
 *  - the check is on by default (setting update_check): once a day the app asks GitHub for the newest release and only says so; nothing is
 *    installed without the person's click, and the check can be switched off;
 *  - an update replaces the app and only the tiles that are installed: only the browser tile, only the full-screen tile, or both.
 *
 * The way of an update (POST /api/v1/update {"action":"install"}):
 *  1. the release ELF and the zip of every installed tile (FAKE86921 full screen, FAKE86922 browser, in /data/homebrew) are downloaded into
 *     update/ with the app's own HTTPS client (upd_http.c, GitHub's roots only, every hop on github.com or *.githubusercontent.com); each file
 *     is kept only when its SHA-256 matches the digest GitHub gives for the asset (a release without digests is not installed);
 *  2. the ELF must be an ELF and carry "PS5CC-VERSION:<new version>:"; a zip must hold only stored files of its own tile, each with the right
 *     CRC-32, and its eboot.bin must carry the same mark. The files go into update/stage/<tile>/;
 *  3. a tile is replaced file by file (rename over the old file) when it does not run. A tile that runs (the full-screen app is open) keeps
 *     its staged files and update/stage/<tile>.ready: the app - this one or the new one, after its start - replaces it once it was closed;
 *  4. when no job of the app runs (jobreg.c), the new ELF is sent to the loader on 127.0.0.1:9021. The new copy ends this one at its start
 *     (main.c, instance lock and retire_siblings), as when a person sends the ELF by hand.
 * Lesson from PS5Upload 13.1.17/13.1.18 (helper replaced while the old one still ran, the console crashed once): the loader is never touched,
 * and the new ELF is sent only once everything else is done.
 *
 * Older copies of the app (selfcopies.c, 20.12.2026): the console may start an older copy again after the next jailbreak, from the folder of
 * its autoloader or from the Payload Manager. The question before the update lists them; what the person ticks goes with the checked ELF into
 * update/keep/, and the NEW version replaces them right after its start (the old one may not know how: the first update to a version with
 * this ran on an older one). A version that finds older copies and was told nothing about them asks once itself, and fetches its own ELF from
 * its release on GitHub (with the digest) when none was left for it. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include "ps5tm.h"
#include "selfcopies.h"
#include "selfupdate.h"
#include "sha256.h"
#include "third_party/cJSON.h"
#include "third_party/libdeflate/libdeflate.h"
#include "titleid.h"
#include "upd_http.h"

#ifndef SU_DIR
#define SU_DIR       PS5TM_DATA_DIR "/update"
#endif
#ifndef SU_HOMEBREW
#define SU_HOMEBREW  "/data/homebrew"
#endif
#define SU_STAGE     SU_DIR "/stage"
#define SU_STATE     SU_DIR "/check.json"
#define SU_KEEP      SU_DIR "/keep"         /* the checked ELF and the choice for the older copies, for the new version (the start cleans only the top) */
#define SU_DECISION  SU_KEEP "/copies.json"
#define SU_API       "https://api.github.com/repos/strongt1me/ps5-cooling-system-center-pro/releases/latest"
#define SU_TAG_API   "https://api.github.com/repos/strongt1me/ps5-cooling-system-center-pro/releases/tags/v"
#define SU_ELF_NAME  "PS5_Cooling_System_Center_v%s.elf"
#define SU_ELF_MAX   (96ll << 20)
#define SU_ZIP_MAX   (512ll << 20)
#define SU_RESTART_WAIT_S 180               /* the new copy ends this one within seconds; after this long it did not come up */
#define SU_DAY_MS    (24ull * 3600 * 1000)
#define SU_OPEN_S    600                    /* opening the app searches at most every ten minutes (GitHub allows 60 questions an hour) */

static const char *const k_tiles[2] = { PS5TM_TV_TITLE_ID, PS5TM_BROWSER_TITLE_ID };

/* ------------------------------------------------------------------ state */

typedef struct {
  char    name[96];
  char    url[384];
  char    sha[65];
  int64_t size;
  int     kind;               /* 0 app, 1 full-screen tile, 2 browser tile */
} su_asset_t;

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_check_queued; /* a search started with "wait": false and not finished yet (guarded by g_mu) */
static int64_t g_tried_s;  /* unix time of the last search that was started, successful or not (guarded by g_mu) */
static struct {
  /* the last check */
  int        checking;
  int64_t    checked_s;       /* unix time of the last answer from GitHub, 0 none */
  char       check_err[200];
  char       latest[24];      /* without "v" */
  char       html_url[200];
  char       published[32];
  su_asset_t assets[3];
  int        nassets;
  int64_t    dismissed_s;     /* "Später": the hint stays away until this time */
  char       dismissed_ver[24];
  char       told_ver[24];    /* the newest version the user has been told about (console notice or the hint in an open app) */
  char       hl[2][PS5TM_SU_HL_MAX][PS5TM_SU_HL_LEN];   /* "what is new" of the latest release: [0] German, [1] English */
  int        nhl[2];
  /* the job */
  int        state;           /* su_state_t */
  int64_t    done, total;
  char       file[96];
  char       msg[300];
} g;
static int g_asked;                                  /* under g_mu: "Jetzt suchen" was used since the start */

static volatile int g_abort;
static int g_started;

/* older copies of the app (all under g_mu) */
enum { CJ_IDLE, CJ_RUNNING, CJ_DONE, CJ_FAILED };
static const char *const k_cj_state[] = { "idle", "running", "done", "failed" };
static ps5tm_sc_copy_t g_copies[PS5TM_SC_MAX];       /* the last search */
static int     g_ncopies;
static char    g_copies_target[24];                  /* the version it compared with */
static int     g_cscan;                              /* a search runs */
static int64_t g_cscan_s;                            /* when the last one ended */
static char    g_cdecl_ver[24];                      /* "Nicht ersetzen": these copies stay in this version (check.json) */
static char    g_cdecl[PS5TM_SC_MAX][320];
static int     g_ncdecl;
static struct {
  int     state, seq;
  int64_t done, total, at;                           /* bytes of the download; unix time of the end */
  char    text[200];                                 /* what it does now */
  char    msg[900];                                  /* the result */
} g_cj;

typedef struct {
  int  n, nskip, from_update;                        /* from_update: the choice came with the update */
  char ids[PS5TM_SC_MAX][320];                       /* to replace */
  char skip[PS5TM_SC_MAX][320];                      /* shown and not ticked: these stay in this version (others found later are asked about) */
} cj_req_t;
static cj_req_t *g_inst_copies;                      /* the choice for the install thread (NULL: none was made) */
static int queue_copies_scan(void);

enum { SU_IDLE, SU_DOWNLOADING, SU_CHECKING, SU_INSTALLING, SU_WAITING, SU_RESTARTING, SU_DONE, SU_FAILED, SU_CANCELLED };
static const char *const k_state[] = { "idle", "downloading", "checking_files", "installing", "waiting", "restarting", "done", "failed", "cancelled" };

/* ------------------------------------------------------------------ small helpers */

/* "2.10.1" > "2.9.3": compared part by part as numbers; a leading "v" is skipped. 1 when a is newer than b. */
int
ps5tm_selfupdate_newer(const char *a, const char *b) {
  if(*a == 'v' || *a == 'V') a++;
  if(*b == 'v' || *b == 'V') b++;
  for(int i = 0; i < 4; i++) {
    long x = strtol(a, (char **)&a, 10), y = strtol(b, (char **)&b, 10);
    if(x != y) return x > y;
    if(*a == '.') a++;
    if(*b == '.') b++;
    if(!*a && !*b) break;
  }
  return 0;
}

static int
version_ok(const char *v) {
  size_t n = strlen(v);
  if(n < 1 || n > 20) return 0;
  for(size_t i = 0; i < n; i++)
    if(!((v[i] >= '0' && v[i] <= '9') || v[i] == '.')) return 0;
  return 1;
}

static int
mkdir_p(const char *path) {
  char p[512];
  snprintf(p, sizeof p, "%s", path);
  for(char *s = p + 1; *s; s++)
    if(*s == '/') { *s = 0; if(mkdir(p, 0777) != 0 && errno != EEXIST) return -1; *s = '/'; }
  return mkdir(p, 0777) == 0 || errno == EEXIST ? 0 : -1;
}

static void
rm_tree(const char *path) {
  struct stat st;
  if(lstat(path, &st) != 0) return;
  if(!S_ISDIR(st.st_mode)) { unlink(path); return; }
  DIR *d = opendir(path);
  if(d) {
    struct dirent *e;
    while((e = readdir(d))) {
      if(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
      char c[1024];
      snprintf(c, sizeof c, "%s/%s", path, e->d_name);
      rm_tree(c);
    }
    closedir(d);
  }
  rmdir(path);
}

static int
write_file_atomic(const char *path, const char *data, size_t n) {
  char tmp[512];
  snprintf(tmp, sizeof tmp, "%s.tmp", path);
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0666);
  if(fd < 0) return -1;
  int ok = write(fd, data, n) == (ssize_t)n && fsync(fd) == 0;
  close(fd);
  if(!ok || rename(tmp, path) != 0) { unlink(tmp); return -1; }
  return 0;
}

/* Whether a file holds this run of bytes (the version mark); read in pieces that overlap by the length of the mark. */
static int
file_has(const char *path, const char *needle) {
  size_t nl = strlen(needle);
  int fd = open(path, O_RDONLY);
  if(fd < 0) return 0;
  const size_t cap = 1 << 20;
  char *buf = malloc(cap + nl);
  if(!buf) { close(fd); return 0; }
  size_t keep = 0;
  int found = 0;
  ssize_t r;
  while(!found && (r = read(fd, buf + keep, cap)) > 0) {
    size_t have = keep + (size_t)r;
    for(size_t i = 0; i + nl <= have && !found; i++)
      if(buf[i] == needle[0] && !memcmp(buf + i, needle, nl)) found = 1;
    keep = have < nl ? have : nl - 1;
    memmove(buf, buf + have - keep, keep);
  }
  free(buf);
  close(fd);
  return found;
}

static int
tile_installed(const char *id) {
  char p[256];
  struct stat st;
  snprintf(p, sizeof p, SU_HOMEBREW "/%s/eboot.bin", id);
  return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

static void
set_job(int state, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

static void
set_job(int state, const char *fmt, ...) {
  pthread_mutex_lock(&g_mu);
  g.state = state;
  g.msg[0] = 0;
  if(fmt) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g.msg, sizeof g.msg, fmt, ap);
    va_end(ap);
  }
  pthread_mutex_unlock(&g_mu);
}

/* 1 and what it is while the app still has something to finish before it may be replaced: a job, or the next entry of the queue of conversions
   or of packages (between two of them no job runs: review 30.12.2026). */
static int
work_left(char *why, size_t n) {
  if(ps5tm_jobs_busy_except(-1, PS5TM_JOBS_NO_SMP, why, n)) return 1;
  const int conv = ps5tm_convqueue_pending();
  if(!conv && !ps5tm_pkgqueue_pending()) return 0;
  if(n) snprintf(why, n, conv ? "Die Konvertier-Warteschlange läuft noch" : "Die Paket-Warteschlange läuft noch");
  return 1;
}

/* ------------------------------------------------------------------ what is kept between runs */

/* {"de": [...], "en": [...]}: "what is new" of the latest release (g_mu held) */
static void
hl_add(cJSON *o, const char *key) {
  cJSON *h = cJSON_AddObjectToObject(o, key);
  for(int k = 0; k < 2; k++) {
    cJSON *a = cJSON_AddArrayToObject(h, k == 0 ? "de" : "en");
    for(int i = 0; i < g.nhl[k]; i++) cJSON_AddItemToArray(a, cJSON_CreateString(g.hl[k][i]));
  }
}

static void
hl_load(const cJSON *o) {
  for(int k = 0; k < 2; k++) {
    g.nhl[k] = 0;
    const cJSON *a = cJSON_GetObjectItem(o, k == 0 ? "de" : "en"), *s;
    cJSON_ArrayForEach(s, a) {
      if(g.nhl[k] >= PS5TM_SU_HL_MAX) break;
      if(cJSON_IsString(s) && s->valuestring[0]) snprintf(g.hl[k][g.nhl[k]++], PS5TM_SU_HL_LEN, "%s", s->valuestring);
    }
  }
}

/* 0, or -1 when check.json could not be written (said in the log). One at a time, from the snapshot to the rename: the daily check, a
   choice on the page and the copies job each save, write_file_atomic has one temporary name, and two of them at once left a file made of
   both, or the older state as the last one written (review 22.12.2026). */
static int
state_save(void) {
  static pthread_mutex_t one = PTHREAD_MUTEX_INITIALIZER;
  pthread_mutex_lock(&one);
  cJSON *j = cJSON_CreateObject();
  pthread_mutex_lock(&g_mu);
  cJSON_AddNumberToObject(j, "checked_s", (double)g.checked_s);
  cJSON_AddStringToObject(j, "latest", g.latest);
  cJSON_AddStringToObject(j, "html_url", g.html_url);
  cJSON_AddStringToObject(j, "published", g.published);
  cJSON_AddNumberToObject(j, "dismissed_s", (double)g.dismissed_s);
  cJSON_AddStringToObject(j, "dismissed_ver", g.dismissed_ver);
  cJSON_AddStringToObject(j, "told_ver", g.told_ver);
  cJSON_AddStringToObject(j, "copies_declined_ver", g_cdecl_ver);
  cJSON *cd = cJSON_AddArrayToObject(j, "copies_declined");
  for(int i = 0; i < g_ncdecl; i++) cJSON_AddItemToArray(cd, cJSON_CreateString(g_cdecl[i]));
  hl_add(j, "highlights");
  cJSON *a =cJSON_AddArrayToObject(j, "assets");
  for(int i = 0; i < g.nassets; i++) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "name", g.assets[i].name);
    cJSON_AddStringToObject(o, "url", g.assets[i].url);
    cJSON_AddStringToObject(o, "sha256", g.assets[i].sha);
    cJSON_AddNumberToObject(o, "size", (double)g.assets[i].size);
    cJSON_AddNumberToObject(o, "kind", g.assets[i].kind);
    cJSON_AddItemToArray(a, o);
  }
  pthread_mutex_unlock(&g_mu);
  char *s = j ? cJSON_PrintUnformatted(j) : NULL;
  cJSON_Delete(j);
  int rc = s ? 0 : -1;
  if(s) {
    (void)mkdir_p(SU_DIR);
    errno = 0;
    rc = write_file_atomic(SU_STATE, s, strlen(s));
    if(rc) PS5TM_WARN("update_state_save", "Update: Der Stand ließ sich nicht speichern (%s). Nach dem nächsten Start fragt die App manches noch einmal.", strerror(errno ? errno : EIO));
    free(s);
  } else {
    PS5TM_WARN("update_state_save", "Update: Der Stand ließ sich nicht speichern (%s). Nach dem nächsten Start fragt die App manches noch einmal.", strerror(ENOMEM));
  }
  pthread_mutex_unlock(&one);
  return rc;
}

static const char *
jstr(const cJSON *o, const char *k) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  return cJSON_IsString(v) ? v->valuestring : "";
}

static double
jnum(const cJSON *o, const char *k) {
  const cJSON *v = cJSON_GetObjectItem(o, k);
  return cJSON_IsNumber(v) ? v->valuedouble : 0;
}

static void
state_load(void) {
  FILE *f = fopen(SU_STATE, "r");
  if(!f) return;
  char *buf = malloc(64 << 10);
  size_t n = buf ? fread(buf, 1, (64 << 10) - 1, f) : 0;
  fclose(f);
  if(!buf) return;
  buf[n] = 0;
  cJSON *j = cJSON_Parse(buf);
  free(buf);
  if(!j) return;
  pthread_mutex_lock(&g_mu);
  g.checked_s = (int64_t)jnum(j, "checked_s");
  snprintf(g.latest, sizeof g.latest, "%s", jstr(j, "latest"));
  if(!version_ok(g.latest)) g.latest[0] = 0;
  snprintf(g.html_url, sizeof g.html_url, "%s", jstr(j, "html_url"));
  snprintf(g.published, sizeof g.published, "%s", jstr(j, "published"));
  g.dismissed_s = (int64_t)jnum(j, "dismissed_s");
  snprintf(g.dismissed_ver, sizeof g.dismissed_ver, "%s", jstr(j, "dismissed_ver"));
  snprintf(g.told_ver, sizeof g.told_ver, "%s", jstr(j, "told_ver"));
  snprintf(g_cdecl_ver, sizeof g_cdecl_ver, "%s", jstr(j, "copies_declined_ver"));
  g_ncdecl = 0;
  const cJSON *cd;
  cJSON_ArrayForEach(cd, cJSON_GetObjectItem(j, "copies_declined")) {
    if(g_ncdecl >= PS5TM_SC_MAX) break;
    if(cJSON_IsString(cd) && cd->valuestring[0] && strlen(cd->valuestring) < sizeof g_cdecl[0]) snprintf(g_cdecl[g_ncdecl++], sizeof g_cdecl[0], "%s", cd->valuestring);
  }
  hl_load(cJSON_GetObjectItem(j, "highlights"));
  g.nassets = 0;
  const cJSON *a = cJSON_GetObjectItem(j, "assets"), *o;
  cJSON_ArrayForEach(o, a) {
    if(g.nassets >= 3) break;
    su_asset_t *s = &g.assets[g.nassets];
    snprintf(s->name, sizeof s->name, "%s", jstr(o, "name"));
    snprintf(s->url, sizeof s->url, "%s", jstr(o, "url"));
    snprintf(s->sha, sizeof s->sha, "%s", jstr(o, "sha256"));
    s->size = (int64_t)jnum(o, "size");
    s->kind = (int)jnum(o, "kind");
    if(s->name[0] && s->url[0] && strlen(s->sha) == 64) g.nassets++;
  }
  pthread_mutex_unlock(&g_mu);
  cJSON_Delete(j);
}

/* ------------------------------------------------------------------ network */

static int
hop_ok(const char *host, int https, void *ctx) {
  (void)ctx;
  if(!https) return 0;
  if(!strcasecmp(host, "github.com") || !strcasecmp(host, "api.github.com")) return 1;
  size_t n = strlen(host);
  static const char tail[] = ".githubusercontent.com";
  return n > sizeof tail - 1 && !strcasecmp(host + n - (sizeof tail - 1), tail);
}

static void
req_init(upd_req_t *r, const char *url, int total_ms) {
  memset(r, 0, sizeof *r);
  r->url = url;
  r->trust = UPD_TRUST_WEB;
  r->max_redirects = 5;
  r->hop_ok = hop_ok;
  r->connect_ms = 15000;
  r->idle_ms = 30000;
  r->total_ms = total_ms;
  r->range_from = -1;
  r->range_to = -1;
}

/* Who started a search: it goes into the log line, and only the daily search in the background may put up a console notice. */
static const char *const k_why[] = { "täglich", "beim Öffnen", "Knopf" };

int
ps5tm_selfupdate_tell(int newer, const char *latest, const char *told, int why) {
  if(!newer || !latest[0] || !strcmp(latest, told)) return 0;
  return why == PS5TM_SU_DAILY ? 2 : 1;
}

/* One point of a list: "**" and "`" taken out, cut on a character boundary with "…" when it is too long. */
static void
hl_copy(char *out, const char *s, size_t len) {
  size_t o = 0, i = 0;
  while(i < len && (s[i] == ' ' || s[i] == '\t')) i++;
  while(i < len) {
    unsigned char c = (unsigned char)s[i];
    if(c == '`') { i++; continue; }
    if(c == '*' && i + 1 < len && s[i + 1] == '*') { i += 2; continue; }
    size_t cl = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
    if(i + cl > len) break;
    if(o + cl > PS5TM_SU_HL_LEN - 1 - 3) { memcpy(out + o, "\xE2\x80\xA6", 3); o += 3; break; }
    memcpy(out + o, s + i, cl);
    o += cl;
    i += cl;
  }
  while(o && out[o - 1] == ' ') o--;
  out[o] = 0;
}

int
ps5tm_selfupdate_highlights(const char *body, int german, char out[][PS5TM_SU_HL_LEN], int max) {
  if(!body || max <= 0) return 0;
  const char *summ = NULL, *de = NULL;           /* the <summary> that names "Deutsch", and the text after it */
  for(const char *p = strstr(body, "<summary"); p; p = strstr(p + 1, "<summary")) {
    const char *e = strstr(p, "</summary>");
    if(!e) break;
    const char *d = strstr(p, "Deutsch");
    if(d && d < e) { summ = p; de = e + 10; break; }
  }
  const char *p = german ? de : body, *end = german ? NULL : summ;
  int n = 0, in = 0;
  while(p && *p && (!end || p < end) && n < max) {
    const char *nl = strchr(p, '\n');
    size_t len = nl ? (size_t)(nl - p) : strlen(p);
    if(end && p + len > end) len = (size_t)(end - p);
    while(len && (p[len - 1] == '\r' || p[len - 1] == ' ')) len--;
    if(len >= 3 && !strncmp(p, "## ", 3)) {
      if(in) break;
      in = len == 13 && !strncmp(p + 3, "Highlights", 10);
    } else if(in && len > 2 && (p[0] == '-' || p[0] == '*') && p[1] == ' ') {
      hl_copy(out[n], p + 2, len - 2);
      if(out[n][0]) n++;
    } else if(in && len && p[0] == '<') {
      break;
    }
    p = nl ? nl + 1 : NULL;
  }
  return n;
}

/* Why GitHub's API gave no answer. Without a login it takes 60 questions an hour from one internet connection, all devices behind it counted
   together; after that it says 403 or 429 (seen at home on 23.12.2026: "http_status 403" told nobody what to do). */
static void
api_why(char *why, size_t wn, const upd_res_t *res) {
  if(res->status == 403 || res->status == 429) snprintf(why, wn, "GitHub begrenzt gerade die Anfragen von dieser Adresse (HTTP %d). Bitte später noch einmal.", res->status);
  else if(res->status) snprintf(why, wn, "GitHub antwortete nicht wie erwartet (%s %d).", res->step[0] ? res->step : "http", res->status);
  else if(upd_http_clock(res)) snprintf(why, wn, UPD_CLOCK_TEXT);
  else snprintf(why, wn, "GitHub ist nicht erreichbar (%s).", res->step[0] ? res->step : "network");
}

/* Reads the newest release (not a draft, not a pre-release: GitHub's "latest"). 0, or -1 with check_err set. */
static int
do_check(int why) {
  pthread_mutex_lock(&g_mu);
  if(g.checking) { pthread_mutex_unlock(&g_mu); return 1; }
  g.checking = 1;
  g_tried_s = (int64_t)(ps5tm_now_ms() / 1000);
  if(why == PS5TM_SU_BUTTON) g_asked = 1;
  pthread_mutex_unlock(&g_mu);

  upd_req_t r;
  req_init(&r, SU_API, 60 * 1000);
  r.extra_header = "Accept: application/vnd.github+json";
  upd_res_t res;
  char *body = NULL;
  size_t len = 0;
  char err[200] = "";
  cJSON *j = NULL;
  if(upd_http_fetch(&r, 1 << 20, &body, &len, &res) != 0) {
    api_why(err, sizeof err, &res);
  } else if(!(j = cJSON_Parse(body))) {
    snprintf(err, sizeof err, "Die Antwort von GitHub ließ sich nicht lesen.");
  }
  free(body);

  su_asset_t as[3];
  int nas = 0;
  char latest[24] = "", url[200] = "", pub[32] = "";
  static char hl[2][PS5TM_SU_HL_MAX][PS5TM_SU_HL_LEN];   /* only one search runs at a time (g.checking) */
  int nhl[2] = { 0, 0 };
  if(j) {
    for(int k = 0; k < 2; k++) nhl[k] = ps5tm_selfupdate_highlights(jstr(j, "body"), k == 0, hl[k], PS5TM_SU_HL_MAX);
    const char *tag = jstr(j, "tag_name");
    snprintf(latest, sizeof latest, "%s", tag[0] == 'v' || tag[0] == 'V' ? tag + 1 : tag);
    if(!version_ok(latest)) { snprintf(err, sizeof err, "Die neueste Release hat keine lesbare Versionsnummer (%.40s).", tag); latest[0] = 0; }
    snprintf(url, sizeof url, "%s", jstr(j, "html_url"));
    if(strncmp(url, "https://github.com/", 19)) url[0] = 0;
    snprintf(pub, sizeof pub, "%s", jstr(j, "published_at"));
    char elfname[96];
    snprintf(elfname, sizeof elfname, "PS5_Cooling_System_Center_v%s.elf", latest);
    const cJSON *o;
    cJSON_ArrayForEach(o, cJSON_GetObjectItem(j, "assets")) {
      const char *name = jstr(o, "name"), *dl = jstr(o, "browser_download_url"), *dg = jstr(o, "digest");
      int kind = !strcmp(name, elfname) ? 0 : !strcmp(name, PS5TM_TV_TITLE_ID ".zip") ? 1 : !strcmp(name, PS5TM_BROWSER_TITLE_ID ".zip") ? 2 : -1;
      if(kind < 0 || nas >= 3 || !latest[0]) continue;
      if(strncmp(dl, "https://github.com/", 19) || strncmp(dg, "sha256:", 7) || strlen(dg) != 71) continue;
      su_asset_t *s = &as[nas++];
      snprintf(s->name, sizeof s->name, "%s", name);
      snprintf(s->url, sizeof s->url, "%s", dl);
      snprintf(s->sha, sizeof s->sha, "%s", dg + 7);
      for(char *c = s->sha; *c; c++) if(*c >= 'A' && *c <= 'F') *c = (char)(*c - 'A' + 'a');
      s->size = (int64_t)jnum(o, "size");
      s->kind = kind;
    }
    cJSON_Delete(j);
  }

  pthread_mutex_lock(&g_mu);
  g.checking = 0;
  snprintf(g.check_err, sizeof g.check_err, "%s", err);
  if(!err[0]) {
    g.checked_s = (int64_t)(ps5tm_now_ms() / 1000);
    snprintf(g.latest, sizeof g.latest, "%s", latest);
    snprintf(g.html_url, sizeof g.html_url, "%s", url);
    snprintf(g.published, sizeof g.published, "%s", pub);
    memcpy(g.assets, as, sizeof as);
    g.nassets = nas;
    memcpy(g.hl, hl, sizeof hl);
    memcpy(g.nhl, nhl, sizeof nhl);
  }
  int newer = !err[0] && ps5tm_selfupdate_newer(latest, PS5TM_VERSION);
  /* a new version is told once: by a console notice when the daily search found it, or by the hint of the open app (10.12.2026) */
  int tell = err[0] ? 0 : ps5tm_selfupdate_tell(newer, latest, g.told_ver, why);
  if(tell) snprintf(g.told_ver, sizeof g.told_ver, "%s", latest);
  pthread_mutex_unlock(&g_mu);
  const char *w = k_why[why >= 0 && why <= PS5TM_SU_BUTTON ? why : 0];
  if(err[0]) { PS5TM_INFO("update_check_failed", "Suche nach einer neuen Version (%s): %s", w, err); return -1; }
  state_save();
  if(newer) PS5TM_INFO("update_available", "Suche nach einer neuen Version (%s): v%s auf GitHub, installiert ist v%s.", w, latest, PS5TM_VERSION);
  else PS5TM_INFO("update_none", "Suche nach einer neuen Version (%s): nichts Neues, v%s ist aktuell.", w, PS5TM_VERSION);
  if(tell == 2) ps5tm_notify_plain(PS5TM_APP_NAME " v%s ist da – in der App „Jetzt aktualisieren“ wählen", latest);
  (void)queue_copies_scan();                           /* the question before the update lists the copies older than the new version */
  return 0;
}

typedef struct {
  int            fd;
  int64_t        got, max;
  int64_t       *prog;        /* bytes so far, under g_mu: g.done or g_cj.done */
  ps5tm_sha256_t sha;
  int            too_big, write_failed, bad_status;
} dl_t;

static int
dl_head(void *ctx, const upd_res_t *res) {
  dl_t *d = ctx;
  if(res->status != 200) { d->bad_status = 1; return 1; }
  if(res->content_length > d->max) { d->too_big = 1; return 1; }
  return 0;
}

static int
dl_body(void *ctx, const void *data, size_t n) {
  dl_t *d = ctx;
  if(d->got + (int64_t)n > d->max) { d->too_big = 1; return 1; }
  const char *p = data;
  size_t left = n;
  while(left) {
    ssize_t w = write(d->fd, p, left);
    if(w <= 0) { if(w < 0 && errno == EINTR) continue; d->write_failed = 1; return 1; }
    p += w;
    left -= (size_t)w;
  }
  ps5tm_sha256_update(&d->sha, data, n);
  d->got += (int64_t)n;
  pthread_mutex_lock(&g_mu);
  *d->prog += (int64_t)n;
  pthread_mutex_unlock(&g_mu);
  return 0;
}

/* Downloads one asset to <dir>/<name>; 0 when its SHA-256 is GitHub's, else -1 with why. prog counts the bytes (g.done for the update, which
   also names the file; g_cj.done for the older copies). */
static int
download(const su_asset_t *a, const char *dir, int64_t *prog, volatile int *abort_flag, char *why, size_t wn) {
  char tmp[256], dst[256];
  snprintf(tmp, sizeof tmp, "%s/%s.part", dir, a->name);
  snprintf(dst, sizeof dst, "%s/%s", dir, a->name);
  if(prog == &g.done) {
    pthread_mutex_lock(&g_mu);
    snprintf(g.file, sizeof g.file, "%s", a->name);
    pthread_mutex_unlock(&g_mu);
  }
  dl_t *d = calloc(1, sizeof *d);
  if(!d) { snprintf(why, wn, "Kein Speicher."); return -1; }
  d->prog = prog;
  d->max = a->kind == 0 ? SU_ELF_MAX : SU_ZIP_MAX;
  ps5tm_sha256_init(&d->sha);
  d->fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0666);
  if(d->fd < 0) { snprintf(why, wn, "%s ließ sich nicht anlegen: %s", a->name, strerror(errno)); free(d); return -1; }
  upd_req_t r;
  req_init(&r, a->url, 30 * 60 * 1000);
  r.on_head = dl_head;
  r.on_body = dl_body;
  r.ctx = d;
  r.abort = abort_flag;
  upd_res_t res;
  int rc = upd_http(&r, &res);
  int ok_fs = fsync(d->fd) == 0;
  close(d->fd);
  char hex[65] = "";
  uint8_t dg[32];
  ps5tm_sha256_final(&d->sha, dg);
  ps5tm_sha256_hex(dg, hex);
  int fail = 1;
  if(abort_flag && *abort_flag) snprintf(why, wn, "Abgebrochen.");
  else if(d->too_big) snprintf(why, wn, "%s ist größer als erwartet.", a->name);
  else if(d->write_failed || !ok_fs) snprintf(why, wn, "%s ließ sich nicht schreiben (Speicher voll?).", a->name);
  else if(rc != 0 && upd_http_clock(&res)) snprintf(why, wn, UPD_CLOCK_TEXT);
  else if(rc != 0 || d->bad_status) {
    char code[48];
    upd_http_why(&res, code, sizeof code);
    snprintf(why, wn, "Der Download von %s scheiterte (%s).", a->name, code);
  }
  else if(strcmp(hex, a->sha)) snprintf(why, wn, "Die Prüfsumme von %s passt nicht zu GitHub. Die Datei wurde verworfen.", a->name);
  else if(rename(tmp, dst) != 0) snprintf(why, wn, "%s ließ sich nicht ablegen: %s", a->name, strerror(errno));
  else fail = 0;
  free(d);
  if(fail) { unlink(tmp); return -1; }
  return 0;
}

/* ------------------------------------------------------------------ the tile zips */

static uint32_t
le32(const unsigned char *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t
le16(const unsigned char *p) { return (uint16_t)(p[0] | p[1] << 8); }

/* A path inside the tile: "<tile>/<rel>" with rel made only of plain parts. */
static int
entry_ok(const char *name, const char *tile, const char **rel) {
  size_t tl = strlen(tile);
  if(strncmp(name, tile, tl) || name[tl] != '/') return 0;
  const char *r = name + tl + 1;
  if(!*r) return 1;                        /* the folder of the tile itself */
  if(strlen(r) > 200) return 0;
  for(const char *s = r; *s; s++) if(*s == '\\' || (unsigned char)*s < 0x20) return 0;
  const char *p = r;
  while(*p) {
    const char *e = strchr(p, '/');
    size_t n = e ? (size_t)(e - p) : strlen(p);
    if(n == 0 || (n == 1 && p[0] == '.') || (n == 2 && p[0] == '.' && p[1] == '.')) return 0;
    if(!e) break;
    p = e + 1;
    if(!*p) return 1;                      /* a folder entry */
  }
  *rel = r;
  return 1;
}

/* The staged tiles are handled by one thread at a time: the install and the ten-second look of bg_thread replaced the same tile side by side, each found files
   the other had just moved away, and the update ended with "ließ sich nicht ganz ersetzen" though everything was in place (review 16.12.2026). Never taken
   with g_mu held, and no other lock is taken inside. */
static pthread_mutex_t g_tile_mu = PTHREAD_MUTEX_INITIALIZER;

/* Unpacks a stored (uncompressed) zip of one tile into <stage>/<tile>/. 0, or -1 with why. Exposed for the host test. */
int
ps5tm_selfupdate_unzip(const char *zip, const char *tile, const char *stage, char *why, size_t wn) {
  char root[512], note[512];
  snprintf(root, sizeof root, "%s/%s", stage, tile);
  /* the note of an earlier try goes first: with it bg_thread would take the half unpacked files for a finished tile */
  snprintf(note, sizeof note, "%s/%s.ready", stage, tile);
  pthread_mutex_lock(&g_tile_mu);
  (void)unlink(note);
  pthread_mutex_unlock(&g_tile_mu);
  rm_tree(root);
  if(mkdir_p(root) != 0) { snprintf(why, wn, "Der Ordner für die neue Kachel ließ sich nicht anlegen."); return -1; }
  int fd = open(zip, O_RDONLY);
  if(fd < 0) { snprintf(why, wn, "%s.zip ließ sich nicht öffnen.", tile); return -1; }
  const size_t cap = 1 << 20;
  unsigned char *buf = malloc(cap);
  if(!buf) { close(fd); snprintf(why, wn, "Kein Speicher."); return -1; }
  int rc = -1, files = 0, eboot = 0;
  for(;;) {
    unsigned char h[30];
    if(read(fd, h, 4) != 4) { snprintf(why, wn, "%s.zip ist unvollständig.", tile); break; }
    uint32_t sig = le32(h);
    if(sig == 0x02014b50 || sig == 0x06054b50) { rc = files > 0 && eboot ? 0 : -1; if(rc) snprintf(why, wn, "%s.zip enthält keine eboot.bin.", tile); break; }
    if(sig != 0x04034b50 || read(fd, h + 4, 26) != 26) { snprintf(why, wn, "%s.zip ist beschädigt.", tile); break; }
    uint16_t flags = le16(h + 6), method = le16(h + 8), nlen = le16(h + 26), xlen = le16(h + 28);
    uint32_t crc = le32(h + 14), csize = le32(h + 18), usize = le32(h + 22);
    char name[260];
    if(nlen == 0 || nlen >= sizeof name || read(fd, name, nlen) != nlen) { snprintf(why, wn, "%s.zip ist beschädigt.", tile); break; }
    name[nlen] = 0;
    if(xlen && lseek(fd, xlen, SEEK_CUR) < 0) { snprintf(why, wn, "%s.zip ist beschädigt.", tile); break; }
    if((flags & 0x0009) || method != 0 || csize != usize || csize == 0xffffffffu) {
      snprintf(why, wn, "%s.zip hat eine unbekannte Form (gepackt oder verschlüsselt).", tile); break;
    }
    const char *rel = NULL;
    if(!entry_ok(name, tile, &rel)) { snprintf(why, wn, "%s.zip enthält einen fremden Pfad.", tile); break; }
    if(!rel) {                                         /* a folder entry */
      if(csize) { snprintf(why, wn, "%s.zip ist beschädigt.", tile); break; }
      continue;
    }
    char out[1024];
    snprintf(out, sizeof out, "%s/%s", root, rel);
    char *slash = strrchr(out, '/');
    *slash = 0;
    if(mkdir_p(out) != 0) { snprintf(why, wn, "Ein Ordner der neuen Kachel ließ sich nicht anlegen."); break; }
    *slash = '/';
    int ofd = open(out, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0777);
    if(ofd < 0) { snprintf(why, wn, "Eine Datei der neuen Kachel ließ sich nicht anlegen: %s", strerror(errno)); break; }
    uint32_t c = 0, left = csize;
    int bad = 0;
    while(left && !bad) {
      size_t want = left < cap ? left : cap;
      ssize_t r = read(fd, buf, want);
      if(r <= 0) { bad = 1; break; }
      c = libdeflate_crc32(c, buf, (size_t)r);
      if(write(ofd, buf, (size_t)r) != r) bad = 2;
      left -= (uint32_t)r;
    }
    if(fsync(ofd) != 0 && !bad) bad = 2;
    close(ofd);
    if(bad == 1) { snprintf(why, wn, "%s.zip ist unvollständig.", tile); break; }
    if(bad == 2) { snprintf(why, wn, "Die neue Kachel ließ sich nicht schreiben (Speicher voll?)."); break; }
    if(c != crc) { snprintf(why, wn, "Eine Datei in %s.zip ist beschädigt (CRC).", tile); break; }
    files++;
    if(!strcmp(rel, "eboot.bin")) eboot = 1;
  }
  free(buf);
  close(fd);
  if(rc) rm_tree(root);
  return rc;
}

/* Moves every file of src into dst (folders made as needed), each by rename over the old file. 0, or -1 (then some files may already be new;
   the staged rest stays and the next try finishes it). */
static int
move_tree(const char *src, const char *dst) {
  if(mkdir(dst, 0777) != 0 && errno != EEXIST) return -1;
  DIR *d = opendir(src);
  if(!d) return -1;
  int rc = 0;
  struct dirent *e;
  while((e = readdir(d))) {
    if(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    char s[1024], t[1024];
    snprintf(s, sizeof s, "%s/%s", src, e->d_name);
    snprintf(t, sizeof t, "%s/%s", dst, e->d_name);
    struct stat st;
    if(lstat(s, &st) != 0) { rc = -1; continue; }
    if(S_ISDIR(st.st_mode)) { if(move_tree(s, t) != 0) rc = -1; continue; }
    struct stat ts;
    if(lstat(t, &ts) == 0 && S_ISDIR(ts.st_mode)) { rc = -1; continue; }
    if(rename(s, t) != 0) rc = -1;
  }
  closedir(d);
  if(rc == 0) rmdir(src);
  return rc;
}

static int
apply_tile_locked(const char *tile, int force_not_running) {
  char ready[256], stage[256], dst[256];
  snprintf(ready, sizeof ready, SU_STAGE "/%s.ready", tile);
  snprintf(stage, sizeof stage, SU_STAGE "/%s", tile);
  snprintf(dst, sizeof dst, SU_HOMEBREW "/%s", tile);
  struct stat st;
  if(stat(ready, &st) != 0) return 1;
  if(!force_not_running && ps5tm_procmgr_title_running(tile) != 0) return 0;      /* 1 runs, -1 unknown: wait */
  char ver[24] = "";
  FILE *f = fopen(ready, "r");
  if(f) { if(!fgets(ver, sizeof ver, f)) ver[0] = 0; fclose(f); }
  ver[strcspn(ver, "\r\n")] = 0;
  if(move_tree(stage, dst) != 0) {
    PS5TM_WARN("update_tile_failed", "Die Kachel %s ließ sich nicht ganz ersetzen; der nächste Versuch macht weiter.", tile);
    return -1;
  }
  unlink(ready);
  PS5TM_INFO("update_tile_replaced", "Kachel %s auf v%s ersetzt.", tile, ver);
  return 1;
}

/* Replaces a staged tile when it does not run. 1 replaced (or nothing staged any more), 0 waits (it runs), -1 failed. Exposed for the host test
   (ps5tm_selfupdate_apply). */
static int
apply_tile(const char *tile, int force_not_running) {
  pthread_mutex_lock(&g_tile_mu);
  const int r = apply_tile_locked(tile, force_not_running);
  pthread_mutex_unlock(&g_tile_mu);
  return r;
}

int
ps5tm_selfupdate_apply(const char *tile) {
  return apply_tile(tile, 1);
}

static int
tile_pending(const char *tile) {
  char ready[256];
  struct stat st;
  snprintf(ready, sizeof ready, SU_STAGE "/%s.ready", tile);
  return stat(ready, &st) == 0;
}

/* An app ELF of this version: the ELF header and "PS5CC-VERSION:<ver>:". */
static int
elf_ok(const char *path, const char *ver) {
  char mark[48];
  snprintf(mark, sizeof mark, "PS5CC-VERSION:%s:", ver);
  unsigned char h[4] = { 0 };
  int fd = open(path, O_RDONLY);
  int ok = fd >= 0 && read(fd, h, 4) == 4 && !memcmp(h, "\x7f" "ELF", 4);
  if(fd >= 0) close(fd);
  return ok && file_has(path, mark);
}

/* The choice for the older copies, for the new version: update/keep/copies.json {"version", "copies": [ids], "skip": [ids]}. */
static int
decision_write(const char *ver, const cj_req_t *rq) {
  cJSON *j = cJSON_CreateObject();
  if(!j) return -1;
  cJSON_AddStringToObject(j, "version", ver);
  cJSON *a = cJSON_AddArrayToObject(j, "copies");
  for(int i = 0; i < rq->n; i++) cJSON_AddItemToArray(a, cJSON_CreateString(rq->ids[i]));
  cJSON *k = cJSON_AddArrayToObject(j, "skip");
  for(int i = 0; i < rq->nskip; i++) cJSON_AddItemToArray(k, cJSON_CreateString(rq->skip[i]));
  char *t = cJSON_PrintUnformatted(j);
  cJSON_Delete(j);
  int rc = t && mkdir_p(SU_KEEP) == 0 ? write_file_atomic(SU_DECISION, t, strlen(t)) : -1;
  free(t);
  return rc;
}

/* ------------------------------------------------------------------ the install */

static void *
install_thread(void *arg) {
  (void)arg;
  char why[300] = "";
  su_asset_t want[3];
  int nwant = 0;
  char ver[24];
  pthread_mutex_lock(&g_mu);
  cj_req_t *dec = g_inst_copies;                       /* the choice for the older copies (NULL: none, the new version asks) */
  g_inst_copies = NULL;
  snprintf(ver, sizeof ver, "%s", g.latest);
  for(int i = 0; i < g.nassets; i++) {
    const su_asset_t *a = &g.assets[i];
    if(a->kind == 0 || (a->kind == 1 && tile_installed(k_tiles[0])) || (a->kind == 2 && tile_installed(k_tiles[1]))) want[nwant++] = *a;
  }
  g.done = 0;
  g.total = 0;
  for(int i = 0; i < nwant; i++) g.total += want[i].size;
  pthread_mutex_unlock(&g_mu);

  int has_elf = 0;
  for(int i = 0; i < nwant; i++) has_elf |= want[i].kind == 0;
  if(!has_elf) { set_job(SU_FAILED, "Die Release v%s enthält keine App-ELF mit Prüfsumme.", ver); goto out; }

  mkdir_p(SU_DIR);
  struct statvfs vf;
  int64_t need = 0;
  for(int i = 0; i < nwant; i++) need += want[i].size * (want[i].kind ? 2 : 1);
  if(statvfs(SU_DIR, &vf) == 0 && (int64_t)vf.f_bavail * (int64_t)vf.f_frsize < need + (64ll << 20)) {
    set_job(SU_FAILED, "Auf der Konsole ist zu wenig Platz frei (gebraucht etwa %lld MB).", (long long)((need >> 20) + 64));
    goto out;
  }

  set_job(SU_DOWNLOADING, NULL);
  for(int i = 0; i < nwant; i++)
    if(download(&want[i], SU_DIR, &g.done, &g_abort, why, sizeof why) != 0) { set_job(g_abort ? SU_CANCELLED : SU_FAILED, "%s", why); goto out; }

  set_job(SU_CHECKING, NULL);
  char mark[48];
  snprintf(mark, sizeof mark, "PS5CC-VERSION:%s:", ver);
  char elf[256] = "";
  for(int i = 0; i < nwant; i++) {
    char path[256];
    snprintf(path, sizeof path, SU_DIR "/%s", want[i].name);
    if(want[i].kind == 0) {
      if(!elf_ok(path, ver)) { set_job(SU_FAILED, "%s ist keine App-ELF der Version %s.", want[i].name, ver); goto out; }
      snprintf(elf, sizeof elf, "%s", path);
      continue;
    }
    const char *tile = k_tiles[want[i].kind - 1];
    if(ps5tm_selfupdate_unzip(path, tile, SU_STAGE, why, sizeof why) != 0) { set_job(SU_FAILED, "%s", why); goto out; }
    unlink(path);
    char eb[256];
    snprintf(eb, sizeof eb, SU_STAGE "/%s/eboot.bin", tile);
    if(!file_has(eb, mark)) { set_job(SU_FAILED, "Die Kachel %s in der Release ist nicht Version %s.", tile, ver); goto out; }
  }

  set_job(SU_INSTALLING, NULL);
  int waiting_tiles = 0, new_tiles = 0;
  for(int i = 0; i < nwant; i++) {
    if(want[i].kind == 0) continue;
    const char *tile = k_tiles[want[i].kind - 1];
    char ready[256];
    snprintf(ready, sizeof ready, SU_STAGE "/%s.ready", tile);
    if(write_file_atomic(ready, ver, strlen(ver)) != 0) { set_job(SU_FAILED, "Die neue Kachel %s ließ sich nicht vormerken.", tile); goto out; }
    int r = apply_tile(tile, 0);
    if(r < 0) { set_job(SU_FAILED, "Die Kachel %s ließ sich nicht ganz ersetzen. Der Rest folgt beim nächsten Start der App.", tile); goto out; }
    if(r == 0) waiting_tiles++;
    else new_tiles++;
  }

  /* the new copy ends this one: only when no job of the app runs (up to 30 minutes) */
  for(int i = 0; ; i++) {
    char busy[160] = "";
    if(!work_left(busy, sizeof busy)) {
      /* from here on no job starts any more (jobreg.c); one that began in this very moment is seen by the second look */
      set_job(SU_RESTARTING, "Die App startet neu.");
      if(!work_left(busy, sizeof busy)) break;
    }
    if(g_abort) { set_job(SU_CANCELLED, "Abgebrochen. Die neue Version liegt bereit; „Jetzt aktualisieren“ startet sie."); goto out; }
    if(i >= 360) { set_job(SU_FAILED, "%s. Die neue Version liegt bereit; „Jetzt aktualisieren“ startet sie, wenn der Auftrag fertig ist.", busy); goto out; }
    set_job(SU_WAITING, "%s. Die App startet neu, sobald der Auftrag fertig ist.", busy);
    sleep(5);
  }

  /* the older copies: the choice and, when one is to be replaced, the checked ELF stay for the new version */
  rm_tree(SU_KEEP);
  int kept = 0;
  if(dec) {
    if(dec->n > 0 && mkdir_p(SU_KEEP) == 0) {
      char kp[256];
      const char *base = strrchr(elf, '/');
      snprintf(kp, sizeof kp, SU_KEEP "%s", base ? base : "/x.elf");
      if(rename(elf, kp) == 0) { snprintf(elf, sizeof elf, "%s", kp); kept = 1; }
      else PS5TM_WARN("copies_keep", "Die geprüfte App-ELF ließ sich nicht für die neue Version aufheben (%s). Sie lädt sie zum Ersetzen der älteren Kopien noch einmal.", strerror(errno));
    }
    if(decision_write(ver, dec) != 0) PS5TM_WARN("copies_decision", "Die Wahl für die älteren Kopien ließ sich nicht ablegen; die neue Version fragt selbst.");
  }

  int fd = open(elf, O_RDONLY);
  struct stat st;
  unsigned char *data = NULL;
  if(fd >= 0 && fstat(fd, &st) == 0 && st.st_size > 0 && st.st_size <= SU_ELF_MAX && (data = malloc((size_t)st.st_size))) {
    size_t got = 0;
    ssize_t r;
    while(got < (size_t)st.st_size && (r = read(fd, data + got, (size_t)st.st_size - got)) > 0) got += (size_t)r;
    if(got != (size_t)st.st_size) { free(data); data = NULL; }
  }
  if(fd >= 0) close(fd);
  if(!data) { set_job(SU_FAILED, "Die neue App-ELF ließ sich nicht lesen."); goto out; }
  if(waiting_tiles) set_job(SU_RESTARTING, "Die App startet neu. Die Vollbild-Kachel wird ersetzt, sobald die Vollbild-App geschlossen ist.");
  else set_job(SU_RESTARTING, "Die App startet neu.");
  PS5TM_INFO("update_restart", "Neue Version v%s wird gestartet (installiert war v%s).", ver, PS5TM_VERSION);
  const char *lwhy = NULL;
  int rc = ps5tm_loader_inject_mem(data, (unsigned long)st.st_size, &lwhy);
  free(data);
  if(rc != 0) {
    if(!lwhy) lwhy = "Der Start der neuen Version scheiterte.";
    /* only when it is so: with no tile on the console, or one that still waits, opening a tile starts the old version (review 30.12.2026) */
    if(new_tiles && !waiting_tiles) set_job(SU_FAILED, "%s Die Kacheln sind schon neu: Eine Kachel öffnen startet die neue Version.", lwhy);
    else set_job(SU_FAILED, "%s Bitte noch einmal „Jetzt aktualisieren“.", lwhy);
    goto out;
  }
  if(!kept) unlink(elf);                               /* a kept one is for the new version, which deletes it when it is done */
  /* This copy is ended by the new one in a few seconds; until then it says so. Still here after three minutes: the new one did not come up. Said then, instead
     of "Die App startet neu." for ever with every further try refused (review 16.12.2026). */
  for(int i = 0; i < SU_RESTART_WAIT_S; i++) sleep(1);
  set_job(SU_FAILED, "Die neue Version hat sich nicht gemeldet, diese läuft weiter. Bitte noch einmal „Jetzt aktualisieren“ oder eine Kachel öffnen.");
  goto out;
out:
  pthread_mutex_lock(&g_mu);
  g_abort = 0;
  int failed = g.state == SU_FAILED;
  snprintf(why, sizeof why, "%s", g.msg);
  pthread_mutex_unlock(&g_mu);
  if(failed) PS5TM_WARN("update_failed", "Aktualisierung auf v%s: %s", ver, why);
  free(dec);
  return NULL;
}

static int
job_running_locked(void) {
  return g.state == SU_DOWNLOADING || g.state == SU_CHECKING || g.state == SU_INSTALLING || g.state == SU_WAITING || g.state == SU_RESTARTING;
}

int
ps5tm_selfupdate_restarting(void) {
  pthread_mutex_lock(&g_mu);
  int r = g.state == SU_RESTARTING;
  pthread_mutex_unlock(&g_mu);
  return r;
}

/* ------------------------------------------------------------------ older copies of the app (selfcopies.c) */

static int
spawn(void *(*fn)(void *), void *arg) {
  pthread_t th;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setstacksize(&at, 256 * 1024);
  pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
  int rc = pthread_create(&th, &at, fn, arg);
  pthread_attr_destroy(&at);
  return rc;
}

/* The version the copies are compared with: the newest on GitHub when the page offers it, else this one. */
static void
copies_target(char *out, size_t n) {
  ps5tm_config_lock();
  int on = g_config.update_check != 0;
  ps5tm_config_unlock();
  pthread_mutex_lock(&g_mu);
  int newer = g.latest[0] && ps5tm_selfupdate_newer(g.latest, PS5TM_VERSION) && (on || g_asked);
  snprintf(out, n, "%s", newer ? g.latest : PS5TM_VERSION);
  pthread_mutex_unlock(&g_mu);
}

/* Held while the copies are searched or replaced: a search that ran beside the job read a file the job was writing, and listed as
   "older" a copy that was being replaced in that moment (review 22.12.2026). Taken before g_mu, never inside it. */
static pthread_mutex_t g_copies_work = PTHREAD_MUTEX_INITIALIZER;

static void
scan_copies(const char *target) {
  ps5tm_sc_copy_t *list = malloc(PS5TM_SC_MAX * sizeof *list);
  pthread_mutex_lock(&g_copies_work);
  int n = list ? ps5tm_sc_scan(target, list, PS5TM_SC_MAX) : 0;
  pthread_mutex_unlock(&g_copies_work);
  pthread_mutex_lock(&g_mu);
  int changed = n != g_ncopies || strcmp(target, g_copies_target);
  for(int i = 0; !changed && i < n; i++) changed = strcmp(list[i].id, g_copies[i].id) || strcmp(list[i].version, g_copies[i].version);
  if(n) memcpy(g_copies, list, (size_t)n * sizeof *list);
  g_ncopies = n;
  snprintf(g_copies_target, sizeof g_copies_target, "%s", target);
  g_cscan_s = (int64_t)(ps5tm_now_ms() / 1000);
  pthread_mutex_unlock(&g_mu);
  if(changed && n) {
    char line[700] = "";
    size_t o = 0;
    for(int i = 0; i < n && o < sizeof line - 1; i++) {
      int w = snprintf(line + o, sizeof line - o, "%s%s v%s", i ? ", " : "", list[i].kind == PS5TM_SC_PLDMGR ? list[i].slot : list[i].id, list[i].version);
      if(w > 0) o += (size_t)w;
    }
    PS5TM_INFO("copies_found", "Ältere Kopien der App (älter als v%s): %s", target, line);
  }
  free(list);
}

static void *
copies_scan_thread(void *arg) {
  (void)arg;
  char t[24];
  copies_target(t, sizeof t);
  scan_copies(t);
  pthread_mutex_lock(&g_mu);
  g_cscan = 0;
  pthread_mutex_unlock(&g_mu);
  return NULL;
}

/* 0 started, 1 one runs (or the copies are being replaced), -1 no thread */
static int
queue_copies_scan(void) {
  pthread_mutex_lock(&g_mu);
  int running = g_cscan || g_cj.state == CJ_RUNNING;
  if(!running) g_cscan = 1;
  pthread_mutex_unlock(&g_mu);
  if(running) return 1;
  if(spawn(copies_scan_thread, NULL) != 0) {
    pthread_mutex_lock(&g_mu);
    g_cscan = 0;
    pthread_mutex_unlock(&g_mu);
    return -1;
  }
  return 0;
}

static void
cj_text(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static void
cj_text(const char *fmt, ...) {
  pthread_mutex_lock(&g_mu);
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_cj.text, sizeof g_cj.text, fmt, ap);
  va_end(ap);
  pthread_mutex_unlock(&g_mu);
}

/* This version's own ELF for the folders: the one the update left, else from its release on GitHub (the digest checked as for an update).
   0 and path, else -1 with why. */
static int
self_elf(char *path, size_t pn, char *why, size_t wn) {
  char name[96];
  snprintf(name, sizeof name, SU_ELF_NAME, PS5TM_VERSION);
  snprintf(path, pn, SU_KEEP "/%s", name);
  if(elf_ok(path, PS5TM_VERSION)) return 0;
  unlink(path);
  cj_text("Fragt GitHub nach v%s …", PS5TM_VERSION);
  upd_req_t r;
  req_init(&r, SU_TAG_API PS5TM_VERSION, 60 * 1000);
  r.extra_header = "Accept: application/vnd.github+json";
  upd_res_t res;
  char *body = NULL;
  size_t len = 0;
  cJSON *j = NULL;
  if(upd_http_fetch(&r, 1 << 20, &body, &len, &res) != 0) {
    if(res.status == 404) snprintf(why, wn, "Auf GitHub gibt es keine Release v%s.", PS5TM_VERSION);
    else api_why(why, wn, &res);
    free(body);
    return -1;
  }
  j = cJSON_Parse(body);
  free(body);
  su_asset_t a;
  memset(&a, 0, sizeof a);
  const cJSON *o;
  cJSON_ArrayForEach(o, cJSON_GetObjectItem(j, "assets")) {
    const char *nm = jstr(o, "name"), *dl = jstr(o, "browser_download_url"), *dg = jstr(o, "digest");
    if(strcmp(nm, name) || strncmp(dl, "https://github.com/", 19) || strncmp(dg, "sha256:", 7) || strlen(dg) != 71) continue;
    snprintf(a.name, sizeof a.name, "%s", nm);
    snprintf(a.url, sizeof a.url, "%s", dl);
    snprintf(a.sha, sizeof a.sha, "%s", dg + 7);
    for(char *c = a.sha; *c; c++) if(*c >= 'A' && *c <= 'F') *c = (char)(*c - 'A' + 'a');
    a.size = (int64_t)jnum(o, "size");
  }
  cJSON_Delete(j);
  if(!a.name[0]) { snprintf(why, wn, "Die Release v%s auf GitHub hat keine App-ELF mit Prüfsumme.", PS5TM_VERSION); return -1; }
  if(mkdir_p(SU_KEEP) != 0) { snprintf(why, wn, "Der Ordner für die neue Datei ließ sich nicht anlegen."); return -1; }
  pthread_mutex_lock(&g_mu);
  g_cj.done = 0;
  g_cj.total = a.size;
  pthread_mutex_unlock(&g_mu);
  cj_text("Lädt %s von GitHub …", a.name);
  int rc = download(&a, SU_KEEP, &g_cj.done, NULL, why, wn);
  pthread_mutex_lock(&g_mu);
  g_cj.done = g_cj.total = 0;
  pthread_mutex_unlock(&g_mu);
  if(rc != 0) return -1;
  if(!elf_ok(path, PS5TM_VERSION)) { unlink(path); snprintf(why, wn, "%s ist keine App-ELF der Version %s.", name, PS5TM_VERSION); return -1; }
  return 0;
}

static int
ids_have(const char (*ids)[320], int n, const char *id) {
  for(int i = 0; i < n; i++)
    if(!strcmp(ids[i], id)) return 1;
  return 0;
}

static int
req_has(const cj_req_t *rq, const char *id) {
  return ids_have(rq->ids, rq->n, id);
}

static void
msg_add(char *m, size_t mn, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

static void
msg_add(char *m, size_t mn, const char *fmt, ...) {
  size_t o = strlen(m);
  if(o >= mn - 1) return;
  if(o) { snprintf(m + o, mn - o, " · "); o = strlen(m); }
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(m + o, mn - o, fmt, ap);
  va_end(ap);
}

/* Replaces the chosen copies by this version. Only copies the search finds now are touched: the ids only pick from them. */
static void *
copies_job_thread(void *arg) {
  cj_req_t *rq = arg;
  ps5tm_sc_copy_t *list = malloc(PS5TM_SC_MAX * sizeof *list);
  char *okm = calloc(1, 450), *bad = calloc(1, 450);
  char why[300] = "", src[256] = "";
  char now[450] = "";                                  /* chosen, and of this version already */
  int n = 0, nok = 0, nbad = 0, need_elf = 0, elf_tried = 0, elf_ok_ = 0;
  unsigned char replaced[PS5TM_SC_MAX] = { 0 };
  pthread_mutex_lock(&g_copies_work);
  if(!list || !okm || !bad) { nbad = 1; goto end; }
  cj_text("Sucht die älteren Kopien …");
  n = ps5tm_sc_scan(PS5TM_VERSION, list, PS5TM_SC_MAX);
  for(int i = 0; i < n; i++) need_elf |= req_has(rq, list[i].id) && list[i].kind == PS5TM_SC_AUTOLOADER;
  for(int i = 0; i < n; i++) {
    const ps5tm_sc_copy_t *c = &list[i];
    if(!req_has(rq, c->id)) continue;
    int rc;
    why[0] = 0;
    if(c->kind == PS5TM_SC_AUTOLOADER) {
      if(need_elf && !elf_tried) { elf_tried = 1; elf_ok_ = self_elf(src, sizeof src, why, sizeof why) == 0; if(!elf_ok_) PS5TM_WARN("copies_elf", "%s", why); }
      if(!elf_ok_) { rc = -1; if(!why[0]) snprintf(why, sizeof why, "Die neue App-ELF fehlt."); }
      else {
        cj_text("Schreibt auf %s …", c->place);
        rc = ps5tm_sc_replace(c, src, PS5TM_VERSION, why, sizeof why);
      }
    } else {
      cj_text("Payload Manager lädt v%s …", PS5TM_VERSION);
      rc = ps5tm_sc_pm_update(c, PS5TM_VERSION, why, sizeof why);
    }
    if(rc == 0) {
      nok++;
      replaced[i] = 1;
      /* "Ersetzt: A · B (jetzt x.elf) · C": the page translates each part on its own */
      if(c->kind == PS5TM_SC_AUTOLOADER && c->rename && why[0]) msg_add(okm, 450, "%s (jetzt %s; %s)", c->place, c->new_name, why);   /* why on a success: a note */
      else if(c->kind == PS5TM_SC_AUTOLOADER && c->rename) msg_add(okm, 450, "%s (jetzt %s)", c->place, c->new_name);
      else msg_add(okm, 450, "%s", c->place);
      if(c->kind == PS5TM_SC_AUTOLOADER && c->rename)
        PS5TM_INFO("copies_replaced", "Ältere Kopie ersetzt: %s (v%s) durch v%s, jetzt %s.", c->id, c->version, PS5TM_VERSION, c->new_name);
      else
        PS5TM_INFO("copies_replaced", "Ältere Kopie ersetzt: %s (v%s) durch v%s.", c->kind == PS5TM_SC_PLDMGR ? c->slot : c->id, c->version, PS5TM_VERSION);
    } else {
      nbad++;
      msg_add(bad, 450, "Nicht ersetzt: %s (%s)", c->place, why);
      PS5TM_WARN("copies_not_replaced", "Ältere Kopie nicht ersetzt: %s (v%s): %s", c->kind == PS5TM_SC_PLDMGR ? c->slot : c->id, c->version, why);
    }
  }
  /* Chosen, and the search of this job did not find it: the stick is out, the Payload Manager answered too late, the file could not be
     read. That is not "replaced", and not "none is there any more" either - it was left out without a word before, and the job ended as
     done (review 22.12.2026). */
  for(int k = 0; k < rq->n; k++) {
    int found = 0;
    for(int i = 0; i < n && !found; i++) found = !strcmp(rq->ids[k], list[i].id);
    if(found) continue;
    char place[200] = "";
    pthread_mutex_lock(&g_mu);
    for(int i = 0; i < g_ncopies && !place[0]; i++)
      if(!strcmp(g_copies[i].id, rq->ids[k])) snprintf(place, sizeof place, "%s", g_copies[i].place);
    pthread_mutex_unlock(&g_mu);
    /* not in the last search either (the choice came with the update, the new version has not searched yet): the file's path says which */
    if(!place[0]) snprintf(place, sizeof place, "%.*s", (int)sizeof place - 1, !strncmp(rq->ids[k], "pldmgr:", 7) ? "Payload Manager" : rq->ids[k]);
    /* a page that was opened before the last replacing still offers it: of this version by now, nothing is wrong with that */
    if(ps5tm_sc_is_version(rq->ids[k], PS5TM_VERSION)) { msg_add(now, sizeof now, "Schon aktuell: %s", place); continue; }
    nbad++;
    msg_add(bad, 450, "Nicht ersetzt: %s (%s)", place, "nicht gefunden");
    PS5TM_WARN("copies_not_found", "Ältere Kopie nicht ersetzt: %s wurde bei der Suche nicht gefunden.", rq->ids[k]);
  }
end:
  pthread_mutex_unlock(&g_copies_work);
  rm_tree(SU_KEEP);                                    /* the kept ELF and the choice: used */
  pthread_mutex_lock(&g_mu);
  if(rq->from_update) {
    /* the copies shown and not ticked before the update stay: the new version does not ask about them again. One the old version did not
       show (its search missed it: the Payload Manager answered late, a stick came later) is asked about. */
    snprintf(g_cdecl_ver, sizeof g_cdecl_ver, "%s", PS5TM_VERSION);
    g_ncdecl = 0;
    for(int i = 0; i < n && g_ncdecl < PS5TM_SC_MAX; i++)
      if(ids_have((const char (*)[320])rq->skip, rq->nskip, list[i].id)) snprintf(g_cdecl[g_ncdecl++], sizeof g_cdecl[0], "%s", list[i].id);
  }
  /* the replaced ones leave the last search now: the search after this takes a while (the new file read on the stick) */
  for(int i = 0; i < n; i++) {
    if(!replaced[i]) continue;
    for(int k = 0; k < g_ncopies; k++)
      if(!strcmp(g_copies[k].id, list[i].id)) { memmove(&g_copies[k], &g_copies[k + 1], (size_t)(g_ncopies - k - 1) * sizeof g_copies[0]); g_ncopies--; break; }
  }
  g_cj.msg[0] = 0;
  const int quiet = rq->n == 0;                        /* nothing was ticked before the update: only remembered */
  if(nok) msg_add(g_cj.msg, sizeof g_cj.msg, "Ersetzt: %s", okm);
  if(now[0]) msg_add(g_cj.msg, sizeof g_cj.msg, "%s", now);
  if(nbad) {
    if(!okm || !bad) msg_add(g_cj.msg, sizeof g_cj.msg, "Kein Speicher.");
    else msg_add(g_cj.msg, sizeof g_cj.msg, "%s", bad);
  }
  g_cj.state = quiet ? CJ_IDLE : nbad ? CJ_FAILED : CJ_DONE;
  g_cj.text[0] = 0;
  if(quiet) g_cj.msg[0] = 0;
  else {
    g_cj.seq++;
    g_cj.at = (int64_t)(ps5tm_now_ms() / 1000);
  }
  int from_update = rq->from_update;
  pthread_mutex_unlock(&g_mu);
  if(from_update) state_save();
  /* the choice was made before the update: the person may not look at the app now */
  if(from_update && (nok || nbad)) {
    if(nbad) ps5tm_notify_plain(PS5TM_APP_NAME ": %d ältere Kopie(n) nicht ersetzt – mehr in der App", nbad);
    else ps5tm_notify_plain(PS5TM_APP_NAME ": %d ältere Kopie(n) durch v%s ersetzt", nok, PS5TM_VERSION);
  }
  free(okm);
  free(bad);
  free(list);
  free(rq);
  char t[24];
  copies_target(t, sizeof t);
  scan_copies(t);
  return NULL;
}

#ifdef PS5TM_HOST_TEST
/* the host test: the job for these ids, run here to its end; how it ended is in the answer of ps5tm_selfupdate_json */
void ps5tm_selfupdate_test_copies_job(const char *const *ids, int n);
void
ps5tm_selfupdate_test_copies_job(const char *const *ids, int n) {
  cj_req_t *rq = calloc(1, sizeof *rq);
  if(!rq) return;
  for(int i = 0; i < n && rq->n < PS5TM_SC_MAX; i++) snprintf(rq->ids[rq->n++], sizeof rq->ids[0], "%s", ids[i]);
  (void)copies_job_thread(rq);
}
#endif

/* 0 started; 1 something runs; -1 no thread. rq is the thread's (freed by it, or here when it does not start). */
static int
start_copies_job(cj_req_t *rq) {
  pthread_mutex_lock(&g_mu);
  int running = g_cj.state == CJ_RUNNING || job_running_locked();
  if(!running) {
    g_cj.state = CJ_RUNNING;
    g_cj.msg[0] = 0;
    g_cj.done = g_cj.total = 0;
    snprintf(g_cj.text, sizeof g_cj.text, "Sucht die älteren Kopien …");
  }
  pthread_mutex_unlock(&g_mu);
  if(running) { free(rq); return 1; }
  if(spawn(copies_job_thread, rq) != 0) {
    pthread_mutex_lock(&g_mu);
    g_cj.state = CJ_FAILED;
    snprintf(g_cj.msg, sizeof g_cj.msg, "Das Ersetzen ließ sich nicht starten.");
    g_cj.text[0] = 0;
    pthread_mutex_unlock(&g_mu);
    free(rq);
    return -1;
  }
  return 0;
}

/* The choice the old version left (update/keep/copies.json), when it was made for this version. NULL none. */
static cj_req_t *
decision_read(void) {
  FILE *f = fopen(SU_DECISION, "r");
  if(!f) {
    if(errno != ENOENT) PS5TM_WARN("copies_decision_read", "Die Wahl für die älteren Kopien ließ sich nicht lesen (%s). Die App fragt selbst.", strerror(errno));
    return NULL;
  }
  char *buf = malloc(16 << 10);
  size_t n = buf ? fread(buf, 1, (16 << 10) - 1, f) : 0;
  fclose(f);
  if(!buf) {
    PS5TM_WARN("copies_decision_read", "Die Wahl für die älteren Kopien ließ sich nicht lesen (%s). Die App fragt selbst.", strerror(ENOMEM));
    return NULL;
  }
  buf[n] = 0;
  cJSON *j = cJSON_Parse(buf);
  free(buf);
  cj_req_t *rq = NULL;
  if(j && !strcmp(jstr(j, "version"), PS5TM_VERSION) && (rq = calloc(1, sizeof *rq))) {
    rq->from_update = 1;
    const cJSON *s;
    cJSON_ArrayForEach(s, cJSON_GetObjectItem(j, "copies"))
      if(rq->n < PS5TM_SC_MAX && cJSON_IsString(s) && strlen(s->valuestring) < sizeof rq->ids[0]) snprintf(rq->ids[rq->n++], sizeof rq->ids[0], "%s", s->valuestring);
    cJSON_ArrayForEach(s, cJSON_GetObjectItem(j, "skip"))
      if(rq->nskip < PS5TM_SC_MAX && cJSON_IsString(s) && strlen(s->valuestring) < sizeof rq->skip[0]) snprintf(rq->skip[rq->nskip++], sizeof rq->skip[0], "%s", s->valuestring);
  }
  cJSON_Delete(j);
  unlink(SU_DECISION);                                 /* read once: a cut-off run does not repeat it for ever */
  return rq;
}

/* After the start: what the old version left is done (rq, read at the start, the job shown as running from then on, so the page does not
   ask in the meantime); else the search, and the page asks when it finds older copies. */
static void *
copies_start_thread(void *arg) {
  cj_req_t *rq = arg;
  sleep(20);                                           /* the old copy is gone and the drives are there */
  if(rq) return copies_job_thread(rq);
  (void)queue_copies_scan();
  return NULL;
}

/* The ids in a (of the copies in the last search: only those it found) into ids. */
static void
ids_from_locked(const cJSON *a, char (*ids)[320], int *n) {
  const cJSON *s;
  cJSON_ArrayForEach(s, a) {
    if(!cJSON_IsString(s) || *n >= PS5TM_SC_MAX) continue;
    for(int i = 0; i < g_ncopies; i++)
      if(!strcmp(g_copies[i].id, s->valuestring) && !ids_have((const char (*)[320])ids, *n, s->valuestring)) { snprintf(ids[(*n)++], 320, "%s", s->valuestring); break; }
  }
}

/* The ids of a request: "copies" to replace, "skip" shown and not ticked. NULL when it names no "copies". */
static cj_req_t *
req_from(const cJSON *b) {
  const cJSON *a = cJSON_GetObjectItemCaseSensitive(b, "copies");
  if(!cJSON_IsArray(a)) return NULL;
  cj_req_t *rq = calloc(1, sizeof *rq);
  if(!rq) return NULL;
  pthread_mutex_lock(&g_mu);
  ids_from_locked(a, rq->ids, &rq->n);
  const cJSON *k = cJSON_GetObjectItemCaseSensitive(b, "skip");
  if(cJSON_IsArray(k)) ids_from_locked(k, rq->skip, &rq->nskip);
  pthread_mutex_unlock(&g_mu);
  return rq;
}

static int
declined_locked(const char *id) {
  if(strcmp(g_cdecl_ver, PS5TM_VERSION)) return 0;
  for(int i = 0; i < g_ncdecl; i++)
    if(!strcmp(g_cdecl[i], id)) return 1;
  return 0;
}

/* "Nicht ersetzen": the copies of the last search stay in this version, the page does not ask about them again. ids NULL: all of them,
   else only those named (and found). Saved in check.json. */
static int
decline(const cJSON *ids) {
  pthread_mutex_lock(&g_mu);
  if(strcmp(g_cdecl_ver, PS5TM_VERSION)) { snprintf(g_cdecl_ver, sizeof g_cdecl_ver, "%s", PS5TM_VERSION); g_ncdecl = 0; }
  for(int i = 0; i < g_ncopies && g_ncdecl < PS5TM_SC_MAX; i++) {
    int pick = !ids;
    const cJSON *x;
    if(ids) cJSON_ArrayForEach(x, ids) if(cJSON_IsString(x) && !strcmp(x->valuestring, g_copies[i].id)) pick = 1;
    if(pick && !declined_locked(g_copies[i].id)) snprintf(g_cdecl[g_ncdecl++], sizeof g_cdecl[0], "%s", g_copies[i].id);
  }
  pthread_mutex_unlock(&g_mu);
  return state_save();
}

/* ------------------------------------------------------------------ the background thread: daily check, waiting tiles */

static void *
bg_thread(void *arg) {
  (void)arg;
  sleep(90);                                         /* the app and the network settle first */
  for(unsigned n = 0; ; n++) {
    for(int i = 0; i < 2; i++)
      if(tile_pending(k_tiles[i])) apply_tile(k_tiles[i], 0);
    if(n % 60 == 0) {                                /* every ten minutes: is a check due? */
      ps5tm_config_lock();
      unsigned on = g_config.update_check;
      ps5tm_config_unlock();
      pthread_mutex_lock(&g_mu);
      int64_t last = g.checked_s;
      pthread_mutex_unlock(&g_mu);
      int64_t now = (int64_t)(ps5tm_now_ms() / 1000);
      if(on && (last <= 0 || now - last >= (int64_t)(SU_DAY_MS / 1000) || now < last)) do_check(PS5TM_SU_DAILY);
    }
    sleep(10);
  }
  return NULL;
}

void
ps5tm_selfupdate_start(void) {
  if(g_started) return;
  g_started = 1;
  state_load();
  /* a download that a crash or a restart cut off */
  DIR *d = opendir(SU_DIR);
  if(d) {
    struct dirent *e;
    while((e = readdir(d))) {
      size_t l = strlen(e->d_name);
      if((l > 5 && !strcmp(e->d_name + l - 5, ".part")) || (l > 4 && !strcmp(e->d_name + l - 4, ".zip")) || (l > 4 && !strcmp(e->d_name + l - 4, ".elf"))) {
        char p[512];
        snprintf(p, sizeof p, SU_DIR "/%s", e->d_name);
        unlink(p);
      }
    }
    closedir(d);
  }
  /* staged files of a tile without its .ready note are an unpack that did not finish */
  for(int i = 0; i < 2; i++)
    if(!tile_pending(k_tiles[i])) {
      char p[256];
      snprintf(p, sizeof p, SU_STAGE "/%s", k_tiles[i]);
      rm_tree(p);
    }
  pthread_t th;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setstacksize(&at, 256 * 1024);
  pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
  if(pthread_create(&th, &at, bg_thread, NULL) != 0)
    PS5TM_WARN("update_thread", "Die tägliche Suche nach einer neuen Version ließ sich nicht starten.");
  pthread_attr_destroy(&at);
  cj_req_t *rq = decision_read();
  if(!rq) {
    /* left by an update to another version, or a choice already used: now, before anything may load into it */
    struct stat st;
    char kp[256];
    snprintf(kp, sizeof kp, SU_KEEP "/" SU_ELF_NAME, PS5TM_VERSION);
    if(stat(kp, &st) != 0) rm_tree(SU_KEEP);
  }
  if(rq) {
    pthread_mutex_lock(&g_mu);
    g_cj.state = CJ_RUNNING;
    snprintf(g_cj.text, sizeof g_cj.text, "Ersetzt gleich die älteren Kopien …");
    pthread_mutex_unlock(&g_mu);
  }
  if(spawn(copies_start_thread, rq) != 0) {
    PS5TM_WARN("copies_thread", "Die Suche nach älteren Kopien der App ließ sich nicht starten.");
    pthread_mutex_lock(&g_mu);
    if(rq) { g_cj.state = CJ_IDLE; g_cj.text[0] = 0; }
    pthread_mutex_unlock(&g_mu);
    free(rq);
  }
}

/* ------------------------------------------------------------------ the API */

cJSON *
ps5tm_selfupdate_json(void) {
  cJSON *o = cJSON_CreateObject();
  if(!o) return NULL;
  ps5tm_config_lock();
  int on = g_config.update_check != 0;
  ps5tm_config_unlock();
  char busy[160] = "";
  work_left(busy, sizeof busy);
  int64_t now = (int64_t)(ps5tm_now_ms() / 1000);
  pthread_mutex_lock(&g_mu);
  /* Searching switched off: a version found earlier (it is kept in the file and outlives a restart) is not shown either – "Jetzt
     aktualisieren" and the note stayed on the page, though the switch was off (forum report 12.12.2026). A search asked for with
     "Jetzt suchen" still shows what it finds. */
  int newer = g.latest[0] && ps5tm_selfupdate_newer(g.latest, PS5TM_VERSION) && (on || g_asked);
  cJSON_AddBoolToObject(o, "enabled", on);
  cJSON_AddStringToObject(o, "current", PS5TM_VERSION);
  cJSON_AddBoolToObject(o, "checking", g.checking || g_check_queued);
  cJSON_AddNumberToObject(o, "checked_at", (double)g.checked_s);
  cJSON_AddStringToObject(o, "check_error", g.check_err);
  cJSON_AddStringToObject(o, "latest", g.latest);
  cJSON_AddBoolToObject(o, "newer", newer);
  cJSON_AddStringToObject(o, "url", g.html_url);
  cJSON_AddStringToObject(o, "published", g.published);
  cJSON_AddBoolToObject(o, "dismissed", newer && !strcmp(g.dismissed_ver, g.latest) && now < g.dismissed_s);
  hl_add(o, "highlights");
  cJSON *files = cJSON_AddArrayToObject(o, "files");
  for(int i = 0; i < g.nassets; i++) {
    const su_asset_t *a = &g.assets[i];
    cJSON *f = cJSON_CreateObject();
    cJSON_AddStringToObject(f, "name", a->name);
    cJSON_AddStringToObject(f, "kind", a->kind == 0 ? "app" : a->kind == 1 ? "tile_fullscreen" : "tile_browser");
    cJSON_AddNumberToObject(f, "size", (double)a->size);
    cJSON_AddBoolToObject(f, "install", a->kind == 0 || tile_installed(k_tiles[a->kind - 1]));
    cJSON_AddItemToArray(files, f);
  }
  cJSON *tiles = cJSON_AddObjectToObject(o, "tiles");
  for(int i = 0; i < 2; i++) {
    cJSON *t = cJSON_AddObjectToObject(tiles, k_tiles[i]);
    cJSON_AddBoolToObject(t, "installed", tile_installed(k_tiles[i]));
    cJSON_AddBoolToObject(t, "pending", tile_pending(k_tiles[i]));
  }
  cJSON_AddStringToObject(o, "busy", busy);
  cJSON *j = cJSON_AddObjectToObject(o, "job");
  cJSON_AddStringToObject(j, "state", k_state[g.state]);
  cJSON_AddNumberToObject(j, "done", (double)g.done);
  cJSON_AddNumberToObject(j, "total", (double)g.total);
  cJSON_AddStringToObject(j, "file", g.file);
  cJSON_AddStringToObject(j, "message", g.msg);
  /* older copies of the app (selfcopies.c): older than copies_target, the newest version when the page offers it, else this one */
  cJSON *cl = cJSON_AddArrayToObject(o, "copies");
  int pend = 0;
  for(int i = 0; i < g_ncopies; i++) {
    const ps5tm_sc_copy_t *c = &g_copies[i];
    cJSON *x = cJSON_CreateObject();
    cJSON_AddStringToObject(x, "id", c->id);
    cJSON_AddStringToObject(x, "kind", c->kind == PS5TM_SC_PLDMGR ? "pldmgr" : "autoloader");
    cJSON_AddStringToObject(x, "place", c->place);
    cJSON_AddStringToObject(x, "dir", c->dir);
    cJSON_AddStringToObject(x, "name", c->name);
    cJSON_AddStringToObject(x, "version", c->version);
    cJSON_AddNumberToObject(x, "line", c->line);
    cJSON_AddBoolToObject(x, "rename", c->rename);
    cJSON_AddStringToObject(x, "new_name", c->kind == PS5TM_SC_PLDMGR ? "" : c->rename ? c->new_name : c->name);
    cJSON_AddStringToObject(x, "slot", c->slot);
    cJSON_AddBoolToObject(x, "local", ps5tm_sc_pm_local(c));
    const int dcl = declined_locked(c->id);
    cJSON_AddBoolToObject(x, "declined", dcl);
    cJSON_AddItemToArray(cl, x);
    if(!strcmp(g_copies_target, PS5TM_VERSION) && !dcl) pend = 1;
  }
  cJSON_AddStringToObject(o, "copies_target", g_copies_target);
  cJSON_AddBoolToObject(o, "copies_pending", pend && !newer && g_cj.state != CJ_RUNNING && !job_running_locked());
  cJSON_AddBoolToObject(o, "copies_scanning", g_cscan);
  cJSON *cj = cJSON_AddObjectToObject(o, "copies_job");
  cJSON_AddStringToObject(cj, "state", k_cj_state[g_cj.state]);
  cJSON_AddNumberToObject(cj, "seq", g_cj.seq);
  cJSON_AddNumberToObject(cj, "at", (double)g_cj.at);
  cJSON_AddStringToObject(cj, "text", g_cj.text);
  cJSON_AddNumberToObject(cj, "done", (double)g_cj.done);
  cJSON_AddNumberToObject(cj, "total", (double)g_cj.total);
  cJSON_AddStringToObject(cj, "message", g_cj.msg);
  int64_t self_size = 0;
  for(int i = 0; i < g.nassets; i++)
    if(g.assets[i].kind == 0 && !strcmp(g.latest, PS5TM_VERSION)) self_size = g.assets[i].size;
  pthread_mutex_unlock(&g_mu);
  char kp[256];
  struct stat st;
  snprintf(kp, sizeof kp, SU_KEEP "/" SU_ELF_NAME, PS5TM_VERSION);
  cJSON_AddNumberToObject(o, "self_size", (double)self_size);       /* the download for the folders, when none was left (0: not known) */
  cJSON_AddBoolToObject(o, "self_kept", stat(kp, &st) == 0);
  return o;
}

static void *check_thread(void *arg) {
  (void)do_check((int)(intptr_t)arg);
  pthread_mutex_lock(&g_mu);
  g_check_queued = 0;
  pthread_mutex_unlock(&g_mu);
  return NULL;
}

/* Starts a search on its own thread. 0 started, 1 one runs already, -1 the thread could not be made. */
static int
queue_check(int why) {
  pthread_mutex_lock(&g_mu);
  int running = g.checking || g_check_queued;
  if(!running) g_check_queued = 1;
  pthread_mutex_unlock(&g_mu);
  if(running) return 1;
  pthread_t th;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setstacksize(&at, 256 * 1024);
  pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
  int rc = pthread_create(&th, &at, check_thread, (void *)(intptr_t)why);
  pthread_attr_destroy(&at);
  if(rc != 0) {
    pthread_mutex_lock(&g_mu);
    g_check_queued = 0;
    pthread_mutex_unlock(&g_mu);
    return -1;
  }
  return 0;
}

int
ps5tm_selfupdate_open_due(int enabled, int busy, int64_t now_s, int64_t tried_s) {
  if(!enabled || busy) return 0;
  return tried_s <= 0 || now_s - tried_s >= SU_OPEN_S || now_s < tried_s;       /* a clock set back must not block it for hours */
}

int
ps5tm_selfupdate_action(const cJSON *b, char *msg, size_t mn) {
  const cJSON *ja = cJSON_GetObjectItem(b, "action");
  const char *a = cJSON_IsString(ja) ? ja->valuestring : "";
  msg[0] = 0;
  if(!strcmp(a, "check")) {
    /* "wait": false (the fullscreen app): the search runs on its own thread and the answer comes at once, so the
       caller's only connection is not held while GitHub answers; GET shows "checking" and then the result */
    const cJSON *w = cJSON_GetObjectItemCaseSensitive(b, "wait");
    if(cJSON_IsFalse(w)) {
      int q = queue_check(PS5TM_SU_BUTTON);
      if(q > 0) { snprintf(msg, mn, "Die Suche läuft schon."); return 409; }
      if(q < 0) { snprintf(msg, mn, "Die Suche ließ sich nicht starten."); return 500; }
      snprintf(msg, mn, "Sucht auf GitHub …");
      return 200;
    }
    int r = do_check(PS5TM_SU_BUTTON);
    if(r == 1) { snprintf(msg, mn, "Die Suche läuft schon."); return 409; }
    pthread_mutex_lock(&g_mu);
    if(r < 0) snprintf(msg, mn, "%s", g.check_err);
    else if(ps5tm_selfupdate_newer(g.latest, PS5TM_VERSION)) snprintf(msg, mn, "Neue Version v%s auf GitHub.", g.latest);
    else snprintf(msg, mn, "Die App ist aktuell (v%s).", PS5TM_VERSION);
    pthread_mutex_unlock(&g_mu);
    return r < 0 ? 502 : 200;
  }
  /* the web page or the fullscreen app was just opened: look for a new version without a button press (10.12.2026). Nothing to report: the hint shows
     itself when there is one. */
  if(!strcmp(a, "opened")) {
    ps5tm_config_lock();
    int on = g_config.update_check != 0;
    ps5tm_config_unlock();
    pthread_mutex_lock(&g_mu);
    int due = ps5tm_selfupdate_open_due(on, g.checking || g_check_queued, (int64_t)(ps5tm_now_ms() / 1000), g_tried_s);
    pthread_mutex_unlock(&g_mu);
    if(due) (void)queue_check(PS5TM_SU_OPENED);
    pthread_mutex_lock(&g_mu);
    int scan = (int64_t)(ps5tm_now_ms() / 1000) - g_cscan_s >= 60;   /* a stick put in since then */
    pthread_mutex_unlock(&g_mu);
    if(scan) (void)queue_copies_scan();
    return 200;
  }
  if(!strcmp(a, "later")) {
    pthread_mutex_lock(&g_mu);
    snprintf(g.dismissed_ver, sizeof g.dismissed_ver, "%s", g.latest);
    g.dismissed_s = (int64_t)(ps5tm_now_ms() / 1000) + (int64_t)(SU_DAY_MS / 1000);
    pthread_mutex_unlock(&g_mu);
    state_save();
    snprintf(msg, mn, "Der Hinweis kommt morgen wieder.");
    return 200;
  }
  if(!strcmp(a, "cancel")) {
    pthread_mutex_lock(&g_mu);
    int run = g.state == SU_DOWNLOADING || g.state == SU_WAITING;
    if(run) g_abort = 1;
    pthread_mutex_unlock(&g_mu);
    snprintf(msg, mn, "%s", run ? "Wird abgebrochen." : "Jetzt lässt sich nichts mehr abbrechen.");
    return run ? 200 : 409;
  }
  if(!strcmp(a, "install")) {
    char busy[160] = "";
    if(work_left(busy, sizeof busy)) { snprintf(msg, mn, "%s. Bitte danach noch einmal auf „Jetzt aktualisieren“ drücken.", busy); return 409; }
    cj_req_t *dec = req_from(b);                       /* "copies": [ids] the older copies to replace; missing: the new version asks */
    if(dec) dec->from_update = 1;
    pthread_mutex_lock(&g_mu);
    if(job_running_locked()) { pthread_mutex_unlock(&g_mu); free(dec); snprintf(msg, mn, "Die Aktualisierung läuft schon."); return 409; }
    if(g_cj.state == CJ_RUNNING) { pthread_mutex_unlock(&g_mu); free(dec); snprintf(msg, mn, "Die älteren Kopien werden gerade ersetzt. Bitte danach noch einmal."); return 409; }
    if(!g.latest[0] || !ps5tm_selfupdate_newer(g.latest, PS5TM_VERSION)) {
      pthread_mutex_unlock(&g_mu);
      free(dec);
      snprintf(msg, mn, "Es gibt keine neuere Version.");
      return 409;
    }
    free(g_inst_copies);
    g_inst_copies = dec;
    g_abort = 0;
    g.state = SU_DOWNLOADING;
    g.msg[0] = 0;
    g.done = g.total = 0;
    snprintf(msg, mn, "v%s wird geladen.", g.latest);
    pthread_mutex_unlock(&g_mu);
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 256 * 1024);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    int rc = pthread_create(&th, &at, install_thread, NULL);
    pthread_attr_destroy(&at);
    if(rc != 0) {
      pthread_mutex_lock(&g_mu);
      free(g_inst_copies);
      g_inst_copies = NULL;
      pthread_mutex_unlock(&g_mu);
      set_job(SU_FAILED, "Die Aktualisierung ließ sich nicht starten.");
      snprintf(msg, mn, "Die Aktualisierung ließ sich nicht starten.");
      return 500;
    }
    return 200;
  }
  /* older copies of the app (selfcopies.c) */
  if(!strcmp(a, "copies_scan")) {
    int q = queue_copies_scan();
    if(q > 0) { snprintf(msg, mn, "Die Suche läuft schon."); return 409; }
    if(q < 0) { snprintf(msg, mn, "Die Suche ließ sich nicht starten."); return 500; }
    snprintf(msg, mn, "Sucht ältere Kopien der App …");
    return 200;
  }
  /* {"copies": [ids] to replace, "skip": [ids] not ticked: these stay} */
  if(!strcmp(a, "copies_replace")) {
    cj_req_t *rq = req_from(b);
    if(!rq || !rq->n) { free(rq); snprintf(msg, mn, "Keine der gewählten Kopien wurde gefunden."); return 400; }
    const cJSON *skip = cJSON_GetObjectItemCaseSensitive(b, "skip");
    int r = start_copies_job(rq);
    if(r > 0) { snprintf(msg, mn, "Es läuft schon eine Aktualisierung oder ein Ersetzen."); return 409; }
    if(r < 0) { snprintf(msg, mn, "Das Ersetzen ließ sich nicht starten."); return 500; }
    /* the job runs already: no 500, but what could not be stored is said here too (review 22.12.2026) */
    if(cJSON_IsArray(skip) && cJSON_GetArraySize(skip) > 0 && decline(skip) != 0)
      snprintf(msg, mn, "Ersetzt die älteren Kopien der App … Welche bleiben sollen, ließ sich nicht speichern; nach dem nächsten Start fragt die App noch einmal.");
    else
      snprintf(msg, mn, "Ersetzt die älteren Kopien der App …");
    return 200;
  }
  /* {"copies": [ids] shown: these stay}; without it all of the last search */
  if(!strcmp(a, "copies_skip")) {
    const cJSON *ids = cJSON_GetObjectItemCaseSensitive(b, "copies");
    /* they stay either way; what could not be stored is asked again after the next start, and that is said (review 22.12.2026) */
    if(decline(cJSON_IsArray(ids) && cJSON_GetArraySize(ids) > 0 ? ids : NULL) != 0) {
      snprintf(msg, mn, "Die älteren Kopien bleiben, wie sie sind. Die Wahl ließ sich aber nicht speichern; nach dem nächsten Start fragt die App noch einmal.");
      return 500;
    }
    snprintf(msg, mn, "Die älteren Kopien bleiben, wie sie sind.");
    return 200;
  }
  snprintf(msg, mn, "Unbekannte Aktion.");
  return 400;
}
