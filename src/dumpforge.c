/* Dump Forge (quer3q, GPL-3.0-or-later, https://github.com/quer3q/ps5-dump-forge) as the engine of the format "FPKG (Debug-.pkg)" (14.11.2026,
 * wish of the user: the format next to exFAT, ffpkg and ffpfsc in the window of the conversions, "Dump Forge als Motor").
 *
 * Writing a debug FPKG is about 18 000 lines of Rust in Dump Forge (container, PFS image, signature, SHA3 digests, PlayGo, Kraken
 * compression), so it is not ported: the app starts Dump Forge's PS5 program (our own build of it, third_party/dump_forge/ORIGIN.md), gives it the
 * job over its interface on 127.0.0.1:8095 (POST /api/start_job, GET /api/jobs, POST /api/cancel_job, POST /api/quit) and shows the
 * progress like that of every other conversion (gameconvert.c). Nothing of Dump Forge's source is in this app.
 *
 * The program is part of the app since 21.11.2026 (wish of the user: whoever sends only the ELF fetches nothing): it (21.0 MiB) lies in
 * the ELF as a zstd frame (9.0 MiB, level 19: third_party/dump_forge, tools/gen_zstd_blob.py, tools/pack-dumpforge.sh). At the start of a conversion
 * it is unpacked in memory, size and SHA-256 are compared with the ones built in, and it is handed to the loader from there.
 *
 * Only the built-in program is started (27.12.2026, wish of the user: a new release is worked into the app by us
 * and tested with it; it is the release again since 01.01.2027, v0.7.4, before that our own build with the trophies in a PS4 package). Until then a newer program won: one loaded on request from the releases of the project,
 * or put by hand into /data/PS5-Cooling-Center/dumpforge or the folder dumpforge/ of a tile. The download is gone and those folders are no longer read
 * (files an earlier version of the app left there stay where they are). */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "lhttp.h"
#include "ps5tm.h"
#include "dfhints.h"
#include "vercmp.h"
#include "sha256.h"
#include "third_party/cJSON.h"
#include "third_party/zstd/lib/zstd.h"
#include "titleid.h"

/* The built-in program (gen/dumpforge_blob.c, tools/gen_zstd_blob.py): a zstd frame, its size, the size and SHA-256 of the program inside, its version. */
extern const unsigned char ps5tm_dumpforge_zst[];
extern const unsigned long ps5tm_dumpforge_zst_len, ps5tm_dumpforge_zst_raw_len;
extern const char          ps5tm_dumpforge_zst_version[], ps5tm_dumpforge_zst_sha256[];

#define DF_PORT      8095
/* Dump Forge makes a home-screen tile of its own (PDFG00001, tile.rs) at every start; the app wants none (user, 14.11.2026): before a start
   the place /user/app/PDFG00001 is kept by an empty file, which Dump Forge leaves alone ("is not a folder"), and a tile made earlier goes
   (its record, tile-PDFG00001.owner, says it is Dump Forge's; the older place of the record is /data/ps5-dump-forge). tilekeep.c. */
#define DF_TILE_ID    "PDFG00001"
#define DF_ELF_MAX   (40u * 1024 * 1024)
#define DF_ELF_MIN   (1024u * 1024)

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t        g_started_ms;      /* the last start: a second one within 20 s waits for that one */

/* ------------------------------------------------------------------ the program */

/* 1 when version a is newer than b ("0.5.5" against "0.5.4"; "" is the oldest): vercmp.h, which ends for every text. */
static int
ver_newer(const char *a, const char *b) {
  return ps5tm_ver_newer(a, b);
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

/* The version of the Dump Forge a job would go to, for the line of the check: one that runs already is used as it is (a person's own may run, and it may
   be another version), else the built-in one is started. 1 when it is one that runs, 0 when it is the built-in one, -1 ("?") when one runs and does not
   answer in time. Until 28.12.2026 the line always named the built-in version. */
int
ps5tm_dumpforge_job_version(char *ver, size_t vn) {
  char v[40] = "";
  const int pr = df_probe(v, sizeof v);
  if(ver && vn) snprintf(ver, vn, "%s", pr == 0 ? ps5tm_dumpforge_zst_version : pr == 1 && v[0] ? v : "?");
  return pr;
}

/* 1 when the Dump Forge a job would use is older than `min`: the one that runs (probe_running; a person's own may run), else the built-in one. ver gets
   that version. A version that is not known is let through. -1 when one runs and does not answer in time (busy): not known. Until 28.12.2026 that read as
   "none runs", the built-in version was taken for it, and a job could go to an old one that takes what it does not know and ignores it. */
int
ps5tm_dumpforge_older_than(const char *min, int probe_running, char *ver, size_t vn) {
  char v[40] = "";
  const int pr = probe_running ? df_probe(v, sizeof v) : 0;
  if(pr < 0) {
    if(ver && vn) snprintf(ver, vn, "?");
    return -1;
  }
  if(pr != 1 || !v[0]) snprintf(v, sizeof v, "%s", ps5tm_dumpforge_zst_version);
  if(!ps5tm_ver_known(v)) return 0;                      /* no version, or text that is no version: let it through */
  if(ver && vn) snprintf(ver, vn, "%s", v);
  return ver_newer(min, v);
}

/* 1 when the Dump Forge a job would use does not know "zstd_unpack" (a version before 0.5.0 takes the field and ignores it, so the package would come out with
   the packs in it and Kraken Mount would refuse it). -1: one runs and does not answer in time. */
int
ps5tm_dumpforge_lacks_zstd_unpack(int probe_running, char *ver, size_t vn) {
  return ps5tm_dumpforge_older_than("0.5.0", probe_running, ver, vn);
}

/* 1 when it cannot pack straight into an image (exfat / ffpkg with "lz4":"pack" or "zstd_pack", 19.11.2026): 0.5.6 is the version this was read from; an older one
   may take the fields and ignore them, and the image would come out unpacked. -1: one runs and does not answer in time. */
int
ps5tm_dumpforge_lacks_image_pack(int probe_running, char *ver, size_t vn) {
  return ps5tm_dumpforge_older_than("0.5.6", probe_running, ver, vn);
}

/* Whether the Dump Forge a job would use builds the PS4 package of a PS4 game with its trophies (op "ps4pkg", 14.12.2026). Every one from 0.7.4 on does, so
   the built-in one too (the release itself since 01.01.2027). Of those before, only our own builds (14.12. to 31.12.2026) did and say so in /api/session
   ("ps4_pkg": true); an official 0.7.3 a person started writes the package without the trophies (the game then stops at start with NP-103284-8), older ones
   none. When none runs the built-in one is started. ver gets the version.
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
        const char *rv = cJSON_IsString(v) ? v->valuestring : "";
        said = cJSON_IsTrue(cJSON_GetObjectItem(j, "ps4_pkg")) || (ps5tm_ver_known(rv) && !ver_newer("0.7.4", rv));
        if(ver && vn) snprintf(ver, vn, "%s", cJSON_IsString(v) ? v->valuestring : "");
      }
      cJSON_Delete(j);
    }
    free(body);
    if(said >= 0) return said;
  }
  if(ver && vn) snprintf(ver, vn, "%s", ps5tm_dumpforge_zst_version);
  return 1;
}

struct cJSON *
ps5tm_dumpforge_state(void) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  char rv[40] = "";
  cJSON_AddBoolToObject(o, "installed", 1);              /* the program is in the ELF: always */
  cJSON_AddStringToObject(o, "version", ps5tm_dumpforge_zst_version);
  cJSON_AddStringToObject(o, "source", "built_in");      /* the one a job would use: only the built-in one since 27.12.2026 */
  cJSON_AddStringToObject(o, "built_in_version", ps5tm_dumpforge_zst_version);
  const int pr = df_probe(rv, sizeof rv);
  cJSON_AddBoolToObject(o, "running", pr == 1);
  if(pr == 1) cJSON_AddStringToObject(o, "running_version", rv);
  cJSON_AddBoolToObject(o, "silent", pr < 0);            /* it takes the connection and does not answer in time: neither "it runs" nor "the app starts it" */
  cJSON_AddStringToObject(o, "project", "https://github.com/quer3q/ps5-dump-forge");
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
    ps5tm_tile_keep_away(DF_TILE_ID, "Dump Forge");
    size_t len = 0;
    char why_in[200] = "";
    unsigned char *elf = unpack_built_in(&len, why_in, sizeof why_in);     /* the built-in program, always (27.12.2026) */
    if(!elf) {
      pthread_mutex_lock(&g_lock); g_started_ms = 0; pthread_mutex_unlock(&g_lock);
      ps5tm_tile_release(DF_TILE_ID);                    /* no start, no blocker file */
      PS5TM_WARN("dumpforge_unpack", "%s", why_in);
      snprintf(msg, n, "%s", why_in);
      return -1;
    }
    const char *why = NULL;
    int rc = ps5tm_loader_inject_mem(elf, (unsigned long)len, &why);
    free(elf);
    if(rc != 0) {
      pthread_mutex_lock(&g_lock); g_started_ms = 0; pthread_mutex_unlock(&g_lock);
      ps5tm_tile_release(DF_TILE_ID);                    /* no start, no blocker file */
      snprintf(msg, n, "%s", why ? why : "Dump Forge ließ sich nicht senden.");
      return -1;
    }
    /* No label in the process list: from 0.6.4 on Dump Forge names its process "ps5-dump-forge.elf" itself (ps5/entry.c, thr_set_name). */
    PS5TM_INFO("dumpforge_start", "Dump Forge %s (in der App eingebaut) an den Payload-Lader gesendet.", ps5tm_dumpforge_zst_version);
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
  pthread_mutex_lock(&g_lock);
  const uint64_t started0 = g_started_ms;              /* a start that comes while this one waits keeps its own time (28.12.2026: it was cleared with ours) */
  pthread_mutex_unlock(&g_lock);
  /* Only one that is really gone needs no quit. One that listens and does not answer in time is there (until 28.12.2026 it counted as gone and a copy the
     app had started stayed for good); the quit with "if_idle" asks it itself whether it has work. */
  if(!force && ps5tm_dumpforge_probe() == 0) return 0;
  const char *body = force ? "{}" : "{\"if_idle\":true}";
  int st = ps5tm_lhttp(DF_PORT, "POST", "/api/quit", "application/json", body, strlen(body), 5000, NULL, NULL);
  if(st == 409) return 1;
  /* it cancels its jobs and cleans up first, and may be silent meanwhile: one that takes the connection and does not answer is still there */
  const uint64_t quit_ms = ps5tm_mono_ms();
  int still;
  while((still = ps5tm_dumpforge_probe() != 0) && ps5tm_mono_ms() - quit_ms < 30000) usleep(500 * 1000);
  pthread_mutex_lock(&g_lock);
  if(g_started_ms == started0) g_started_ms = 0;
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
   preflight ("ampr_emu is no longer bundled"), so a request for it is refused here with a sentence instead (cvpack.c refuses new ones already).
   whole_game (Dump Forge 0.7.3, 28.12.2026): the person's word that a PS4 source whose param.sfo says "update" (CATEGORY gp) is the whole game with its
   update installed ("whole_game":true: it is converted as a game). Sent only when set: an older Dump Forge is asked what it always was. */
int
ps5tm_dumpforge_job_start(const char *source, const char *output, const char *format, const char *level, int full_verify, int unpack, int whole_game,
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
    if(whole_game) cJSON_AddBoolToObject(req, "whole_game", 1);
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

/* The state of job `job` from GET /api/jobs. state: 0 running, 1 done, 2 failed; -1 when the job (or the program) cannot be found. hints, when given, takes what
   the job's log says that the person should hear (dfhints.h, 28.12.2026): the whole log is looked at every time, a sentence that is there already is not added. */
int
ps5tm_dumpforge_job_poll_hints(int job, ps5tm_dumpforge_job_t *out, ps5tm_dfhints_t *hints) {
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
      if(hints) {
        int over = 0;
        const cJSON *ln;
        cJSON_ArrayForEach(ln, log) if(cJSON_IsString(ln)) (void)ps5tm_dfhints_line(hints, ln->valuestring, &over);
        if(over) hints->more = 1;
      }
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
ps5tm_dumpforge_job_poll(int job, ps5tm_dumpforge_job_t *out) {
  return ps5tm_dumpforge_job_poll_hints(job, out, NULL);
}

int
ps5tm_dumpforge_job_cancel(int job) {
  char b[48];
  snprintf(b, sizeof b, "{\"id\":%d}", job);
  return ps5tm_lhttp(DF_PORT, "POST", "/api/cancel_job", "application/json", b, strlen(b), 10000, NULL, NULL);
}
