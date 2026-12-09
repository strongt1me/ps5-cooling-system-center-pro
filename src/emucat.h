/* PS5 Cooling & System Center - Pro: the catalog of the "Emulatoren" area, the parts that need no network (emucat.h, 09.12.2026).
 *
 * The emulators come from the ProsperoStore catalog (prosperostore.net, GPL-3.0-or-later; the way it is read and checked follows the store's own
 * source, src/catalog/catalog.cpp): manifest.json is signed with Ed25519 (manifest.sig, 64 bytes, one of two public keys), it lists the SHA-256
 * of index.json, versions.json and every apps/<id>.json, and its "sequence" never goes back. Everything that comes from the network is checked
 * here before anything of it is used: the signature, the hash of each file against the manifest, the shape of each field, the host of each
 * address. The functions are plain (no sockets, no files) so that a host test can try them (test/emustore). */
#ifndef PS5TM_EMUCAT_H
#define PS5TM_EMUCAT_H

#include <stddef.h>
#include <stdint.h>

struct cJSON;

#define EMUCAT_MAX_MANIFEST (1u << 20)
#define EMUCAT_MAX_INDEX    (8u << 20)
#define EMUCAT_MAX_DETAIL   (64u << 10)
#define EMUCAT_MAX_ICON     (256u << 10)
#define EMUCAT_MAX_ENTRIES  256              /* emulators kept from the index (42 at the time of writing) */
#define EMUCAT_MAX_ARTIFACT (4096ull << 20)  /* a download larger than this is refused whatever the catalog says */

typedef struct {
  char     id[52];               /* the record id: the title id, or title id + "-" + a suffix (apps/<id>.json) */
  char     title_id[10];         /* PPSAxxxxx */
  char     name[96];             /* cleaned (emucat_clean_text) */
  char     author[64];
  char     version[40];
  char     content_version[12];  /* "00.005.000" or "" */
  char     desc[400];            /* cleaned and shortened */
  char     icon[300];            /* https address of the small icon, checked, or "" */
  char     icon_hash[20];
  char     sandbox[10];          /* "stays", "leaves", "unclear" or "" */
  uint64_t size;                 /* of the download, bytes; 0 unknown */
} emucat_entry_t;

typedef struct {
  char     url[512];             /* of the archive: https://github.com/... */
  char     sha256[65];           /* lower case hex */
  uint64_t size;
  char     content_version[12];
  char     title_id[10];
  char     sandbox[10];
} emucat_detail_t;

/* The signature of manifest.json and its shape. 0 when one of the two keys signed `body` and the manifest is valid and its sequence is at least
   `highest`; then *sequence is set and *files (a cJSON object, path -> hex digest, the caller deletes it) holds the files this version knows.
   Else -1 with a reason in err (a sentence, "Der Katalog ließ sich nicht prüfen" for a failed signature). */
int  emucat_manifest_verify(const char *body, size_t n, const uint8_t sig[64], uint64_t highest, uint64_t *sequence, struct cJSON **files,
                            char *err, size_t en);
/* 1 when `files` lists `path` and the SHA-256 of data[0..n) is the digest listed. */
int  emucat_manifest_has(const struct cJSON *files, const char *path, const void *data, size_t n);
/* 1 when the manifest lists `path`; the digest goes to hex (65 bytes). */
int  emucat_manifest_digest(const struct cJSON *files, const char *path, char hex[65]);

/* index.json: the available entries of the category "emulators" (at most max). Returns how many, -1 when it is not an index. The date of the
   index ("generated", "2026-12-09T18:03:38Z") goes to generated (at most gn bytes), "" when it has none. */
int  emucat_parse_index(const char *json, size_t n, emucat_entry_t *out, int max, char *generated, size_t gn);
/* apps/<id>.json of one entry: the download. 0 when it is whole and belongs to `e`, else -1 with the reason. */
int  emucat_parse_detail(const char *json, size_t n, const emucat_entry_t *e, emucat_detail_t *d, char *err, size_t en);

/* A catalog text for the screen: control characters and runs of blanks become one blank, the names of other consoles' makers are left out (the app
   names none of them), the end is cut at a character boundary with "..." when it does not fit. */
void emucat_clean_text(const char *in, char *out, size_t n);

/* PPSA + 5 digits; CUSA and NPXS titles are not apps of this catalog. */
int  emucat_title_id_ok(const char *id);
/* The title id, or title id + "-" + lower case letters, digits, "-" (up to 49 bytes in all). Never a path. */
int  emucat_record_id_ok(const char *id);
/* 64 lower or upper case hex digits. */
int  emucat_hex64_ok(const char *s);

/* The address of an archive: https, github.com, port 443, printable, under 512 bytes. */
int  emucat_artifact_url_ok(const char *url);
/* Hosts a download may pass through: github.com and what GitHub redirects its release files to. https only. */
int  emucat_artifact_hop_ok(const char *host, int https);
/* Hosts the catalog is read from (prosperostore.net, its GitHub Pages mirror). https only. */
int  emucat_catalog_hop_ok(const char *host, int https);
/* The address of an icon: https, one of the catalog hosts, path /api/v1/icons/... or /ps5-homebrew-catalog/api/v1/icons/... */
int  emucat_icon_url_ok(const char *url);

/* "00.005.000" (two digits, point, three digits, point, three digits). */
int  emucat_content_version_ok(const char *v);
/* 1 when `a` is newer than `b` (both content versions; unreadable ones: 0). */
int  emucat_version_newer(const char *a, const char *b);

#endif
