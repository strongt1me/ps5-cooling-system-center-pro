/* PS5 Cooling & System Center - Pro: the "Emulatoren" area (emustore.c, 09.12.2026). See emustore.h.
 *
 * The catalog is the ProsperoStore's (prosperostore.net, mirror darkxex.github.io); what is checked of it is in emucat.c. Downloads come from
 * the release pages of GitHub (HTTPS, the app's own client, upd_http.c), are checked against the SHA-256 of the catalog while they come in, and
 * are unpacked into a staging folder first; the folder gets its name only when it is whole. One download at a time (src/jobreg.c).
 *
 * An emulator lands in a folder ShadowMountPlus searches (<drive>/homebrew/<title id>): ShadowMountPlus puts the tile on the home screen and
 * keeps it. It is started from here or from its tile; deleting it takes the tile off and the folder away (gamedelete.c, the game list's way). */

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
#include "emucat.h"
#include "emustore.h"
#include "emuzip.h"
#include "sha256.h"
#include "upd_http.h"
#include "third_party/cJSON.h"

#define EM_DIR         PS5TM_DATA_DIR "/emustore"
#define EM_ICONS       EM_DIR "/icons"
#define EM_STATE       EM_DIR "/state.json"
#define EM_INSTALLED   EM_DIR "/installed.json"
#define EM_SUB         "PS5-Cooling-Center/emulators"
#define EM_AGE_MS      (3ull * 3600 * 1000)
#define EM_SPACE_EXTRA (64ull << 20)

static const char *const k_bases[2] = {
  "https://prosperostore.net/api/v1/",
  "https://darkxex.github.io/ps5-homebrew-catalog/api/v1/",
};

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_file_lock = PTHREAD_MUTEX_INITIALIZER;   /* installed.json and state.json */
static pthread_mutex_t g_icon_lock = PTHREAD_MUTEX_INITIALIZER;   /* one icon download at a time */

static emucat_entry_t *g_entries;           /* the catalog */
static int             g_n;
static cJSON          *g_files;             /* the manifest's path -> digest */
static char            g_base[80];
static char            g_date[16];
static char            g_err[200];
static uint64_t        g_seq;               /* the highest sequence accepted */
static uint64_t        g_fetched_ms;        /* wall clock of the last good fetch */
static int             g_loaded, g_offline, g_fetching, g_cache_read;
static char            g_place[48] = "internal";

enum { EJ_IDLE = 0, EJ_LOADING, EJ_UNPACKING, EJ_FAILED };
static struct {
  int      state;
  int      running;                         /* a thread works on it */
  char     id[52];
  uint64_t done, total;
  char     error[220];
} g_job;
static volatile int g_abort, g_shutdown;
static char            g_removing[12];                       /* title id of the emulator being deleted, empty none (guarded by g_lock) */
static pthread_mutex_t g_sweep_lock = PTHREAD_MUTEX_INITIALIZER;   /* leftovers are cleared only while no download can start; before g_lock */
#define EM_LEFT_MAX 8
static struct { char tid[12]; char em[220]; } g_left[EM_LEFT_MAX];   /* old versions that still hold the person's files (g_lock) */

/* ---------------------------------------------------------------- files */

static char *
read_file(const char *path, size_t max, size_t *len) {
  int fd = open(path, O_RDONLY | O_NOFOLLOW);
  if(fd < 0) return NULL;
  struct stat st;
  if(fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || (size_t)st.st_size > max) { close(fd); return NULL; }
  char *b = malloc((size_t)st.st_size + 1);
  if(!b) { close(fd); return NULL; }
  size_t off = 0;
  while(off < (size_t)st.st_size) {
    ssize_t r = read(fd, b + off, (size_t)st.st_size - off);
    if(r < 0 && errno == EINTR) continue;
    if(r <= 0) break;
    off += (size_t)r;
  }
  close(fd);
  if(off != (size_t)st.st_size) { free(b); return NULL; }
  b[off] = 0;
  if(len) *len = off;
  return b;
}

static int
write_atomic(const char *path, const void *data, size_t n) {
  char tmp[600];
  static unsigned seq;
  snprintf(tmp, sizeof tmp, "%s.%d-%u.tmp", path, (int)getpid(), __atomic_add_fetch(&seq, 1, __ATOMIC_RELAXED));
  (void)unlink(tmp);
  int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0666);
  if(fd < 0) return -1;
  const char *p = data;
  size_t off = 0;
  while(off < n) {
    ssize_t w = write(fd, p + off, n - off);
    if(w < 0 && errno == EINTR) continue;
    if(w <= 0) { close(fd); unlink(tmp); return -1; }
    off += (size_t)w;
  }
  if(fsync(fd) != 0) { close(fd); unlink(tmp); return -1; }
  if(close(fd) != 0) { unlink(tmp); return -1; }
  if(rename(tmp, path) != 0) { unlink(tmp); return -1; }
  return 0;
}

static void
make_data_dirs(void) {
  mkdir(PS5TM_DATA_DIR, 0777);
  mkdir(EM_DIR, 0777);
  mkdir(EM_ICONS, 0777);
}

/* Removes a folder and what is in it: never through a link, never onto another file system, not deeper than 48. */
static int
rm_tree(const char *path, dev_t dev, int depth) {
  struct stat st;
  if(lstat(path, &st) != 0) return errno == ENOENT ? 0 : -1;
  if(!S_ISDIR(st.st_mode)) return unlink(path);
  if(depth > 48) { errno = ELOOP; return -1; }
  if(depth && st.st_dev != dev) { errno = EXDEV; return -1; }
  if(!depth) dev = st.st_dev;
  DIR *d = opendir(path);
  if(!d) return -1;
  int rc = 0;
  struct dirent *e;
  while((e = readdir(d))) {
    if(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    char *child = NULL;
    if(asprintf(&child, "%s/%s", path, e->d_name) < 0) { rc = -1; break; }
    if(rm_tree(child, dev, depth + 1) != 0) rc = -1;
    free(child);
  }
  closedir(d);
  return rc == 0 ? rmdir(path) : -1;
}

/* ---------------------------------------------------------------- state on disk */

static void
state_save(void) {
  pthread_mutex_lock(&g_file_lock);
  make_data_dirs();
  cJSON *o = cJSON_CreateObject();
  pthread_mutex_lock(&g_lock);
  cJSON_AddNumberToObject(o, "sequence", (double)g_seq);
  cJSON_AddNumberToObject(o, "fetched_at", (double)g_fetched_ms);
  cJSON_AddStringToObject(o, "place", g_place);
  pthread_mutex_unlock(&g_lock);
  char *t = cJSON_PrintUnformatted(o);
  if(t && write_atomic(EM_STATE, t, strlen(t)) != 0) PS5TM_WARN("emu_state", "Emulatoren: Stand nicht gespeichert (%s).", strerror(errno));
  free(t);
  cJSON_Delete(o);
  pthread_mutex_unlock(&g_file_lock);
}

static cJSON *
installed_load(void) {
  size_t n = 0;
  char *t = read_file(EM_INSTALLED, 64 << 10, &n);
  cJSON *o = t ? cJSON_ParseWithLength(t, n) : NULL;
  free(t);
  if(!cJSON_IsObject(o)) { cJSON_Delete(o); o = cJSON_CreateObject(); }
  return o;
}

/* what was loaded for a title id: the record, its catalog version and the folder it went to (id NULL: forget it) */
static void
installed_set(const char *tid, const char *id, const char *version, const char *cv, const char *dir) {
  pthread_mutex_lock(&g_file_lock);
  make_data_dirs();
  cJSON *o = installed_load();
  cJSON_DeleteItemFromObjectCaseSensitive(o, tid);
  if(id) {
    cJSON *e = cJSON_AddObjectToObject(o, tid);
    cJSON_AddStringToObject(e, "id", id);
    cJSON_AddStringToObject(e, "version", version ? version : "");
    cJSON_AddStringToObject(e, "content_version", cv ? cv : "");
    cJSON_AddStringToObject(e, "dir", dir ? dir : "");
  }
  char *t = cJSON_PrintUnformatted(o);
  if(t && write_atomic(EM_INSTALLED, t, strlen(t)) != 0) PS5TM_WARN("emu_installed", "Emulatoren: Liste nicht gespeichert (%s).", strerror(errno));
  free(t);
  cJSON_Delete(o);
  pthread_mutex_unlock(&g_file_lock);
}

/* ---------------------------------------------------------------- the catalog */

static int
cat_hop(const char *host, int https, void *ctx) {
  (void)ctx;
  return emucat_catalog_hop_ok(host, https);
}

static int
art_hop(const char *host, int https, void *ctx) {
  (void)ctx;
  return emucat_artifact_hop_ok(host, https);
}

static int
http_get(const char *url, size_t max, char **out, size_t *len) {
  upd_req_t r;
  memset(&r, 0, sizeof r);
  r.url = url;
  r.trust = UPD_TRUST_WEB;
  r.max_redirects = 2;
  r.hop_ok = cat_hop;
  r.connect_ms = 8000;
  r.idle_ms = 20000;
  r.total_ms = 45000;
  r.range_from = -1;
  r.range_to = -1;
  upd_res_t res;
  int rc = upd_http_fetch(&r, max, out, len, &res);
  if(rc != 0) PS5TM_WARN("emu_http", "Emulatoren: %s ließ sich nicht laden (%s %d).", url, res.step[0] ? res.step : "http", res.status);
  return rc;
}

/* g_lock held: the new catalog takes the place of the old one */
static void
catalog_take_locked(emucat_entry_t *entries, int n, cJSON *files, const char *base, uint64_t seq, const char *date) {
  free(g_entries);
  g_entries = entries;
  g_n = n;
  cJSON_Delete(g_files);
  g_files = files;
  snprintf(g_base, sizeof g_base, "%s", base);
  snprintf(g_date, sizeof g_date, "%s", date);
  if(seq > g_seq) g_seq = seq;
  g_loaded = 1;
}

/* the copies of the last good fetch, checked like fresh ones (once) */
static void
load_cached(void) {
  pthread_mutex_lock(&g_lock);
  if(g_cache_read) { pthread_mutex_unlock(&g_lock); return; }
  g_cache_read = 1;
  pthread_mutex_unlock(&g_lock);

  size_t n = 0;
  char *s = read_file(EM_STATE, 4096, &n);
  cJSON *st = s ? cJSON_ParseWithLength(s, n) : NULL;
  free(s);
  const cJSON *jseq = cJSON_GetObjectItemCaseSensitive(st, "sequence");
  const cJSON *jat = cJSON_GetObjectItemCaseSensitive(st, "fetched_at");
  const cJSON *jpl = cJSON_GetObjectItemCaseSensitive(st, "place");
  pthread_mutex_lock(&g_lock);
  if(cJSON_IsNumber(jseq) && jseq->valuedouble >= 0) g_seq = (uint64_t)jseq->valuedouble;
  if(cJSON_IsNumber(jat) && jat->valuedouble >= 0) g_fetched_ms = (uint64_t)jat->valuedouble;
  if(cJSON_IsString(jpl) && strlen(jpl->valuestring) < sizeof g_place) snprintf(g_place, sizeof g_place, "%s", jpl->valuestring);
  uint64_t highest = g_seq;
  pthread_mutex_unlock(&g_lock);
  cJSON_Delete(st);

  size_t ml = 0, sl = 0, il = 0;
  char *man = read_file(EM_DIR "/manifest.json", EMUCAT_MAX_MANIFEST, &ml);
  char *sig = read_file(EM_DIR "/manifest.sig", 64, &sl);
  char *ix = read_file(EM_DIR "/index.json", EMUCAT_MAX_INDEX, &il);
  cJSON *files = NULL;
  uint64_t seq = 0;
  char err[160] = "";
  emucat_entry_t *e = calloc(EMUCAT_MAX_ENTRIES, sizeof *e);
  int count = -1;
  char date[16] = "";
  if(man && sig && sl == 64 && ix && e && emucat_manifest_verify(man, ml, (const uint8_t *)sig, highest, &seq, &files, err, sizeof err) == 0 &&
     emucat_manifest_has(files, "index.json", ix, il))
    count = emucat_parse_index(ix, il, e, EMUCAT_MAX_ENTRIES, date, sizeof date);
  pthread_mutex_lock(&g_lock);
  if(count >= 0 && !g_loaded) { catalog_take_locked(e, count, files, k_bases[0], seq, date); e = NULL; files = NULL; }
  pthread_mutex_unlock(&g_lock);
  free(e);
  cJSON_Delete(files);
  free(man);
  free(sig);
  free(ix);
}

/* Reads the catalog now. 0 read, 1 another read runs, -1 not reachable or refused (g_err says why). */
static int
fetch_catalog(void) {
  load_cached();
  pthread_mutex_lock(&g_lock);
  if(g_fetching) { pthread_mutex_unlock(&g_lock); return 1; }
  g_fetching = 1;
  uint64_t highest = g_seq;
  pthread_mutex_unlock(&g_lock);

  char err[160] = "Der Katalog ist nicht erreichbar.";
  int ok = 0;
  for(int b = 0; b < 2 && !ok; b++) {
    char url[256];
    char *man = NULL, *sig = NULL, *ix = NULL;
    size_t ml = 0, sl = 0, il = 0;
    cJSON *files = NULL;
    uint64_t seq = 0;
    emucat_entry_t *e = NULL;
    snprintf(url, sizeof url, "%smanifest.json", k_bases[b]);
    if(http_get(url, EMUCAT_MAX_MANIFEST, &man, &ml) != 0) goto next;
    snprintf(url, sizeof url, "%smanifest.sig", k_bases[b]);
    if(http_get(url, 128, &sig, &sl) != 0) goto next;
    if(sl != 64) { snprintf(err, sizeof err, "Die Signatur des Katalogs ist ungültig."); goto next; }
    if(emucat_manifest_verify(man, ml, (const uint8_t *)sig, highest, &seq, &files, err, sizeof err) != 0) goto next;
    /* the index is read again only when the manifest names another one */
    ix = read_file(EM_DIR "/index.json", EMUCAT_MAX_INDEX, &il);
    if(!ix || !emucat_manifest_has(files, "index.json", ix, il)) {
      free(ix);
      ix = NULL;
      snprintf(url, sizeof url, "%sindex.json", k_bases[b]);
      if(http_get(url, EMUCAT_MAX_INDEX, &ix, &il) != 0) { snprintf(err, sizeof err, "Der Katalog ist nicht erreichbar."); goto next; }
      if(!emucat_manifest_has(files, "index.json", ix, il)) { snprintf(err, sizeof err, "Der Katalog passt nicht zu seiner Signatur."); goto next; }
    }
    e = calloc(EMUCAT_MAX_ENTRIES, sizeof *e);
    char date[16] = "";
    int count = e ? emucat_parse_index(ix, il, e, EMUCAT_MAX_ENTRIES, date, sizeof date) : -1;
    if(count < 0) { snprintf(err, sizeof err, "Der Katalog ist ungültig."); goto next; }
    make_data_dirs();
    if(write_atomic(EM_DIR "/manifest.json", man, ml) != 0 || write_atomic(EM_DIR "/manifest.sig", sig, sl) != 0 ||
       write_atomic(EM_DIR "/index.json", ix, il) != 0)
      PS5TM_WARN("emu_cache", "Emulatoren: Katalog ließ sich nicht speichern (%s).", strerror(errno));
    pthread_mutex_lock(&g_lock);
    catalog_take_locked(e, count, files, k_bases[b], seq, date);
    g_fetched_ms = ps5tm_now_ms();
    g_offline = 0;
    g_err[0] = 0;
    pthread_mutex_unlock(&g_lock);
    e = NULL;
    files = NULL;
    ok = 1;
    PS5TM_INFO("emu_catalog", "Emulatoren: Katalog gelesen, %d Einträge (Stand %s).", count, date);
  next:
    free(man);
    free(sig);
    free(ix);
    free(e);
    cJSON_Delete(files);
  }

  pthread_mutex_lock(&g_lock);
  g_fetching = 0;
  if(!ok) {
    g_offline = 1;
    snprintf(g_err, sizeof g_err, "%s", err);
  }
  pthread_mutex_unlock(&g_lock);
  if(ok) state_save();
  return ok ? 0 : -1;
}

static void *
fetch_thread(void *arg) {
  (void)arg;
  fetch_catalog();
  return NULL;
}

static int
spawn(void *(*fn)(void *), void *arg) {
  pthread_t th;
  pthread_attr_t a;
  pthread_attr_init(&a);
  pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
  pthread_attr_setstacksize(&a, 512 * 1024);
  int rc = pthread_create(&th, &a, fn, arg);
  pthread_attr_destroy(&a);
  return rc;
}

/* a copy of the entry of a record id; 0, -1 unknown */
static int
entry_of(const char *id, emucat_entry_t *out) {
  load_cached();
  int rc = -1;
  pthread_mutex_lock(&g_lock);
  for(int i = 0; i < g_n; i++)
    if(!strcmp(g_entries[i].id, id)) { *out = g_entries[i]; rc = 0; break; }
  pthread_mutex_unlock(&g_lock);
  return rc;
}

/* apps/<id>.json, checked against the manifest. A catalog that changed meanwhile is read again once. */
static int
fetch_detail(const emucat_entry_t *e, emucat_detail_t *d, char *err, size_t n) {
  for(int attempt = 0; attempt < 2; attempt++) {
    char path[80], base[80], url[256], want[65];
    snprintf(path, sizeof path, "apps/%s.json", e->id);
    pthread_mutex_lock(&g_lock);
    int listed = g_files && emucat_manifest_digest(g_files, path, want);
    snprintf(base, sizeof base, "%s", g_base);
    pthread_mutex_unlock(&g_lock);
    if(listed) {
      snprintf(url, sizeof url, "%s%s", base, path);
      char *buf = NULL;
      size_t len = 0;
      if(http_get(url, EMUCAT_MAX_DETAIL, &buf, &len) == 0) {
        pthread_mutex_lock(&g_lock);
        int good = g_files && emucat_manifest_has(g_files, path, buf, len);
        pthread_mutex_unlock(&g_lock);
        if(good) {
          int rc = emucat_parse_detail(buf, len, e, d, err, n);
          free(buf);
          return rc;
        }
        free(buf);
      }
    }
    if(attempt == 0) fetch_catalog();
  }
  snprintf(err, n, "Die Angaben zum Emulator ließen sich nicht laden.");
  return -1;
}

/* ---------------------------------------------------------------- places and what lies there */

typedef struct {
  char     id[48];                    /* "internal" or the mount */
  char     name[40];
  char     base[40];                  /* "/data" or the mount */
  uint64_t free_bytes;
  int      internal;
} em_place_t;

static int
list_places(em_place_t *out, int max) {
  ps5tm_pkgdrive_t d[16];
  unsigned n = ps5tm_pkg_drives(d, 16);
  int k = 0;
  for(unsigned i = 0; i < n && k < max; i++) {
    em_place_t *p = &out[k++];
    memset(p, 0, sizeof *p);
    p->internal = d[i].internal;
    snprintf(p->id, sizeof p->id, "%s", d[i].internal ? "internal" : d[i].mount);
    snprintf(p->name, sizeof p->name, "%s", d[i].internal ? "Interne SSD" : d[i].label);
    snprintf(p->base, sizeof p->base, "%s", d[i].base);
    p->free_bytes = d[i].free_bytes;
  }
  return k;
}

/* downloads, old versions: below the app's own folder, on the same drive as the emulator (so a rename takes the new folder over) */
static void
em_dir(char *out, size_t n, const char *base) {
  snprintf(out, n, "%s/%s", base, EM_SUB);
}

/* the place a path lies on: its index, -1 none (the internal base is /data, a drive's its mount) */
static int
place_of(const em_place_t *p, int np, const char *path) {
  for(int i = 0; i < np; i++) {
    size_t l = strlen(p[i].base);
    if(!strncmp(path, p[i].base, l) && path[l] == '/') return i;
  }
  return -1;
}

/* 1 when the program in dir names another title in its param.json: such a folder is not this emulator and is left alone. The caller holds the
   drive gate. */
static int
holds_other(const char *dir, const char *tid) {
  char path[600];
  snprintf(path, sizeof path, "%s/sce_sys/param.json", dir);
  size_t n = 0;
  char *t = read_file(path, 256 << 10, &n);
  cJSON *j = t ? cJSON_ParseWithLength(t, n) : NULL;
  const cJSON *id = cJSON_GetObjectItemCaseSensitive(j, "titleId");
  const int other = cJSON_IsString(id) && strcmp(id->valuestring, tid);
  cJSON_Delete(j);
  free(t);
  return other;
}

/* 1 when dir holds the PS5 program of this title; its contentVersion goes to cv. Reads through the drive gate. */
static int
app_in(const em_place_t *p, int np, const char *dir, const char *tid, char *cv, size_t cvn) {
  if(cv && cvn) cv[0] = 0;
  int at = place_of(p, np, dir);
  if(at < 0 || (!p[at].internal && ps5tm_usbeject_settling(p[at].base))) return 0;
  int gate = ps5tm_drive_enter(p[at].base);
  if(gate == 0) return 0;
  char path[600];
  struct stat st;
  int found = 0;
  snprintf(path, sizeof path, "%s/eboot.bin", dir);
  if(stat(path, &st) == 0 && S_ISREG(st.st_mode) && !holds_other(dir, tid)) {
    snprintf(path, sizeof path, "%s/sce_sys/param.json", dir);
    size_t n = 0;
    char *t = read_file(path, 256 << 10, &n);
    if(t) {
      found = 1;
      cJSON *j = cJSON_ParseWithLength(t, n);
      const cJSON *v = cJSON_GetObjectItemCaseSensitive(j, "contentVersion");
      if(cv && cJSON_IsString(v) && strlen(v->valuestring) < cvn) memcpy(cv, v->valuestring, strlen(v->valuestring) + 1);
      cJSON_Delete(j);
      free(t);
    }
  }
  ps5tm_drive_leave(gate);
  return found;
}

/* The folder an installed title runs from, with its contentVersion in cv: the one ShadowMountPlus reads it from (also one the ProsperoStore or
   the person put there), else the one this area wrote down, else <drive>/homebrew/<title id>. 0 found. */
static int
folder_of(const em_place_t *p, int np, const cJSON *inst, const char *tid, char *dir, size_t dn, char *cv, size_t cvn) {
  ps5tm_smp_game_t g;
  if(ps5tm_smp_find(tid, &g) == 0 && !strcmp(g.source_type, "folder") && g.available && app_in(p, np, g.path, tid, cv, cvn)) {
    snprintf(dir, dn, "%s", g.path);
    return 0;
  }
  const cJSON *rec = cJSON_GetObjectItemCaseSensitive(inst, tid);
  const cJSON *jd = cJSON_GetObjectItemCaseSensitive(rec, "dir");
  if(cJSON_IsString(jd) && jd->valuestring[0] && app_in(p, np, jd->valuestring, tid, cv, cvn)) {
    snprintf(dir, dn, "%s", jd->valuestring);
    return 0;
  }
  for(int i = 0; i < np; i++) {
    char d[300];
    snprintf(d, sizeof d, "%s/homebrew/%s", p[i].base, tid);
    if(app_in(p, np, d, tid, cv, cvn)) { snprintf(dir, dn, "%s", d); return 0; }
  }
  return -1;
}

/* The titles the console's app database lists, read afresh. ShadowMountPlus puts a tile on the home screen on its own, up to a minute after
   the download; the app's games list is read again only when the app changed something (or the games page asks), so it would not know the
   new tile - the card would say "Kachel wird angelegt" for good (found at the Slim, 09.12.2026). n < 0: not readable. */
#define EM_IDS_MAX 1024
typedef struct {
  char (*ids)[12];
  int    n;
} em_ids_t;

static void
ids_read(em_ids_t *s) {
  s->ids = calloc(EM_IDS_MAX, sizeof *s->ids);
  s->n = s->ids ? ps5tm_library_installed_ids(s->ids, EM_IDS_MAX) : -1;
  if(s->n > EM_IDS_MAX) s->n = EM_IDS_MAX;
}

static int
listed(const em_ids_t *s, const char *tid) {
  for(int i = 0; i < s->n; i++)
    if(!strcmp(s->ids[i], tid)) return 1;
  return 0;
}

/* 1 when the games list knows the title and can start it */
static int
cached_on_system(const char *tid) {
  char name[128], link[96];
  return ps5tm_library_launch_info(tid, name, sizeof name, link, sizeof link) == 0;
}

/* 1 when the console has the title (its tile is on the home screen). For an action: the games list is read again when it says otherwise,
   so the start and the deletion that follow find the title. */
static int
on_system(const char *tid) {
  em_ids_t s;
  ids_read(&s);
  int in = s.n < 0 ? -1 : listed(&s, tid);
  free(s.ids);
  int cached = cached_on_system(tid);
  if(in < 0) return cached;
  if(in != cached) {
    ps5tm_smp_forget();                                       /* the games list takes ShadowMountPlus' part from there */
    ps5tm_library_forget();
    (void)cached_on_system(tid);
  }
  return in;
}

/* 1 while the title runs */
static int
runs(const char *tid) {
  if(ps5tm_procmgr_appinfo_ready()) {
    char t[16] = { 0 };
    if(ps5tm_procmgr_game_title(0, t, sizeof t) == 0 && t[0]) return !strcmp(t, tid);
  }
  ps5tm_gamestate_t gs;
  ps5tm_gamestate_get(&gs);
  return !strcmp(gs.title_id, tid);
}

/* Where a new emulator goes on a drive: <drive>/homebrew, which ShadowMountPlus searches unless the person gave it folders of their own; then
   the one of those on this drive. 0, else -1 with why. Without an answer from ShadowMountPlus the default is taken. */
static int
scan_folder(const em_place_t *p, char *out, size_t n, char *why, size_t wn) {
  char want[300];
  snprintf(want, sizeof want, "%s/homebrew", p->base);
  snprintf(out, n, "%s", want);
  char err[200] = "";
  cJSON *s = ps5tm_smp_call("/settings", NULL, 4000, err, sizeof err);
  const cJSON *list = cJSON_GetObjectItemCaseSensitive(s, "scan_paths");
  int rc = 0;
  if(cJSON_IsArray(list) && cJSON_GetArraySize(list) > 0) {
    char other[300] = "";
    int listed = 0;
    size_t bl = strlen(p->base);
    const cJSON *it;
    cJSON_ArrayForEach(it, list) {
      if(!cJSON_IsString(it)) continue;
      const char *path = it->valuestring;
      size_t l = strlen(path);
      while(l > 1 && path[l - 1] == '/') l--;
      if(l == strlen(want) && !strncmp(path, want, l)) listed = 1;
      else if(!other[0] && l >= bl && l < sizeof other && !strncmp(path, p->base, bl) && (l == bl || path[bl] == '/') && !strstr(path, "/.."))
        snprintf(other, sizeof other, "%.*s", (int)l, path);
    }
    if(!listed && other[0]) snprintf(out, n, "%s", other);
    else if(!listed) {
      snprintf(why, wn, "ShadowMountPlus durchsucht auf „%s“ keinen Ordner. Bitte in seinen Einstellungen einen Suchordner ergänzen oder einen anderen Speicherort wählen.", p->name);
      rc = -1;
    }
  }
  cJSON_Delete(s);
  return rc;
}

/* ---------------------------------------------------------------- GET /api/v1/emu */

static int
by_name(const void *a, const void *b) {
  return strcasecmp(((const emucat_entry_t *)a)->name, ((const emucat_entry_t *)b)->name);
}

static void sweep(const em_place_t *p, int np);

cJSON *
ps5tm_emustore_json(int refresh) {
  load_cached();
  pthread_mutex_lock(&g_lock);
  int loaded = g_loaded;
  uint64_t now = ps5tm_now_ms();
  int stale = !g_fetched_ms || now < g_fetched_ms || now - g_fetched_ms > EM_AGE_MS;
  int fetching = g_fetching;
  pthread_mutex_unlock(&g_lock);
  /* The first catalog is read on a thread too (review 16.12.2026): without internet the answer took up to a minute, and the full-screen app, which asks on the
     thread that also reads the temperatures, stood still that long. The answer says "fetching", and both pages ask again. */
  int started = 0;
  if(refresh >= 2) fetch_catalog();
  else if(refresh == 1 && (stale || !loaded) && !fetching) {
    started = spawn(fetch_thread, NULL) == 0;
    if(!started) PS5TM_WARN("emu_thread", "Emulatoren: Faden für den Katalog fehlt.");
  }

  em_place_t p[16];
  int np = list_places(p, 16);

  /* when the page is first opened, and again when a drive comes or goes: finish what a cut-off update left, before the folders are read */
  static uint64_t swept;
  uint64_t drives = 0;
  for(int i = 0; i < np; i++)
    for(const char *c = p[i].base; *c; c++) drives = drives * 131 + (unsigned char)*c;
  int again = drives && __atomic_exchange_n(&swept, drives, __ATOMIC_ACQ_REL) != drives;
  /* files that could not be taken over yet are tried again, at most once a minute */
  static uint64_t tried;
  pthread_mutex_lock(&g_lock);
  for(int i = 0; i < EM_LEFT_MAX; i++)
    if(g_left[i].tid[0] && ps5tm_mono_ms() - tried >= 60000) again = 1;
  if(again) tried = ps5tm_mono_ms();
  pthread_mutex_unlock(&g_lock);
  if(again) sweep(p, np);

  emucat_entry_t *list = calloc(EMUCAT_MAX_ENTRIES, sizeof *list);
  if(!list) return NULL;
  cJSON *o = cJSON_CreateObject();
  pthread_mutex_lock(&g_lock);
  int n = g_n;
  if(n > 0) memcpy(list, g_entries, (size_t)n * sizeof *list);
  cJSON_AddBoolToObject(o, "loaded", g_loaded);
  cJSON_AddBoolToObject(o, "fetching", g_fetching || started);      /* the thread may not have said so itself yet */
  cJSON_AddBoolToObject(o, "offline", g_offline);
  cJSON_AddStringToObject(o, "catalog_date", g_date);
  cJSON_AddStringToObject(o, "error", g_err);
  char place[48];
  snprintf(place, sizeof place, "%s", g_place);
  int jstate = g_job.state, jrun = g_job.running;
  char jid[52], jerr[220];
  snprintf(jid, sizeof jid, "%s", g_job.id);
  snprintf(jerr, sizeof jerr, "%s", g_job.error);
  double jprog = g_job.total ? (double)g_job.done / (double)g_job.total : 0.0;
  if(jprog > 1.0) jprog = 1.0;
  pthread_mutex_unlock(&g_lock);
  qsort(list, (size_t)n, sizeof *list, by_name);

  int pi = 0;
  for(int i = 0; i < np; i++)
    if(!strcmp(p[i].id, place)) pi = i;
  cJSON_AddStringToObject(o, "place", np ? p[pi].id : "internal");
  cJSON_AddStringToObject(o, "place_name", np ? p[pi].name : "");
  cJSON_AddNumberToObject(o, "free_bytes", np ? (double)p[pi].free_bytes : 0);
  cJSON *places = cJSON_AddArrayToObject(o, "places");
  for(int i = 0; i < np; i++) {
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "id", p[i].id);
    cJSON_AddStringToObject(j, "name", p[i].name);
    cJSON_AddNumberToObject(j, "free", (double)p[i].free_bytes);
    cJSON_AddNumberToObject(j, "free_bytes", (double)p[i].free_bytes);
    cJSON_AddItemToArray(places, j);
  }

  cJSON *inst = installed_load();
  /* a deletion in progress (gamedelete.c does it): its title, and what it waits for */
  cJSON *del = ps5tm_gamedelete_status();
  const cJSON *dact = cJSON_GetObjectItemCaseSensitive(del, "active");
  const cJSON *did = cJSON_GetObjectItemCaseSensitive(del, "id");
  const cJSON *dph = cJSON_GetObjectItemCaseSensitive(del, "phase");
  const char *deleting = cJSON_IsTrue(dact) && cJSON_IsString(did) ? did->valuestring : "";
  cJSON *apps = cJSON_AddArrayToObject(o, "apps");
  em_ids_t ids;
  ids_read(&ids);                                             /* once for all entries */
  for(int i = 0; i < n; i++) {
    const emucat_entry_t *e = &list[i];
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "id", e->id);
    cJSON_AddStringToObject(a, "title_id", e->title_id);
    cJSON_AddStringToObject(a, "name", e->name);
    cJSON_AddStringToObject(a, "description", e->desc);
    cJSON_AddStringToObject(a, "author", e->author);
    cJSON_AddStringToObject(a, "version", e->version);
    cJSON_AddNumberToObject(a, "size", (double)e->size);
    cJSON_AddStringToObject(a, "sandbox", e->sandbox);

    char cv[24] = "", dir[300] = "";
    int found = folder_of(p, np, inst, e->title_id, dir, sizeof dir, cv, sizeof cv) == 0;
    int tile = ids.n < 0 ? cached_on_system(e->title_id) : listed(&ids, e->title_id);
    const cJSON *rec = cJSON_GetObjectItemCaseSensitive(inst, e->title_id);
    const cJSON *rid = cJSON_GetObjectItemCaseSensitive(rec, "id");
    /* a title two catalog entries share belongs to the one that was loaded */
    int mine = (found || tile) && (!cJSON_IsString(rid) || !strcmp(rid->valuestring, e->id));
    const char *state = "none";
    const char *iv = "";
    const char *error = "";
    if(jrun && !strcmp(jid, e->id)) {
      state = jstate == EJ_UNPACKING ? "unpacking" : "downloading";
    } else if(!strcmp(deleting, e->title_id) && (!cJSON_IsString(rid) || !strcmp(rid->valuestring, e->id))) {
      /* until the job has ended: the tile and param.json go first, the data (it can take a while) after them */
      state = "deleting";
      if(cJSON_IsString(dph)) error = dph->valuestring;        /* shown as the step it is in */
    } else if(mine) {
      const cJSON *rv = cJSON_GetObjectItemCaseSensitive(rec, "version");
      const cJSON *rcv = cJSON_GetObjectItemCaseSensitive(rec, "content_version");
      int same = cJSON_IsString(rcv) && !strcmp(rcv->valuestring, cv);
      iv = same && cJSON_IsString(rv) && rv->valuestring[0] ? rv->valuestring : cv;
      if(jstate == EJ_FAILED && !strcmp(jid, e->id)) error = jerr;      /* an update that failed: the card keeps its state and says why */
      if(runs(e->title_id)) state = "running";
      else if(!tile) state = "pending";                        /* the folder is there, the tile not yet */
      else if(cv[0] && emucat_version_newer(e->content_version, cv)) state = "update";
      else state = "ready";
    } else if(jstate == EJ_FAILED && !strcmp(jid, e->id)) {
      state = "error";
      error = jerr;
    }
    cJSON_AddStringToObject(a, "state", state);
    cJSON_AddStringToObject(a, "installed_version", iv);
    cJSON_AddNumberToObject(a, "progress", jrun && !strcmp(jid, e->id) ? jprog : 0);
    int at = mine && found ? place_of(p, np, dir) : -1;
    cJSON_AddStringToObject(a, "drive", at >= 0 ? p[at].name : "");
    cJSON_AddStringToObject(a, "path", mine && found ? dir : "");
    cJSON_AddStringToObject(a, "error", error);
    cJSON_AddBoolToObject(a, "tile", mine && tile);
    /* the old version's folder while it still holds files of the person (on a drive that is there) */
    char left[260] = "";
    pthread_mutex_lock(&g_lock);
    for(int k = 0; k < EM_LEFT_MAX && !left[0]; k++) {
      if(strcmp(g_left[k].tid, e->title_id)) continue;
      for(int q = 0; q < np; q++) {
        const size_t bl = strlen(p[q].base);
        if(!strncmp(g_left[k].em, p[q].base, bl) && g_left[k].em[bl] == '/') {
          snprintf(left, sizeof left, "%s/.previous/%s", g_left[k].em, e->title_id);
          break;
        }
      }
    }
    pthread_mutex_unlock(&g_lock);
    cJSON_AddStringToObject(a, "left", mine ? left : "");
    cJSON_AddItemToArray(apps, a);
  }
  free(ids.ids);
  cJSON_Delete(inst);
  cJSON_Delete(del);
  free(list);
  return o;
}

/* ---------------------------------------------------------------- download and unpacking */

typedef struct {
  emucat_entry_t e;
  em_place_t     place;
  char           target[320];           /* the emulator's folder: <drive>/homebrew/<title id>, or where it already lies */
  int            gate;
} load_args_t;

static void
job_set(int state, uint64_t done, uint64_t total) {
  pthread_mutex_lock(&g_lock);
  g_job.state = state;
  g_job.done = done;
  g_job.total = total;
  pthread_mutex_unlock(&g_lock);
}

static void job_fail(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static void
job_fail(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  pthread_mutex_lock(&g_lock);
  g_job.state = EJ_FAILED;
  vsnprintf(g_job.error, sizeof g_job.error, fmt, ap);
  pthread_mutex_unlock(&g_lock);
  va_end(ap);
}

typedef struct {
  int            fd;
  uint64_t       have;                  /* bytes already in the file */
  uint64_t       want;                  /* the whole size */
  ps5tm_sha256_t sha;
  int            bad, full;
  int            err;                   /* why writing failed */
} dl_t;

static int
dl_head(void *ctx, const upd_res_t *res) {
  dl_t *d = ctx;
  if(res->status == 206 && res->range_start == (int64_t)d->have) return 0;
  if(res->status == 200) {                                   /* the whole file again */
    if(d->have && (ftruncate(d->fd, 0) != 0 || lseek(d->fd, 0, SEEK_SET) != 0)) { d->full = 1; d->err = errno; return 1; }
    d->have = 0;
    ps5tm_sha256_init(&d->sha);
    return 0;
  }
  /* a passing error of the server (429, 503, ...) says nothing about the part on the drive: it stays and the next try goes on (upd_http ends
     with "http_status"). Only an answer that does not fit the part discards it. */
  if(res->status >= 400 && res->status != 416) return 0;
  d->bad = 1;
  return 1;
}

static int
dl_body(void *ctx, const void *data, size_t n) {
  dl_t *d = ctx;
  if(d->have + n > d->want) { d->bad = 1; return 1; }
  const unsigned char *p = data;
  size_t left = n;
  while(left) {
    ssize_t w = write(d->fd, p, left);
    if(w < 0 && errno == EINTR) continue;
    if(w <= 0) { d->full = 1; d->err = w < 0 ? errno : ENOSPC; return 1; }
    p += w;
    left -= (size_t)w;
  }
  ps5tm_sha256_update(&d->sha, data, n);
  d->have += n;
  job_set(EJ_LOADING, d->have, d->want);
  return 0;
}

static uint64_t
free_at(const char *dir) {
  struct statvfs v;
  if(statvfs(dir, &v) != 0) return 0;
  return (uint64_t)v.f_bavail * (uint64_t)v.f_frsize;
}

/* The downloaded archive and the note that says what it is */
static void
drop_archive(const char *zip) {
  char side[320];
  snprintf(side, sizeof side, "%s.id", zip);
  unlink(zip);
  unlink(side);
}

/* 1 the file has this size and SHA-256; 0 it does not, cannot be read, or the person cancelled */
static int
file_matches(const char *path, const char *sha256, uint64_t size) {
  int fd = open(path, O_RDONLY | O_NOFOLLOW);
  if(fd < 0) return 0;
  unsigned char *buf = malloc(1 << 16);
  ps5tm_sha256_t sha;
  ps5tm_sha256_init(&sha);
  uint64_t got = 0;
  ssize_t r;
  while(buf && !g_abort && (r = read(fd, buf, 1 << 16)) > 0) {
    ps5tm_sha256_update(&sha, buf, (size_t)r);
    got += (uint64_t)r;
    job_set(EJ_LOADING, got < size ? got : size, size);
  }
  free(buf);
  close(fd);
  if(g_abort || got != size) return 0;
  uint8_t dg[32];
  char hex[65];
  ps5tm_sha256_final(&sha, dg);
  ps5tm_sha256_hex(dg, hex);
  return !strcmp(hex, sha256);
}

/* The archive into zip (resumed where an earlier try stopped). 0, 1 cancelled, -1 failed (job_fail done). */
static int
download(const emucat_detail_t *d, const char *zip) {
  char part[320], side[320];
  snprintf(part, sizeof part, "%s.part", zip);
  snprintf(side, sizeof side, "%s.id", zip);
  struct stat st;
  /* which archive the pieces on the drive belong to: the part is resumed only for the same one */
  char mine[96];
  snprintf(mine, sizeof mine, "%s %llu", d->sha256, (unsigned long long)d->size);
  size_t sl = 0;
  char *note = read_file(side, 256, &sl);
  int same = note && !strcmp(note, mine);
  free(note);
  if(!same) {
    unlink(zip);
    unlink(part);
    if(write_atomic(side, mine, strlen(mine)) != 0) { job_fail("Auf dem Laufwerk lässt sich nichts schreiben (%s).", strerror(errno)); return -1; }
  }
  if(stat(zip, &st) == 0 && (uint64_t)st.st_size == d->size) {      /* an earlier try fetched it whole: proven again, the drive was away since */
    if(file_matches(zip, d->sha256, d->size)) return 0;
    if(g_abort) {
      if(!g_shutdown) drop_archive(zip);
      return 1;
    }
    unlink(zip);
  }

  dl_t dl;
  memset(&dl, 0, sizeof dl);
  dl.want = d->size;
  ps5tm_sha256_init(&dl.sha);
  dl.fd = open(part, O_RDWR | O_CREAT | O_NOFOLLOW, 0666);
  if(dl.fd < 0) { job_fail("Auf dem Laufwerk lässt sich nichts schreiben (%s).", strerror(errno)); return -1; }
  if(fstat(dl.fd, &st) == 0 && st.st_size > 0 && (uint64_t)st.st_size < d->size) {
    unsigned char *buf = malloc(1 << 16);
    ssize_t r;
    while(buf && !g_abort && (r = read(dl.fd, buf, 1 << 16)) > 0) {
      ps5tm_sha256_update(&dl.sha, buf, (size_t)r);
      dl.have += (uint64_t)r;
    }
    free(buf);
  }
  if(g_abort) {                                                 /* while the old part was read: it stays whole when only the app ends */
    close(dl.fd);
    if(!g_shutdown) { unlink(part); unlink(side); }
    return 1;
  }
  if((off_t)dl.have != lseek(dl.fd, 0, SEEK_END)) {            /* the old part could not be read: from the start */
    if(ftruncate(dl.fd, 0) != 0 || lseek(dl.fd, 0, SEEK_SET) != 0) { close(dl.fd); job_fail("Der Rest des letzten Versuchs ließ sich nicht verwerfen."); return -1; }
    dl.have = 0;
    ps5tm_sha256_init(&dl.sha);
  }
  job_set(EJ_LOADING, dl.have, d->size);

  upd_req_t r;
  memset(&r, 0, sizeof r);
  r.url = d->url;
  r.trust = UPD_TRUST_WEB;
  r.max_redirects = 5;
  r.hop_ok = art_hop;
  r.connect_ms = 15000;
  r.idle_ms = 60000;
  r.total_ms = 0;                                              /* a large file takes as long as it takes */
  r.range_from = dl.have ? (int64_t)dl.have : -1;
  r.range_to = -1;
  r.on_head = dl_head;
  r.on_body = dl_body;
  r.ctx = &dl;
  r.abort = &g_abort;
  upd_res_t res;
  int rc = upd_http(&r, &res);
  if(!dl.full && fsync(dl.fd) != 0) { dl.full = 1; dl.err = errno; }
  close(dl.fd);

  if(g_abort) {
    if(!g_shutdown) { unlink(part); unlink(side); }       /* the app ends: the part stays, the next try goes on */
    return 1;
  }
  if(dl.full && (dl.err == ENOSPC || dl.err == EDQUOT)) { unlink(part); job_fail("Auf dem Laufwerk ist nicht genug Platz."); return -1; }
  if(dl.full) {                                              /* pulled out, or an error of the drive: what is there stays, the next try reads it back and goes on (review 30.12.2026) */
    job_fail("Auf dem Laufwerk lässt sich nichts schreiben (%s).", strerror(dl.err));
    return -1;
  }
  if(dl.bad) { unlink(part); job_fail("Der Server hat eine unpassende Antwort geschickt (%d).", res.status); return -1; }
  if(rc != 0 || dl.have != d->size) {
    char code[48];
    upd_http_why(&res, code, sizeof code);
    if(upd_http_clock(&res)) job_fail(UPD_CLOCK_TEXT);
    else if(res.status == 404 || res.status == 410) job_fail("Diese Datei gibt es beim Anbieter nicht mehr (HTTP %d). Bitte die Liste neu laden.", res.status);
    else if(res.status == 403 || res.status == 429) job_fail("Der Anbieter begrenzt gerade die Downloads (HTTP %d). Bitte später noch einmal.", res.status);
    else job_fail("Der Download brach ab (%s). Ein neuer Versuch macht weiter, wo er stand.", code);
    return -1;
  }
  uint8_t dg[32];
  char hex[65];
  ps5tm_sha256_final(&dl.sha, dg);
  ps5tm_sha256_hex(dg, hex);
  if(strcmp(hex, d->sha256)) { unlink(part); unlink(side); job_fail("Die Prüfsumme der Datei passt nicht zum Katalog. Die Datei wurde verworfen."); return -1; }
  if(rename(part, zip) != 0) { job_fail("Die Datei ließ sich nicht ablegen (%s).", strerror(errno)); return -1; }
  return 0;
}

typedef struct { uint64_t total; } unz_t;

static int
unz_tick(void *ctx, uint64_t done) {
  const unz_t *u = ctx;
  job_set(EJ_UNPACKING, done, u->total);
  return g_abort != 0;
}

/* Moves the files of the old folder that the new one does not have into the new one (the person's games, saves and settings inside the app's
   folder); what both have stays with the old one, which goes to .previous. Returns how many could not be moved. */
static int
keep_own_files(const char *from, const char *to, int depth) {
  if(depth > 24) return 1;
  DIR *d = opendir(from);
  if(!d) return errno == ENOENT ? 0 : 1;
  /* the names first: entries are taken out of the folder, and a folder must not be changed while it is read */
  char **names = NULL;
  size_t n = 0, cap = 0;
  int left = 0;
  const size_t fl = strlen(from);
  const int in_sce_sys = fl >= 8 && !strcmp(from + fl - 8, "/sce_sys");
  struct dirent *e;
  while((e = readdir(d))) {
    if(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    if(in_sce_sys && !strcmp(e->d_name, "param.json.old")) continue;           /* the app's own mark, see param_aside() */
    if(n == cap) {
      size_t c = cap ? cap * 2 : 64;
      char **g = realloc(names, c * sizeof *g);
      if(!g) { left++; break; }
      names = g;
      cap = c;
    }
    if(!(names[n] = strdup(e->d_name))) { left++; break; }
    n++;
  }
  closedir(d);
  for(size_t i = 0; i < n; i++) {
    char *a = NULL, *b = NULL;
    if(asprintf(&a, "%s/%s", from, names[i]) < 0) a = NULL;
    if(asprintf(&b, "%s/%s", to, names[i]) < 0) b = NULL;
    struct stat sa, sb;
    if(!a || !b || lstat(a, &sa) != 0) left++;
    else if(lstat(b, &sb) != 0) {
      if(errno != ENOENT || rename(a, b) != 0) {
        PS5TM_WARN("emu_keep", "Emulatoren: %s ließ sich nicht übernehmen (%s).", names[i], strerror(errno));
        left++;
      }
    } else if(S_ISDIR(sa.st_mode) && S_ISDIR(sb.st_mode)) {
      left += keep_own_files(a, b, depth + 1);
    }
    free(a);
    free(b);
    free(names[i]);
  }
  free(names);
  return left;
}

/* the old version must not look like a game: a scanner would find the title twice. back puts the file where it was. */
static void
param_aside(const char *dir, int back) {
  char a[340], b[340];
  snprintf(a, sizeof a, "%s/sce_sys/param.json", dir);
  snprintf(b, sizeof b, "%s/sce_sys/param.json.old", dir);
  struct stat st;
  if(!back) (void)rename(a, b);
  else if(lstat(a, &st) != 0) (void)rename(b, a);
}

/* An update changes the folders first and moves the person's files over from the old version afterwards. A note beside .previous says where the
   emulator belongs while that is still to do, so that a cut in between (power, the app replaced, an error) is made up for later, and a folder that
   may hold their files is not deleted before. 0 nothing left to do, -1 not yet. */
static int
swap_end(const char *em, const char *tid) {
  char mark[320], prev[300];
  snprintf(mark, sizeof mark, "%s/.previous/%s.merge", em, tid);
  snprintf(prev, sizeof prev, "%s/.previous/%s", em, tid);
  struct stat st;
  if(lstat(mark, &st) != 0) return errno == ENOENT ? 0 : -1;
  size_t n = 0;
  char *target = read_file(mark, 320, &n);
  if(!target) return -1;
  int rc = 0;
  if(!target[0]) {
    /* an empty note: nothing it could say */
  } else if(lstat(prev, &st) != 0) {
    if(errno != ENOENT) rc = -1;                                 /* no old version: the exchange had not begun */
  } else if(lstat(target, &st) != 0) {                           /* cut off between the two renames: the old version goes back */
    if(errno != ENOENT || rename(prev, target) != 0) rc = -1;
    else param_aside(target, 1);
  } else {
    param_aside(prev, 0);
    if(keep_own_files(prev, target, 0) != 0) rc = -1;
  }
  free(target);
  if(rc == 0) (void)unlink(mark);
  return rc;
}

static void
left_note(const char *em, const char *tid, int open) {
  pthread_mutex_lock(&g_lock);
  int spare = -1, at = -1;
  for(int i = 0; i < EM_LEFT_MAX; i++) {
    if(!g_left[i].tid[0]) { if(spare < 0) spare = i; }
    else if(!strcmp(g_left[i].tid, tid) && !strcmp(g_left[i].em, em)) at = i;
  }
  if(open && at < 0) at = spare;
  if(at >= 0) {
    snprintf(g_left[at].tid, sizeof g_left[at].tid, "%s", open ? tid : "");
    snprintf(g_left[at].em, sizeof g_left[at].em, "%s", em);
  }
  pthread_mutex_unlock(&g_lock);
}

static int
finish_swap(const char *em, const char *tid) {
  const int rc = swap_end(em, tid);
  left_note(em, tid, rc != 0);
  return rc;
}

static int
removing_begin(const char *tid) {
  pthread_mutex_lock(&g_lock);
  const int ok = !g_removing[0];
  if(ok) snprintf(g_removing, sizeof g_removing, "%s", tid);
  pthread_mutex_unlock(&g_lock);
  return ok;
}

static void
removing_end(void) {
  pthread_mutex_lock(&g_lock);
  g_removing[0] = 0;
  pthread_mutex_unlock(&g_lock);
}

/* What an earlier try left behind on the drives there are now: a cut-off exchange is finished, half unpacked folders go (partial downloads stay to
   be resumed). Not while something is loading or being deleted. At the start of the app no drive is known yet, so this runs when the page is read
   and when a download is asked for. */
static void
sweep(const em_place_t *p, int np) {
  pthread_mutex_lock(&g_sweep_lock);
  pthread_mutex_lock(&g_lock);
  const int busy = g_job.running || g_removing[0];
  pthread_mutex_unlock(&g_lock);
  for(int i = 0; !busy && !ps5tm_gamedelete_busy() && i < np; i++) {
    if(!p[i].internal && (ps5tm_usbeject_active() || ps5tm_usbeject_settling(p[i].base))) continue;
    int gate = ps5tm_drive_enter(p[i].base);
    if(gate == 0) continue;
    char em[220], dir[260];
    em_dir(em, sizeof em, p[i].base);
    snprintf(dir, sizeof dir, "%s/.previous", em);
    DIR *d = opendir(dir);
    if(d) {
      struct dirent *e;
      while((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        char tid[12];
        if(l <= 6 || l - 6 >= sizeof tid || strcmp(e->d_name + l - 6, ".merge")) continue;
        memcpy(tid, e->d_name, l - 6);
        tid[l - 6] = 0;
        if(finish_swap(em, tid) != 0) PS5TM_WARN("emu_keep", "Emulatoren: eigene Dateien von %s liegen noch in %s.", tid, dir);
      }
      closedir(d);
    }
    snprintf(dir, sizeof dir, "%s/.staging", em);
    d = opendir(dir);
    if(d) {
      struct dirent *e;
      while((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if(l <= 4 || strcmp(e->d_name + l - 4, ".new")) continue;
        char *sub = NULL;
        if(asprintf(&sub, "%s/%s", dir, e->d_name) >= 0) { rm_tree(sub, 0, 0); free(sub); }
      }
      closedir(d);
    }
    ps5tm_drive_leave(gate);
  }
  pthread_mutex_unlock(&g_sweep_lock);
}

static int
smp_game_call(const char *route, const char *tid, char *err, size_t n) {
  cJSON *body = cJSON_CreateObject();
  cJSON_AddStringToObject(body, "title_id", tid);
  cJSON *r = ps5tm_smp_call(route, body, 30000, err, n);
  cJSON_Delete(body);
  if(!r) return -1;
  cJSON_Delete(r);
  return 0;
}

/* ShadowMountPlus lets go of the old folder before it is exchanged. 1 it was mounted and is not now, 0 nothing to do, -1 it would not. */
static int
release_mount(const char *tid, char *err, size_t n) {
  ps5tm_smp_game_t g;
  ps5tm_smp_forget();
  if(ps5tm_smp_find(tid, &g) != 0 || !g.mounted) return 0;
  if(smp_game_call("/games/unmount", tid, err, n) != 0) return -1;
  for(int i = 0; i < 60; i++) {
    ps5tm_smp_forget();
    if(ps5tm_smp_find(tid, &g) != 0 || !g.mounted) return 1;
    usleep(250 * 1000);
  }
  snprintf(err, n, "bleibt eingehängt");
  return -1;
}

static void
load_run(load_args_t *a) {
  uint64_t t0 = ps5tm_mono_ms(), bytes = 0;
  const emucat_entry_t *e = &a->e;
  char root[200], em[220], stage[260], zip[300], udir[300], parent[320], prevdir[280], prev[300];
  const char *target = a->target;
  snprintf(root, sizeof root, "%s/PS5-Cooling-Center", a->place.base);
  em_dir(em, sizeof em, a->place.base);
  snprintf(stage, sizeof stage, "%s/.staging", em);
  snprintf(zip, sizeof zip, "%s/%s.zip", stage, e->title_id);
  snprintf(udir, sizeof udir, "%s/%s.new", stage, e->title_id);
  snprintf(parent, sizeof parent, "%s", target);
  char *sl = strrchr(parent, '/');
  if(sl) *sl = 0;
  snprintf(prevdir, sizeof prevdir, "%s/.previous", em);
  snprintf(prev, sizeof prev, "%s/%s", prevdir, e->title_id);

  const char *result = "failed";
  int updated = 0, kept = 0;
  emucat_detail_t d;
  emuzip_t *z = NULL;
  char err[200] = "";
  ps5tm_powerguard_hold();                             /* the console does not go to rest in the middle of a large download */
  if(fetch_detail(e, &d, err, sizeof err) != 0) { job_fail("%s", err); goto out; }
  bytes = d.size;
  mkdir(root, 0777);
  mkdir(em, 0777);
  if(mkdir(stage, 0777) != 0 && errno != EEXIST) { job_fail("Auf dem Laufwerk lässt sich nichts anlegen (%s).", strerror(errno)); goto out; }
  struct stat st;
  /* what an earlier try fetched is not needed again (and if it belongs to another archive, download() deletes it, which frees the same) */
  char part[320];
  snprintf(part, sizeof part, "%s.part", zip);
  uint64_t have = stat(zip, &st) == 0 ? (uint64_t)st.st_size : 0;
  if(stat(part, &st) == 0) have += (uint64_t)st.st_size;
  if(free_at(stage) + have < d.size + EM_SPACE_EXTRA) { job_fail("Auf dem Laufwerk ist nicht genug Platz."); goto out; }

  int rc = download(&d, zip);
  if(rc == 1) { result = "cancelled"; goto out; }
  if(rc != 0) goto out;

  job_set(EJ_UNPACKING, 0, 1);
  unz_t u = { 0 };
  char cv[16] = "";
  uint32_t files = 0;
  if(emuzip_open(zip, &z, err, sizeof err) != 0 || emuzip_find_app(z, e->title_id, cv, sizeof cv, &u.total, &files, err, sizeof err) != 0) {
    drop_archive(zip);
    job_fail("%s", err);
    goto out;
  }
  if(free_at(stage) < u.total + EM_SPACE_EXTRA) { job_fail("Auf dem Laufwerk ist nicht genug Platz zum Entpacken."); goto out; }
  if(rm_tree(udir, 0, 0) != 0 || mkdir(udir, 0777) != 0) { job_fail("Der Ordner zum Entpacken ließ sich nicht anlegen (%s).", strerror(errno)); goto out; }
  chmod(udir, 0777);
  rc = emuzip_extract(z, udir, unz_tick, &u, err, sizeof err);
  if(rc == 1) { result = "cancelled"; rm_tree(udir, 0, 0); if(!g_shutdown) drop_archive(zip); goto out; }
  if(rc != 0) { rm_tree(udir, 0, 0); job_fail("%s", err); goto out; }

  if(mkdir(parent, 0777) != 0 && errno != EEXIST) { rm_tree(udir, 0, 0); job_fail("Der Ordner %.120s ließ sich nicht anlegen (%s).", parent, strerror(errno)); goto out; }
  if(finish_swap(em, e->title_id) != 0) {             /* an earlier exchange is still open: the old version may hold the person's files */
    int er = errno;
    rm_tree(udir, 0, 0);
    job_fail("Die alte Fassung ließ sich nicht ersetzen (%s).", strerror(er));
    goto out;
  }
  if(holds_other(target, e->title_id)) {              /* put there while the download ran */
    rm_tree(udir, 0, 0);
    job_fail("Im Ordner %.120s liegt ein anderes Programm. Die App lässt es, wie es ist.", target);
    goto out;
  }
  if(lstat(target, &st) == 0) {
    if(runs(e->title_id)) { rm_tree(udir, 0, 0); job_fail("Der Emulator läuft gerade. Bitte erst beenden und dann noch einmal laden."); goto out; }
    int released = release_mount(e->title_id, err, sizeof err);
    if(released < 0) { rm_tree(udir, 0, 0); job_fail("ShadowMountPlus gibt den alten Ordner nicht frei (%.120s).", err); goto out; }
    char mark[320];
    snprintf(mark, sizeof mark, "%s/%s.merge", prevdir, e->title_id);
    mkdir(prevdir, 0777);
    /* the folders change places first, the person's files move over afterwards: whatever fails, nothing of theirs is in a folder that is deleted */
    const int moved = rm_tree(prev, 0, 0) == 0 && write_atomic(mark, target, strlen(target)) == 0 && rename(target, prev) == 0 && rename(udir, target) == 0;
    const int er = errno;
    if(!moved) {
      if(lstat(target, &st) != 0 && lstat(prev, &st) == 0) (void)rename(prev, target);
      if(lstat(target, &st) == 0) (void)unlink(mark);          /* the old version is where it was */
      rm_tree(udir, 0, 0);
    } else if(finish_swap(em, e->title_id) != 0) {
      kept = 1;
      PS5TM_WARN("emu_keep", "Emulatoren: eigene Dateien von %s liegen noch in %s; sie werden später übernommen.", e->name, prev);
    }
    sync();
    if(released) (void)smp_game_call("/games/mount", e->title_id, err, sizeof err);
    ps5tm_smp_forget();
    if(!moved) { job_fail("Die alte Fassung ließ sich nicht ersetzen (%s).", strerror(er)); goto out; }
    updated = 1;
  } else if(rename(udir, target) != 0) {
    int er = errno;
    rm_tree(udir, 0, 0);
    job_fail("Der neue Ordner ließ sich nicht ablegen (%s).", strerror(er));
    goto out;
  }
  drop_archive(zip);
  installed_set(e->title_id, e->id, e->version, d.content_version[0] ? d.content_version : cv, target);
  ps5tm_library_forget();
  result = "done";
out:
  emuzip_close(z);
  ps5tm_drive_leave(a->gate);
  char error[220];
  pthread_mutex_lock(&g_lock);
  if(strcmp(result, "failed")) { g_job.state = EJ_IDLE; g_job.error[0] = 0; }
  snprintf(error, sizeof error, "%s", g_job.error);
  g_job.running = 0;
  pthread_mutex_unlock(&g_lock);

  if(!strcmp(result, "done")) {
    PS5TM_INFO("emu_loaded", "Emulator geladen: %s %s nach %s.", e->name, e->version, target);
    if(updated && kept) ps5tm_notify("„%s“ ist aktualisiert. Eigene Dateien liegen noch in .previous.", e->name);
    else if(updated) ps5tm_notify("„%s“ ist aktualisiert.", e->name);
    else if(ps5tm_smp_available(NULL, 0)) ps5tm_notify("„%s“ ist geladen. Die Kachel erscheint gleich auf dem Startbildschirm.", e->name);
    else ps5tm_notify("„%s“ ist geladen. ShadowMountPlus legt die Kachel an, sobald es läuft.", e->name);
  } else if(!strcmp(result, "failed")) {
    PS5TM_WARN("emu_failed", "Emulator %s: %s", e->name, error);
    ps5tm_notify("„%s“ ließ sich nicht laden: %s", e->name, error);
  } else {
    PS5TM_INFO("emu_cancelled", "Emulator-Download abgebrochen: %s.", e->name);
  }
  ps5tm_hist_add("emu_load", e->name, e->version, result, !strcmp(result, "failed") ? error : NULL, bytes, ps5tm_mono_ms() - t0);
  ps5tm_powerguard_release();
  free(a);
}

static void *
load_thread(void *arg) {
  load_run(arg);
  return NULL;
}

static int say(char *msg, size_t n, int status, const char *fmt, ...) __attribute__((format(printf, 4, 5)));

static int
say(char *msg, size_t n, int status, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(msg, n, fmt, ap);
  va_end(ap);
  return status;
}

static int
action_load(const emucat_entry_t *e, char *msg, size_t n) {
  char why[300] = "";
  if(ps5tm_jobs_busy_except(PS5TM_JOB_EMU, 0, why, sizeof why)) return say(msg, n, 409, "%s. Bitte danach noch einmal.", why);
  if(runs(e->title_id)) return say(msg, n, 409, "„%s“ läuft gerade. Bitte erst beenden.", e->name);
  em_place_t p[16];
  int np = list_places(p, 16);
  if(!np) return say(msg, n, 409, "Es ist kein Speicherort verfügbar.");
  sweep(p, np);                                      /* a cut-off update is finished before the folder is looked for */
  cJSON *inst = installed_load();
  const cJSON *rec = cJSON_GetObjectItemCaseSensitive(inst, e->title_id);
  const cJSON *rid = cJSON_GetObjectItemCaseSensitive(rec, "id");
  char dir[320] = "", cv[24] = "";
  int found = folder_of(p, np, inst, e->title_id, dir, sizeof dir, cv, sizeof cv) == 0;
  int tile = on_system(e->title_id);
  int other = (found || tile) && cJSON_IsString(rid) && strcmp(rid->valuestring, e->id);
  cJSON_Delete(inst);
  if(other) return say(msg, n, 409, "Von dieser Titel-ID ist schon ein anderes Programm installiert. Bitte erst löschen.");
  if(!found && tile) return say(msg, n, 409, "„%s“ ist schon auf der Konsole, aber nicht als Ordner. Die App lässt es, wie es ist.", e->name);
  int at = -1;
  if(found) at = place_of(p, np, dir);                         /* an update goes where the emulator already lies */
  else {
    pthread_mutex_lock(&g_lock);
    for(int i = 0; i < np; i++)
      if(!strcmp(p[i].id, g_place)) at = i;
    pthread_mutex_unlock(&g_lock);
  }
  if(at < 0) return say(msg, n, 409, "Der gewählte Speicherort ist nicht angeschlossen.");
  if(!p[at].internal && (ps5tm_usbeject_active() || ps5tm_usbeject_settling(p[at].base)))
    return say(msg, n, 409, "Ein Laufwerk wird gerade ausgeworfen. Bitte gleich noch einmal.");
  char folder[300];
  if(!found) {
    if(scan_folder(&p[at], folder, sizeof folder, why, sizeof why) != 0) return say(msg, n, 409, "%s", why);
  }

  load_args_t *a = calloc(1, sizeof *a);
  if(!a) return say(msg, n, 503, "Zu wenig Arbeitsspeicher.");
  a->e = *e;
  a->place = p[at];
  if(found) snprintf(a->target, sizeof a->target, "%s", dir);
  else snprintf(a->target, sizeof a->target, "%s/%s", folder, e->title_id);
  a->gate = ps5tm_drive_enter(p[at].base);
  if(a->gate == 0) { free(a); return say(msg, n, 409, "Das Laufwerk wird gerade ausgeworfen."); }
  if(!found && holds_other(a->target, e->title_id)) {
    ps5tm_drive_leave(a->gate);
    const int st = say(msg, n, 409, "Im Ordner %.120s liegt ein anderes Programm. Die App lässt es, wie es ist.", a->target);
    free(a);
    return st;
  }
  pthread_mutex_lock(&g_sweep_lock);
  pthread_mutex_lock(&g_lock);
  if(g_job.running || g_removing[0]) {
    const int loading = g_job.running;
    pthread_mutex_unlock(&g_lock);
    pthread_mutex_unlock(&g_sweep_lock);
    ps5tm_drive_leave(a->gate);
    free(a);
    return loading ? say(msg, n, 409, "Es lädt schon ein Emulator.") : say(msg, n, 409, "Es wird gerade ein Emulator gelöscht. Bitte danach noch einmal.");
  }
  g_job.running = 1;
  g_job.state = EJ_LOADING;
  g_job.done = 0;
  g_job.total = e->size;
  g_job.error[0] = 0;
  snprintf(g_job.id, sizeof g_job.id, "%s", e->id);
  g_abort = 0;
  pthread_mutex_unlock(&g_lock);
  pthread_mutex_unlock(&g_sweep_lock);

  /* a job that claimed its place in the same instant: each sees the other now, and both stand down (as gamecopy.c does; review 30.12.2026) */
  if(ps5tm_jobs_busy_except(PS5TM_JOB_EMU, PS5TM_JOBS_NO_SMP, why, sizeof why)) {
    pthread_mutex_lock(&g_lock);
    g_job.running = 0;
    g_job.state = EJ_IDLE;
    pthread_mutex_unlock(&g_lock);
    ps5tm_drive_leave(a->gate);
    free(a);
    return say(msg, n, 409, "%s. Bitte danach noch einmal.", why);
  }

  if(spawn(load_thread, a) != 0) {
    pthread_mutex_lock(&g_lock);
    g_job.running = 0;
    g_job.state = EJ_IDLE;
    pthread_mutex_unlock(&g_lock);
    ps5tm_drive_leave(a->gate);
    free(a);
    return say(msg, n, 503, "Der Download ließ sich nicht starten.");
  }
  return say(msg, n, 200, "„%s“ wird geladen.", e->name);
}

/* What this area kept of a title goes with it: the old version, a partial download, the record (gamedelete.c calls this after every deleted
   game, so a deletion from the game list counts too). Nothing is touched for a title this area never loaded. */
void
ps5tm_emustore_forget(const char *title_id) {
  cJSON *inst = installed_load();
  int mine = cJSON_GetObjectItemCaseSensitive(inst, title_id) != NULL;
  cJSON_Delete(inst);
  if(!mine) return;
  const int own = removing_begin(title_id);          /* from gamedelete.c: the job is done already, a new download must still wait */
  em_place_t p[16];
  int np = list_places(p, 16);
  for(int i = 0; i < np; i++) {
    if(!p[i].internal && (ps5tm_usbeject_active() || ps5tm_usbeject_settling(p[i].base))) continue;
    int gate = ps5tm_drive_enter(p[i].base);
    if(gate == 0) continue;
    /* the note first: an old version that goes must not be taken back for a cut-off update */
    static const char *const k_left[] = { ".previous/%s.merge", ".previous/%s", ".staging/%s.new", ".staging/%s.zip", ".staging/%s.zip.part", ".staging/%s.zip.id" };
    char em[220], rest[300], path[560];
    em_dir(em, sizeof em, p[i].base);
    for(size_t k = 0; k < sizeof k_left / sizeof k_left[0]; k++) {
      snprintf(rest, sizeof rest, k_left[k], title_id);
      snprintf(path, sizeof path, "%s/%s", em, rest);
      (void)rm_tree(path, 0, 0);
    }
    left_note(em, title_id, 0);
    ps5tm_drive_leave(gate);
  }
  installed_set(title_id, NULL, NULL, NULL, NULL);
  if(own) removing_end();
}

/* With the tile on the home screen it goes the way of a game in the game list (gamedelete.c: ShadowMountPlus lets it go, then the folder is
   deleted, as a job); a folder without a tile yet is removed here. The page has asked the person before. */
static int
action_delete(const emucat_entry_t *e, char *msg, size_t n) {
  pthread_mutex_lock(&g_lock);
  int loading = g_job.running && !strcmp(g_job.id, e->id);
  pthread_mutex_unlock(&g_lock);
  if(loading) return say(msg, n, 409, "„%s“ wird gerade geladen. Bitte erst abbrechen.", e->name);
  if(runs(e->title_id)) return say(msg, n, 409, "„%s“ läuft gerade. Bitte erst beenden.", e->name);

  if(on_system(e->title_id)) {
    em_place_t pl[16];
    int npl = list_places(pl, 16);
    cJSON *rec = installed_load();
    char at_dir[320] = "", at_cv[24] = "";
    const int has_folder = folder_of(pl, npl, rec, e->title_id, at_dir, sizeof at_dir, at_cv, sizeof at_cv) == 0;
    cJSON_Delete(rec);
    int http = 0;
    /* both lists afresh: one read before ShadowMountPlus listed the new title calls it "installed", and then the console takes only the tile
       off - the folder stays and the tile is back a quarter of a minute later (found on a USB stick, 10.12.2026) */
    ps5tm_smp_forget();
    ps5tm_library_forget();
    cJSON *plan = ps5tm_gamedelete_plan("game", e->title_id, &http);
    if(!plan) return say(msg, n, 409, "„%s“ lässt sich gerade nicht löschen.", e->name);
    const cJSON *can = cJSON_GetObjectItemCaseSensitive(plan, "can_delete");
    const cJSON *why = cJSON_GetObjectItemCaseSensitive(plan, "why");
    const cJSON *tok = cJSON_GetObjectItemCaseSensitive(plan, "confirm");
    if(!cJSON_IsTrue(can) || !cJSON_IsString(tok)) {
      say(msg, n, 409, "%s", cJSON_IsString(why) ? why->valuestring : "Das lässt sich gerade nicht löschen.");
      cJSON_Delete(plan);
      return 409;
    }
    const cJSON *kind = cJSON_GetObjectItemCaseSensitive(plan, "kind");
    const cJSON *keeps = cJSON_GetObjectItemCaseSensitive(plan, "keeps");
    if(cJSON_IsString(kind) && !strcmp(kind->valuestring, "installed") && cJSON_IsString(keeps) && keeps->valuestring[0]) {
      cJSON_Delete(plan);
      return say(msg, n, 409, "„%s“ lässt sich gerade nicht ganz löschen: ShadowMountPlus kennt den Emulator noch nicht. Bitte gleich noch einmal.", e->name);
    }
    if(cJSON_IsString(kind) && !strcmp(kind->valuestring, "installed") && !has_folder) {   /* a package: not what this area loads or deletes */
      cJSON_Delete(plan);
      return say(msg, n, 409, "„%s“ ist schon auf der Konsole, aber nicht als Ordner. Die App lässt es, wie es ist.", e->name);
    }
    char err[420] = "";
    int st = ps5tm_gamedelete_start("game", e->title_id, tok->valuestring, err, sizeof err);
    cJSON_Delete(plan);
    if(st != 200) return say(msg, n, st, "%s", err);
    return say(msg, n, 200, "„%s“ wird gelöscht.", e->name);
  }

  em_place_t p[16];
  int np = list_places(p, 16);
  cJSON *inst = installed_load();
  char dir[320] = "", cv[24] = "";
  int found = folder_of(p, np, inst, e->title_id, dir, sizeof dir, cv, sizeof cv) == 0;
  cJSON_Delete(inst);
  if(!found) return say(msg, n, 404, "„%s“ ist nicht installiert.", e->name);
  int at = place_of(p, np, dir);
  if(at < 0 || (!p[at].internal && (ps5tm_usbeject_active() || ps5tm_usbeject_settling(p[at].base))))
    return say(msg, n, 409, "Ein Laufwerk wird gerade ausgeworfen. Bitte gleich noch einmal.");
  char why[300] = "";
  if(ps5tm_jobs_busy_except(PS5TM_JOB_EMU, 0, why, sizeof why)) return say(msg, n, 409, "%s. Bitte danach noch einmal.", why);
  int gate = ps5tm_drive_enter(p[at].base);
  if(gate == 0) return say(msg, n, 409, "Das Laufwerk wird gerade ausgeworfen.");
  if(!removing_begin(e->title_id)) {                  /* no download into the folder and no other work on it while it goes */
    ps5tm_drive_leave(gate);
    return say(msg, n, 409, "Es wird gerade ein Emulator gelöscht. Bitte danach noch einmal.");
  }
  if(ps5tm_jobs_busy_except(PS5TM_JOB_EMU, PS5TM_JOBS_NO_SMP, why, sizeof why)) {   /* a job that claimed its place in the same instant, as in action_load */
    removing_end();
    ps5tm_drive_leave(gate);
    return say(msg, n, 409, "%s. Bitte danach noch einmal.", why);
  }
  char mark[360];
  snprintf(mark, sizeof mark, "%s/sce_sys/param.json", dir);   /* first: ShadowMountPlus must not take the half deleted rest for a game */
  (void)unlink(mark);
  int rc = rm_tree(dir, 0, 0);
  int er = errno;
  ps5tm_drive_leave(gate);
  if(rc == 0) ps5tm_emustore_forget(e->title_id);
  removing_end();
  if(rc != 0) return say(msg, n, 500, "„%s“ ließ sich nicht ganz löschen (%s).", e->name, strerror(er));
  ps5tm_hist_add("emu_delete", e->name, NULL, "done", NULL, e->size, 0);
  PS5TM_INFO("emu_deleted", "Emulator gelöscht: %s.", e->name);
  return say(msg, n, 200, "„%s“ ist gelöscht.", e->name);
}

int
ps5tm_emustore_start(const char *id, char *title_id, size_t tn, char *name, size_t nn, char *msg, size_t n) {
  emucat_entry_t e;
  load_cached();
  if(!emucat_record_id_ok(id) || entry_of(id, &e) != 0) return say(msg, n, 404, "Dieser Emulator steht nicht im Katalog.");
  if(!on_system(e.title_id)) {
    em_place_t p[16];
    int np = list_places(p, 16);
    cJSON *inst = installed_load();
    char dir[320] = "", cv[24] = "";
    int found = folder_of(p, np, inst, e.title_id, dir, sizeof dir, cv, sizeof cv) == 0;
    cJSON_Delete(inst);
    if(found) return say(msg, n, 409, "Die Kachel von „%s“ ist noch nicht angelegt. ShadowMountPlus braucht dafür bis zu einer halben Minute.", e.name);
    return say(msg, n, 404, "„%s“ ist nicht installiert. Bitte erst herunterladen.", e.name);
  }
  snprintf(title_id, tn, "%s", e.title_id);
  snprintf(name, nn, "%s", e.name);
  return say(msg, n, 200, "„%s“ wird gestartet.", e.name);
}

int
ps5tm_emustore_action(const cJSON *body, char *msg, size_t n) {
  const cJSON *ja = cJSON_GetObjectItemCaseSensitive(body, "action");
  const cJSON *ji = cJSON_GetObjectItemCaseSensitive(body, "id");
  const cJSON *jn = cJSON_GetObjectItemCaseSensitive(body, "name");
  const char *act = cJSON_IsString(ja) ? ja->valuestring : "";
  const char *id = cJSON_IsString(ji) ? ji->valuestring : "";
  load_cached();

  if(!strcmp(act, "refresh")) {
    int rc = fetch_catalog();
    if(rc == 1) return say(msg, n, 200, "Der Katalog wird schon gelesen.");
    if(rc != 0) {
      pthread_mutex_lock(&g_lock);
      say(msg, n, 502, "%s", g_err);
      pthread_mutex_unlock(&g_lock);
      return 502;
    }
    return say(msg, n, 200, "Der Katalog ist neu gelesen.");
  }
  if(!strcmp(act, "place")) {
    const char *want = id[0] ? id : cJSON_IsString(jn) ? jn->valuestring : "";
    em_place_t p[16];
    int np = list_places(p, 16);
    for(int i = 0; i < np; i++)
      if(!strcmp(p[i].id, want) || !strcmp(p[i].name, want)) {
        pthread_mutex_lock(&g_lock);
        snprintf(g_place, sizeof g_place, "%s", p[i].id);
        pthread_mutex_unlock(&g_lock);
        state_save();
        return say(msg, n, 200, "Neue Emulatoren kommen auf: %s.", p[i].name);
      }
    return say(msg, n, 404, "Diesen Speicherort gibt es nicht.");
  }

  emucat_entry_t e;
  if(!emucat_record_id_ok(id) || entry_of(id, &e) != 0) return say(msg, n, 404, "Dieser Emulator steht nicht im Katalog.");
  if(!strcmp(act, "load")) return action_load(&e, msg, n);
  if(!strcmp(act, "cancel")) {
    pthread_mutex_lock(&g_lock);
    int mine = g_job.running && !strcmp(g_job.id, e.id);
    pthread_mutex_unlock(&g_lock);
    if(!mine) return say(msg, n, 409, "Es lädt gerade nichts.");
    g_abort = 1;
    return say(msg, n, 200, "Wird abgebrochen.");
  }
  if(!strcmp(act, "delete")) return action_delete(&e, msg, n);
  return say(msg, n, 400, "action: refresh, place, load, cancel, start oder delete.");
}

int
ps5tm_emustore_busy(void) {
  pthread_mutex_lock(&g_lock);
  int b = g_job.running || g_removing[0];
  pthread_mutex_unlock(&g_lock);
  return b;
}

/* ---------------------------------------------------------------- pictures */

int
ps5tm_emustore_icon(const char *id, char *path, size_t pn, const char **ctype) {
  emucat_entry_t e;
  if(!emucat_record_id_ok(id) || entry_of(id, &e) != 0 || !e.icon[0]) return -1;
  snprintf(path, pn, "%s/%s.png", EM_ICONS, e.icon_hash[0] ? e.icon_hash : e.id);
  *ctype = "image/png";
  struct stat st;
  if(stat(path, &st) == 0 && st.st_size > 0) return 0;
  pthread_mutex_lock(&g_icon_lock);
  int rc = 0;
  if(stat(path, &st) != 0 || st.st_size <= 0) {
    char *buf = NULL;
    size_t len = 0;
    rc = -1;
    if(http_get(e.icon, EMUCAT_MAX_ICON, &buf, &len) == 0 && len > 8 && !memcmp(buf, "\x89PNG\r\n\x1a\n", 8)) {
      make_data_dirs();
      rc = write_atomic(path, buf, len);
    }
    free(buf);
  }
  pthread_mutex_unlock(&g_icon_lock);
  return rc;
}

/* ---------------------------------------------------------------- end of the app */

void
ps5tm_emustore_shutdown(void) {
  g_shutdown = 1;
  g_abort = 1;
}
