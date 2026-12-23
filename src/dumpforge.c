/* Dump Forge (quer3q, GPL-3.0-or-later, https://github.com/quer3q/ps5-dump-forge) as the engine of the format "FPKG (Debug-.pkg)" (14.11.2026,
 * wish of the user: the format next to exFAT, ffpkg and ffpfsc in the window of the conversions, "Dump Forge als Motor").
 *
 * Writing a debug FPKG is about 18 000 lines of Rust in Dump Forge (container, PFS image, signature, SHA3 digests, PlayGo, Kraken
 * compression), so it is not ported: the app starts Dump Forge's PS5 program (the release file ps5-dump-forge-<version>-ps5.elf), gives it the
 * job over its interface on 127.0.0.1:8095 (POST /api/start_job, GET /api/jobs, POST /api/cancel_job, POST /api/quit) and shows the
 * progress like that of every other conversion (gameconvert.c). Nothing of Dump Forge's source is in this app.
 *
 * The program is part of the app since 21.11.2026 (wish of the user: whoever sends only the ELF fetches nothing): the released file (17.7 MiB) lies in
 * the ELF as a zstd frame (8.0 MiB, level 19: third_party/dump_forge, tools/gen_zstd_blob.py, tools/pack-dumpforge.sh). At the start of a conversion
 * it is unpacked in memory, size and SHA-256 are compared with the ones built in, and it is handed to the loader from there (as the file of the folder
 * is). A newer program wins: one in the folder /data/PS5-Cooling-Center/dumpforge (put there by hand as ps5-dump-forge-<version>-ps5.elf, or loaded on
 * request from the releases of the project: HTTPS, SHA256SUMS of the release checked; nothing goes online unless the person presses the button) or in the
 * folder dumpforge/ of a tile (older tiles brought a copy there, /data/homebrew/FAKE86921/dumpforge and .../FAKE86922/dumpforge). On the same version the
 * file of the folder comes first, so a build placed by hand is not overruled; a file that names no version is older than the built-in one. A file of a
 * folder counts only when it is whole (dfcheck.h, 21.11.2026): of the built-in version its SHA-256 must be the built-in one, a newer one must not be cut off
 * (its headers and what they point at lie inside the file; the app knows no sum of a version it was not built with). Otherwise the file is passed over
 * (a line dumpforge_file in the log) and the next best, at last the built-in program, takes its place. */
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "dfcheck.h"
#include "lhttp.h"
#include "ps5tm.h"
#include "vercmp.h"
#include "sha256.h"
#include "third_party/cJSON.h"
#include "third_party/zstd/lib/zstd.h"
#include "titleid.h"
#include "upd_http.h"

/* The built-in program (gen/dumpforge_blob.c, tools/gen_zstd_blob.py): a zstd frame, its size, the size and SHA-256 of the program inside, its version. */
extern const unsigned char ps5tm_dumpforge_zst[];
extern const unsigned long ps5tm_dumpforge_zst_len, ps5tm_dumpforge_zst_raw_len;
extern const char          ps5tm_dumpforge_zst_version[], ps5tm_dumpforge_zst_sha256[];

#define DF_PORT      8095
#define DF_DIR       PS5TM_DATA_DIR "/dumpforge"
#define DF_TILE_DIR  "/data/homebrew/%s/dumpforge"   /* the folder of a tile: %s is its title id */
/* Dump Forge makes a home-screen tile of its own (PDFG00001, tile.rs) at every start; the app wants none (user, 14.11.2026): before a start
   the place /user/app/PDFG00001 is kept by an empty file, which Dump Forge leaves alone ("is not a folder"), and a tile made earlier goes
   (its record, tile-PDFG00001.owner, says it is Dump Forge's; the older place of the record is /data/ps5-dump-forge). tilekeep.c. */
#define DF_TILE_ID    "PDFG00001"
#define DF_ELF_MAX   (40u * 1024 * 1024)
#define DF_ELF_MIN   (1024u * 1024)
#define DF_STEM      "ps5-dump-forge"

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int             g_fetching;
static uint64_t        g_started_ms;      /* the last start: a second one within 20 s waits for that one */

/* ------------------------------------------------------------------ the file */

/* The version of a name "ps5-dump-forge-<version>-ps5.elf" ("0.5.5"), "" for "ps5-dump-forge.elf"; -1 when it is neither. */
static int
elf_name_version(const char *name, char *ver, size_t n) {
  ver[0] = 0;
  if(!strcmp(name, DF_STEM ".elf")) return 0;
  size_t stem = strlen(DF_STEM "-");
  size_t l = strlen(name);
  static const char tail[] = "-ps5.elf";
  if(l <= stem + sizeof tail - 1 || strncmp(name, DF_STEM "-", stem) || strcmp(name + l - (sizeof tail - 1), tail)) return -1;
  size_t vl = l - stem - (sizeof tail - 1);
  if(vl == 0 || vl >= n) return -1;
  for(size_t i = 0; i < vl; i++) {
    char c = name[stem + i];
    if(!((c >= '0' && c <= '9') || c == '.')) return -1;
  }
  memcpy(ver, name + stem, vl);
  ver[vl] = 0;
  return 1;
}

/* 1 when version a is newer than b ("0.5.5" against "0.5.4"; "" is the oldest): vercmp.h, which ends for every text. */
static int
ver_newer(const char *a, const char *b) {
  return ps5tm_ver_newer(a, b);
}

static int
elf_file_ok(const char *path, size_t *size) {
  struct stat st;
  if(stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < (off_t)DF_ELF_MIN || st.st_size > (off_t)DF_ELF_MAX) return 0;
  FILE *f = fopen(path, "rb");
  if(!f) return 0;
  unsigned char m[4];
  int ok = fread(m, 1, 4, f) == 4 && !memcmp(m, "\x7f" "ELF", 4);
  fclose(f);
  if(ok && size) *size = (size_t)st.st_size;
  return ok;
}

/* What was found out about a file of a folder (is it whole?): its place, size and time of change decide whether the answer still holds, so that a question
   about the state (the page asks every few seconds) does not read 18 MB each time. */
#define DF_VC 8
static struct { char path[300]; off_t size; time_t mtime; int ok; } g_vc[DF_VC];
static unsigned        g_vc_next;
static pthread_mutex_t g_vc_lock = PTHREAD_MUTEX_INITIALIZER;     /* only for the table: no file is read while it is held */

/* 1 when the file `path`, named for version `ver` (not older than the built-in one), may be used in place of the built-in program: of the built-in version
   it has the SHA-256 built in, of a newer one it is not cut off (the app knows no sum of that). The answer is kept; a file that could not be read to its
   end is passed over this time and not remembered. */
static int
file_whole(const char *path, const char *ver) {
  struct stat st;
  if(stat(path, &st) != 0) return 0;
  pthread_mutex_lock(&g_vc_lock);
  for(int i = 0; i < DF_VC; i++) {
    if(g_vc[i].path[0] && !strcmp(g_vc[i].path, path) && g_vc[i].size == st.st_size && g_vc[i].mtime == st.st_mtime) {
      int ok = g_vc[i].ok;
      pthread_mutex_unlock(&g_vc_lock);
      return ok;
    }
  }
  pthread_mutex_unlock(&g_vc_lock);
  int ok;
  if(!ver_newer(ver, ps5tm_dumpforge_zst_version)) {               /* the built-in version: its sum is known */
    int m = ps5tm_df_sha_matches(path, ps5tm_dumpforge_zst_sha256);
    if(m < 0) return 0;
    ok = m;
    if(!ok) PS5TM_WARN("dumpforge_file", "%s ist nicht die Datei von Dump Forge %s (die Prüfsumme stimmt nicht) und wird nicht benutzt.", path, ver);
  } else {
    ok = ps5tm_df_elf_complete(path, (uint64_t)st.st_size);
    if(!ok) PS5TM_WARN("dumpforge_file", "%s ist abgeschnitten oder keine ELF-Datei für die PS5 und wird nicht benutzt.", path);
  }
  pthread_mutex_lock(&g_vc_lock);
  unsigned i = g_vc_next++ % DF_VC;
  snprintf(g_vc[i].path, sizeof g_vc[i].path, "%s", path);
  g_vc[i].size  = st.st_size;
  g_vc[i].mtime = st.st_mtime;
  g_vc[i].ok    = ok;
  pthread_mutex_unlock(&g_vc_lock);
  return ok;
}

/* The best program in one folder: its path and version into path/ver when it is newer than what is there (found: 1 when path/ver hold one). A file older
   than the built-in program never wins, so it is not even read; one that is not whole (file_whole) is passed over. */
static int
scan_dir(const char *dir, char *path, size_t pn, char *ver, size_t vn, int found) {
  DIR *d = opendir(dir);
  if(!d) return found;
  struct dirent *e;
  while((e = readdir(d))) {
    char v[40];
    if(elf_name_version(e->d_name, v, sizeof v) < 0 || ver_newer(ps5tm_dumpforge_zst_version, v)) continue;
    char p[300];
    if(snprintf(p, sizeof p, "%s/%s", dir, e->d_name) >= (int)sizeof p || !elf_file_ok(p, NULL) || !file_whole(p, v)) continue;
    if(!found || ver_newer(v, ver)) {
      found = 1;
      snprintf(ver, vn, "%s", v);
      snprintf(path, pn, "%s", p);
    }
  }
  closedir(d);
  return found;
}

/* Where find_elf found the program. */
#define DF_FILE     1                             /* a file in the folder of the app or of a tile (path is set) */
#define DF_BUILT_IN 2                             /* the one in the ELF (path is empty) */

static void sha_hex(const unsigned char *d, size_t n, char out[65]);

/* The program: DF_FILE with its path and version (the newest of the files that are ELFs of the right size, in the folder of the app and in the folders
   of the two tiles; the folder of the app wins on the same version) when that is at least as new as the built-in one, else DF_BUILT_IN with the
   version of the built-in one. Never 0: the program is in the ELF. */
static int
find_elf(char *path, size_t pn, char *ver, size_t vn) {
  char best[64] = "";
  int found = scan_dir(DF_DIR, path, pn, best, sizeof best, 0);
  static const char *const tiles[] = { PS5TM_TV_TITLE_ID, PS5TM_BROWSER_TITLE_ID };
  for(size_t i = 0; i < sizeof tiles / sizeof tiles[0]; i++) {
    char dir[160];
    snprintf(dir, sizeof dir, DF_TILE_DIR, tiles[i]);
    found = scan_dir(dir, path, pn, best, sizeof best, found);
  }
  if(found && !ver_newer(ps5tm_dumpforge_zst_version, best)) {
    snprintf(ver, vn, "%s", best);
    return DF_FILE;
  }
  if(pn) path[0] = 0;
  snprintf(ver, vn, "%s", ps5tm_dumpforge_zst_version);
  return DF_BUILT_IN;
}

/* The built-in program, unpacked: a malloc'd copy of len bytes, or NULL with the reason in why. Size, the ELF mark and SHA-256 are checked against what
   was built in, so that a damaged ELF never hands a broken program to the loader. */
static unsigned char *
unpack_built_in(size_t *len, char *why, size_t wn) {
  size_t raw = (size_t)ps5tm_dumpforge_zst_raw_len;
  if(raw < DF_ELF_MIN || raw > DF_ELF_MAX) { snprintf(why, wn, "Die eingebaute Fassung von Dump Forge hat eine unglaubwürdige Größe."); return NULL; }
  unsigned char *buf = malloc(raw);
  if(!buf) { snprintf(why, wn, "Für Dump Forge fehlt der Speicher (%zu Bytes zum Entpacken).", raw); return NULL; }
  size_t got = ZSTD_decompress(buf, raw, ps5tm_dumpforge_zst, (size_t)ps5tm_dumpforge_zst_len);
  char sha[65];
  if(ZSTD_isError(got) || got != raw) { snprintf(why, wn, "Die eingebaute Fassung von Dump Forge ließ sich nicht entpacken."); free(buf); return NULL; }
  sha_hex(buf, raw, sha);
  if(memcmp(buf, "\x7f" "ELF", 4) || strcmp(sha, ps5tm_dumpforge_zst_sha256)) {
    snprintf(why, wn, "Die eingebaute Fassung von Dump Forge ist beschädigt (Prüfsumme stimmt nicht).");
    free(buf);
    return NULL;
  }
  *len = raw;
  return buf;
}

/* The folder of the app for the program Dump Forge, made at every start of the app (0777 as an FTP copy): whoever puts ps5-dump-forge-VERSION-ps5.elf
   there by hand finds the folder, and the page names it. */
void
ps5tm_dumpforge_prepare(void) {
  if(mkdir(DF_DIR, 0777) != 0 && errno != EEXIST) PS5TM_WARN("dumpforge_dir", "Der Ordner %s ließ sich nicht anlegen: %s", DF_DIR, strerror(errno));
}

/* ------------------------------------------------------------------ state */

/* Dump Forge answers on its port: GET /api/session names it. Its version goes to ver when asked for. 1 = it runs, 0 = nothing of it, -1 = it
   listens but does not answer in time (busy, not gone: a second copy must not be sent, and it must not be taken for one the app started). */
static int
df_probe(char *ver, size_t vn) {
  unsigned char *body = NULL;
  size_t n = 0;
  int st = ps5tm_lhttp(DF_PORT, "GET", "/api/session", NULL, NULL, 0, 1500, &body, &n);
  int ok = 0;
  if(st == 200 && body) {
    cJSON *j = cJSON_Parse((char *)body);
    const cJSON *app = j ? cJSON_GetObjectItem(j, "app") : NULL, *v = j ? cJSON_GetObjectItem(j, "version") : NULL;
    ok = cJSON_IsString(app) && !strcmp(app->valuestring, "ps5-dump-forge");
    if(ok && ver && vn) snprintf(ver, vn, "%s", cJSON_IsString(v) ? v->valuestring : "");
    cJSON_Delete(j);
  }
  free(body);
  if(ok) return 1;
  return (st == LHTTP_NO_ANSWER || st == LHTTP_TOO_BIG) ? -1 : 0;
}

static int
running_version(char *ver, size_t vn) {
  return df_probe(ver, vn) == 1;
}

int
ps5tm_dumpforge_running(void) {
  return running_version(NULL, 0);
}

int
ps5tm_dumpforge_probe(void) {
  return df_probe(NULL, 0);
}

/* 1 when the program is there (path and version out). */
int
ps5tm_dumpforge_installed(char *ver, size_t vn) {
  char path[300];
  return find_elf(path, sizeof path, ver, vn);
}

/* 1 when the Dump Forge a job would use is older than `min`: the one that runs (probe_running), else the one in the folder. ver gets that version. A version
   that is not known (a file without one in its name) is let through. */
int
ps5tm_dumpforge_older_than(const char *min, int probe_running, char *ver, size_t vn) {
  char v[40] = "";
  if(!probe_running || !running_version(v, sizeof v) || !v[0]) {
    char path[300];
    v[0] = 0;
    if(!find_elf(path, sizeof path, v, sizeof v)) v[0] = 0;
  }
  if(!ps5tm_ver_known(v)) return 0;                      /* no version, or text that is no version: let it through */
  if(ver && vn) snprintf(ver, vn, "%s", v);
  return ver_newer(min, v);
}

/* 1 when the Dump Forge a job would use does not know "zstd_unpack" (a version before 0.5.0 takes the field and ignores it, so the package would come out with
   the packs in it and Kraken Mount would refuse it). */
int
ps5tm_dumpforge_lacks_zstd_unpack(int probe_running, char *ver, size_t vn) {
  return ps5tm_dumpforge_older_than("0.5.0", probe_running, ver, vn);
}

/* 1 when it cannot pack straight into an image (exfat / ffpkg with "lz4":"pack" or "zstd_pack", 19.11.2026): 0.5.6 is the version this was read from; an older one
   may take the fields and ignore them, and the image would come out unpacked. */
int
ps5tm_dumpforge_lacks_image_pack(int probe_running, char *ver, size_t vn) {
  return ps5tm_dumpforge_older_than("0.5.6", probe_running, ver, vn);
}

/* Whether the Dump Forge a job would use builds the PS4 package of a PS4 game with its trophies (op "ps4pkg", 14.12.2026). The built-in one does (our
   build of 0.7.2 with the trophy entries, 23.12.2026; its /api/session says "ps4_pkg": true). One that runs says so itself (probe_running): a person's
   own official 0.7.2 has the same version and writes PS4 packages without the trophies (the game then stops at start with NP-103284-8), older ones
   none; their session has no such field. A file that is not running: one of the built-in version is the built-in one (file_whole), a
   newer one is let through (the job asks it again once it runs, gameconvert.c). ver gets the version.
   1 yes, 0 no, -1 one runs that does not answer in time (busy): not known, and not taken for a yes (review 22.12.2026: it was, and the job went to
   a Dump Forge that may write the package without the trophies). */
int
ps5tm_dumpforge_builds_ps4pkg(int probe_running, char *ver, size_t vn) {
  if(probe_running) {
    unsigned char *body = NULL;
    size_t n = 0;
    int st = ps5tm_lhttp(DF_PORT, "GET", "/api/session", NULL, NULL, 0, 1500, &body, &n);
    int said = -1;
    if(st == LHTTP_NO_ANSWER || st == LHTTP_TOO_BIG) {
      free(body);
      if(ver && vn) snprintf(ver, vn, "?");
      return -1;
    }
    if(st == 200 && body) {
      cJSON *j = cJSON_Parse((char *)body);
      const cJSON *app = j ? cJSON_GetObjectItem(j, "app") : NULL, *v = j ? cJSON_GetObjectItem(j, "version") : NULL;
      if(cJSON_IsString(app) && !strcmp(app->valuestring, "ps5-dump-forge")) {
        said = cJSON_IsTrue(cJSON_GetObjectItem(j, "ps4_pkg"));
        if(ver && vn) snprintf(ver, vn, "%s", cJSON_IsString(v) ? v->valuestring : "");
      }
      cJSON_Delete(j);
    }
    free(body);
    if(said >= 0) return said;
  }
  char path[300], v[40] = "";
  find_elf(path, sizeof path, v, sizeof v);
  if(ver && vn) snprintf(ver, vn, "%s", v);
  return 1;
}

struct cJSON *
ps5tm_dumpforge_state(void) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  char ver[40] = "", rv[40] = "", path[300] = "";
  int have = find_elf(path, sizeof path, ver, sizeof ver);
  cJSON_AddBoolToObject(o, "installed", have != 0);      /* the program is in the ELF: always */
  if(have) cJSON_AddStringToObject(o, "version", ver);
  cJSON_AddStringToObject(o, "source", have == DF_BUILT_IN ? "built_in" : "folder");     /* the one a job would use */
  cJSON_AddStringToObject(o, "built_in_version", ps5tm_dumpforge_zst_version);
  cJSON_AddStringToObject(o, "folder", DF_DIR);
  int run = running_version(rv, sizeof rv);
  cJSON_AddBoolToObject(o, "running", run);
  if(run) cJSON_AddStringToObject(o, "running_version", rv);
  cJSON_AddStringToObject(o, "project", "https://github.com/quer3q/ps5-dump-forge");
  pthread_mutex_lock(&g_lock);
  cJSON_AddBoolToObject(o, "fetching", g_fetching);
  pthread_mutex_unlock(&g_lock);
  return o;
}

/* ------------------------------------------------------------------ start and stop */

int
ps5tm_dumpforge_start(char *msg, size_t n) {
  return ps5tm_dumpforge_start_c(msg, n, NULL);
}

/* As the start, with a question the wait for its port asks every half second: 1 = the person has cancelled (the wait ends). */
int
ps5tm_dumpforge_start_c(char *msg, size_t n, int (*cancelled)(void)) {
  int pr = df_probe(NULL, 0);
  if(pr == 1) { snprintf(msg, n, "Dump Forge läuft schon."); return 0; }
  /* It listens but does not answer: it is busy (a job, a drive that hangs), not gone. A second copy would only send the first one away. */
  if(pr < 0) { snprintf(msg, n, "Dump Forge antwortet gerade nicht (es arbeitet vermutlich). Bitte gleich noch einmal versuchen."); return -1; }
  pthread_mutex_lock(&g_lock);
  uint64_t now = ps5tm_mono_ms();
  int again = g_started_ms && now - g_started_ms < 20000;
  if(!again) g_started_ms = now;
  pthread_mutex_unlock(&g_lock);
  if(!again) {
    char path[300], ver[40];
    int from = find_elf(path, sizeof path, ver, sizeof ver);
    ps5tm_tile_keep_away(DF_TILE_ID, "Dump Forge");
    size_t len = 0;
    unsigned char *elf = NULL;
    char why_in[200] = "";
    if(from == DF_BUILT_IN) {
      elf = unpack_built_in(&len, why_in, sizeof why_in);
    } else if(elf_file_ok(path, &len)) {
      FILE *f = fopen(path, "rb");
      elf = f ? malloc(len) : NULL;
      if(f && elf && fread(elf, 1, len, f) != len) { free(elf); elf = NULL; }
      if(f) fclose(f);
    }
    if(!elf) {
      pthread_mutex_lock(&g_lock); g_started_ms = 0; pthread_mutex_unlock(&g_lock);
      ps5tm_tile_release(DF_TILE_ID);                    /* no start, no blocker file */
      if(why_in[0]) PS5TM_WARN("dumpforge_unpack", "%s", why_in);
      snprintf(msg, n, "%s", why_in[0] ? why_in : "Die Datei von Dump Forge ließ sich nicht lesen.");
      return -1;
    }
    const char *why = NULL;
    int before[64];
    const int nbefore = ps5tm_procmgr_unnamed_pids(before, 64);   /* named in the payload list (procmgr.c) */
    int rc = ps5tm_loader_inject_mem(elf, (unsigned long)len, &why);
    free(elf);
    if(rc != 0) {
      pthread_mutex_lock(&g_lock); g_started_ms = 0; pthread_mutex_unlock(&g_lock);
      ps5tm_tile_release(DF_TILE_ID);                    /* no start, no blocker file */
      snprintf(msg, n, "%s", why ? why : "Dump Forge ließ sich nicht senden.");
      return -1;
    }
    /* A label in the process list only for a version before 0.6.4: from then on Dump Forge names its process "ps5-dump-forge.elf" itself
       (ps5/entry.c, thr_set_name), and a naming job would take the next new "payload.elf" for it instead (Kraken Mount or a payload sent a
       moment later). A file without a version in its name may be either, so it gets none either. */
    if(ps5tm_ver_known(ver) && ver_newer("0.6.4", ver)) {
      char label[64];
      snprintf(label, sizeof(label), "Dump Forge %s", ver);
      ps5tm_procmgr_name_next(before, nbefore, label);
    }
    PS5TM_INFO("dumpforge_start", "Dump Forge %s (%s) an den Payload-Lader gesendet.", ver[0] ? ver : "?", from == DF_BUILT_IN ? "in der App eingebaut" : "Datei aus dem Ordner");
    ps5tm_tile_release_later(DF_TILE_ID, 60);      /* then it has made (or left) its tile; started on its own later it makes the tile (03.12.2026) */
  }
  for(int i = 0; i < 80; i++) {                    /* it takes a few seconds to bind its port */
    if(ps5tm_dumpforge_running()) { snprintf(msg, n, "Dump Forge läuft."); return 0; }
    if(cancelled && cancelled()) { snprintf(msg, n, "Abgebrochen."); return -1; }
    usleep(500 * 1000);
  }
  snprintf(msg, n, "Dump Forge hat sich nicht gemeldet.");
  return -1;
}

/* force 0: only when Dump Forge has nothing to do (it takes {"if_idle":true} and answers 409 while a job is queued or running, or a
   paired device transfers: the job of someone who works on its own page is not cut off); force 1: always, it cancels its jobs first.
   0 when it is ended or was not running, 1 when it was left running because it is busy. */
int
ps5tm_dumpforge_stop(int force) {
  if(!force && !ps5tm_dumpforge_running()) return 0;   /* forced: also when it does not answer (stuck), the quit is sent all the same */
  const char *body = force ? "{}" : "{\"if_idle\":true}";
  int st = ps5tm_lhttp(DF_PORT, "POST", "/api/quit", "application/json", body, strlen(body), 5000, NULL, NULL);
  if(st == 409) return 1;
  int still = 1;
  for(int i = 0; i < 60 && (still = ps5tm_dumpforge_running()) != 0; i++) usleep(500 * 1000);    /* it cancels its jobs and cleans up first */
  pthread_mutex_lock(&g_lock);
  g_started_ms = 0;
  pthread_mutex_unlock(&g_lock);
  /* said as it is: after 30 s it may still be there (core audit 01.12.2026) */
  if(still) PS5TM_WARN("dumpforge_stop_slow", "Dump Forge läuft 30 Sekunden nach dem Beenden noch.");
  else PS5TM_INFO("dumpforge_stop", "Dump Forge beendet.");
  return 0;
}

/* ------------------------------------------------------------------ the jobs */

/* A job: source (a folder or an image) into the debug FPKG `output`; level "fast", "balanced", "smallest" or "stored". unpack 1 / 2: the source's
   LZ4 / zstd packs are decoded into the logical files first ("lz4":"unpack" / "zstd_unpack":true of Dump Forge's request; the two cannot be asked for
   together), as Kraken Mount takes no package with packs in it. 0 and the job's number, else -1 with a sentence.
   pack != NULL with pack->kind 1 / 2 (19.11.2026): not a package but the image `format` ("exfat" or "ffpkg") written straight with the game packed into LZ4 / zstd
   packs ("lz4":"pack" + "lz4_level" + "lz4_runtime", or "zstd_pack":true + "zstd_level"; Dump Forge measures the game first and reads it twice).
   Since Dump Forge 0.6.0 LZ4 packs get AMPR EMU NG only: it no longer carries the ampr_emu release build and refuses "lz4_runtime":"ampr_emu" in its
   preflight ("ampr_emu is no longer bundled"), so a request for it is refused here with a sentence instead (cvpack.c refuses new ones already). */
int
ps5tm_dumpforge_job_start(const char *source, const char *output, const char *format, const char *level, int full_verify, int unpack,
                          const ps5tm_cvpack_t *pack, int *job, char *err, size_t n) {
  *job = 0;
  const int packing = pack && (pack->kind == 1 || pack->kind == 2);
  if(packing && pack->kind == 1 && pack->runtime == 1) {
    snprintf(err, n, "Dump Forge packt LZ4 seit Version 0.6.0 nur noch mit AMPR EMU NG; die Laufzeit APR-EMU Original gibt es dort nicht mehr.");
    return -1;
  }
  cJSON *req = cJSON_CreateObject();
  cJSON_AddStringToObject(req, "source", source);
  cJSON_AddStringToObject(req, "format", format && *format ? format : "pkg");
  cJSON_AddStringToObject(req, "output", output);
  cJSON_AddNullToObject(req, "compression_threads");
  cJSON_AddNullToObject(req, "inner");
  cJSON_AddBoolToObject(req, "remove_backport", 0);
  cJSON_AddBoolToObject(req, "full_verify", full_verify ? 1 : 0);
  if(packing) {
    if(pack->kind == 2) {
      cJSON_AddBoolToObject(req, "zstd_pack", 1);
      cJSON_AddNumberToObject(req, "zstd_level", pack->level > 0 ? pack->level : 5);
    } else {
      cJSON_AddStringToObject(req, "lz4", "pack");
      cJSON_AddNumberToObject(req, "lz4_level", pack->level);
      cJSON_AddStringToObject(req, "lz4_runtime", "ng");
    }
  } else {
    if(unpack == 2) cJSON_AddBoolToObject(req, "zstd_unpack", 1);
    else if(unpack == 1) cJSON_AddStringToObject(req, "lz4", "unpack");
    cJSON_AddStringToObject(req, "kraken_level", level && *level ? level : "fast");
  }
  cJSON *body = cJSON_CreateObject();
  cJSON_AddItemToObject(body, "request", req);
  char *text = cJSON_PrintUnformatted(body);
  cJSON_Delete(body);
  if(!text) { snprintf(err, n, "Zu wenig Speicher."); return -1; }
  unsigned char *reply = NULL;
  size_t rn = 0;
  int st = ps5tm_lhttp(DF_PORT, "POST", "/api/start_job", "application/json", text, strlen(text), 30000, &reply, &rn);
  free(text);
  int rc = -1;
  if(st == 200 && reply) {
    cJSON *j = cJSON_Parse((char *)reply);
    if(cJSON_IsNumber(j)) { *job = (int)j->valuedouble; rc = 0; }
    cJSON_Delete(j);
  }
  if(rc != 0) {
    if(st < 0) rc = -2;                                  /* no answer: the job may have been taken all the same */
    /* Dump Forge's own reason: {"error":"…"} */
    cJSON *j = reply ? cJSON_Parse((char *)reply) : NULL;
    const cJSON *e = j ? cJSON_GetObjectItem(j, "error") : NULL;
    snprintf(err, n, "Dump Forge hat den Auftrag abgelehnt: %s", cJSON_IsString(e) ? e->valuestring : st < 0 ? "keine Antwort" : "ohne Angabe");
    cJSON_Delete(j);
  }
  free(reply);
  return rc;
}

/* One file put into an image in place (12.12.2026): Dump Forge's edit job (ConvertRequest.edits, edit_job.rs: scan, preflight, write with an undo
   journal beside the image, a check through the image's reader, finalize; a failure after writing rolls back). The app uses it to give an image
   it just had Dump Forge write the app's newest AMPR EMU NG (gameconvert.c cv_ng_upgrade): Dump Forge carries an older one, and keeps a newer
   one it finds in a game ("ampr-emu-ng at the bundled version or newer", lz4.rs RuntimeAction::Keep). */
int
ps5tm_dumpforge_job_start_put(const char *image, const char *format, const char *from, const char *to, int *job, char *err, size_t n) {
  *job = 0;
  cJSON *body = cJSON_CreateObject(), *req = cJSON_CreateObject();
  if(!body || !req || !cJSON_AddItemToObject(body, "request", req)) {   /* not attached: both go, nothing leaks on low memory (review 13.12.2026) */
    cJSON_Delete(body);
    cJSON_Delete(req);
    snprintf(err, n, "Zu wenig Speicher.");
    return -1;
  }
  /* every field or nothing (review 13.12.2026): a request without its edit has source == output and could be taken for a conversion of the
     image into itself */
  cJSON *edits = NULL, *ed = cJSON_CreateObject();
  int whole = cJSON_AddStringToObject(req, "source", image) && cJSON_AddStringToObject(req, "format", format) &&
              cJSON_AddStringToObject(req, "output", image) &&      /* an edit writes its source; the field is required */
              cJSON_AddBoolToObject(req, "full_verify", 0) && (edits = cJSON_AddArrayToObject(req, "edits")) != NULL && ed &&
              cJSON_AddStringToObject(ed, "op", "add") && cJSON_AddStringToObject(ed, "from", from) && cJSON_AddStringToObject(ed, "to", to);
  if(whole && cJSON_AddItemToArray(edits, ed)) ed = NULL;          /* attached: body owns it */
  else whole = 0;
  cJSON_Delete(ed);
  char *text = whole ? cJSON_PrintUnformatted(body) : NULL;
  cJSON_Delete(body);
  if(!text) { snprintf(err, n, "Zu wenig Speicher."); return -1; }
  unsigned char *reply = NULL;
  size_t rn = 0;
  int st = ps5tm_lhttp(DF_PORT, "POST", "/api/start_job", "application/json", text, strlen(text), 30000, &reply, &rn);
  free(text);
  int rc = -1;
  if(st == 200 && reply) {
    cJSON *j = cJSON_Parse((char *)reply);
    if(cJSON_IsNumber(j)) { *job = (int)j->valuedouble; rc = 0; }
    cJSON_Delete(j);
  }
  if(rc != 0) {
    if(st < 0 || st == 200) rc = -2;                /* a 200 without a job number may still be a taken job: no answer, not a refusal (review 14.12.2026) */
    cJSON *j = reply ? cJSON_Parse((char *)reply) : NULL;
    const cJSON *e = j ? cJSON_GetObjectItem(j, "error") : NULL;
    snprintf(err, n, "Dump Forge hat den Auftrag abgelehnt: %s", cJSON_IsString(e) ? e->valuestring : rc == -2 ? "keine Antwort" : "ohne Angabe");
    cJSON_Delete(j);
  }
  free(reply);
  return rc;
}

/* The DLC job (Dump Forge 0.6.1, 30.11.2026): a debug package of its own for each content id of ids (the game's dlc_emu.ini lists them), built from
   the game `source` into the folder `outdir` as <content id>.pkg; one already there is kept, one that fails does not stop the rest. Dump Forge
   refuses every other option in this job (no edit, unpack, packs, backport, delete): the request carries only the level and the check. 0 and the
   job's number, -2 when no answer came, else -1; the reason in err. */
int
ps5tm_dumpforge_job_start_dlc(const char *source, const char *outdir, const char *const *ids, int n, const char *level, int full_verify, int *job,
                              char *err, size_t errn) {
  *job = 0;
  cJSON *req = cJSON_CreateObject();
  cJSON_AddStringToObject(req, "source", source);
  cJSON_AddStringToObject(req, "format", "pkg");
  cJSON_AddStringToObject(req, "output", outdir);
  cJSON_AddNullToObject(req, "compression_threads");
  cJSON_AddNullToObject(req, "inner");
  cJSON_AddBoolToObject(req, "remove_backport", 0);
  cJSON_AddBoolToObject(req, "full_verify", full_verify ? 1 : 0);
  cJSON_AddStringToObject(req, "kraken_level", level && *level ? level : "fast");
  cJSON *list = cJSON_AddArrayToObject(req, "dlc");
  for(int i = 0; i < n; i++) cJSON_AddItemToArray(list, cJSON_CreateString(ids[i]));
  cJSON *body = cJSON_CreateObject();
  cJSON_AddItemToObject(body, "request", req);
  char *text = cJSON_PrintUnformatted(body);
  cJSON_Delete(body);
  if(!text) { snprintf(err, errn, "Zu wenig Speicher."); return -1; }
  unsigned char *reply = NULL;
  size_t rn = 0;
  int st = ps5tm_lhttp(DF_PORT, "POST", "/api/start_job", "application/json", text, strlen(text), 30000, &reply, &rn);
  free(text);
  int rc = -1;
  if(st == 200 && reply) {
    cJSON *j = cJSON_Parse((char *)reply);
    if(cJSON_IsNumber(j)) { *job = (int)j->valuedouble; rc = 0; }
    cJSON_Delete(j);
  }
  if(rc != 0) {
    if(st < 0) rc = -2;
    cJSON *j = reply ? cJSON_Parse((char *)reply) : NULL;
    const cJSON *e = j ? cJSON_GetObjectItem(j, "error") : NULL;
    snprintf(err, errn, "Dump Forge hat die DLC-Pakete abgelehnt: %s", cJSON_IsString(e) ? e->valuestring : st < 0 ? "keine Antwort" : "ohne Angabe");
    cJSON_Delete(j);
  }
  free(reply);
  return rc;
}

/* The state of job `job` from GET /api/jobs. state: 0 running, 1 done, 2 failed; -1 when the job (or the program) cannot be found. */
int
ps5tm_dumpforge_job_poll(int job, ps5tm_dumpforge_job_t *out) {
  memset(out, 0, sizeof *out);
  out->state = -1;
  unsigned char *body = NULL;
  size_t n = 0;
  int st = ps5tm_lhttp(DF_PORT, "GET", "/api/jobs", NULL, NULL, 0, 6000, &body, &n);
  if(st == LHTTP_TOO_BIG) { free(body); return -2; }      /* it answers, the list is only too long to read: alive, nothing known */
  if(st != 200 || !body) { free(body); return -1; }
  cJSON *root = cJSON_Parse((char *)body);
  free(body);
  const cJSON *jobs = root ? cJSON_GetObjectItem(root, "jobs") : NULL, *x;
  /* 0.7.0: someone held the queue in Dump Forge's own page; a job started then waits without a stage until it is released there. The app
     does not release it (that is that person's choice), but the job says why it does not move. */
  const int held = root && cJSON_IsTrue(cJSON_GetObjectItem(root, "held"));
  cJSON_ArrayForEach(x, jobs) {
    const cJSON *id = cJSON_GetObjectItem(x, "id");
    if(!cJSON_IsNumber(id) || (int)id->valuedouble != job) continue;
    out->state = 0;
    const cJSON *pr = cJSON_GetObjectItem(x, "progress"), *stages = cJSON_GetObjectItem(x, "stages");
    if(cJSON_IsObject(pr)) {
      const cJSON *s = cJSON_GetObjectItem(pr, "stage"), *d = cJSON_GetObjectItem(pr, "done"), *t = cJSON_GetObjectItem(pr, "total");
      if(cJSON_IsString(s)) snprintf(out->stage, sizeof out->stage, "%s", s->valuestring);
      if(cJSON_IsNumber(d)) out->done = (uint64_t)d->valuedouble;
      if(cJSON_IsNumber(t)) out->total = (uint64_t)t->valuedouble;
      /* since 0.6.0 also the stage's own bytes (jobs.rs Ctx::progress: stage_done, stage_total): exact where the app had to guess */
      const cJSON *sd = cJSON_GetObjectItem(pr, "stage_done"), *stt = cJSON_GetObjectItem(pr, "stage_total");
      if(cJSON_IsNumber(sd) && sd->valuedouble > 0) out->stage_done = (uint64_t)sd->valuedouble;
      if(cJSON_IsNumber(stt) && stt->valuedouble > 0) out->stage_total = (uint64_t)stt->valuedouble;
    }
    if(cJSON_IsArray(stages)) {
      out->stage_count = cJSON_GetArraySize(stages);
      int i = 0;
      const cJSON *sg;
      cJSON_ArrayForEach(sg, stages) {
        if(cJSON_IsString(sg) && !strcmp(sg->valuestring, out->stage)) out->stage_index = i;
        if(cJSON_IsString(sg) && !strcmp(sg->valuestring, "compress")) out->has_compress = 1;
        i++;
      }
    }
    const cJSON *log = cJSON_GetObjectItem(x, "log");
    if(cJSON_IsArray(log) && cJSON_GetArraySize(log) > 0) {
      const cJSON *last = cJSON_GetArrayItem(log, cJSON_GetArraySize(log) - 1);
      if(cJSON_IsString(last)) snprintf(out->log, sizeof out->log, "%s", last->valuestring);
    }
    out->held = held;
    const cJSON *done = cJSON_GetObjectItem(x, "done");
    if(held && !out->stage[0] && !out->log[0] && !cJSON_IsObject(done)) {   /* a job that ended while held (cancelled) does not wait (review 19.12.2026) */
      snprintf(out->log, sizeof out->log, "Die Warteschlange von Dump Forge ist angehalten: Der Auftrag wartet, bis sie in Dump Forge wieder freigegeben wird.");
      out->held_note = 1;
    }
    if(cJSON_IsObject(done)) {
      const cJSON *res = cJSON_GetObjectItem(done, "result"), *ok = res ? cJSON_GetObjectItem(res, "Ok") : NULL, *er = res ? cJSON_GetObjectItem(res, "Err") : NULL;
      if(cJSON_IsObject(ok)) {
        out->state = 1;
        const cJSON *b = cJSON_GetObjectItem(ok, "bytes"), *o = cJSON_GetObjectItem(ok, "output"), *fl = cJSON_GetObjectItem(ok, "files");
        if(cJSON_IsNumber(b)) out->bytes = (uint64_t)b->valuedouble;
        if(cJSON_IsNumber(fl)) out->files = (unsigned)fl->valuedouble;
        if(cJSON_IsString(o)) snprintf(out->output, sizeof out->output, "%s", o->valuestring);
      } else {
        out->state = 2;
        snprintf(out->error, sizeof out->error, "%s", cJSON_IsString(er) ? er->valuestring : "ohne Angabe");
      }
    }
    cJSON_Delete(root);
    return out->state;
  }
  cJSON_Delete(root);
  return -1;
}

int
ps5tm_dumpforge_job_cancel(int job) {
  char b[48];
  snprintf(b, sizeof b, "{\"id\":%d}", job);
  return ps5tm_lhttp(DF_PORT, "POST", "/api/cancel_job", "application/json", b, strlen(b), 10000, NULL, NULL);
}

/* ------------------------------------------------------------------ loading a release */

static int
hop_ok(const char *host, int https, void *ctx) {
  (void)ctx;
  if(!https) return 0;
  if(!strcasecmp(host, "github.com") || !strcasecmp(host, "api.github.com")) return 1;
  size_t n = strlen(host);
  static const char tail[] = ".githubusercontent.com";
  return n > sizeof tail - 1 && !strcasecmp(host + n - (sizeof tail - 1), tail);
}

static int
fetch_url(const char *url, size_t max, char **buf, size_t *len, char *why, size_t why_len, const char *what) {
  upd_req_t r;
  memset(&r, 0, sizeof r);
  r.url = url;
  r.trust = UPD_TRUST_WEB;
  r.max_redirects = 5;
  r.hop_ok = hop_ok;
  r.connect_ms = 15000;
  r.idle_ms = 30000;
  r.total_ms = 3 * 60 * 1000;                       /* as with Kraken Mount; three files at most, so under ten minutes in all */
  r.range_from = -1;
  r.range_to = -1;
  upd_res_t res;
  if(upd_http_fetch(&r, max, buf, len, &res) != 0) {
    const char *step = res.step[0] ? res.step : "http";
    if(res.status == 403 || res.status == 429) snprintf(why, why_len, "%s ließ sich nicht laden: GitHub begrenzt gerade die Anfragen von dieser Adresse (HTTP %d). Bitte später noch einmal.", what, res.status);
    else if(res.status) snprintf(why, why_len, "%s ließ sich nicht laden (%s %d).", what, step, res.status);
    else snprintf(why, why_len, "%s ließ sich nicht laden (%s).", what, step);
    free(*buf);
    *buf = NULL;
    return -1;
  }
  return 0;
}

static void
sha_hex(const unsigned char *d, size_t n, char out[65]) {
  ps5tm_sha256_t s;
  uint8_t dg[32];
  ps5tm_sha256_init(&s);
  ps5tm_sha256_update(&s, d, n);
  ps5tm_sha256_final(&s, dg);
  ps5tm_sha256_hex(dg, out);
}

/* Older versions of the program in the app's folder are removed once a newer one is there (each is about 18 MB, and every question about the
   state looks at all of them). */
static void
prune_old(const char *keep_name, const char *ver) {
  DIR *d = opendir(DF_DIR);
  if(!d) return;
  struct dirent *e;
  while((e = readdir(d))) {
    char v[40];
    if(!strcmp(e->d_name, keep_name) || elf_name_version(e->d_name, v, sizeof v) != 1 || !ver_newer(ver, v)) continue;
    char p[300];
    if(snprintf(p, sizeof p, "%s/%s", DF_DIR, e->d_name) < (int)sizeof p) unlink(p);
  }
  closedir(d);
}

/* The newest release's program from GitHub into the folder. 200 (also "already there"), else an HTTP-like status with a sentence. */
int
ps5tm_dumpforge_fetch(char *msg, size_t n) {
  pthread_mutex_lock(&g_lock);
  if(g_fetching) { pthread_mutex_unlock(&g_lock); snprintf(msg, n, "Dump Forge wird gerade schon geladen."); return 409; }
  g_fetching = 1;
  pthread_mutex_unlock(&g_lock);
  char why[300] = "";
  char *rel = NULL, *sums = NULL, *elf = NULL;
  size_t rel_n = 0, sums_n = 0, elf_n = 0;
  int rc = 502;
  cJSON *j = NULL;
  if(fetch_url("https://api.github.com/repos/quer3q/ps5-dump-forge/releases/latest", 512 * 1024, &rel, &rel_n, why, sizeof why, "Die Release-Liste von Dump Forge")) goto done;
  j = cJSON_Parse(rel);
  const cJSON *tag = j ? cJSON_GetObjectItem(j, "tag_name") : NULL, *assets = j ? cJSON_GetObjectItem(j, "assets") : NULL, *a;
  if(!cJSON_IsString(tag) || strlen(tag->valuestring) > 30) { snprintf(why, sizeof why, "Die Antwort von GitHub war nicht lesbar."); goto done; }
  char ver[40];
  snprintf(ver, sizeof ver, "%s", tag->valuestring[0] == 'v' ? tag->valuestring + 1 : tag->valuestring);
  for(const char *c = ver; *c; c++)
    if(!((*c >= '0' && *c <= '9') || *c == '.')) { snprintf(why, sizeof why, "Der Versionsname der Veröffentlichung ist ungewöhnlich."); goto done; }
  char name[96];
  snprintf(name, sizeof name, DF_STEM "-%s-ps5.elf", ver);
  char have_ver[40] = "", have_path[300];
  if(find_elf(have_path, sizeof have_path, have_ver, sizeof have_ver) && !ver_newer(ver, have_ver)) {
    snprintf(msg, n, "Die neueste Fassung (%s) ist schon da.", ver);
    rc = 200;
    goto done;
  }
  char elf_url[400] = "", sums_url[400] = "";
  cJSON_ArrayForEach(a, assets) {
    const cJSON *nm = cJSON_GetObjectItem(a, "name"), *u = cJSON_GetObjectItem(a, "browser_download_url");
    if(!cJSON_IsString(nm) || !cJSON_IsString(u) || strlen(u->valuestring) >= 400) continue;
    if(!strcmp(nm->valuestring, name)) snprintf(elf_url, sizeof elf_url, "%s", u->valuestring);
    else if(!strcmp(nm->valuestring, "SHA256SUMS")) snprintf(sums_url, sizeof sums_url, "%s", u->valuestring);
  }
  if(!elf_url[0] || !sums_url[0]) { snprintf(why, sizeof why, "Die Veröffentlichung %s hat nicht die erwarteten Dateien.", ver); goto done; }
  if(fetch_url(sums_url, 8192, &sums, &sums_n, why, sizeof why, "SHA256SUMS")) goto done;
  /* the line whose file name is exactly this one (as sums_find in amprng.c): a name that only contains it (a .sig beside it, another
     build) is not taken (review 08.12.2026, K-16) */
  char want[65] = "";
  const size_t nl = strlen(name);
  for(const char *p = sums; *p && !want[0];) {
    const char *e = strchr(p, '\n');
    size_t l = e ? (size_t)(e - p) : strlen(p);
    if(l >= 64 + 2 + nl) {
      int ok = 1;
      for(int i = 0; i < 64; i++) if(!((p[i] >= '0' && p[i] <= '9') || (p[i] >= 'a' && p[i] <= 'f'))) ok = 0;
      const char *fn = p + 64;
      while(fn < p + l && (*fn == ' ' || *fn == '*')) fn++;
      size_t fl = (size_t)(p + l - fn);
      while(fl && (fn[fl - 1] == '\r' || fn[fl - 1] == ' ')) fl--;
      if(ok && fl == nl && !strncmp(fn, name, nl)) { memcpy(want, p, 64); want[64] = 0; }
    }
    if(!e) break;
    p = e + 1;
  }
  if(!want[0]) { snprintf(why, sizeof why, "In SHA256SUMS steht keine Prüfsumme für %s.", name); goto done; }
  if(fetch_url(elf_url, DF_ELF_MAX, &elf, &elf_n, why, sizeof why, name)) goto done;
  char got[65];
  sha_hex((const unsigned char *)elf, elf_n, got);
  if(strcmp(got, want)) { snprintf(why, sizeof why, "Die Prüfsumme von %s passt nicht zu SHA256SUMS. Die Datei wurde verworfen.", name); goto done; }
  if(elf_n < DF_ELF_MIN || memcmp(elf, "\x7f" "ELF", 4)) { snprintf(why, sizeof why, "%s ist keine ELF-Datei.", name); goto done; }
  if(mkdir(DF_DIR, 0777) != 0 && errno != EEXIST) { snprintf(why, sizeof why, "Der Ordner %s ließ sich nicht anlegen: %s", DF_DIR, strerror(errno)); goto done; }
  char path[300];
  snprintf(path, sizeof path, DF_DIR "/%s", name);
  int e = ps5tm_put_lib_file(path, (const unsigned char *)elf, elf_n);
  if(e) { snprintf(why, sizeof why, "Die Datei ließ sich nicht ablegen: %s", strerror(e)); goto done; }
  prune_old(name, ver);
  PS5TM_INFO("dumpforge_fetched", "Dump Forge %s geladen (%zu Bytes, SHA-256 geprüft).", ver, elf_n);
  snprintf(msg, n, "Dump Forge %s ist geladen.", ver);
  rc = 200;
done:
  if(why[0]) {
    PS5TM_WARN("dumpforge_fetch", "%s", why);
    snprintf(msg, n, "%s", why);
  }
  cJSON_Delete(j);
  free(rel); free(sums); free(elf);
  pthread_mutex_lock(&g_lock);
  g_fetching = 0;
  pthread_mutex_unlock(&g_lock);
  return rc;
}
