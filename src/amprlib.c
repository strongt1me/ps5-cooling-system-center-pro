/* The APR-EMU file of a game (11.10.2026): which libSceAmpr.sprx a game loads, choosing one of the versions the person
 * keeps, putting it in, taking it out, putting the game's own file back. The same for the PlayGo stub (12.10.2026,
 * libScePlayGo.sprx of drakmor's pgo_stub, store folder PlayGo): everything below holds for both, K_AMPR and K_PLAYGO say
 * where they differ.
 *
 * How ShadowMountPlus finds the file (checked at its source by the converter this follows, "PS5 Dump & Image Converter",
 * shadowmount_generation.py, and by ShadowMountPlus 1.7beta1 to 1.7beta7): first in
 * <scanpath>/backports/<TITLE_ID>/ (fakelib2, then fakelib; since beta6 also a folder that only begins with the title id,
 * "PPSA12345 Game Name": the exact name wins, else the first in byte order), then in the game (fakelib2 since 1.7beta1, then fakelib);
 * the first folder that exists wins, even an empty one, and only that one is used. Since 1.7beta14 (23.12.2026) the fakelib of the backport
 * folder and the fakelib of the game are put together, the backport's file wins where both have one of the same name; a fakelib2 still counts
 * alone. So a file put into the backport folder counts in every version, and that is where this app puts it. Folders are named exactly fakelib
 * or fakelib2. Only the name fakelib is read by every version, so that is the one this app writes; a fakelib2 beside
 * it would win from 1.7beta1 on and leave the file unused, which is why the page warns about it.
 *
 * Where it is put:
 *   game      a dump folder, an .exfat or an .ffpkg: <game>/fakelib/libSceAmpr.sprx. An image is mounted read-write
 *             through ShadowMountPlus for the job and released again (amprindex.c, the use the person allowed on 11.10.2026).
 *   backport  a compressed .ffpfsc cannot be written, so the file goes to <scanpath>/backports/<TITLE_ID>/fakelib, the
 *             game stays untouched. Because that folder hides the game's own fakelib before 1.7beta14, a new one is first given a
 *             copy of what the game's fakelib holds (read from the image, nothing mounted). A backport folder that is already
 *             there is used for every format, since it is what ShadowMountPlus reads first.
 *
 * The file the game brought itself is kept once as libSceAmpr.sprx.orig and never overwritten by a later change. A file
 * that is itself an APR-EMU (it carries "[AMPR_EMU]", true for every build of drakmor's ampr_emu, or "ampr-emu-ng <version>",
 * the mark of quer3q's fork ampr-emu-ng) or a PlayGo stub is no original and is not kept. Changing, restoring and removing never touch another file of the game.
 *
 * The versions are files in /data/PS5-Cooling-Center/AMPR_EMU, named like drakmor's release files:
 * libSceAmpr.sprx-<version>-<variant> (0.4.2.1-test-pack, 0.3.1-ng-debug ...). They are put there by the person (the
 * file manager of this app does it); each is checked for the SELF header and the APR-EMU mark before it is offered.
 * The variants with "pack" in their name (not "nopack") can read LZ4 asset packs. ShadowMountPlus can also replace the
 * file at the start of a game from /data/shadowmount/emus (update_emulators, on by default): the page says so.
 *
 * ampr-emu-ng (quer3q, GPL-3.0-or-later, wish of the user 03.11.2026) is a fork of drakmor's ampr_emu that reads the same packs (and zstd
 * ones). Its builds are kept as libSceAmpr.sprx-<version>-ng and -ng-debug, shown as "NG <version>" and listed first. The app
 * carries release 0.3.1 (06.11.2026, in place of the old 0.3.6.6 builds) and fetches a newer known release on request
 * (amprng.c). */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "imgedit.h"
#include "imgread.h"
#include "ps5tm.h"
#include "smpcfg.h"
#include "sha256.h"
#include "third_party/cJSON.h"
#include "third_party/libdeflate/libdeflate.h"

#define AL_ORIG       ".orig"
#define AL_MAX_BYTES  (4u * 1024 * 1024)
#define AL_STACK      (768 * 1024)
#ifndef AL_SM_DIR                                 /* the host test points these at folders of its own */
#define AL_SM_DIR     "/data/shadowmount"
#endif
#ifndef AL_BP_FALLBACK
#define AL_BP_FALLBACK "/data/homebrew"
#endif
#define AL_SM_CONFIG  AL_SM_DIR "/config.ini"

/* The two libraries a game can bring and this page replaces: the APR-EMU (libSceAmpr.sprx) and the PlayGo stub
   (libScePlayGo.sprx, drakmor's pgo_stub). Same folders, same rules; they differ in name, in the store folder, in the
   mark that says "this is a build of that project" and in the built-in versions. Only the APR-EMU can read LZ4 packs. */
typedef struct {
  const char             *id;           /* "ampr" or "playgo" (the page's lib=) */
  const char             *lib;          /* the file name in fakelib */
  const char             *prefix;       /* the names of the versions: <prefix><version>-<variant> */
  const char             *dir;          /* the store folder */
  const char             *old_dir;      /* the name of the first version of that folder, renamed when found, or NULL */
  const char             *mark;         /* in every build of the project */
  const char             *mark2;        /* or this one (the fork ampr-emu-ng), or NULL */
  const ps5tm_emu_blob_t *blobs;
  const unsigned         *nblobs;
} al_kind_t;

static const al_kind_t K_AMPR = { "ampr", "libSceAmpr.sprx", "libSceAmpr.sprx-", PS5TM_DATA_DIR "/AMPR_EMU", PS5TM_DATA_DIR "/ampr-emu",
                                  "[AMPR_EMU]", "ampr-emu-ng ", ps5tm_emu_blobs, &ps5tm_emu_blob_count };
static const al_kind_t K_PLAYGO = { "playgo", "libScePlayGo.sprx", "libScePlayGo.sprx-", PS5TM_DATA_DIR "/PlayGo", NULL,
                                    "playgo_stub.dat", NULL, ps5tm_playgo_blobs, &ps5tm_playgo_blob_count };

static const al_kind_t *
kind_of(const char *lib) {
  if(!lib || !lib[0] || !strcmp(lib, "ampr")) return &K_AMPR;
  if(!strcmp(lib, "playgo")) return &K_PLAYGO;
  return NULL;
}

/* ---------------------------------------------------------------- small helpers */

typedef struct {
  char     name[96];
  char     version[24];
  char     variant[40];
  int      pack, debug, valid;
  int      ng;                     /* a build of ampr-emu-ng (name ...-ng or ...-ng-<variant>) */
  int      stored;                 /* the file is in the folder AMPR_EMU */
  int      bundled;                /* the app carries this very file (same name and hash) */
  uint64_t size;
  char     sha[65];
} al_ver_t;

static int
has_mark(const uint8_t *d, size_t n, const char *mark) {
  size_t m = strlen(mark);
  if(n < m) return 0;
  for(size_t i = 0; i + m <= n; i++)
    if(d[i] == (uint8_t)mark[0] && !memcmp(d + i, mark, m)) return 1;
  return 0;
}

/* "ampr-emu-ng 0.3.1" stands in every build of the fork (checked on 0.2.0 and 0.3.1, both builds each, 03.11. and 06.11.2026) */
#define AL_NG_MARK "ampr-emu-ng "

static int
is_ng(const uint8_t *d, size_t n) {
  return has_mark(d, n, AL_NG_MARK);
}

/* A build of the APR-EMU (drakmor's or the fork) or a PlayGo stub: not what a game brings itself. */
static int
is_replacement(const uint8_t *d, size_t n) {
  return has_mark(d, n, "[AMPR_EMU]") || is_ng(d, n) || has_mark(d, n, "playgo_stub.dat");
}

/* The version an ampr-emu-ng build names after its mark ("ampr-emu-ng 0.2.0"), "" when there is none. */
static void
ng_version_of(const uint8_t *d, size_t n, char *out, size_t out_len) {
  out[0] = 0;
  size_t m = strlen(AL_NG_MARK);
  for(size_t i = 0; i + m < n; i++) {
    if(d[i] != 'a' || memcmp(d + i, AL_NG_MARK, m)) continue;
    size_t k = 0, j = i + m;
    while(j < n && k + 1 < out_len && (isdigit(d[j]) || d[j] == '.')) out[k++] = (char)d[j++];
    out[k] = 0;
    if(k && isdigit((unsigned char)out[0])) return;
    out[0] = 0;
  }
}

/* An APR-EMU with the reader of LZ4 packs: the PackedStdio builds ("pack", "debug-pack") carry the names of the two formats
   (AMPRPAK4 manifest, AMPRDAT3 volumes), the LooseStdio builds ("nopack", the 0.3 ones) do not (checked on the five built-in
   files, 15.10.2026; ampr-emu-ng 0.2.0 carries both in its two builds). By content, so that a pack build of another name or
   version counts too. */
static int
reads_packs(const uint8_t *d, size_t n) {
  return (has_mark(d, n, "[AMPR_EMU]") || is_ng(d, n)) && has_mark(d, n, "AMPRPAK4");
}

/* Does the file read zstd packs (ampr_zstd.index, AMPRZPK1)? Only the builds of ampr-emu-ng do, and they carry the magic (checked
   on 0.3.2 and 0.3.1, 06.11.2026); drakmor's runtime does not know them. */
static int
reads_zstd(const uint8_t *d, size_t n) {
  return is_ng(d, n) && has_mark(d, n, "AMPRZPK1");
}

static void
sha_of(const uint8_t *d, size_t n, char out[65]) {
  ps5tm_sha256_t s;
  uint8_t dg[32];
  ps5tm_sha256_init(&s);
  ps5tm_sha256_update(&s, d, n);
  ps5tm_sha256_final(&s, dg);
  ps5tm_sha256_hex(dg, out);
}

/* Reads a whole file of at most max bytes into memory. 0 and *data (malloc) / *len, or an errno. */
static int
slurp(const char *path, uint8_t **data, size_t *len, size_t max) {
  int fd = open(path, O_RDONLY);
  if(fd < 0) return errno ? errno : EIO;
  struct stat st;
  const int fst = fstat(fd, &st);
  if(fst != 0 || !S_ISREG(st.st_mode)) { int e = fst != 0 ? (errno ? errno : EIO) : EINVAL; close(fd); return e; }
  if((uint64_t)st.st_size > max) { close(fd); return EFBIG; }
  uint8_t *buf = malloc((size_t)st.st_size + 1);
  if(!buf) { close(fd); return ENOMEM; }
  size_t have = 0;
  while(have < (size_t)st.st_size) {
    ssize_t r = read(fd, buf + have, (size_t)st.st_size - have);
    if(r < 0 && errno == EINTR) continue;
    if(r <= 0) { int e = r < 0 ? (errno ? errno : EIO) : EIO; free(buf); close(fd); return e; }
    have += (size_t)r;
  }
  close(fd);
  *data = buf;
  *len = have;
  return 0;
}

/* tmp file, fsync, rename: a half-written file is never seen under the real name.
 * The file is a library the game loads (12.10.2026, Arkanoid): on the internal drive a file without an execute bit
 * (0644) is refused by the loader ("mount flag / attribute error", the game ends at once), while eboot.bin and the
 * files of PC tools are 0777 / 0755. So it is made 0755 whatever the umask says. */
static int
put_file_unlocked(const char *path, const uint8_t *d, size_t n) {
  char tmp[PATH_MAX];
  if(snprintf(tmp, sizeof(tmp), "%s.ps5cc-teil", path) >= (int)sizeof(tmp)) return ENAMETOOLONG;
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0755);
  if(fd < 0) return errno ? errno : EIO;
  (void)fchmod(fd, 0755);
  size_t off = 0;
  int rc = 0;
  while(off < n) {
    ssize_t w = write(fd, d + off, n - off);
    if(w < 0 && errno == EINTR) continue;
    if(w <= 0) { rc = w < 0 && errno ? errno : EIO; break; }
    off += (size_t)w;
  }
  if(!rc && fsync(fd) != 0) rc = errno ? errno : EIO;
  if(close(fd) != 0 && !rc) rc = errno ? errno : EIO;
  if(!rc && rename(tmp, path) != 0) rc = errno ? errno : EIO;
  if(rc) unlink(tmp);
  return rc;
}

/* One writer at a time (audit 11.11.2026, F-20): all of them use the same temporary name "<file>.ps5cc-teil", and two at once cut each other's file. */
static pthread_mutex_t g_put_lock = PTHREAD_MUTEX_INITIALIZER;

static int
put_file(const char *path, const uint8_t *d, size_t n) {
  pthread_mutex_lock(&g_put_lock);
  int rc = put_file_unlocked(path, d, n);
  pthread_mutex_unlock(&g_put_lock);
  return rc;
}

static void
make_writable(const char *path) {
  struct stat st;
  if(stat(path, &st) == 0 && !(st.st_mode & S_IWUSR)) chmod(path, st.st_mode | S_IWUSR);
}

static int
mkdir_p(const char *path) {
  char tmp[PATH_MAX];
  snprintf(tmp, sizeof(tmp), "%s", path);
  for(char *p = tmp + 1; *p; p++) {
    if(*p != '/') continue;
    *p = 0;
    if(mkdir(tmp, 0777) != 0 && errno != EEXIST) return errno ? errno : EIO;
    *p = '/';
  }
  if(mkdir(tmp, 0777) != 0 && errno != EEXIST) return errno ? errno : EIO;
  return 0;
}

static int
is_dir(const char *p) {
  struct stat st;
  return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static int
is_file(const char *p) {
  struct stat st;
  return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

/* "libSceAmpr.sprx-0.4.2.1-test-pack": version and variant. 0 when the name is not of that shape. */
static int
parse_name(const al_kind_t *k, const char *name, al_ver_t *v) {
  memset(v, 0, sizeof(*v));
  size_t pl = strlen(k->prefix);
  if(strncmp(name, k->prefix, pl) || strlen(name) >= sizeof(v->name)) return 0;
  const char *p = name + pl;
  size_t vl = 0;
  while(p[vl] && (isdigit((unsigned char)p[vl]) || p[vl] == '.')) vl++;
  if(vl == 0 || vl >= sizeof(v->version) || !isdigit((unsigned char)p[0]) || p[vl - 1] == '.') return 0;
  memcpy(v->version, p, vl);
  const char *var = p + vl;
  if(*var == '-') var++;
  if(strlen(var) >= sizeof(v->variant)) return 0;
  for(const char *c = var; *c; c++)
    if(!isalnum((unsigned char)*c) && *c != '-' && *c != '_' && *c != '.') return 0;
  snprintf(v->variant, sizeof(v->variant), "%s", var);
  snprintf(v->name, sizeof(v->name), "%s", name);
  v->debug = strstr(var, "debug") != NULL || (k == &K_PLAYGO && !strcmp(var, "log"));          /* writes a log */
  v->ng = k == &K_AMPR && (!strcmp(var, "ng") || !strncmp(var, "ng-", 3));
  v->pack = k == &K_AMPR && (v->ng || (strstr(var, "pack") != NULL && strstr(var, "nopack") == NULL));
  return 1;
}

/* ---------------------------------------------------------------- the versions built into the app */

static const ps5tm_emu_blob_t *
find_blob(const al_kind_t *k, const char *name) {
  for(unsigned i = 0; i < *k->nblobs; i++)
    if(!strcmp(k->blobs[i].name, name)) return &k->blobs[i];
  return NULL;
}

/* The store folder (AMPR_EMU, PlayGo): made if it is not there; the folder of the first version of this feature is renamed. */
static void
store_ready(const al_kind_t *k) {
  if(k->old_dir && !is_dir(k->dir) && is_dir(k->old_dir)) rename(k->old_dir, k->dir);
  mkdir_p(k->dir);
}

/* Puts a built-in version into the folder AMPR_EMU (unpacked, hash checked). A file of that name that is already there stays,
   whatever it holds: it is the person's. 0 or an errno with the reason in why. */
static int
materialize(const al_kind_t *k, const ps5tm_emu_blob_t *b, char *why, size_t why_len) {
  store_ready(k);
  char path[PATH_MAX];
  if(snprintf(path, sizeof(path), "%s/%s", k->dir, b->name) >= (int)sizeof(path)) return ENAMETOOLONG;
  if(is_file(path)) return 0;
  uint8_t *buf = malloc(b->size ? b->size : 1);
  if(!buf) { snprintf(why, why_len, "Kein Speicher."); return ENOMEM; }
  struct libdeflate_decompressor *dc = libdeflate_alloc_decompressor();
  size_t got = 0;
  int rc = 0;
  if(!dc || libdeflate_zlib_decompress(dc, b->z, b->z_size, buf, b->size, &got) != LIBDEFLATE_SUCCESS || got != b->size) {
    rc = EIO;
    snprintf(why, why_len, "Die mitgelieferte Datei %s ließ sich nicht entpacken.", b->name);
  } else {
    char sha[65];
    sha_of(buf, got, sha);
    if(strcmp(sha, b->sha256)) { rc = EIO; snprintf(why, why_len, "Die mitgelieferte Datei %s ist beschädigt (Prüfsumme).", b->name); }
    else {
      rc = put_file(path, buf, got);
      if(rc) snprintf(why, why_len, "%s ließ sich nicht in den Ordner %s legen: %s", b->name, strrchr(k->dir, '/') + 1, strerror(rc));
    }
  }
  if(dc) libdeflate_free_decompressor(dc);
  free(buf);
  return rc;
}

/* A built-in file unpacked and checked, for the other modules that carry built-in files (plugins.c, trace.c). */
int
ps5tm_blob_unpack(const ps5tm_emu_blob_t *b, uint8_t **data, size_t *len) {
  uint8_t *buf = malloc(b->size ? b->size : 1);
  if(!buf) return ENOMEM;
  struct libdeflate_decompressor *dc = libdeflate_alloc_decompressor();
  size_t got = 0;
  int rc = 0;
  if(!dc || libdeflate_zlib_decompress(dc, b->z, b->z_size, buf, b->size, &got) != LIBDEFLATE_SUCCESS || got != b->size) rc = EIO;
  else {
    char sha[65];
    sha_of(buf, got, sha);
    if(strcmp(sha, b->sha256)) rc = EIO;
  }
  if(dc) libdeflate_free_decompressor(dc);
  if(rc) { free(buf); return rc; }
  *data = buf;
  *len = got;
  return 0;
}

int
ps5tm_put_lib_file(const char *path, const uint8_t *d, size_t n) {
  return put_file(path, d, n);
}

/* Reads one store file: its mark, size and hash. 1 when it can be offered. */
static int
read_version(const al_kind_t *k, const char *name, al_ver_t *v) {
  if(!parse_name(k, name, v)) return 0;
  char path[PATH_MAX];
  snprintf(path, sizeof(path), "%s/%s", k->dir, name);
  uint8_t *d = NULL;
  size_t n = 0;
  if(slurp(path, &d, &n, AL_MAX_BYTES) != 0) return 0;
  v->size = n;
  sha_of(d, n, v->sha);
  /* SELF magic 4F 15 3D 1D, and the mark of every APR-EMU build */
  v->valid = n > 0x100 && d[0] == 0x4F && d[1] == 0x15 && d[2] == 0x3D && d[3] == 0x1D &&
             (has_mark(d, n, k->mark) || (k->mark2 && has_mark(d, n, k->mark2)));
  if(v->ng) v->pack = reads_packs(d, n);                 /* a fork build: what it reads, by content */
  v->stored = 1;
  const ps5tm_emu_blob_t *b = find_blob(k, name);
  v->bundled = b && !strcmp(b->sha256, v->sha);
  free(d);
  return 1;
}

static int
ver_cmp_num(const char *a, const char *b) {
  while(*a || *b) {
    unsigned long x = strtoul(a, (char **)&a, 10), y = strtoul(b, (char **)&b, 10);
    if(x != y) return x < y ? -1 : 1;
    if(*a == '.') a++;
    if(*b == '.') b++;
  }
  return 0;
}

static int
cmp_ver(const void *pa, const void *pb) {
  const al_ver_t *a = pa, *b = pb;
  if(a->ng != b->ng) return a->ng ? -1 : 1;             /* the fork first, it is the newer line */
  int c = ver_cmp_num(b->version, a->version);          /* newest first */
  if(c) return c;
  return strcmp(a->variant, b->variant);
}

/* All versions: the files of the folder AMPR_EMU and those built into the app that are not in the folder yet, newest first.
   The caller frees *out. */
static size_t
list_versions_all(const al_kind_t *k, al_ver_t **out) {
  *out = NULL;
  store_ready(k);
  size_t n = 0, cap = 16 + *k->nblobs;
  al_ver_t *v = malloc(cap * sizeof(*v));
  if(!v) return 0;
  DIR *d = opendir(k->dir);
  struct dirent *e;
  while(d && (e = readdir(d)) != NULL) {
    if(e->d_name[0] == '.') continue;
    al_ver_t x;
    if(!read_version(k, e->d_name, &x)) continue;
    if(n == cap) {
      al_ver_t *nv = realloc(v, cap * 2 * sizeof(*v));
      if(!nv) break;                       /* cap stays what v really holds */
      v = nv;
      cap *= 2;
    }
    v[n++] = x;
  }
  if(d) closedir(d);
  for(unsigned i = 0; i < *k->nblobs; i++) {
    const ps5tm_emu_blob_t *b = &k->blobs[i];
    int have = 0;
    for(size_t j = 0; j < n; j++) if(!strcmp(v[j].name, b->name)) { have = 1; break; }
    if(have || n == cap) continue;
    al_ver_t x;
    if(!parse_name(k, b->name, &x)) continue;
    x.valid = 1;
    x.bundled = 1;
    x.stored = 0;
    x.size = b->size;
    snprintf(x.sha, sizeof(x.sha), "%s", b->sha256);
    v[n++] = x;
  }
  if(n) qsort(v, n, sizeof(*v), cmp_ver);
  *out = v;
  return n;
}

/* NOTE: when a build stops carrying a version, add the SHA-256 of its two files here.
   SHA-256 of the ampr-emu-ng files that earlier versions of the app carried (0.3.2 to 0.5.1): such a file in the folder came from the app, even though it is no
   longer built in and no ledger names it (the app of that time copied it into the folder when the person chose "put the carried versions into the folder"). */
static const char *const NG_EARLIER_SHA[] = {
  "9a8f553a68d4e6e6be11bd9f8d5519b5faa68560761881966abff1dd65bf19f7", "5e4f1fcbfb83c9beb06d892dcd807a7f077bd54aa57cefa1d712b6f067ddae5d",
  "1c1051f91bc7cba19b15362b2b832114b53a4c3d6193f50c90fdf1ae5d78d268", "1ae61d604fd2da60728175a37f700a1283a8ceb0c36e6f28770ab663215ab364",
  "7d1bb260f954b755ed687733e52ccfa38c31440a9b88a6fbba5b3b75e08bfa26", "717299ddd8122716ba11c89e03cc56d05207d0cae2ef898da8a9a65536640997",
  "998f2029b250d954725f864b57f2eee72aefbfb88054a3f1c3df550d4d6c8261", "a76c0336d667b486ba1a30b43a23281563dc323a20589cb28bc2454a70af581b",
  "8320eb65c16565f42031b9d88b15a447039f0fd7e5694faf5f1cb84cafdba218", "d27f7c58a92da9807366db5d15423ef19257ad06df3b78ea0d0fbaea3ce664f6",
  "9c7c41b3216bc4f877d67e3c2e5c9c8f9ffabdd5065f4f3fe0dd98fa7228386f", "f82e26aa9306f142a4120eb1ab70c52403a840b8441f136ec88ce19f2c7f97a2",   /* 0.4.1 */
  "7379e49953d8f14f26b45ff06a863ecea56aa90a60ba3d5a375f61c52618a174", "3b8c5c6fc6c168d75298231fb8a0a5ff7c26d582ba9f80e1e45bdab0d9f3306c",   /* 0.5.0 */
  "7ca61afc444f0b44d2f005506dde16cb43e74dae4b1e045323b291b8db1c3d5d", "b7b269f5f6ac0f60e414a7057087f077a73e6e7bbede89f6923d54301d277d30",   /* 0.5.1 */
};

static int
ng_was_carried(const char *sha) {
  for(size_t i = 0; i < sizeof(NG_EARLIER_SHA) / sizeof(NG_EARLIER_SHA[0]); i++)
    if(!strcmp(NG_EARLIER_SHA[i], sha)) return 1;
  return 0;
}

/* An ampr-emu-ng file that an earlier version of the app carried and that this one no longer carries (v1.86.2): it is not offered any more and the app deletes it at its start. */
static int
ng_retired(const al_ver_t *v) {
  return v->ng && v->valid && v->stored && !v->bundled && ng_was_carried(v->sha);
}

/* What the person is offered: of the builds of ampr-emu-ng only the two newest versions (15.11.2026, wish of the user: a newer one comes on top, the
   oldest drops out). The list is sorted, the fork first, newest first. */
static size_t
list_versions(const al_kind_t *k, al_ver_t **out) {
  size_t n = list_versions_all(k, out);
  if(k != &K_AMPR || !n) return n;
  al_ver_t *v = *out;
  size_t w = 0;
  int distinct = 0;
  char last[sizeof(v[0].version)] = "";
  for(size_t i = 0; i < n; i++) {
    if(ng_retired(&v[i])) continue;              /* a version that is no longer carried is not offered (the app deletes its file at the start) */
    if(v[i].ng && v[i].valid) {                  /* a broken file takes no place of a good version */
      if(strcmp(v[i].version, last)) { distinct++; snprintf(last, sizeof(last), "%s", v[i].version); }
      if(distinct > 2) continue;
    }
    if(w != i) v[w] = v[i];
    w++;
  }
  return w;
}

/* Names of the ampr-emu-ng files the app put into the folder itself (fetched from GitHub): only those are deleted when a version drops out. */
#define NG_LEDGER PS5TM_DATA_DIR "/AMPR_EMU/.fetched"

int
ps5tm_amprlib_ng_note(const char *name) {
  FILE *f = fopen(NG_LEDGER, "a");
  if(!f) return errno ? errno : EIO;
  int rc = fprintf(f, "%s\n", name) < 0 ? EIO : 0;
  if(fclose(f) != 0) rc = EIO;
  return rc;
}

static int
ng_ledger_has(const char *name) {
  uint8_t *d = NULL;
  size_t n = 0;
  if(slurp(NG_LEDGER, &d, &n, 64 * 1024) != 0) return 0;
  size_t l = strlen(name);
  int found = 0;
  for(size_t i = 0; i + l <= n && !found; i++)
    if((i == 0 || d[i - 1] == '\n') && !memcmp(d + i, name, l) && (i + l == n || d[i + l] == '\n')) found = 1;
  free(d);
  return found;
}

/* The files of builds that dropped out of the two newest, or are retired, and that the app itself put into the folder (carried files, earlier carried ones, fetched ones).
   The number removed. Called at the start of the app and after a version was loaded. */
unsigned
ps5tm_amprlib_ng_prune(void) {
  al_ver_t *v = NULL;
  size_t n = list_versions_all(&K_AMPR, &v);
  char keep1[sizeof(v[0].version)] = "", keep2[sizeof(v[0].version)] = "";
  for(size_t i = 0; i < n; i++) {
    if(!v[i].ng || !v[i].valid || ng_retired(&v[i])) continue;
    if(!keep1[0]) snprintf(keep1, sizeof(keep1), "%s", v[i].version);
    else if(!keep2[0] && strcmp(v[i].version, keep1)) snprintf(keep2, sizeof(keep2), "%s", v[i].version);
  }
  unsigned removed = 0;
  for(size_t i = 0; i < n; i++) {
    if(!v[i].ng || !v[i].valid || !v[i].stored) continue;
    if(!ng_retired(&v[i]) && (!strcmp(v[i].version, keep1) || !strcmp(v[i].version, keep2))) continue;
    if(!v[i].bundled && !ng_retired(&v[i]) && !ng_ledger_has(v[i].name)) continue;       /* a file of the person's own stays */
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", K_AMPR.dir, v[i].name);
    if(unlink(path) == 0) removed++;
  }
  free(v);
  return removed;
}

/* The newest ampr-emu-ng build offered (the plain one, not the debug one): its file name and version. 1, or 0 when there is none. */
int
ps5tm_amprlib_ng_newest(char *name, size_t nn, char *ver, size_t vn) {
  al_ver_t *v = NULL;
  size_t n = list_versions(&K_AMPR, &v);
  int found = 0;
  for(size_t i = 0; i < n && !found; i++) {
    if(!v[i].ng || !v[i].valid || v[i].debug) continue;
    if(name && nn) snprintf(name, nn, "%s", v[i].name);
    if(ver && vn) snprintf(ver, vn, "%s", v[i].version);
    found = 1;
  }
  free(v);
  return found;
}

static const al_ver_t *
find_by_sha(const al_ver_t *v, size_t n, const char *sha) {
  for(size_t i = 0; i < n; i++)
    if(v[i].valid && !strcmp(v[i].sha, sha)) return &v[i];
  return NULL;
}

/* "0.4.2.1 test-pack"; a fork build "NG 0.3.1" or "NG 0.3.1 debug" */
static void
label_of(const al_ver_t *v, char *out, size_t n) {
  if(v->ng) {
    const char *rest = v->variant + 2;
    if(*rest == '-') rest++;
    snprintf(out, n, "NG %s%s%s", v->version, rest[0] ? " " : "", rest);
    return;
  }
  /* the build without pack support goes by its version alone ("0.4.2.1" for libSceAmpr.sprx-0.4.2.1-test-nopack; the list says
     "ohne Paketunterstützung" beside it, 10.11.2026, wish of the user) */
  if(strstr(v->variant, "nopack")) {
    snprintf(out, n, "%s", v->version);
    return;
  }
  snprintf(out, n, "%s%s%s", v->version, v->variant[0] ? " " : "", v->variant);
}

/* ---------------------------------------------------------------- ShadowMountPlus settings that matter here */

typedef struct {
  int         present;
  int         update_emulators;
  char        path[300];
  int         format;          /* PS5TM_SMPFMT_*: what the config.ini is in */
  int         mode;            /* PS5TM_SMP_*: the version of ShadowMountPlus the person named */
  char        version[8];      /* the setting smp_version as saved ("" = not asked yet) */
  const char *key;             /* update_emulators or update_enabled: the line this app reads and changes (never NULL) */
  const char *warning;         /* "" or a sentence when the named version and the file do not fit (never NULL) */
} al_emus_t;

static void
read_emus(const al_kind_t *k, al_emus_t *e) {
  memset(e, 0, sizeof(*e));
  e->update_emulators = 1;                                   /* the default of ShadowMountPlus */
  ps5tm_config_smp_version(e->version, sizeof(e->version));
  e->mode = ps5tm_smpcfg_mode_of(e->version);
  e->format = PS5TM_SMPFMT_NONE;
  snprintf(e->path, sizeof(e->path), "%s/emus/%s", AL_SM_DIR, k->lib);
  uint8_t *d = NULL;
  size_t n = 0;
  if(slurp(AL_SM_CONFIG, &d, &n, 256 * 1024) == 0) {
    d[n] = 0;
    ps5tm_smpcfg_t c;                                        /* the flat file of ShadowMountPlus up to 1.7beta11 and the sectioned one (v2) from 1.7beta12 (smpcfg.c) */
    ps5tm_smpcfg_parse((const char *)d, n, &c);
    e->format = ps5tm_smpcfg_format((const char *)d, n);
    e->update_emulators = c.update_emulators;
    if(c.emulators_path[0]) {
      size_t m = strlen(c.emulators_path);
      if(c.emulators_path[m - 1] == '/') c.emulators_path[m - 1] = 0;
      snprintf(e->path, sizeof(e->path), "%s/%s", c.emulators_path, k->lib);
    }
    free(d);
  }
  e->present = is_file(e->path);
  e->key = ps5tm_smpcfg_key(e->format, e->mode);
  e->warning = ps5tm_smpcfg_mismatch(e->format, e->mode);
}

static void
add_emus_info(cJSON *e, const al_emus_t *em) {
  cJSON_AddStringToObject(e, "key", em->key);
  cJSON_AddStringToObject(e, "format", em->format == PS5TM_SMPFMT_V2 ? "v2" : em->format == PS5TM_SMPFMT_FLAT ? "flat" : "none");
  cJSON_AddStringToObject(e, "smp_version", em->version);
  cJSON_AddStringToObject(e, "warning", em->warning);
}

/* The person said yes to "switch off the automatic fakelib update of ShadowMountPlus" (06.11.2026): update_emulators=0 goes
   into its config.ini (smpcfg.c: only that line, the rest of the file as it was, the old file kept once as .ps5cc-bak).
   ShadowMountPlus takes it up from its file (newer ones at once, older ones at the latest with their next start).
   0 on success, else an errno with the reason in why. */
int
ps5tm_amprlib_smp_update(int enabled, char *why, size_t why_len) {
  al_emus_t em;
  read_emus(&K_AMPR, &em);                                   /* the named version decides for a file that says nothing */
  return ps5tm_smpcfg_set_update(AL_SM_CONFIG, enabled, em.mode, why, why_len);
}

void
ps5tm_amprlib_smp_info(cJSON *o) {
  al_emus_t em;
  read_emus(&K_AMPR, &em);
  add_emus_info(o, &em);
}

const char *
ps5tm_amprlib_smp_key(void) {
  al_emus_t em;
  read_emus(&K_AMPR, &em);
  return em.key;
}

/* Is the automatic fakelib update of ShadowMountPlus on (its default)? */
int
ps5tm_amprlib_smp_update_on(void) {
  al_emus_t em;
  read_emus(&K_AMPR, &em);
  return em.update_emulators;
}

/* ---------------------------------------------------------------- a big stack for the image reader */

typedef struct { void *(*fn)(void *); void *arg; } big_t;

static void *
big_main(void *p) {
  big_t *b = p;
  b->fn(b->arg);
  return NULL;
}

static int
run_big(void *(*fn)(void *), void *arg) {
  big_t b = { fn, arg };
  pthread_t th;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setstacksize(&at, AL_STACK);
  int rc = pthread_create(&th, &at, big_main, &b);
  pthread_attr_destroy(&at);
  if(rc != 0) return -1;
  pthread_join(th, NULL);
  return 0;
}

/* ---------------------------------------------------------------- what is in a game, and where a change goes */

typedef struct {
  const al_kind_t *k;
  ps5tm_libdel_t li;
  int      folder;                 /* the game is a folder */
  int      readable;               /* the content could be looked at */
  int      lib_present, lib_emu, lib_packs, has_orig, fakelib_dir, fakelib2, packed, packed_zstd;
  uint64_t lib_size;
  char     lib_sha[65];
  char     lib_ng[16];             /* the version of an ampr-emu-ng build, "" when it is none */
  char     scanpath[256];
  char     bp_dir[300];            /* <scanpath>/backports/<id>[ suffix] that exists, or the one that would be made */
  int      bp_exists, bp_fakelib, bp_fakelib2, bp_lib_present, bp_lib_emu, bp_lib_packs, bp_has_orig;
  char     bp_sha[65];
  char     bp_ng[16];
  uint64_t bp_lib_size;
  char     place[10];              /* "game", "backport" or "" */
  char     why[240];
  char     prefer[10];             /* "backport" or "game" when the person chose the place, else "" */
  int      forced;                 /* the place is no choice: a backport folder is there already, or the image is a compressed .ffpfsc */
  char     reason[12];             /* why the place is the backport folder: "existing", "compressed" or "chosen"; else "" */
  int      opt_game, opt_backport; /* each of the two places is possible */
  char     why_game[200], why_backport[200];   /* why one is not (empty when it is) */
} al_probe_t;

/* The backport folder has a fakelib without this library, and ShadowMountPlus (1.7beta14 on) takes the one from the game's own fakelib then;
   so does Kraken Mount (0.6.3 on) for a game it plays itself. */
static int
game_lib_counts(const al_probe_t *p) {
  return p->bp_exists && p->bp_fakelib && !p->bp_fakelib2 && !p->bp_lib_present && p->lib_present &&
         (p->li.kraken_held ? ps5tm_kraken_merges_fakelib() : ps5tm_smp_merges_fakelib());
}

static void
parent_of(const char *path, char *out, size_t n) {
  snprintf(out, n, "%s", path);
  char *s = strrchr(out, '/');
  if(s && s != out) *s = 0;
}

static void
probe_backport(al_probe_t *p, const char *id) {
  const char *roots[2] = { p->scanpath, AL_BP_FALLBACK };
  snprintf(p->bp_dir, sizeof(p->bp_dir), "%s/backports/%s", p->scanpath, id);
  for(int i = 0; i < 2; i++) {
    char found[300];
    if(!ps5tm_backport_dir(roots[i], id, found, sizeof(found))) continue;
    snprintf(p->bp_dir, sizeof(p->bp_dir), "%s", found);
    p->bp_exists = 1;
    break;
  }
  if(!p->bp_exists) return;
  char f[PATH_MAX];
  snprintf(f, sizeof(f), "%s/fakelib", p->bp_dir);
  p->bp_fakelib = is_dir(f);
  snprintf(f, sizeof(f), "%s/fakelib2", p->bp_dir);
  p->bp_fakelib2 = is_dir(f);
  snprintf(f, sizeof(f), "%s/fakelib/%s", p->bp_dir, p->k->lib);
  uint8_t *d = NULL;
  size_t n = 0;
  if(slurp(f, &d, &n, AL_MAX_BYTES) == 0) {
    p->bp_lib_present = 1;
    p->bp_lib_emu = is_replacement(d, n);
    p->bp_lib_packs = reads_packs(d, n);
    p->bp_lib_size = n;
    sha_of(d, n, p->bp_sha);
    ng_version_of(d, n, p->bp_ng, sizeof(p->bp_ng));
    free(d);
  }
  snprintf(f, sizeof(f), "%s/fakelib/%s" AL_ORIG, p->bp_dir, p->k->lib);
  p->bp_has_orig = is_file(f);
}

/* the reading half, on a big stack (an image goes through imgread.c) */
static void *
probe_thread(void *arg) {
  al_probe_t *p = arg;
  uint8_t *d = NULL;
  size_t n = 0;
  if(p->folder) {
    char f[PATH_MAX];
    snprintf(f, sizeof(f), "%s/fakelib", p->li.path);
    p->fakelib_dir = is_dir(f);
    snprintf(f, sizeof(f), "%s/fakelib2", p->li.path);
    p->fakelib2 = is_dir(f);
    snprintf(f, sizeof(f), "%s/ampr_assets.index", p->li.path);
    p->packed = p->k == &K_AMPR && is_file(f);
    snprintf(f, sizeof(f), "%s/ampr_zstd.index", p->li.path);
    p->packed_zstd = p->k == &K_AMPR && is_file(f);
    snprintf(f, sizeof(f), "%s/fakelib/%s", p->li.path, p->k->lib);
    if(slurp(f, &d, &n, AL_MAX_BYTES) == 0) {
      p->lib_present = 1; p->lib_emu = is_replacement(d, n); p->lib_packs = reads_packs(d, n); p->lib_size = n; sha_of(d, n, p->lib_sha);
      ng_version_of(d, n, p->lib_ng, sizeof(p->lib_ng));
      free(d);
    }
    snprintf(f, sizeof(f), "%s/fakelib/%s" AL_ORIG, p->li.path, p->k->lib);
    p->has_orig = is_file(f);
    p->readable = 1;
    return NULL;
  }
  imgr_t *r = imgr_open(p->li.path, NULL, 0);
  if(!r) return NULL;
  p->readable = 1;
  uint8_t probe[1];
  p->fakelib_dir = imgr_list(r, "/fakelib", NULL, NULL) == 0;
  p->fakelib2 = imgr_list(r, "/fakelib2", NULL, NULL) == 0;
  p->packed = p->k == &K_AMPR && imgr_pread(r, "/ampr_assets.index", 0, probe, 1) >= 0;
  p->packed_zstd = p->k == &K_AMPR && imgr_pread(r, "/ampr_zstd.index", 0, probe, 1) >= 0;
  char ip[160];
  snprintf(ip, sizeof(ip), "/fakelib/%s" AL_ORIG, p->k->lib);
  p->has_orig = imgr_pread(r, ip, 0, probe, 1) >= 0;
  d = malloc(AL_MAX_BYTES);
  if(d) {
    snprintf(ip, sizeof(ip), "/fakelib/%s", p->k->lib);
    long got = imgr_pread(r, ip, 0, d, AL_MAX_BYTES);
    if(got >= 0) {
      p->lib_present = 1; p->lib_emu = is_replacement(d, (size_t)got); p->lib_packs = reads_packs(d, (size_t)got); p->lib_size = (uint64_t)got;
      sha_of(d, (size_t)got, p->lib_sha);
      ng_version_of(d, (size_t)got, p->lib_ng, sizeof(p->lib_ng));
    }
    free(d);
  }
  imgr_close(r);
  return NULL;
}

/* Fills the probe for a title. 0, or -1 when the title is not on the list. */
static int
probe_game(const al_kind_t *k, const char *id, const char *prefer, al_probe_t *p) {
  memset(p, 0, sizeof(*p));
  p->k = k;
  if(prefer && (!strcmp(prefer, "backport") || !strcmp(prefer, "game"))) snprintf(p->prefer, sizeof(p->prefer), "%s", prefer);
  if(!id || ps5tm_library_delete_info(id, &p->li) != 0) return -1;
  p->folder = !strcmp(p->li.format, "folder");
  int image = !p->folder && strcmp(p->li.format, "pkg") && p->li.path[0] == '/';
  if(!p->folder && !image) {
    snprintf(p->why, sizeof(p->why), "%s", !strcmp(p->li.format, "pkg") ? "Installierte Spiele (PKG) haben keinen Spielordner, in den die Datei käme."
                                           : p->li.kraken_pkg ? PS5TM_KRAKEN_WHY(p->li.kraken_pkg)
                                                                       : "Wo die Spieldaten liegen, ist nicht bekannt.");
    return 0;
  }
  parent_of(p->li.path, p->scanpath, sizeof(p->scanpath));
  if(run_big(probe_thread, p) != 0) { snprintf(p->why, sizeof(p->why), "Das Spiel lässt sich gerade nicht lesen."); return 0; }
  probe_backport(p, id);
  if(!p->readable && !p->folder) { snprintf(p->why, sizeof(p->why), "Das Abbild lässt sich nicht lesen."); return 0; }
  /* The two places a change can go (19.11.2026: the person may choose for an image; before, the backport folder was used only for a
     compressed .ffpfsc and where one was there already). A game folder is changed in place. */
  const int compressed = !strcmp(p->li.format, "ffpfsc");
  /* a backport folder decides only when it has a fakelib (or fakelib2): without one ShadowMountPlus reads the game's own (README 1.7beta12),
     and since 05.12.2026 a folder may hold only the AMPR index of an image (amprindex.c) */
  const int bp_libs = p->bp_exists && (p->bp_fakelib || p->bp_fakelib2);
  p->forced = bp_libs || compressed;
  /* a game folder with a backport fakelib beside it is no exception: that one wins, so the file goes there (from 19.11. to 23.12.2026 such a game
     could not be changed at all, with "Ein Spielordner wird direkt geändert") */
  if(p->folder && !bp_libs) snprintf(p->why_backport, sizeof(p->why_backport), "Ein Spielordner wird direkt geändert, ein Backport-Ordner ist dafür nicht nötig.");
  else if(p->bp_exists && p->bp_fakelib2) snprintf(p->why_backport, sizeof(p->why_backport), "Im Backport-Ordner liegt ein fakelib2: ShadowMountPlus liest nur dieses, eine Datei in fakelib bliebe ungenutzt. Zuerst fakelib2 entfernen.");
  else if(!p->bp_exists && p->fakelib2) snprintf(p->why_backport, sizeof(p->why_backport), "Das Abbild enthält ein fakelib2; ein Backport-Ordner würde es verdecken. Zuerst entpacken.");
  else if(!p->forced && !p->li.smp) snprintf(p->why_backport, sizeof(p->why_backport), "Nur für Abbilder, die ShadowMountPlus verwaltet.");
  p->opt_backport = !p->why_backport[0];
  if(compressed) snprintf(p->why_game, sizeof(p->why_game), "Ein komprimiertes Abbild (.ffpfsc) lässt sich nicht beschreiben.");
  else if(bp_libs) snprintf(p->why_game, sizeof(p->why_game), "Im Backport-Ordner liegt schon eine fakelib: ShadowMountPlus liest zuerst diese, eine Datei im Abbild bliebe ungenutzt.");
  else if(!p->folder && !p->li.smp) snprintf(p->why_game, sizeof(p->why_game), "Nur für Abbilder, die ShadowMountPlus verwaltet.");
  else if(!p->folder && !ps5tm_smp_available(NULL, 0)) snprintf(p->why_game, sizeof(p->why_game), "ShadowMountPlus antwortet gerade nicht.");
  p->opt_game = !p->why_game[0];
  /* where a change goes */
  if(p->forced) {
    snprintf(p->place, sizeof(p->place), "backport");
    snprintf(p->reason, sizeof(p->reason), "%s", p->bp_exists ? "existing" : "compressed");
    snprintf(p->why, sizeof(p->why), "%s", p->why_backport);
  } else if(!strcmp(p->prefer, "backport") && p->opt_backport) {
    snprintf(p->place, sizeof(p->place), "backport");
    snprintf(p->reason, sizeof(p->reason), "chosen");
  } else {
    snprintf(p->place, sizeof(p->place), "game");
    snprintf(p->why, sizeof(p->why), "%s", p->why_game);
  }
  return 0;
}

/* ---------------------------------------------------------------- the page: versions and state */

struct cJSON *
ps5tm_amprlib_versions(const char *lib) {
  const al_kind_t *k = kind_of(lib);
  if(!k) return NULL;
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "lib", k->id);
  cJSON_AddStringToObject(o, "dir", k->dir);
  cJSON *arr = cJSON_AddArrayToObject(o, "versions");
  al_ver_t *v = NULL;
  size_t n = list_versions(k, &v);                             /* also makes the folder, so that the page can upload into it */
  for(size_t i = 0; i < n; i++) {
    cJSON *e = cJSON_CreateObject();
    char lab[80];
    label_of(&v[i], lab, sizeof(lab));
    cJSON_AddStringToObject(e, "name", v[i].name);
    cJSON_AddStringToObject(e, "label", lab);
    cJSON_AddStringToObject(e, "version", v[i].version);
    cJSON_AddStringToObject(e, "variant", v[i].variant);
    cJSON_AddNumberToObject(e, "size", (double)v[i].size);
    cJSON_AddStringToObject(e, "sha256", v[i].sha);
    cJSON_AddBoolToObject(e, "pack", v[i].pack);
    cJSON_AddBoolToObject(e, "debug", v[i].debug);
    cJSON_AddBoolToObject(e, "valid", v[i].valid);
    cJSON_AddBoolToObject(e, "ng", v[i].ng);
    cJSON_AddStringToObject(e, "family", v[i].ng ? "ampr-emu-ng" : k == &K_AMPR ? "ampr_emu" : "pgo_stub");
    cJSON_AddBoolToObject(e, "stored", v[i].stored);
    cJSON_AddBoolToObject(e, "bundled", v[i].bundled);
    cJSON_AddItemToArray(arr, e);
  }
  free(v);
  if(k == &K_AMPR) ps5tm_amprng_json(o);                       /* the release of ampr-emu-ng the app can fetch */
  al_emus_t em;
  read_emus(k, &em);
  cJSON *e = cJSON_AddObjectToObject(o, "emus");
  cJSON_AddStringToObject(e, "path", em.path);
  cJSON_AddBoolToObject(e, "present", em.present);
  cJSON_AddBoolToObject(e, "update_emulators", em.update_emulators);
  add_emus_info(e, &em);
  return o;
}

/* The built-in versions put into the folder AMPR_EMU, those that are not there yet. The versions JSON, with "installed". */
struct cJSON *
ps5tm_amprlib_install_bundled(const char *lib, char *why, size_t why_len) {
  if(why && why_len) why[0] = 0;
  const al_kind_t *k = kind_of(lib);
  if(!k) { snprintf(why, why_len, "Unbekannte Bibliothek."); return NULL; }
  unsigned put = 0;
  al_ver_t *offered = NULL;
  size_t noff = list_versions(k, &offered);                    /* an old ampr-emu-ng build that dropped out is not put back */
  for(unsigned i = 0; i < *k->nblobs; i++) {
    const ps5tm_emu_blob_t *b = &k->blobs[i];
    char path[PATH_MAX];
    int listed = 0;
    for(size_t j = 0; j < noff && !listed; j++) listed = !strcmp(offered[j].name, b->name);
    if(!listed) continue;
    store_ready(k);
    snprintf(path, sizeof(path), "%s/%s", k->dir, b->name);
    if(is_file(path)) continue;
    int rc = materialize(k, b, why, why_len);
    if(rc) { free(offered); return NULL; }
    put++;
  }
  free(offered);
  cJSON *o = ps5tm_amprlib_versions(lib);
  cJSON_AddNumberToObject(o, "installed", put);
  return o;
}

struct cJSON *
ps5tm_amprlib_state(const char *lib, const char *id, const char *prefer, int *http) {
  *http = 200;
  const al_kind_t *k = kind_of(lib);
  if(!k) { *http = 400; return NULL; }
  al_probe_t *p = calloc(1, sizeof(*p));
  if(!p) { *http = 500; return NULL; }
  if(probe_game(k, id, prefer, p) != 0) { free(p); *http = 404; return NULL; }
  al_ver_t *vers = NULL;
  size_t nv = list_versions(k, &vers);
  free(vers);
  size_t nall = list_versions_all(k, &vers);                   /* what is built into a game is found even when its version dropped out of the offer */
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "lib", k->id);
  cJSON_AddStringToObject(o, "id", id);
  cJSON_AddStringToObject(o, "name", p->li.name);
  cJSON_AddStringToObject(o, "format", p->li.format);
  cJSON_AddStringToObject(o, "place", p->place);
  /* where a change can go: place_forced = no choice (a backport folder is there, or a compressed image); place_choice = the person may pick
     one of the two for this image; place_options says for each why it is not possible (the page offers only what is) */
  cJSON_AddBoolToObject(o, "place_forced", p->forced);
  cJSON_AddBoolToObject(o, "place_choice", !p->forced && !p->folder && p->opt_backport);
  if(p->reason[0]) cJSON_AddStringToObject(o, "place_reason", p->reason);
  cJSON *po = cJSON_AddObjectToObject(o, "place_options");
  cJSON *og = cJSON_AddObjectToObject(po, "game");
  cJSON_AddBoolToObject(og, "ok", p->opt_game);
  if(p->why_game[0]) cJSON_AddStringToObject(og, "why", p->why_game);
  cJSON *ob = cJSON_AddObjectToObject(po, "backport");
  cJSON_AddBoolToObject(ob, "ok", p->opt_backport);
  if(p->why_backport[0]) cJSON_AddStringToObject(ob, "why", p->why_backport);
  cJSON_AddStringToObject(o, "game_path", p->li.path);
  cJSON_AddBoolToObject(o, "can_change", p->place[0] && !p->why[0] && p->readable);
  if(p->why[0]) cJSON_AddStringToObject(o, "why", p->why);
  cJSON_AddBoolToObject(o, "packed", p->packed);
  cJSON_AddBoolToObject(o, "packed_zstd", p->packed_zstd);
  cJSON_AddBoolToObject(o, "fakelib2", p->fakelib2);
  /* Kraken Mount plays it itself: it puts its own AMPR EMU NG over the game's and the backport's libSceAmpr.sprx, unless that is switched off in
     its settings or theirs is a newer NG (its cache.rs, injects_ampr and keep_game_ng; seen on a console, 25.12.2026) */
  cJSON_AddBoolToObject(o, "kraken_ng", p->li.kraken_held && k == &K_AMPR);
  /* the file that counts: the backport one when ShadowMountPlus reads that folder, else the game's own */
  int use_bp = !strcmp(p->place, "backport");
  int present = use_bp ? p->bp_lib_present : p->lib_present;
  cJSON *inst = cJSON_AddObjectToObject(o, "installed");
  cJSON_AddBoolToObject(inst, "present", present);
  if(present) {
    const char *sha = use_bp ? p->bp_sha : p->lib_sha;
    const al_ver_t *m = find_by_sha(vers, nall, sha);
    cJSON_AddNumberToObject(inst, "size", (double)(use_bp ? p->bp_lib_size : p->lib_size));
    cJSON_AddStringToObject(inst, "sha256", sha);
    cJSON_AddBoolToObject(inst, "emu", use_bp ? p->bp_lib_emu : p->lib_emu);
    cJSON_AddBoolToObject(inst, "reads_packs", use_bp ? p->bp_lib_packs : p->lib_packs);
    cJSON_AddBoolToObject(inst, "known", m != NULL);
    const char *ngv = use_bp ? p->bp_ng : p->lib_ng;
    cJSON_AddBoolToObject(inst, "ng", ngv[0] != 0);
    if(ngv[0]) cJSON_AddStringToObject(inst, "ng_version", ngv);
    if(m) { char lab[80]; label_of(m, lab, sizeof(lab)); cJSON_AddStringToObject(inst, "label", lab); cJSON_AddStringToObject(inst, "name", m->name); cJSON_AddBoolToObject(inst, "pack", m->pack); }
  }
  cJSON_AddBoolToObject(inst, "has_orig", use_bp ? p->bp_has_orig : p->has_orig);
  /* what the game itself brings, when a backport hides it */
  if(use_bp) {
    cJSON_AddBoolToObject(inst, "game_lib", p->lib_present);
    cJSON_AddBoolToObject(inst, "game_lib_emu", p->lib_emu);
    cJSON_AddBoolToObject(inst, "game_lib_used", game_lib_counts(p));   /* nothing hides it: it is taken from the game */
  }
  cJSON *bp = cJSON_AddObjectToObject(o, "backport");
  cJSON_AddStringToObject(bp, "dir", p->bp_dir);
  cJSON_AddBoolToObject(bp, "exists", p->bp_exists);
  cJSON_AddBoolToObject(bp, "fakelib2", p->bp_fakelib2);
  al_emus_t em;
  read_emus(k, &em);
  cJSON *e = cJSON_AddObjectToObject(o, "emus");
  cJSON_AddStringToObject(e, "path", em.path);
  cJSON_AddBoolToObject(e, "present", em.present);
  cJSON_AddBoolToObject(e, "update_emulators", em.update_emulators);
  cJSON_AddBoolToObject(e, "overrides", em.present && em.update_emulators);
  add_emus_info(e, &em);
  cJSON_AddNumberToObject(o, "versions", (double)nv);
  free(vers);
  free(p);
  return o;
}


/* ---------------------------------------------------------------- the changes */

#include <stdarg.h>

static void say(char *buf, size_t n, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void
say(char *buf, size_t n, const char *fmt, ...) {
  if(!buf || !n) return;
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, n, fmt, ap);
  va_end(ap);
}

static void
add_note(char *buf, size_t n, const char *text) {
  if(!buf || !n || !text[0]) return;
  size_t l = strlen(buf);
  if(l && l + 1 < n) { buf[l++] = ' '; buf[l] = 0; }
  snprintf(buf + l, n - l, "%s", text);
}

/* "The game's own file is kept": with the name it has in this library (a PlayGo change used to name the APR-EMU file, review 16.12.2026) */
static const char *
orig_kept_text(const al_kind_t *k) {
  return k == &K_AMPR ? "Die Datei des Spiels ist als libSceAmpr.sprx.orig gesichert." : "Die Datei des Spiels ist als libScePlayGo.sprx.orig gesichert.";
}

/* Puts the store file in <fakelib>/libSceAmpr.sprx. The game's own file is kept once as .orig: taken from the target if
   it is there and no replacement, else from game_own (what the image's fakelib holds, for a new backport). */
static int
put_lib(const al_kind_t *k, const char *fakelib, const al_ver_t *ver, const uint8_t *data, size_t n, const uint8_t *game_own, size_t game_own_len,
        char *note, size_t note_len, char *why, size_t why_len) {
  char target[PATH_MAX], orig[PATH_MAX];
  if(snprintf(target, sizeof(target), "%s/%s", fakelib, k->lib) >= (int)sizeof(target) ||
     snprintf(orig, sizeof(orig), "%s/%s" AL_ORIG, fakelib, k->lib) >= (int)sizeof(orig)) {
    say(why, why_len, "Der Pfad ist zu lang.");
    return ENAMETOOLONG;
  }
  int rc = mkdir_p(fakelib);
  if(rc) { say(why, why_len, "Der Ordner fakelib ließ sich nicht anlegen: %s", strerror(rc)); return rc; }
  if(!is_file(orig)) {
    uint8_t *cur = NULL;
    size_t cl = 0;
    int sr = slurp(target, &cur, &cl, AL_MAX_BYTES);
    if(sr == 0) {
      if(!is_replacement(cur, cl)) {
        rc = put_file(orig, cur, cl);
        if(rc) { free(cur); say(why, why_len, "Das Original ließ sich nicht sichern: %s", strerror(rc)); return rc; }
        add_note(note, note_len, orig_kept_text(k));
      }
      free(cur);
    } else if(sr != ENOENT && is_file(target)) {
      /* the file is there but cannot be read: it would be replaced without a copy of it */
      say(why, why_len, "Die vorhandene Datei des Spiels ließ sich nicht lesen (%s). Sie wird nicht ersetzt, solange es keine Sicherung gibt.", strerror(sr));
      return sr;
    } else if(game_own && game_own_len && !is_replacement(game_own, game_own_len)) {
      rc = put_file(orig, game_own, game_own_len);
      if(rc) { say(why, why_len, "Das Original ließ sich nicht sichern: %s", strerror(rc)); return rc; }
      add_note(note, note_len, orig_kept_text(k));
    }
  }
  make_writable(target);
  rc = put_file(target, data, n);
  if(rc) { say(why, why_len, "Die Datei ließ sich nicht schreiben: %s", strerror(rc)); return rc; }
  uint8_t *back = NULL;
  size_t bl = 0;
  char sha[65];
  if(slurp(target, &back, &bl, AL_MAX_BYTES) != 0) { say(why, why_len, "Die geschriebene Datei ist nicht lesbar."); return EIO; }
  sha_of(back, bl, sha);
  free(back);
  if(strcmp(sha, ver->sha)) { say(why, why_len, "Die geschriebene Datei weicht von der Version ab. Ist das Laufwerk in Ordnung?"); return EIO; }
  return 0;
}

/* The .orig back as libSceAmpr.sprx; the .orig goes. */
static int
restore_lib(const al_kind_t *k, const char *fakelib, char *why, size_t why_len) {
  char target[PATH_MAX], orig[PATH_MAX];
  snprintf(target, sizeof(target), "%s/%s", fakelib, k->lib);
  snprintf(orig, sizeof(orig), "%s/%s" AL_ORIG, fakelib, k->lib);
  uint8_t *d = NULL;
  size_t n = 0;
  int rc = slurp(orig, &d, &n, AL_MAX_BYTES);
  if(rc) { say(why, why_len, "Das gesicherte Original ist nicht lesbar: %s", strerror(rc)); return rc; }
  make_writable(target);
  rc = put_file(target, d, n);
  free(d);
  if(rc) { say(why, why_len, "Das Original ließ sich nicht zurückschreiben: %s", strerror(rc)); return rc; }
  make_writable(orig);
  unlink(orig);
  return 0;
}

/* names of the image's /fakelib */
typedef struct { char names[64][96]; unsigned n; } al_names_t;

static int
collect_cb(const char *name, int dir, void *ctx) {
  al_names_t *c = ctx;
  if(!dir && c->n < 64 && strlen(name) < sizeof(c->names[0]) && !strchr(name, '/')) snprintf(c->names[c->n++], sizeof(c->names[0]), "%s", name);
  return 0;
}

/* What the image's fakelib holds (read, nothing mounted): the game's own libSceAmpr.sprx, and with mirror a copy of the
   other files into the backport fakelib dest (never over a file that is there). */
typedef struct {
  const al_kind_t *k;
  const char *image;
  const char *dest;
  int         mirror;
  al_names_t  made;              /* mirror: the names copied in this run, so that a run that fails can take them away again */
  unsigned    copied;
  int         rc;
  char        why[240];
  uint8_t    *own;
  size_t      own_len;
} al_img_t;

/* A whole file of the image; the caller frees. NULL when it is not there or too big (64 MiB). */
static uint8_t *
img_read_all(imgr_t *r, const char *path, size_t *len) {
  size_t cap = 1u << 20, have = 0;
  uint8_t *buf = malloc(cap);
  if(!buf) return NULL;
  for(;;) {
    if(have == cap) {
      if(cap >= (64u << 20)) { free(buf); return NULL; }
      uint8_t *nb = realloc(buf, cap *= 2);
      if(!nb) { free(buf); return NULL; }
      buf = nb;
    }
    long got = imgr_pread(r, path, have, buf + have, cap - have);
    if(got < 0) { free(buf); return NULL; }
    if(got == 0) break;
    have += (size_t)got;
  }
  *len = have;
  return buf;
}

static void *
img_thread(void *arg) {
  al_img_t *m = arg;
  imgr_t *r = imgr_open(m->image, NULL, 0);
  if(!r) { m->rc = EIO; say(m->why, sizeof(m->why), "Das Abbild lässt sich nicht lesen."); return NULL; }
  char ownp[160];
  snprintf(ownp, sizeof(ownp), "/fakelib/%s", m->k->lib);
  m->own = img_read_all(r, ownp, &m->own_len);
  if(m->mirror) {
    al_names_t *c = calloc(1, sizeof(*c));
    if(c && imgr_list(r, "/fakelib", collect_cb, c) == 0) {
      for(unsigned i = 0; i < c->n && !m->rc; i++) {
        char own_orig[120];
        snprintf(own_orig, sizeof(own_orig), "%s" AL_ORIG, m->k->lib);
        if(!strcmp(c->names[i], m->k->lib) || !strcmp(c->names[i], own_orig)) continue;
        char src[160], dst[PATH_MAX];
        snprintf(src, sizeof(src), "/fakelib/%s", c->names[i]);
        if(snprintf(dst, sizeof(dst), "%s/%s", m->dest, c->names[i]) >= (int)sizeof(dst)) continue;
        if(is_file(dst)) continue;
        size_t ln = 0;
        uint8_t *d = img_read_all(r, src, &ln);
        if(!d) { m->rc = EIO; say(m->why, sizeof(m->why), "%s im Abbild ließ sich nicht lesen.", c->names[i]); break; }
        int rc = put_file(dst, d, ln);
        free(d);
        if(rc) { m->rc = rc; say(m->why, sizeof(m->why), "%s ließ sich nicht kopieren: %s", c->names[i], strerror(rc)); break; }
        m->copied++;
        if(m->made.n < 64) snprintf(m->made.names[m->made.n++], sizeof(m->made.names[0]), "%s", c->names[i]);
      }
    }
    free(c);
  }
  imgr_close(r);
  return NULL;
}

static int
dir_empty(const char *p) {
  DIR *d = opendir(p);
  if(!d) return 0;
  struct dirent *e;
  int empty = 1;
  while((e = readdir(d)) != NULL)
    if(strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) { empty = 0; break; }
  closedir(d);
  return empty;
}

/* An empty backport folder would hide the game's own fakelib for nothing: it goes, and the "backports" folder above it
   when that is empty too. */
static void
drop_empty_backport(const char *fakelib, const char *bp_dir) {
  if(dir_empty(fakelib)) rmdir(fakelib);
  if(dir_empty(bp_dir)) {
    rmdir(bp_dir);
    char parent[300];
    snprintf(parent, sizeof(parent), "%s", bp_dir);
    char *s = strrchr(parent, '/');
    if(s && s != parent) {
      *s = 0;
      const char *base = strrchr(parent, '/');
      if(base && !strcmp(base + 1, "backports") && dir_empty(parent)) rmdir(parent);
    }
  }
}

/* A backport fakelib that this run made and could not finish goes again, with everything it put there: left half filled it hid the game's own fakelib,
   and the next try took it for a finished one and copied nothing more (review 16.12.2026). */
static void
undo_new_backport(const al_kind_t *k, const char *fakelib, const al_names_t *made, const char *bp_dir) {
  char p[PATH_MAX];
  for(unsigned i = 0; i < made->n; i++)
    if(snprintf(p, sizeof(p), "%s/%s", fakelib, made->names[i]) < (int)sizeof(p)) (void)unlink(p);
  if(snprintf(p, sizeof(p), "%s/%s", fakelib, k->lib) < (int)sizeof(p)) (void)unlink(p);
  if(snprintf(p, sizeof(p), "%s/%s" AL_ORIG, fakelib, k->lib) < (int)sizeof(p)) (void)unlink(p);
  drop_empty_backport(fakelib, bp_dir);
}

/* The emulator files of ShadowMountPlus replace this file at the start of a game. */
static void
note_emus(const al_kind_t *k, char *note, size_t n) {
  al_emus_t em;
  read_emus(k, &em);
  if(em.present && em.update_emulators) {
    char t[320];
    snprintf(t, sizeof(t), k == &K_AMPR ? "ShadowMountPlus ersetzt libSceAmpr.sprx beim Spielstart aus dem Emulator-Ordner (%s=1): diese Datei gewinnt dann."
                                        : "ShadowMountPlus ersetzt libScePlayGo.sprx beim Spielstart aus dem Emulator-Ordner (%s=1): diese Datei gewinnt dann.", em.key);
    add_note(note, n, t);
  }
}

int
ps5tm_amprlib_place(const char *lib, const char *id, const char *prefer, char *place, size_t place_len, char *why, size_t why_len) {
  const al_kind_t *k = kind_of(lib);
  if(!k) return -1;
  al_probe_t *p = calloc(1, sizeof(*p));
  if(!p) return -1;
  int rc = probe_game(k, id, prefer, p);
  if(rc == 0) {
    say(place, place_len, "%s", p->place);
    say(why, why_len, "%s", p->why);
    if(!p->place[0] && !p->why[0]) say(why, why_len, "Für dieses Spiel geht das nicht.");
    /* a place was asked for and is not the one that goes: say why, so that nothing is written somewhere else */
    if(p->prefer[0] && strcmp(p->prefer, p->place)) {
      const char *w = !strcmp(p->prefer, "backport") ? p->why_backport : p->why_game;
      say(why, why_len, "%s", w[0] ? w : "Diese Ablage geht für dieses Spiel nicht.");
    }
  }
  free(p);
  return rc;
}

/* The version's file out of the store folder (a built-in one is put there first), checked against its SHA-256. 0, or an errno with why. */
static int
load_store(const al_kind_t *k, const char *store_name, al_ver_t *ver, uint8_t **data, size_t *dn, char *why, size_t why_len) {
  const ps5tm_emu_blob_t *blob = store_name ? find_blob(k, store_name) : NULL;
  if(blob) {
    int rc1 = materialize(k, blob, why, why_len);              /* it then also stands in the store folder */
    if(rc1) return rc1;
  }
  if(!store_name || !read_version(k, store_name, ver) || !ver->valid) {
    say(why, why_len, k == &K_AMPR ? "Diese Version gibt es nicht im Speicher, oder sie ist keine APR-EMU-Datei."
                                   : "Diese Version gibt es nicht im Speicher, oder sie ist keine PlayGo-Datei.");
    return ENOENT;
  }
  char path[PATH_MAX];
  snprintf(path, sizeof(path), "%s/%s", k->dir, store_name);
  int rc0 = slurp(path, data, dn, AL_MAX_BYTES);
  if(rc0) { say(why, why_len, "Die Datei der Version ist nicht lesbar: %s", strerror(rc0)); return rc0; }
  char sha[65];
  sha_of(*data, *dn, sha);
  if(strcmp(sha, ver->sha)) { free(*data); *data = NULL; say(why, why_len, "Die Datei der Version hat sich beim Lesen verändert."); return EIO; }
  return 0;
}

/* The newest ampr-emu-ng build offered (not the debug one), unpacked or read and checked against its SHA-256, and its version: the app gives it to
   Kraken Mount (kraken.c). A built-in one is unpacked in memory only. 0, or an errno; the caller frees *data. */
int
ps5tm_amprlib_ng_data(uint8_t **data, size_t *dn, char *ver, size_t vn) {
  char name[96], why[256];
  if(!ps5tm_amprlib_ng_newest(name, sizeof(name), ver, vn)) return ENOENT;
  const ps5tm_emu_blob_t *b = find_blob(&K_AMPR, name);
  if(b) return ps5tm_blob_unpack(b, data, dn);
  al_ver_t v;
  memset(&v, 0, sizeof(v));
  return load_store(&K_AMPR, name, &v, data, dn, why, sizeof(why));
}

/* The ampr-emu-ng in an image's fakelib (libSceAmpr.sprx), read through the image's own file system, as the game sees it. */
typedef struct { const char *image; int there; char ver[32]; char sha[65]; } al_imgng_t;

static void *
imgng_thread(void *arg) {
  al_imgng_t *m = arg;
  imgr_t *r = imgr_open(m->image, NULL, 0);
  if(!r) return NULL;
  size_t n = 0;
  uint8_t *d = img_read_all(r, "/fakelib/libSceAmpr.sprx", &n);
  imgr_close(r);
  if(!d) return NULL;
  m->there = 1;
  if(is_ng(d, n)) ng_version_of(d, n, m->ver, sizeof(m->ver));
  sha_of(d, n, m->sha);
  free(d);
  return NULL;
}

/* 1 when the image has a fakelib/libSceAmpr.sprx (ver: the version of an ampr-emu-ng build, "" for another file; sha: its SHA-256, may be NULL),
   0 when it has none or cannot be read. */
int
ps5tm_amprlib_image_ng(const char *image, char *ver, size_t vn, char sha[65]) {
  al_imgng_t m;
  memset(&m, 0, sizeof(m));
  m.image = image;
  if(run_big(imgng_thread, &m) != 0) return 0;
  if(ver && vn) snprintf(ver, vn, "%s", m.ver);
  if(sha) snprintf(sha, 65, "%s", m.sha);
  return m.there;
}

/* op: "apply" (store_name), "restore" (the .orig back) or "remove" (the .orig back when there is one, else the file goes).
   root: the game's root (a folder, or an image mounted read-write) for the place "game"; NULL for the place "backport".
   0 on success (note says what else is worth knowing); an errno with why otherwise. */
int
ps5tm_amprlib_run(const char *lib, const char *op, const char *id, const char *root, const char *store_name, char *note, size_t note_len,
                  char *why, size_t why_len) {
  if(note && note_len) note[0] = 0;
  if(why && why_len) why[0] = 0;
  const al_kind_t *k = kind_of(lib);
  if(!k) { say(why, why_len, "Unbekannte Bibliothek."); return EINVAL; }
  int apply = !strcmp(op, "apply"), restore = !strcmp(op, "restore"), remove_ = !strcmp(op, "remove");
  if(!apply && !restore && !remove_) { say(why, why_len, "Unbekannter Vorgang."); return EINVAL; }
  al_ver_t ver;
  uint8_t *data = NULL;
  size_t dn = 0;
  memset(&ver, 0, sizeof(ver));
  if(apply) {
    int rc0 = load_store(k, store_name, &ver, &data, &dn, why, why_len);
    if(rc0) return rc0;
  }
  int rc = 0;
  char fakelib[PATH_MAX];
  int packed = 0, packed_zstd = 0;
  uint8_t *own = NULL;
  size_t own_len = 0;
  al_probe_t *p = NULL;
  char bp_dir[300] = "";
  al_names_t *made = NULL;                                /* not NULL: the backport fakelib is new, with these files of the game in it */

  if(root) {                                              /* the game itself */
    snprintf(fakelib, sizeof(fakelib), "%s/fakelib", root);
    char f[PATH_MAX];
    snprintf(f, sizeof(f), "%s/ampr_assets.index", root);
    packed = k == &K_AMPR && is_file(f);
    snprintf(f, sizeof(f), "%s/ampr_zstd.index", root);
    packed_zstd = k == &K_AMPR && is_file(f);
    snprintf(f, sizeof(f), "%s/fakelib2", root);
    if(is_dir(f)) add_note(note, note_len, "Im Spielordner liegt auch ein fakelib2: ShadowMountPlus ab 1.7beta1 liest dann nur dieses, die Datei in fakelib bliebe ungenutzt.");
  } else {                                                /* a backport folder */
    p = calloc(1, sizeof(*p));
    if(!p || probe_game(k, id, "backport", p) != 0) { rc = ENOENT; say(why, why_len, "Das Spiel ist nicht mehr in der Liste."); goto out; }
    if(strcmp(p->place, "backport") || p->why[0]) { rc = EPERM; say(why, why_len, "%s", p->why[0] ? p->why : "Hier geht das nicht."); goto out; }
    snprintf(fakelib, sizeof(fakelib), "%s/fakelib", p->bp_dir);
    snprintf(bp_dir, sizeof(bp_dir), "%s", p->bp_dir);
    packed = p->packed;
    packed_zstd = p->packed_zstd;
    if(apply && !((packed && !ver.pack) || (packed_zstd && !ver.ng)) && !p->bp_fakelib) {
      /* a new backport fakelib hides the game's own before ShadowMountPlus 1.7beta14: it gets a copy of what is there first (also in a backport folder
         that held no fakelib yet, e.g. only the AMPR index of the image, 05.12.2026) */
      rc = mkdir_p(fakelib);
      if(rc) { say(why, why_len, "Der Backport-Ordner ließ sich nicht anlegen: %s", strerror(rc)); goto out; }
      al_img_t *m = calloc(1, sizeof(*m));
      if(!m) { rc = ENOMEM; goto out; }
      m->k = k;
      m->image = p->li.path;
      m->dest = fakelib;
      m->mirror = 1;
      if(run_big(img_thread, m) != 0) { m->rc = EIO; say(m->why, sizeof(m->why), "Das Abbild lässt sich gerade nicht lesen."); }
      own = m->own;
      own_len = m->own_len;
      if(m->rc) {
        rc = m->rc;
        say(why, why_len, "%s", m->why);
        undo_new_backport(k, fakelib, &m->made, bp_dir);
        free(m);
        goto out;
      }
      made = malloc(sizeof(*made));
      if(!made) { rc = ENOMEM; say(why, why_len, "Kein Speicher."); undo_new_backport(k, fakelib, &m->made, bp_dir); free(m); goto out; }
      *made = m->made;
      if(m->copied) {
        char t[200];
        say(t, sizeof(t), "Aus der fakelib des Spiels sind %u Dateien mitkopiert, denn ShadowMountPlus vor 1.7beta14 liest nur den Backport-Ordner.", m->copied);
        add_note(note, note_len, t);
      }
      free(m);
      add_note(note, note_len, "Die Datei liegt im Backport-Ordner, das Spiel selbst bleibt unberührt.");
    }
  }

  if(packed && !(apply && ver.pack)) {
    rc = EPERM;
    say(why, why_len, apply ? "Das Spiel liegt in LZ4-Paketen: nur eine Version mit Paketunterstützung (pack) kann sie lesen."
                            : "Das Spiel liegt in LZ4-Paketen: die APR-EMU-Datei lässt sich erst ändern, wenn es wieder entpackt ist.");
    goto out;
  }
  if(packed_zstd && !(apply && ver.ng)) {
    rc = EPERM;
    say(why, why_len, apply ? "Das Spiel liegt in zstd-Paketen: nur AMPR EMU NG kann sie lesen."
                            : "Das Spiel liegt in zstd-Paketen: die APR-EMU-Datei lässt sich erst ändern, wenn es wieder entpackt ist.");
    goto out;
  }

  if(apply) {
    rc = put_lib(k, fakelib, &ver, data, dn, own, own_len, note, note_len, why, why_len);
    if(!rc) note_emus(k, note, note_len);
    else if(made) undo_new_backport(k, fakelib, made, bp_dir);
    else if(bp_dir[0]) drop_empty_backport(fakelib, bp_dir);   /* a backport folder made for this file and left empty would hide the game's own fakelib for nothing (core audit 01.12.2026) */
  } else {
    char orig[PATH_MAX], target[PATH_MAX];
    snprintf(orig, sizeof(orig), "%s/%s" AL_ORIG, fakelib, k->lib);
    snprintf(target, sizeof(target), "%s/%s", fakelib, k->lib);
    if(is_file(orig)) {
      rc = restore_lib(k, fakelib, why, why_len);
    } else if(restore) {
      rc = ENOENT;
      say(why, why_len, "Es ist kein Original gesichert.");
    } else {
      make_writable(target);
      if(is_file(target) && unlink(target) != 0) {
        rc = errno ? errno : EIO;
        say(why, why_len, "Die Datei ließ sich nicht entfernen: %s", strerror(rc));
      } else if(bp_dir[0]) {
        drop_empty_backport(fakelib, bp_dir);
      }
    }
  }
out:
  free(data);
  free(own);
  free(made);
  free(p);
  return rc;
}

/* ---------------------------------------------------------------- straight into a .ffpkg / .ffpfs (imgedit.c, 05.12.2026) */

typedef struct {
  const al_kind_t *k;
  const char *image;
  int      fakelib_dir, fakelib2, packed, packed_zstd;
  int      cur_there, orig_there;
  uint8_t *cur, *orig;
  size_t   cur_len, orig_len;
  int      rc;
  char     why[240];
} al_direct_t;

/* what the image holds now (read before anything is changed) */
static void *
direct_read_thread(void *arg) {
  al_direct_t *d = arg;
  imgr_t *r = imgr_open(d->image, NULL, 0);
  if(!r) { d->rc = EIO; say(d->why, sizeof(d->why), "Das Abbild lässt sich nicht lesen."); return NULL; }
  uint8_t probe[1];
  d->fakelib_dir = imgr_list(r, "/fakelib", NULL, NULL) == 0;
  d->fakelib2 = imgr_list(r, "/fakelib2", NULL, NULL) == 0;
  d->packed = d->k == &K_AMPR && imgr_pread(r, "/ampr_assets.index", 0, probe, 1) >= 0;
  d->packed_zstd = d->k == &K_AMPR && imgr_pread(r, "/ampr_zstd.index", 0, probe, 1) >= 0;
  char ip[160];
  snprintf(ip, sizeof(ip), "/fakelib/%s", d->k->lib);
  if(imgr_pread(r, ip, 0, probe, 1) >= 0) {
    d->cur_there = 1;
    d->cur = img_read_all(r, ip, &d->cur_len);
    if(!d->cur) { d->rc = EIO; say(d->why, sizeof(d->why), "Die vorhandene Datei des Spiels ließ sich nicht lesen. Sie wird nicht ersetzt, solange es keine Sicherung gibt."); }
  }
  snprintf(ip, sizeof(ip), "/fakelib/%s" AL_ORIG, d->k->lib);
  if(!d->rc && imgr_pread(r, ip, 0, probe, 1) >= 0) {
    d->orig_there = 1;
    d->orig = img_read_all(r, ip, &d->orig_len);
    if(!d->orig) { d->rc = EIO; say(d->why, sizeof(d->why), "Das gesicherte Original im Abbild ist nicht lesbar."); }
  }
  imgr_close(r);
  return NULL;
}

/* what the image holds afterwards: the SHA-256 of the file */
typedef struct { const char *image; char path[160]; char sha[65]; int there; } al_verify_t;

static void *
direct_verify_thread(void *arg) {
  al_verify_t *v = arg;
  imgr_t *r = imgr_open(v->image, NULL, 0);
  if(!r) return NULL;
  size_t n = 0;
  uint8_t *d = img_read_all(r, v->path, &n);
  if(d) { v->there = 1; sha_of(d, n, v->sha); free(d); }
  imgr_close(r);
  return NULL;
}

int
ps5tm_amprlib_run_image(const char *lib, const char *op, const char *id, const char *image, const char *store_name, char *note, size_t note_len,
                        char *why, size_t why_len, int *untouched) {
  int dummy;
  if(!untouched) untouched = &dummy;
  *untouched = 1;
  if(note && note_len) note[0] = 0;
  if(why && why_len) why[0] = 0;
  const al_kind_t *k = kind_of(lib);
  if(!k) { say(why, why_len, "Unbekannte Bibliothek."); return EINVAL; }
  int apply = !strcmp(op, "apply"), restore = !strcmp(op, "restore"), remove_ = !strcmp(op, "remove");
  if(!apply && !restore && !remove_) { say(why, why_len, "Unbekannter Vorgang."); return EINVAL; }
  al_ver_t ver;
  memset(&ver, 0, sizeof(ver));
  uint8_t *data = NULL;
  size_t dn = 0;
  if(apply) {
    int rc0 = load_store(k, store_name, &ver, &data, &dn, why, why_len);
    if(rc0) return rc0;
  }
  al_direct_t *d = calloc(1, sizeof(*d));
  if(!d) { free(data); say(why, why_len, "Kein Speicher."); return ENOMEM; }
  d->k = k;
  d->image = image;
  int rc = 0, err = 0, changes = 1;
  imged_t *e = NULL;
  char ew[400] = "", target[128], orig[136];
  const uint8_t *put = NULL;
  size_t put_len = 0;
  snprintf(target, sizeof(target), "fakelib/%s", k->lib);
  snprintf(orig, sizeof(orig), "fakelib/%s" AL_ORIG, k->lib);
  {
    /* a journal of a broken-off run first: what is read below must be the image as it is */
    char jw[300] = "";
    const int jr = imged_recover(image, jw, sizeof(jw));
    if(jr < 0) { *untouched = 0; rc = EIO; say(why, why_len, "%s", jw[0] ? jw : "Das Undo-Journal neben dem Abbild ist nicht lesbar."); goto out; }
    if(jr > 0) add_note(note, note_len, jw);
  }
  if(run_big(direct_read_thread, d) != 0) { d->rc = EIO; say(d->why, sizeof(d->why), "Das Abbild lässt sich gerade nicht lesen."); }
  if(d->rc) { rc = d->rc; say(why, why_len, "%s", d->why); goto out; }
  if(d->fakelib2) add_note(note, note_len, "Im Abbild liegt auch ein fakelib2: ShadowMountPlus ab 1.7beta1 liest dann nur dieses, die Datei in fakelib bliebe ungenutzt.");
  if(d->packed && !(apply && ver.pack)) {
    rc = EPERM;
    say(why, why_len, apply ? "Das Spiel liegt in LZ4-Paketen: nur eine Version mit Paketunterstützung (pack) kann sie lesen."
                            : "Das Spiel liegt in LZ4-Paketen: die APR-EMU-Datei lässt sich erst ändern, wenn es wieder entpackt ist.");
    goto out;
  }
  if(d->packed_zstd && !(apply && ver.ng)) {
    rc = EPERM;
    say(why, why_len, apply ? "Das Spiel liegt in zstd-Paketen: nur AMPR EMU NG kann sie lesen."
                            : "Das Spiel liegt in zstd-Paketen: die APR-EMU-Datei lässt sich erst ändern, wenn es wieder entpackt ist.");
    goto out;
  }
  e = imged_open(image, &err, ew, sizeof(ew));
  if(!e) { rc = err ? err : EIO; say(why, why_len, "%s", ew[0] ? ew : "Das Abbild lässt sich nicht zum Schreiben öffnen."); goto out; }
  if(ew[0]) add_note(note, note_len, ew);                       /* a broken-off run of before was put back */
  if(apply) {
    if(!d->fakelib_dir) rc = imged_mkdir(e, "fakelib");
    if(!rc && !d->orig_there && d->cur_there && !is_replacement(d->cur, d->cur_len)) {
      rc = imged_put(e, orig, d->cur, d->cur_len);
      if(!rc) add_note(note, note_len, orig_kept_text(k));
    }
    put = data;
    put_len = dn;
    if(!rc) rc = imged_put(e, target, put, put_len);
  } else if(d->orig_there) {
    put = d->orig;
    put_len = d->orig_len;
    rc = imged_put(e, target, put, put_len);
    if(!rc) rc = imged_remove(e, orig);
  } else if(restore) {
    rc = ENOENT;
    say(why, why_len, "Es ist kein Original gesichert.");
    goto out;
  } else if(d->cur_there) {
    rc = imged_remove(e, target);
  } else changes = 0;                                            /* nothing there to remove */
  if(!rc && changes) {
    char bw[200];
    const int busy = ps5tm_ampr_image_busy(id, image, bw, sizeof(bw));
    if(busy) { rc = busy; say(why, why_len, "%s", bw); goto out; }
    rc = imged_commit(e);
  }
  if(rc) {
    *untouched = !imged_damaged(e);
    say(why, why_len, "%s", imged_why(e)[0] ? imged_why(e) : strerror(rc));
    goto out;
  }
  imged_close(e);
  e = NULL;
  if(put) {
    /* read back through the image's own file system, as the game will see it */
    al_verify_t *v = calloc(1, sizeof(*v));
    char want[65];
    sha_of(put, put_len, want);
    int ok = 0;
    if(v) {
      v->image = image;
      snprintf(v->path, sizeof(v->path), "/%s", target);
      ok = run_big(direct_verify_thread, v) == 0 && v->there && !strcmp(v->sha, want);
      free(v);
    }
    if(!ok) {
      *untouched = 0;
      rc = EIO;
      say(why, why_len, "Die geschriebene Datei weicht im Abbild ab. Ist das Laufwerk in Ordnung?");
      goto out;
    }
  }
  if(apply) note_emus(k, note, note_len);
out:
  if(e) imged_close(e);
  free(d->cur);
  free(d->orig);
  free(d);
  free(data);
  return rc;
}

/* After an ampr-emu-ng build went into a game (wish of the user 03.11.2026): its developer says ShadowMountPlus must not
   refresh the fakelib (update_emulators=0, update_enabled=0 in the v2 file), else the file is replaced at the start of the
   game. 2 with the warning when the setting is on (the default), 1 with a short confirmation when it is off, 0 for any
   other version. */
int
ps5tm_amprlib_ng_warning(const char *store_name, char *out, size_t n) {
  al_ver_t v;
  if(n) out[0] = 0;
  if(!store_name || !parse_name(&K_AMPR, store_name, &v) || !v.ng) return 0;
  al_emus_t em;
  read_emus(&K_AMPR, &em);
  if(em.update_emulators) {
    say(out, n, "AMPR EMU NG: Schalte in ShadowMountPlus das Aktualisieren der fakelib ab (%s=0), sonst ersetzt "
                "ShadowMountPlus die Datei beim Spielstart.", em.key);
    return 2;
  }
  say(out, n, "AMPR EMU NG: Das Aktualisieren der fakelib ist in ShadowMountPlus schon abgeschaltet (%s=0).", em.key);
  return 1;
}

/* For the check of LZ4 packs (imgjob_lz4.inc, after LZ4 Compression 1.4.3, read on 15.10.2026): does the APR-EMU that
   ShadowMountPlus gives the game read packs? Counted is the folder that wins: the backport folder before the game, fakelib2
   before fakelib, the first that exists (since 1.7beta14 a file that the backport's fakelib lacks comes from the game's). 0 it does; 1 it was missing or reads no packs, and with repair the app's
   AMPR EMU NG (until 24.12.2026 0.4.2.1 test-pack for LZ4) is now in fakelib (the game's own file kept as .orig); 2 a fakelib2 without the reader wins, which this
   app leaves alone (why says so); -1 with why. warn: ShadowMountPlus would replace the file at the start of the game from
   its emulator folder by one that reads no packs. root: the game folder. */
int
ps5tm_amprlib_pack_check(const char *id, const char *root, int repair, int zstd, char *warn, size_t warn_len, char *why, size_t why_len) {
  if(warn && warn_len) warn[0] = 0;
  if(why && why_len) why[0] = 0;
  al_probe_t *p = calloc(1, sizeof(*p));
  if(!p) { say(why, why_len, "Kein Speicher."); return -1; }
  if(probe_game(&K_AMPR, id, "", p) != 0 || !p->folder) { free(p); say(why, why_len, "Das Spiel ist nicht mehr in der Liste."); return -1; }
  char dir[PATH_MAX];
  int bp = 0, two = 0;
  if(p->bp_exists && p->bp_fakelib2) { snprintf(dir, sizeof(dir), "%s/fakelib2", p->bp_dir); bp = 1; two = 1; }
  else if(p->bp_exists && p->bp_fakelib) { snprintf(dir, sizeof(dir), "%s/fakelib", p->bp_dir); bp = 1; }
  else if(p->fakelib2) { snprintf(dir, sizeof(dir), "%s/fakelib2", root); two = 1; }
  else snprintf(dir, sizeof(dir), "%s/fakelib", root);
  char f[PATH_MAX + 32];
  if(bp && game_lib_counts(p)) snprintf(f, sizeof(f), "%s/fakelib/%s", root, K_AMPR.lib);
  else snprintf(f, sizeof(f), "%s/%s", dir, K_AMPR.lib);
  uint8_t *d = NULL;
  size_t n = 0;
  int ok = slurp(f, &d, &n, AL_MAX_BYTES) == 0 && (zstd ? reads_zstd(d, n) : reads_packs(d, n));
  free(d);
  int rc = 0;
  if(!ok && two) {
    rc = 2;
    if(bp) say(why, why_len, "Im Backport-Ordner liegt ein fakelib2 ohne Paketleser; ShadowMountPlus liest dann nur dieses. Bitte fakelib2 dort entfernen.");
    else say(why, why_len, "Im Spielordner liegt ein fakelib2 ohne Paketleser; ShadowMountPlus liest dann nur dieses. Bitte den Mitschnitt beenden oder fakelib2 entfernen.");
  } else if(!ok) {
    rc = 1;
    if(repair) {
      char note[300] = "";
      const char *want = ps5tm_amprng_name();                   /* reads both kinds of packs */
      int r = ps5tm_amprlib_run("ampr", "apply", id, bp ? NULL : root, want, note, sizeof(note), why, why_len);
      if(r) rc = -1;
      else {                                                    /* a file of the person under that name is used instead of the app's */
        d = NULL;
        n = 0;
        snprintf(f, sizeof(f), "%s/%s", dir, K_AMPR.lib);         /* where it was put: into the folder that wins */
        if(!(slurp(f, &d, &n, AL_MAX_BYTES) == 0 && (zstd ? reads_zstd(d, n) : reads_packs(d, n)))) {
          rc = -1;
          say(why, why_len, zstd ? "Die Datei %s im Ordner AMPR_EMU liest keine zstd-Pakete. Lösche sie dort, dann nimmt die App die mitgelieferte."
                                 : "Die Datei %s im Ordner AMPR_EMU liest keine LZ4-Pakete. Lösche sie dort, dann nimmt die App die mitgelieferte.", want);
        }
        free(d);
      }
    }
  }
  al_emus_t em;
  read_emus(&K_AMPR, &em);
  if(em.present && em.update_emulators) {
    d = NULL;
    n = 0;
    if(slurp(em.path, &d, &n, AL_MAX_BYTES) == 0 && !(zstd ? reads_zstd(d, n) : reads_packs(d, n)))
      say(warn, warn_len, zstd ? "ShadowMountPlus ersetzt libSceAmpr.sprx beim Spielstart aus %s (%s=1), und diese Datei liest keine zstd-Pakete: "
          "Das gepackte Spiel bliebe schwarz. Lege dort AMPR EMU NG ab oder setze %s=0."
          : "ShadowMountPlus ersetzt libSceAmpr.sprx beim Spielstart aus %s (%s=1), und diese Datei liest keine LZ4-Pakete: "
          "Das gepackte Spiel bliebe schwarz. Lege dort eine Version mit „pack“ ab oder setze %s=0.", em.path, em.key, em.key);
    free(d);
  }
  free(p);
  return rc;
}
