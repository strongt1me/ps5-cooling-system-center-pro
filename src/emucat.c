/* PS5 Cooling & System Center - Pro: the catalog of the "Emulatoren" area, the parts that need no network (emucat.c, 09.12.2026).
 * See emucat.h. The checks follow the ProsperoStore's own catalog reader (GPL-3.0-or-later). */

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "emucat.h"
#include "sha256.h"
#include "third_party/cJSON.h"
#include "third_party/monocypher/monocypher-ed25519.h"

/* The two public keys of the catalog (catalog.cpp of the ProsperoStore, public_keys()). A signature of either one counts. */
static const char k_keys[2][65] = {
  "87391bf1698ecef101bf5e29dc8585ee5947d571e19470de7411c5d3b137b5cf",
  "509bcfab7edfb4e5ed23639488517c6ef2657c13b6b7f2bf699c8989d9b0dd7b",
};

static int
hexv(int c) {
  if(c >= '0' && c <= '9') return c - '0';
  if(c >= 'a' && c <= 'f') return c - 'a' + 10;
  if(c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static int
hex_decode(const char *hex, uint8_t *out, size_t n) {
  for(size_t i = 0; i < n; i++) {
    int a = hexv((unsigned char)hex[2 * i]), b = hexv((unsigned char)hex[2 * i + 1]);
    if(a < 0 || b < 0) return -1;
    out[i] = (uint8_t)(a << 4 | b);
  }
  return 0;
}

static void
say(char *err, size_t en, const char *s) {
  if(err && en) snprintf(err, en, "%s", s);
}

int
emucat_hex64_ok(const char *s) {
  if(!s || strlen(s) != 64) return 0;
  for(int i = 0; i < 64; i++)
    if(hexv((unsigned char)s[i]) < 0) return 0;
  return 1;
}

int
emucat_title_id_ok(const char *id) {
  if(!id || strlen(id) != 9) return 0;
  if(!strncmp(id, "CUSA", 4) || !strncmp(id, "NPXS", 4)) return 0;
  for(int i = 0; i < 4; i++)
    if(id[i] < 'A' || id[i] > 'Z') return 0;
  for(int i = 4; i < 9; i++)
    if(id[i] < '0' || id[i] > '9') return 0;
  return 1;
}

int
emucat_record_id_ok(const char *id) {
  if(!id) return 0;
  size_t n = strlen(id);
  if(n == 9) return emucat_title_id_ok(id);
  if(n < 11 || n > 9 + 1 + 39) return 0;
  char t[10];
  memcpy(t, id, 9);
  t[9] = 0;
  if(!emucat_title_id_ok(t) || id[9] != '-') return 0;
  for(size_t i = 10; i < n; i++) {
    char c = id[i];
    if(!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return 0;
  }
  return 1;
}

int
emucat_content_version_ok(const char *v) {
  if(!v || strlen(v) != 10 || v[2] != '.' || v[6] != '.') return 0;
  for(int i = 0; i < 10; i++)
    if(i != 2 && i != 6 && (v[i] < '0' || v[i] > '9')) return 0;
  return 1;
}

int
emucat_version_newer(const char *a, const char *b) {
  if(!emucat_content_version_ok(a) || !emucat_content_version_ok(b)) return 0;
  return strcmp(a, b) > 0;                       /* the same width and the same shape: the text order is the number order */
}

/* ---------------------------------------------------------------- the manifest */

int
emucat_manifest_verify(const char *body, size_t n, const uint8_t sig[64], uint64_t highest, uint64_t *sequence, cJSON **files_out, char *err, size_t en) {
  say(err, en, "Der Katalog ließ sich nicht prüfen.");
  if(!body || !sig || !n || n > EMUCAT_MAX_MANIFEST) return -1;
  int signed_ok = 0;
  for(int k = 0; k < 2; k++) {
    uint8_t pub[32];
    if(hex_decode(k_keys[k], pub, 32) != 0) return -1;
    if(crypto_ed25519_check(sig, pub, (const uint8_t *)body, n) == 0) signed_ok = 1;
  }
  if(!signed_ok) return -1;

  say(err, en, "Das Verzeichnis des Katalogs ist ungültig.");
  cJSON *root = cJSON_ParseWithLength(body, n);
  if(!root) return -1;
  const cJSON *seq = cJSON_GetObjectItemCaseSensitive(root, "sequence");
  const cJSON *files = cJSON_GetObjectItemCaseSensitive(root, "files");
  const cJSON *commit = cJSON_GetObjectItemCaseSensitive(root, "commit");
  if(!cJSON_IsNumber(seq) || !cJSON_IsObject(files) || !cJSON_IsString(commit) || strlen(commit->valuestring) > 64 ||
     seq->valuedouble < 0 || seq->valuedouble > 9007199254740992.0 || seq->valuedouble != floor(seq->valuedouble)) {
    cJSON_Delete(root);
    return -1;
  }
  uint64_t s = (uint64_t)seq->valuedouble;
  if(s < highest) {
    cJSON_Delete(root);
    say(err, en, "Ein älterer Katalog wurde abgelehnt.");
    return -1;
  }
  cJSON *keep = cJSON_CreateObject();
  if(!keep) { cJSON_Delete(root); return -1; }
  int bad = 0;
  for(const cJSON *it = files->child; it && !bad; it = it->next) {
    const char *key = it->string;
    if(!key) { bad = 1; break; }
    size_t kl = strlen(key);
    int known = !strcmp(key, "index.json") || !strcmp(key, "versions.json");
    if(!known && kl > 10 && !strncmp(key, "apps/", 5) && !strcmp(key + kl - 5, ".json")) {
      char rid[64];
      if(kl - 10 < sizeof rid) {
        memcpy(rid, key + 5, kl - 10);
        rid[kl - 10] = 0;
        known = emucat_record_id_ok(rid);
      }
    }
    if(!known) continue;                           /* a file this version does not know: passed over, so the catalog can add one */
    if(!cJSON_IsString(it) || !emucat_hex64_ok(it->valuestring)) { bad = 1; break; }
    if(cJSON_GetObjectItemCaseSensitive(files, key) != it) { bad = 1; break; }   /* the same path twice */
    char low[65];
    for(int i = 0; i < 64; i++) low[i] = (char)tolower((unsigned char)it->valuestring[i]);
    low[64] = 0;
    cJSON_AddStringToObject(keep, key, low);
  }
  cJSON_Delete(root);
  if(bad || !cJSON_GetObjectItemCaseSensitive(keep, "index.json") || !cJSON_GetObjectItemCaseSensitive(keep, "versions.json")) {
    cJSON_Delete(keep);
    return -1;
  }
  if(sequence) *sequence = s;
  *files_out = keep;
  if(err && en) err[0] = 0;
  return 0;
}

int
emucat_manifest_digest(const cJSON *files, const char *path, char hex[65]) {
  const cJSON *d = cJSON_GetObjectItemCaseSensitive(files, path);
  if(!cJSON_IsString(d) || strlen(d->valuestring) != 64) return 0;
  memcpy(hex, d->valuestring, 65);
  return 1;
}

int
emucat_manifest_has(const cJSON *files, const char *path, const void *data, size_t n) {
  char want[65];
  if(!emucat_manifest_digest(files, path, want)) return 0;
  ps5tm_sha256_t s;
  uint8_t d[32];
  char got[65];
  ps5tm_sha256_init(&s);
  ps5tm_sha256_update(&s, data, n);
  ps5tm_sha256_final(&s, d);
  ps5tm_sha256_hex(d, got);
  return !strcmp(want, got);
}

/* ---------------------------------------------------------------- texts */

/* Words the app does not use on its screens (the names of other consoles' makers). Case-insensitive, whole words; longer ones first. */
static const char *const k_banned[] = { "Nintendo Switch", "Nintendo", "Switch", "Sony", NULL };

static int
is_word_char(unsigned char c) {
  return isalnum(c) || c >= 0x80;
}

static size_t
banned_at(const char *s, size_t i) {
  if(i > 0 && is_word_char((unsigned char)s[i - 1])) return 0;
  for(int b = 0; k_banned[b]; b++) {
    size_t l = strlen(k_banned[b]);
    size_t j = 0;
    while(j < l && s[i + j] && tolower((unsigned char)s[i + j]) == tolower((unsigned char)k_banned[b][j])) j++;
    if(j == l && !is_word_char((unsigned char)s[i + l])) return l;
  }
  return 0;
}

void
emucat_clean_text(const char *in, char *out, size_t n) {
  if(!n) return;
  out[0] = 0;
  if(!in) return;
  size_t cap = n - 1, o = 0;
  int space = 0, cut = 0;
  for(size_t i = 0; in[i];) {
    size_t b = banned_at(in, i);
    if(b) { i += b; space = 1; continue; }
    unsigned char c = (unsigned char)in[i];
    if(c < 0x20 || c == 0x7f || c == ' ') { i++; space = 1; continue; }
    /* the length of this UTF-8 character; a broken one is dropped */
    size_t l = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
    if(!l) { i++; continue; }
    size_t k = 1;
    while(k < l && ((unsigned char)in[i + k] & 0xC0) == 0x80) k++;
    if(k != l) { i++; continue; }
    size_t need = l + (space && o ? 1 : 0);
    if(o + need > cap) { cut = 1; break; }
    if(space && o) out[o++] = ' ';
    space = 0;
    memcpy(out + o, in + i, l);
    o += l;
    i += l;
  }
  out[o] = 0;
  /* what the left-out words leave behind: a dash or a comma at the start or end */
  while(o && (out[o - 1] == '-' || out[o - 1] == ',' || out[o - 1] == ' ')) out[--o] = 0;
  if((unsigned char)out[0] == 0xE2 && (unsigned char)out[1] == 0x80 && ((unsigned char)out[2] == 0x93 || (unsigned char)out[2] == 0x94)) {   /* - or - at the start */
    memmove(out, out + 3, o - 2);
    o -= 3;
    while(out[0] == ' ') { memmove(out, out + 1, o); o--; }
  }
  if(cut && o + 3 <= cap) memcpy(out + o, "...", 4);
  else if(cut && cap >= 3 && o > cap - 3) {
    size_t p = cap - 3;
    while(p && ((unsigned char)out[p] & 0xC0) == 0x80) p--;
    memcpy(out + p, "...", 4);
  }
}

/* ---------------------------------------------------------------- addresses */

/* host, port and the path of an https address; 0 when it is none or has anything but printable ASCII in it. */
static int
split_https(const char *u, char *host, size_t hn, int *port, const char **path) {
  if(!u || strncmp(u, "https://", 8)) return 0;
  size_t len = strlen(u);
  if(len < 12 || len > 4096) return 0;
  for(size_t i = 0; i < len; i++) {
    unsigned char c = (unsigned char)u[i];
    if(c <= 32 || c >= 127 || c == '\\' || c == '"' || c == '<' || c == '>') return 0;
  }
  const char *h = u + 8;
  size_t e = 0;
  while(h[e] && h[e] != '/' && h[e] != '?' && h[e] != '#') e++;
  if(!h[e] || h[e] != '/') return 0;               /* a path is needed */
  char tmp[256];
  if(e == 0 || e >= sizeof tmp) return 0;
  memcpy(tmp, h, e);
  tmp[e] = 0;
  if(strchr(tmp, '@')) return 0;
  int p = 443;
  char *colon = strchr(tmp, ':');
  if(colon) {
    *colon = 0;
    p = atoi(colon + 1);
    if(p <= 0 || p > 65535) return 0;
  }
  if(!strchr(tmp, '.')) return 0;
  if(host) snprintf(host, hn, "%s", tmp);
  if(port) *port = p;
  if(path) *path = h + e;
  return 1;
}

int
emucat_artifact_hop_ok(const char *host, int https) {
  if(!https || !host) return 0;
  if(!strcasecmp(host, "github.com")) return 1;
  if(!strcasecmp(host, "release-assets.githubusercontent.com") || !strcasecmp(host, "objects.githubusercontent.com")) return 1;
  return 0;
}

int
emucat_catalog_hop_ok(const char *host, int https) {
  if(!https || !host) return 0;
  return !strcasecmp(host, "prosperostore.net") || !strcasecmp(host, "darkxex.github.io");
}

int
emucat_artifact_url_ok(const char *url) {
  char host[256];
  int port = 0;
  const char *path = NULL;
  if(!url || strlen(url) >= 512) return 0;
  if(!split_https(url, host, sizeof host, &port, &path)) return 0;
  return port == 443 && !strcasecmp(host, "github.com") && !strstr(path, "..");
}

int
emucat_icon_url_ok(const char *url) {
  char host[256];
  int port = 0;
  const char *path = NULL;
  if(!url || strlen(url) >= 300) return 0;
  if(!split_https(url, host, sizeof host, &port, &path) || port != 443 || !emucat_catalog_hop_ok(host, 1) || strstr(path, "..")) return 0;
  return !strncmp(path, "/api/v1/icons/", 14) || !strncmp(path, "/ps5-homebrew-catalog/api/v1/icons/", 35);
}

/* ---------------------------------------------------------------- index and detail */

static void
copy_str(const cJSON *o, const char *key, char *dst, size_t n, size_t maxlen) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
  dst[0] = 0;
  if(cJSON_IsString(v) && strlen(v->valuestring) <= maxlen) snprintf(dst, n, "%s", v->valuestring);
}

static void
copy_clean(const cJSON *o, const char *key, char *dst, size_t n) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
  dst[0] = 0;
  if(cJSON_IsString(v)) emucat_clean_text(v->valuestring, dst, n);
}

static void
sandbox_word(const cJSON *o, char *dst, size_t n) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, "sandbox");
  dst[0] = 0;
  if(cJSON_IsString(v) && (!strcmp(v->valuestring, "stays") || !strcmp(v->valuestring, "leaves") || !strcmp(v->valuestring, "unclear")))
    snprintf(dst, n, "%s", v->valuestring);
}

int
emucat_parse_index(const char *json, size_t n, emucat_entry_t *out, int max, char *generated, size_t gn) {
  if(generated && gn) generated[0] = 0;
  if(!json || !n || n > EMUCAT_MAX_INDEX) return -1;
  cJSON *root = cJSON_ParseWithLength(json, n);
  if(!root) return -1;
  const cJSON *apps = cJSON_GetObjectItemCaseSensitive(root, "apps");
  if(!cJSON_IsArray(apps) || cJSON_GetArraySize(apps) > 10000) { cJSON_Delete(root); return -1; }
  if(generated && gn) {
    const cJSON *g = cJSON_GetObjectItemCaseSensitive(root, "generated");
    if(cJSON_IsString(g) && strlen(g->valuestring) < 40) snprintf(generated, gn, "%.10s", g->valuestring);   /* the date only */
  }
  int count = 0;
  /* "shared" lists entries that share a title id with an earlier one; they are kept out of "apps" for the older stores and read like them */
  const cJSON *lists[2] = { apps, cJSON_GetObjectItemCaseSensitive(root, "shared") };
  for(int li = 0; li < 2; li++) {
    if(!cJSON_IsArray(lists[li])) continue;
    for(const cJSON *a = lists[li]->child; a; a = a->next) {
      if(!cJSON_IsObject(a)) continue;
      const cJSON *cat = cJSON_GetObjectItemCaseSensitive(a, "category");
      const cJSON *st = cJSON_GetObjectItemCaseSensitive(a, "status");
      if(!cJSON_IsString(cat) || strcmp(cat->valuestring, "emulators")) continue;
      if(!cJSON_IsString(st) || strcmp(st->valuestring, "available")) continue;
      if(count >= max) break;
      emucat_entry_t e;
      memset(&e, 0, sizeof e);
      char tid[64], rid[64];
      copy_str(a, "titleid", tid, sizeof tid, 63);
      copy_str(a, "id", rid, sizeof rid, 63);
      if(!emucat_title_id_ok(tid)) continue;
      /* the id of an older catalog is the title id; with an id of its own the entry is addressed by it and the console knows it by the title id */
      if(!rid[0] || !strcmp(rid, tid)) memcpy(e.id, tid, 10);
      else if(emucat_record_id_ok(rid) && !strncmp(rid, tid, 9)) memcpy(e.id, rid, strlen(rid) + 1);
      else continue;
      memcpy(e.title_id, tid, 10);
      copy_clean(a, "name", e.name, sizeof e.name);
      if(!e.name[0]) continue;
      copy_clean(a, "author", e.author, sizeof e.author);
      copy_clean(a, "version", e.version, sizeof e.version);
      copy_clean(a, "description", e.desc, sizeof e.desc);
      char cv[24];
      copy_str(a, "content_version", cv, sizeof cv, 23);
      if(emucat_content_version_ok(cv)) memcpy(e.content_version, cv, 11);
      char ic[320];
      copy_str(a, "icon_small", ic, sizeof ic, 299);
      if(emucat_icon_url_ok(ic)) memcpy(e.icon, ic, strlen(ic) + 1);
      char ih[40];
      copy_str(a, "icon_hash", ih, sizeof ih, 19);
      for(size_t i = 0; ih[i]; i++)
        if(hexv((unsigned char)ih[i]) < 0) { ih[0] = 0; break; }
      memcpy(e.icon_hash, ih, strlen(ih) + 1);
      sandbox_word(a, e.sandbox, sizeof e.sandbox);
      const cJSON *sz = cJSON_GetObjectItemCaseSensitive(a, "size");
      if(cJSON_IsNumber(sz) && sz->valuedouble >= 0 && sz->valuedouble <= (double)EMUCAT_MAX_ARTIFACT) e.size = (uint64_t)sz->valuedouble;
      int dup = 0;
      for(int i = 0; i < count; i++)
        if(!strcmp(out[i].id, e.id)) dup = 1;
      if(dup) continue;
      out[count++] = e;
    }
  }
  cJSON_Delete(root);
  return count;
}

int
emucat_parse_detail(const char *json, size_t n, const emucat_entry_t *e, emucat_detail_t *d, char *err, size_t en) {
  say(err, en, "Die Angaben zum Emulator sind ungültig.");
  if(!json || !n || n > EMUCAT_MAX_DETAIL) return -1;
  cJSON *root = cJSON_ParseWithLength(json, n);
  if(!root) return -1;
  memset(d, 0, sizeof *d);
  char tid[64], st[24], fmt[24];
  copy_str(root, "titleid", tid, sizeof tid, 63);
  copy_str(root, "status", st, sizeof st, 23);
  copy_str(root, "format", fmt, sizeof fmt, 23);
  int ok = !strcmp(tid, e->title_id) && !strcmp(st, "available") && !strcmp(fmt, "zip");
  if(!ok) { cJSON_Delete(root); say(err, en, "Die Angaben zum Emulator passen nicht zum Katalog."); return -1; }
  copy_str(root, "artifact_url", d->url, sizeof d->url, 511);
  char dig[80];
  copy_str(root, "sha256", dig, sizeof dig, 79);
  if(!emucat_artifact_url_ok(d->url)) { cJSON_Delete(root); say(err, en, "Die Download-Adresse des Emulators ist nicht zulässig."); return -1; }
  if(!emucat_hex64_ok(dig)) { cJSON_Delete(root); return -1; }
  for(int i = 0; i < 64; i++) d->sha256[i] = (char)tolower((unsigned char)dig[i]);
  d->sha256[64] = 0;
  const cJSON *sz = cJSON_GetObjectItemCaseSensitive(root, "size");
  if(!cJSON_IsNumber(sz) || sz->valuedouble < 1 || sz->valuedouble > (double)EMUCAT_MAX_ARTIFACT || sz->valuedouble != floor(sz->valuedouble)) {
    cJSON_Delete(root);
    say(err, en, "Die Größe des Emulators fehlt im Katalog.");
    return -1;
  }
  d->size = (uint64_t)sz->valuedouble;
  char cv[24];
  copy_str(root, "content_version", cv, sizeof cv, 23);
  if(emucat_content_version_ok(cv)) memcpy(d->content_version, cv, 11);
  memcpy(d->title_id, tid, 10);
  const cJSON *safety = cJSON_GetObjectItemCaseSensitive(root, "safety");
  if(cJSON_IsObject(safety)) sandbox_word(safety, d->sandbox, sizeof d->sandbox);
  cJSON_Delete(root);
  if(err && en) err[0] = 0;
  return 0;
}
