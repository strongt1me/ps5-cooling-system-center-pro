/* The games on the home screen, the way the home screen itself lists them.
 *
 * The shell draws its tiles from the system's app database,
 * /system_data/priv/mms/app.db, read here with sqlite_ro.c. Two tables carry
 * everything the games page shows (measured 28.09.2026, FW 12.00, PS5 Pro):
 *
 *   tbl_iconinfo_<user>  one row per tile of that user — visible or not, the
 *                        row it sits in (dispLocation), last played, play
 *                        time in seconds, lastAccessIndex (higher = more
 *                        recent, the home screen's order). <user> is the user
 *                        id in decimal, ten digits: 0x12345678 = 0305419896.
 *   tbl_contentinfo      one row per installed title — content id, the name
 *                        as the home screen shows it (already localised),
 *                        size, install time, the cover's path (icon0Info),
 *                        platform, and AppInfoJson with what param.json or
 *                        param.sfo say: version, required system software.
 *
 * dispLocation 138 is the games row. On the test console 28 visible tiles sat
 * there: PS5 and PS4 games, and two homebrew titles filed under games. 188 is
 * the media row (YouTube, this app's own tile, most homebrew), 146/148/154
 * are the shell's own tiles (Store, game library, media gallery).
 *
 * Titles mounted from another drive (ShadowMount and the like) leave a
 * mount.lnk in /user/app/<id>/ naming where their data really lives; the
 * size the database gives for them is only the local part.
 *
 * Times in the database are UTC ("2026-09-27 23:04:23.714"): a session that
 * ended at 03:22 local (CEST) is stored as 01:22. They go out as ISO 8601 with
 * a Z, and the browser shows local time.
 *
 * For a PS5 title mounted from a folder, the folder itself says what was done
 * to the dump (measured 28.09.2026 on three of them):
 *
 *   fakelib/libSceAmpr.sprx    AMPR emulation; ampr_emu.index ("AMPRIDX3")
 *                              appears beside the game once it has run
 *   fakelib/libScePlayGo.sprx  PlayGo emulation; writes playlgo.log
 *   fakelib/<other>.sprx       system libraries carried for a lower firmware
 *   eboot.bin                  a backport patches the SDK version in its
 *                              process parameters down: Arkanoid's param.json
 *                              says SDK 5.00, its eboot.bin 4.00. Fishing
 *                              (4.00/4.00) and AC Shadows (10.00/10.00) are
 *                              untouched.
 *
 * A title ShadowMount keeps in a disc image is only readable while the image
 * is mounted under /mnt/shadowmnt; until then the answer is "unknown".
 *
 * With "Covers & Metadaten speichern" on (config.library_cache) the slow parts of all
 * this survive a restart: libcache.c keeps each title's folder size and backport check
 * in /data/PS5-Cooling-Center/covers_and_more/<title>/meta.json and a copy of its cover
 * as icon0.png. cache_seed() puts the metas back into the two in-memory caches below
 * before the first scan (where they are judged by the same keys as anything else in them),
 * cache_save() writes back what changed after each scan, and the cover route serves the
 * copy. A title that appears in the list is stored by the scan that finds it. */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "dynsym.h"
#include "imgread.h"
#include "ps4m.h"
#include "probefail.h"
#include "ps5tm.h"
#include "sqlite_ro.h"
#include "third_party/cJSON.h"
#include "smphold.h"

#define APPDB_PATH       "/system_data/priv/mms/app.db"
#define APPDB_JOURNAL    APPDB_PATH "-journal"
#define APPDB_MAX_BYTES  (32u * 1024 * 1024)
#define LIBRARY_TTL_MS   15000
#define SIZE_TTL_MS      (10u * 60 * 1000)   /* folder sizes: see real_size() */
#define SIZE_SEED_TTL_MS (6u * 60 * 60 * 1000) /* ... one read from the cache folder counts this long */
#define LIBRARY_MAX      256
#define LIBRARY_SCAN_MAX 1024                /* rows read per refresh (audit F-253): the list itself keeps LIBRARY_MAX, the most recently used */
#define ROW_GAMES        138
#define MOD_LIB_NAMES    6

enum { MODS_NONE = 0, MODS_CHECKED, MODS_UNREACHABLE };

typedef struct {
  int      state;                /* MODS_*                                  */
  int      backport;
  int      ampr;                 /* fakelib/libSceAmpr.sprx                 */
  int      playgo;               /* fakelib/libScePlayGo.sprx               */
  int      ampr_index;           /* ampr_emu.index: the emulation has run   */
  int      playgo_log;           /* playlgo.log: likewise                   */
  int      lz4;                  /* ampr_assets.index: the game lies in LZ4 packs */
  int      zstd;                 /* ampr_zstd.index: the game lies in zstd packs (06.11.2026) */
  int      extra_libs;           /* other libraries in fakelib              */
  int      fakelib2;             /* the libraries come from fakelib2 (it replaces fakelib, as ShadowMountPlus uses it) */
  int      bp_from;              /* 0 none, 1 in the game, 2 from <scanpath>/backports/<TITLE_ID>, 3 from both together (ShadowMountPlus 1.7beta14 on, Kraken Mount 0.6.3 on) */
  uint32_t eboot_sdk;            /* from eboot.bin, 0 = not readable        */
  int      nlibs;
  int      more_libs;
  char     libs[MOD_LIB_NAMES][32];
} lib_mods_t;

typedef struct {
  char     title_id[12];
  char     content_id[40];
  char     name[128];
  char     version[16];
  char     system_ver[8];       /* "12.60" — PS4 titles: PS4 system software */
  int      platform;            /* 0 PS5, 1 PS4, -1 unknown */
  int64_t  size;                /* bytes as the system counts them, -1 */
  char     installed[24];       /* ISO 8601, UTC */
  char     last_played[24];
  int64_t  played_s;            /* this user's play time, -1 unknown */
  int64_t  order;               /* lastAccessIndex */
  int      disp;                /* contentinfo's row, for the fallback */
  int      picked;
  char     cover[160];          /* checked path, or empty */
  char     cover_ts[16];        /* the database's ?ts=, for the browser cache */
  char     source[128];         /* mount.lnk target, or empty */
  char     deeplink[96];        /* the tile's own link: psgm:play?id=... */
  uint64_t param_sdk;           /* param.json sdkVersion, PS5 titles */
  lib_mods_t mods;
  /* Where the data really lies, and in what form — see detect_storage(). */
  char     real_path[256];      /* folder, image file or installed app dir */
  char     format[8];           /* folder exfat ffpkg ffpfs ffpfsc image pkg */
  int      smp;                 /* ShadowMountPlus manages it */
  int      smp_mounted;
  int      smp_available;
  /* Asked of ShadowMountPlus while the list is built, not while the answer is:
     the call can wait on its socket, and the answer is made under g_lock. */
  int      smp_can_move;
  int      smp_can_unpack;
  int      ps4mount;            /* an installed package that PS4Mount serves from a USB drive (29.10.2026) */
  int      kraken_held;         /* Kraken Mount plays it from a folder or an image that ShadowMountPlus does not list (kraken_source, 28.11.2026) */
  int      kraken_pkg;          /* nothing else known, and Kraken Mount plays it: 1 from a .pkg file, 2 from Kraken-Games (kraken_pkg_mark) */
} lib_game_t;

/* The folder checks read the USB drive; their result is kept per title and
   only redone when eboot.bin or fakelib changes. */
typedef struct {
  char       title_id[12];
  char       source[128];
  int64_t    eboot_mtime, eboot_size, fakelib_mtime;
  int64_t    img_size, img_mtime;      /* the image file the image probe read it from; 0 when it was read from a mount */
  lib_mods_t mods;
} mods_cache_t;

/* A folder's size, kept for SIZE_TTL_MS: summing it means a stat() for every
   file in it, which on a game of 100 000 files on a USB drive is not something
   to repeat every few seconds. */
typedef struct {
  char     path[256];
  int64_t  size;
  uint64_t ms;                   /* mono clock, when it was measured (or would have been) */
  uint32_t ttl_ms;               /* how long it counts: SIZE_TTL_MS, or SIZE_SEED_TTL_MS for a seed */
  int64_t  wall_s;               /* the same moment as a date, for the cache folder        */
} size_cache_t;

/* Two locks, in this order. g_refresh_lock lets one thread at a time read the
   database and the drives — slow, and it can block on a drive that has gone
   away — and guards the two caches below, which only refresh() touches.
   g_lock guards what the answers are made from (g_games and the fields next to
   it) and is only ever held briefly, so that a launch, a cover or a copy
   request never waits for a drive. */
static pthread_mutex_t g_refresh_lock = PTHREAD_MUTEX_INITIALIZER;
static mods_cache_t    g_mods_cache[LIBRARY_MAX];
static int             g_mods_cached;
static size_cache_t    g_size_cache[LIBRARY_MAX];
static int             g_sizes_cached;

static lib_game_t      g_games[LIBRARY_MAX];
static int             g_count;
static int             g_truncated;       /* more rows than LIBRARY_MAX */
static int             g_state;           /* 0 never read, 1 ok, -1 failed */
static char            g_error[160];
static int             g_user_matched;    /* the foreground user's own table */
static int             g_from_tiles;      /* 0 = contentinfo fallback */
static uint64_t        g_read_ms;
/* The change counter of app.db (header offset 24) at the last good read (11.12.2026): it grows with every write, so a title
   ShadowMountPlus registered (or removed) shows on the next poll instead of up to LIBRARY_TTL_MS later. */
static uint32_t        g_db_counter;
static unsigned g_forget_gen;                       /* counts ps5tm_library_forget: part of ps5tm_library_stamp */
static int             g_db_counter_ok;
#define LIBRARY_RECHECK_MS 2000u   /* the counter is looked at no more often: each change means a whole read of app.db */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;


static int
is_title_id(const char *s) {
  for(int i = 0; i < 4; i++) if(s[i] < 'A' || s[i] > 'Z') return 0;
  for(int i = 4; i < 9; i++) if(s[i] < '0' || s[i] > '9') return 0;
  return s[9] == 0;
}

/* "2026-09-27 23:04:23.714" -> "2026-09-27T23:04:23Z"; anything else -> "". */
static void
iso_time(const char *in, char *out, size_t out_len) {
  static const char pat[] = "dddd-dd-dd dd:dd:dd";
  out[0] = 0;
  if(out_len < 21) return;
  for(size_t i = 0; i < sizeof(pat) - 1; i++) {
    if(pat[i] == 'd' ? (in[i] < '0' || in[i] > '9') : in[i] != pat[i]) return;
  }
  memcpy(out, in, 19);
  out[10] = 'T';
  out[19] = 'Z';
  out[20] = 0;
}

/* Only a PNG inside the title's own metadata directories. The path comes out
   of the database, and the cover route must not become a way to read any
   file on the console. */
static int
cover_ok(const char *path, const char *tid) {
  static const char *const roots[] = {
    "/user/app/", "/user/appmeta/", "/system_data/priv/appmeta/",
    "/mnt/ext0/user/app/", "/mnt/ext0/user/appmeta/",
    "/mnt/ext1/user/app/", "/mnt/ext1/user/appmeta/",
  };
  size_t n = strlen(path);
  if(n < 20 || ps5tm_path_has_dotdot(path) ||
     strcasecmp(path + n - 4, ".png") != 0)
    return 0;
  for(size_t i = 0; i < sizeof(roots) / sizeof(roots[0]); i++) {
    size_t rl = strlen(roots[i]);
    if(!strncmp(path, roots[i], rl) && !strncmp(path + rl, tid, 9) &&
       path[rl + 9] == '/')
      return 1;
  }
  return 0;
}

/* The version word counts in BCD: 0x1260000000000000 is 12.60 on a PS5
   title, 0x05508000 is 5.50 on a PS4 one. */
static void
system_version(const cJSON *j, int platform, char *out, size_t out_len) {
  out[0] = 0;
  const cJSON *v = cJSON_GetObjectItem(j, platform == 1 ? "SYSTEM_VER"
                                                         : "SYSTEM_VER_PPR");
  uint64_t w = 0;
  if(cJSON_IsNumber(v) && v->valuedouble > 0 && v->valuedouble < 1.8e19)
    w = (uint64_t)v->valuedouble;
  else if(cJSON_IsString(v))
    w = strtoull(v->valuestring, NULL, 10);
  if(!w) return;
  unsigned major = platform == 1 ? (unsigned)(w >> 24) & 0xFF
                                 : (unsigned)(w >> 56) & 0xFF;
  unsigned minor = platform == 1 ? (unsigned)(w >> 16) & 0xFF
                                 : (unsigned)(w >> 48) & 0xFF;
  if(major) snprintf(out, out_len, "%x.%02x", major, minor);
}

static void
read_mount_source(const char *tid, char *out, size_t out_len) {
  char path[64];
  snprintf(path, sizeof(path), "/user/app/%s/mount.lnk", tid);
  out[0] = 0;
  int fd = open(path, O_RDONLY);
  if(fd < 0) return;
  char buf[160];
  ssize_t n = read(fd, buf, sizeof(buf) - 1);
  close(fd);
  if(n <= 1 || buf[0] != '/') return;
  size_t len = (size_t)n;
  while(len && (buf[len - 1] == '\n' || buf[len - 1] == '\r' || !buf[len - 1]))
    len--;
  for(size_t i = 0; i < len; i++)
    if((unsigned char)buf[i] < 0x20) return;     /* not a path */
  if(len >= out_len) return;                      /* cut, it would be wrong */
  memcpy(out, buf, len);
  out[len] = 0;
  if(ps5tm_path_has_dotdot(out)) out[0] = 0;
}


static uint32_t
rd16(const unsigned char *p) {
  return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

static uint32_t
rd32(const unsigned char *p) {
  return rd16(p) | rd16(p + 2) << 16;
}

static uint64_t
rd64(const unsigned char *p) {
  return (uint64_t)rd32(p) | (uint64_t)rd32(p + 4) << 32;
}

/* The SDK version eboot.bin was built for, or patched to. A fake-signed SELF
 * (magic 4F 15 3D 1D, or 54 14 F5 EE) stores its segments in the clear:
 *
 *   0x18       u16 entry count n; entries of 32 bytes from 0x20 — props,
 *              offset, file size, memory size. Each program segment has a
 *              digest entry (props bit 0x10000) and a data entry; the ELF
 *              program header it belongs to is props >> 20.
 *   0x20+32n   the ELF header, then its program headers
 *
 * PT_SCE_PROCPARAM (0x61000001) lies inside a LOAD segment, and its file
 * offset maps through that segment's data entry. The block starts with its
 * size, "ORBI" and an entry count; the u32 at +0x14 is the SDK version,
 * 0x04000033 = 4.00, 0x10000040 = 10.00.
 *
 * Two small reads, never the whole file — AC Shadows' eboot.bin is 212 MB. */
typedef long (*rd_at_fn)(void *ctx, uint64_t off, void *buf, size_t n);   /* bytes read, -1 on error */

static uint32_t
eboot_sdk_rd(rd_at_fn rd, void *ctx) {
  unsigned char h[4096];
  uint32_t sdk = 0;
  long     n   = rd(ctx, 0, h, sizeof(h));
  if(n < 0x100 || (memcmp(h, "\x4f\x15\x3d\x1d", 4) != 0 &&
                   memcmp(h, "\x54\x14\xf5\xee", 4) != 0))
    goto out;

  uint32_t cnt = rd16(h + 0x18);
  size_t   elf = 0x20 + (size_t)cnt * 0x20;
  if(cnt == 0 || cnt > 64 || elf + 64 > (size_t)n ||
     memcmp(h + elf, "\x7f" "ELF", 4) != 0)
    goto out;
  uint64_t phoff = rd64(h + elf + 32);
  uint32_t phent = rd16(h + elf + 54), phnum = rd16(h + elf + 56);
  if(phent != 56 || phnum == 0 || phnum > 64 || phoff > (uint64_t)n ||
     elf + phoff + (uint64_t)phnum * 56 > (uint64_t)n)
    goto out;
  const unsigned char *ph = h + elf + phoff;

  uint64_t pp = UINT64_MAX;
  for(uint32_t i = 0; i < phnum; i++)
    if(rd32(ph + i * 56) == 0x61000001) { pp = rd64(ph + i * 56 + 8); break; }
  if(pp == UINT64_MAX) goto out;

  for(uint32_t i = 0; i < phnum; i++) {
    const unsigned char *p = ph + i * 56;
    uint64_t off = rd64(p + 8), fsz = rd64(p + 32);
    if(rd32(p) != 1 || pp < off || pp - off + 0x18 > fsz) continue;
    for(uint32_t e = 0; e < cnt; e++) {
      const unsigned char *en = h + 0x20 + e * 0x20;
      uint64_t props = rd64(en);
      if(((props >> 20) & 0xFFFF) != i || (props & 0x10000)) continue;
      if(props & 0xA) goto out;                  /* encrypted or compressed */
      uint64_t eoff = rd64(en + 8), efsz = rd64(en + 16), rel = pp - off;
      unsigned char b[0x18];
      if(rel + sizeof(b) <= efsz &&
         rd(ctx, eoff + rel, b, sizeof(b)) == (long)sizeof(b) &&
         memcmp(b + 8, "ORBI", 4) == 0)
        sdk = rd32(b + 0x14);
      goto out;
    }
    goto out;
  }
out:
  return sdk;
}

static long
rd_fd_at(void *ctx, uint64_t off, void *buf, size_t n) {
  ssize_t k = pread(*(int *)ctx, buf, n, (off_t)off);
  return (long)k;
}

static uint32_t
eboot_sdk(const char *root) {
  char path[192];
  snprintf(path, sizeof(path), "%s/eboot.bin", root);
  /* only a regular file, never waiting on one (a FIFO would hold the list's refresh for ever; audit 23.11.2026) */
  struct stat pre;
  if(lstat(path, &pre) != 0 || !S_ISREG(pre.st_mode)) return 0;
  int fd = open(path, O_RDONLY | O_NONBLOCK | O_NOFOLLOW);
  if(fd < 0) return 0;
  uint32_t sdk = eboot_sdk_rd(rd_fd_at, &fd);
  close(fd);
  return sdk;
}

/* A library name found in fakelib: what it is counted as. */
static void
fakelib_add(lib_mods_t *m, const char *nm) {
  size_t len = strlen(nm);
  if(nm[0] == '.') return;
  if(!(len > 5 && !strcasecmp(nm + len - 5, ".sprx")) &&
     !(len > 4 && !strcasecmp(nm + len - 4, ".prx")))
    return;
  if(!strcasecmp(nm, "libSceAmpr.sprx"))        m->ampr = 1;
  else if(!strcasecmp(nm, "libScePlayGo.sprx")) m->playgo = 1;
  else                                          m->extra_libs++;
  if(m->nlibs < MOD_LIB_NAMES)
    snprintf(m->libs[m->nlibs++], sizeof(m->libs[0]), "%s", nm);
  else
    m->more_libs++;
}

/* The libraries in one folder; 1 when the folder is there. */
static int
scan_libdir(const char *path, lib_mods_t *m) {
  DIR *d = opendir(path);
  if(!d) return 0;
  struct dirent *e;
  while((e = readdir(d)) != NULL) fakelib_add(m, e->d_name);
  closedir(d);
  return 1;
}

/* fakelib2 replaces fakelib when it is there (ShadowMountPlus mounts one or the other). */
static void
scan_fakelib(const char *root, lib_mods_t *m) {
  char path[192];
  snprintf(path, sizeof(path), "%s/fakelib2", root);
  if(scan_libdir(path, m)) { m->fakelib2 = 1; return; }
  snprintf(path, sizeof(path), "%s/fakelib", root);
  scan_libdir(path, m);
}

/* The backport folder of a title under <scan_root>/backports, the way ShadowMountPlus (1.7beta6) picks it: the folder named
   exactly like the title id wins; else the first folder, in byte order of the names, that begins with the title id
   ("PPSA12345 Game Name"). Files are no candidates. 1 and the path in out, or 0 when there is none. */
int
ps5tm_backport_dir(const char *scan_root, const char *title_id, char *out, size_t out_len) {
  if(!scan_root || !title_id || !title_id[0] || !out || out_len < 2) return 0;
  char root[300], path[512];
  struct stat st;
  snprintf(root, sizeof(root), "%s/backports", scan_root);
  snprintf(path, sizeof(path), "%s/%s", root, title_id);
  if(stat(path, &st) == 0 && S_ISDIR(st.st_mode)) { snprintf(out, out_len, "%s", path); return 1; }
  DIR *d = opendir(root);
  if(!d) return 0;
  size_t tl = strlen(title_id);
  char best[256] = "";
  struct dirent *e;
  while((e = readdir(d))) {
    if(strncmp(e->d_name, title_id, tl) != 0 || (best[0] && strcmp(e->d_name, best) >= 0)) continue;
    snprintf(path, sizeof(path), "%s/%s", root, e->d_name);
    if(stat(path, &st) == 0 && S_ISDIR(st.st_mode)) snprintf(best, sizeof(best), "%s", e->d_name);
  }
  closedir(d);
  if(!best[0]) return 0;
  snprintf(out, out_len, "%s/%s", root, best);
  return 1;
}

/* Is this library in the backport folder (its names are only kept up to MOD_LIB_NAMES, so the folder itself is asked too)? */
static int
bp_has_lib(const lib_mods_t *bp, const char *bp_dir, const char *nm) {
  for(int k = 0; k < bp->nlibs; k++) if(!strcasecmp(bp->libs[k], nm)) return 1;
  char path[600];
  struct stat st;
  snprintf(path, sizeof(path), "%s/%s", bp_dir, nm);
  return stat(path, &st) == 0;
}

/* Adds the libraries of the game's own fakelib to those of its backport folder (bp_dir), those that folder does not bring itself. 1 when one was
   added. Read from the game's folder; of an image that is not mounted only what is remembered of it (own) can be taken. */
static int
add_game_libs(lib_mods_t *bp, const char *bp_dir, const char *source, const lib_mods_t *own) {
  char path[300];
  const int had = bp->nlibs + bp->more_libs;
  snprintf(path, sizeof(path), "%s/fakelib", source);
  DIR *d = opendir(path);
  if(d) {
    struct dirent *e;
    while((e = readdir(d)) != NULL) if(!bp_has_lib(bp, bp_dir, e->d_name)) fakelib_add(bp, e->d_name);
    closedir(d);
  } else {
    for(int i = 0; i < own->nlibs; i++) if(!bp_has_lib(bp, bp_dir, own->libs[i])) fakelib_add(bp, own->libs[i]);
    bp->more_libs += own->more_libs;                       /* without names: counted as they are */
    bp->extra_libs += own->more_libs;
  }
  return bp->nlibs + bp->more_libs > had;
}

/* The external backport folder ShadowMountPlus prefers over the game's own libraries:
   <scanpath>/backports/<TITLE_ID>[ suffix]/fakelib2, else .../fakelib. Looked for beside the game (or its image) and in the
   places ShadowMountPlus scans by default. Not cached: a few stat calls. Before 1.7beta14 this folder alone counts; since then its
   fakelib and the game's fakelib count together (a fakelib2, on either side, never does). Kraken Mount does the same from 0.6.3 on for a
   game it plays itself (kraken_held). */
static void
overlay_backports(const lib_game_t *g, lib_mods_t *m) {
  char roots[16][160];
  int  n = 0;
  const char *own = g->real_path[0] == '/' ? g->real_path
                  : strncmp(g->source, "/mnt/shadowmnt/", 15) ? g->source : "";    /* the folder or image of the game */
  if(own[0] == '/') {
    snprintf(roots[n], sizeof(roots[0]), "%s", own);
    char *sl = strrchr(roots[n], '/');
    if(sl && sl != roots[n]) { *sl = 0; n++; }
  }
  snprintf(roots[n++], sizeof(roots[0]), "/data/homebrew");
  snprintf(roots[n++], sizeof(roots[0]), "/data/etaHEN/games");
  snprintf(roots[n++], sizeof(roots[0]), "/mnt/ext0/etaHEN/games");
  snprintf(roots[n++], sizeof(roots[0]), "/mnt/ext1/etaHEN/games");
  for(int u = 0; u < 4 && n < 16; u++) snprintf(roots[n++], sizeof(roots[0]), "/mnt/usb%d/etaHEN/games", u);

  for(int i = 0; i < n; i++) {
    char base[240], p2[300];
    if(ps5tm_usbeject_settling(roots[i])) continue;        /* a drive that is being ejected is not looked at (22.11.2026) */
    if(!ps5tm_backport_dir(roots[i], g->title_id, base, sizeof(base))) continue;
    lib_mods_t t;
    memset(&t, 0, sizeof(t));
    snprintf(p2, sizeof(p2), "%s/fakelib2", base);
    int is2 = 1;
    if(!scan_libdir(p2, &t)) {
      snprintf(p2, sizeof(p2), "%s/fakelib", base);
      is2 = 0;
      if(!scan_libdir(p2, &t)) continue;
    }
    if(t.nlibs + t.more_libs == 0) continue;               /* an empty folder is not an overlay */
    const int both = !is2 && !m->fakelib2 && (g->kraken_held ? ps5tm_kraken_merges_fakelib() : ps5tm_smp_merges_fakelib())
                     && add_game_libs(&t, p2, g->source, m);
    m->ampr = t.ampr;
    m->playgo = t.playgo;
    m->extra_libs = t.extra_libs;
    m->nlibs = t.nlibs;
    m->more_libs = t.more_libs;
    memcpy(m->libs, t.libs, sizeof(m->libs));
    m->fakelib2 = is2;
    m->bp_from = both ? 3 : 2;
    return;
  }
  if(m->nlibs + m->more_libs > 0) m->bp_from = 1;
}

static int64_t
stat_mtime(const char *path, int64_t *size) {
  struct stat st;
  if(stat(path, &st) != 0) return -1;
  if(size) *size = (int64_t)st.st_size;
  return (int64_t)st.st_mtime;
}

/* Called from refresh(), with g_refresh_lock held. */
static void
detect_mods(lib_game_t *g) {
  lib_mods_t *m = &g->mods;
  memset(m, 0, sizeof(*m));
  if(g->platform != 0 || !g->source[0]) return;           /* MODS_NONE */

  struct stat st;
  if(stat(g->source, &st) != 0 || !S_ISDIR(st.st_mode)) {
    /* An image that is not mounted: what was found while it was (a game running from it, or the image probe at the
       start) is the last thing known, and better than "unknown". The pack marks (lz4, zstd) are kept too: they were read
       with the image (17.11.2026); the two live marks of a folder (ampr_index, playgo_log) are not known, the backport
       verdict is drawn again from the saved parts. */
    if(!strncmp(g->source, "/mnt/shadowmnt/", 15)) {
      for(int i = 0; i < g_mods_cached; i++) {
        mods_cache_t *c = &g_mods_cache[i];
        if(strcmp(c->title_id, g->title_id)) continue;   /* by title only: ShadowMountPlus gives the mount point another name after every mount */
        *m = c->mods;
        m->ampr_index = 0;
        m->playgo_log = 0;
        overlay_backports(g, m);
        uint32_t eb0 = (m->eboot_sdk >> 16) & 0xFFFF;
        uint32_t pj0 = (uint32_t)(g->param_sdk >> 48) & 0xFFFF;
        m->backport = m->extra_libs > 0 || (eb0 && pj0 && eb0 < pj0);
        return;
      }
    }
    m->state = MODS_UNREACHABLE;
    return;
  }

  char    path[192];
  int64_t eb_size = -1;
  snprintf(path, sizeof(path), "%s/eboot.bin", g->source);
  int64_t eb_mtime = stat_mtime(path, &eb_size);
  snprintf(path, sizeof(path), "%s/fakelib", g->source);
  int64_t fl_mtime = stat_mtime(path, NULL);
  snprintf(path, sizeof(path), "%s/fakelib2", g->source);
  int64_t fl2_mtime = stat_mtime(path, NULL);
  if(fl2_mtime > fl_mtime) fl_mtime = fl2_mtime;
  else if(fl2_mtime >= 0) fl_mtime += 1;                  /* a fakelib2 appearing must change the key */

  mods_cache_t *c = NULL;
  for(int i = 0; i < g_mods_cached; i++)
    if(!strcmp(g_mods_cache[i].title_id, g->title_id)) { c = &g_mods_cache[i]; break; }

  if(c && !strcmp(c->source, g->source) && c->eboot_mtime == eb_mtime &&
     c->eboot_size == eb_size && c->fakelib_mtime == fl_mtime) {
    *m = c->mods;
  } else {
    m->state     = MODS_CHECKED;
    scan_fakelib(g->source, m);
    m->eboot_sdk = eboot_sdk(g->source);
    if(!c && g_mods_cached < LIBRARY_MAX) c = &g_mods_cache[g_mods_cached++];
    if(c) {
      snprintf(c->title_id, sizeof(c->title_id), "%s", g->title_id);
      snprintf(c->source, sizeof(c->source), "%s", g->source);
      c->eboot_mtime   = eb_mtime;
      c->eboot_size    = eb_size;
      c->fakelib_mtime = fl_mtime;
      c->mods          = *m;
    }
  }

  /* These appear once the game has run; two stats, never cached. */
  snprintf(path, sizeof(path), "%s/ampr_emu.index", g->source);
  m->ampr_index = stat(path, &st) == 0;
  snprintf(path, sizeof(path), "%s/playlgo.log", g->source);
  m->playgo_log = stat(path, &st) == 0;
  snprintf(path, sizeof(path), "%s/ampr_assets.index", g->source);
  m->lz4 = stat(path, &st) == 0;
  snprintf(path, sizeof(path), "%s/ampr_zstd.index", g->source);
  m->zstd = stat(path, &st) == 0;
  if(c) { c->mods.lz4 = m->lz4; c->mods.zstd = m->zstd; }   /* an image: its pack marks stay known when it is unmounted again */
  overlay_backports(g, m);

  uint32_t eb = (m->eboot_sdk >> 16) & 0xFFFF;              /* 0x0400 = 4.00 */
  uint32_t pj = (uint32_t)(g->param_sdk >> 48) & 0xFFFF;    /* 0x0500 = 5.00 */
  m->backport = m->extra_libs > 0 || (eb && pj && eb < pj);
}

/* A game Kraken Mount (KrakenMount) plays from a .pkg has no folder of its own to look into. Kraken Mount unpacks what it runs with into its
   cache, <cache>/<TITLE_ID> (mounted as /system_ex/app/<TITLE_ID>): the eboot.bin - a backport's over the package's - and the fakelib it put
   together, the backport's or else the game's, plus the emulators it brings itself: ampr-emu-ng always (libSceAmpr.sprx), pgo_stub
   (libScePlayGo.sprx) for a game that uses PlayGo, the three files of dlc_emu when a dlc_emu.ini lies beside the game. So the cache says
   whether a backport is applied, as a folder does; Kraken Mount's own libraries are no backport and are left out, and so are its packs
   index and the marks of a folder (23.11.2026, Marsupilami 2 at the Pro: the param.json asks for 13.60, the eboot.bin is SDK 12.00, no
   backport, it runs on 12.00). Only for a title with nothing else to look at - no folder, no image, no installed package - and the cache
   of a .pkg (kraken.image). */
static int
kraken_own_lib(const char *nm, int dlc_ini) {
  if(!strcasecmp(nm, "libSceAmpr.sprx") || !strcasecmp(nm, "libScePlayGo.sprx")) return 1;
  return dlc_ini && (!strcasecmp(nm, "libSceAppContent.sprx") || !strcasecmp(nm, "libSceGameUpdate.sprx") ||
                     !strcasecmp(nm, "libSceNpEntitlementAccess.sprx"));
}

/* A title that ShadowMountPlus does not list and that Kraken Mount plays from a folder or an image (it has ShadowMountPlus's folders while that does
   not run): its source is Kraken Mount's live mount and its data the folder or the image file Kraken Mount names, not the mount.lnk ShadowMountPlus
   wrote once (Kraken Mount writes none). Without this, such an image game pointed at a dead /mnt/shadowmnt/... and was "not mounted", and copying
   or converting it had no source (review 28.11.2026). kr: a copy of Kraken Mount's list taken before the round. */
/* A title with no folder, image or installed package of its own that Kraken Mount plays from a .pkg file: the pages say so instead of "not
   known" or "unpack it into a folder" (audit 30.11.2026, L7). After detect_storage. */
static void
kraken_pkg_mark(lib_game_t *g, const ps5tm_kraken_game_t *kr, int n) {
  g->kraken_pkg = 0;
  if(!kr || n <= 0 || g->kraken_held || g->ps4mount) return;
  /* Kraken Mount's PS4 fake install (0.5.0) looks like an installed package to ShadowMountPlus (format "pkg"): its app.pkg in /user/app is a link
     into Kraken Mount's hold dir, a real install's is a file (review 14.12.2026). Those count as Kraken Mount's too; the format stays. */
  int ps4fake = 0;
  if(!strcmp(g->format, "pkg")) {
    char ap[64];
    struct stat st;
    snprintf(ap, sizeof ap, "/user/app/%s/app.pkg", g->title_id);
    ps4fake = lstat(ap, &st) == 0 && S_ISLNK(st.st_mode);
  }
  if(g->format[0] && !ps4fake) return;
  for(int i = 0; i < n; i++) {
    if(strcmp(kr[i].title_id, g->title_id) || kr[i].duplicate) continue;
    if(ps4fake && strcmp(kr[i].kind, "pkg")) continue;     /* kraken.c keeps "pkg" for both kinds of package (its "ps4pkg" too, kr_file_kind) */
    if(strcmp(kr[i].kind, "folder")) { g->kraken_pkg = 1; return; }
    /* a folder or an image in Kraken-Games (kraken_source leaves those as they are): the pages name Kraken Mount, not ShadowMountPlus */
    const char *data = kr[i].image[0] ? kr[i].image : kr[i].path;
    if(strstr(data, "/" PS5TM_KRAKEN_GAMES "/") || strstr(data, "/" PS5TM_KRAKEN_GAMES_OLD "/")) { g->kraken_pkg = 2; return; }
  }
}

static void
kraken_source(lib_game_t *g, const ps5tm_kraken_game_t *kr, int n) {
  ps5tm_smp_game_t s;
  if(!kr || n <= 0 || ps5tm_smp_find(g->title_id, &s) == 0) return;
  for(int i = 0; i < n; i++) {
    const ps5tm_kraken_game_t *k = &kr[i];
    if(strcmp(k->title_id, g->title_id) || k->duplicate) continue;      /* the copy it does not play is never the source */
    if(strcmp(k->kind, "folder") || !k->path[0]) return;                /* it plays a .pkg: as before */
    /* one in Kraken-Games stays as before (the mark KrakenMount, its cache): only ShadowMountPlus's folders and the drives' main folders, where a
       game Kraken Mount registered while ShadowMountPlus did not run has no mount.lnk at all, and one ShadowMountPlus registered once has a dead one
       (test at the Pro, 28.11.2026) */
    const char *data = k->image[0] ? k->image : k->path;
    if(strstr(data, "/" PS5TM_KRAKEN_GAMES "/") || strstr(data, "/" PS5TM_KRAKEN_GAMES_OLD "/")) return;
    /* the copy holds 191 bytes of a path: one that fills it may be cut, and a wrong path is worse than none */
    if(strlen(k->path) >= sizeof(k->path) - 1 || strlen(k->image) >= sizeof(k->image) - 1 || strlen(k->path) >= sizeof(g->source)) return;
    snprintf(g->source, sizeof(g->source), "%s", k->path);
    snprintf(g->real_path, sizeof(g->real_path), "%s", k->image[0] ? k->image : k->path);
    g->kraken_held = 1;
    return;
  }
}

static void
kraken_cache_mods(lib_game_t *g) {
  if(g->platform != 0 || g->source[0] || g->format[0] || g->mods.state != MODS_NONE) return;
  char dir[160], root[128], path[192];
  struct stat st;
  ps5tm_kraken_cache_dir(dir, sizeof(dir));
  if((size_t)snprintf(root, sizeof(root), "%s/%s", dir, g->title_id) >= sizeof(root)) return;
  snprintf(path, sizeof(path), "%s/kraken.image", root);
  if(stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return;

  lib_mods_t *m = &g->mods;
  int64_t eb_size = -1;
  snprintf(path, sizeof(path), "%s/eboot.bin", root);
  int64_t eb_mtime = stat_mtime(path, &eb_size);
  snprintf(path, sizeof(path), "%s/fakelib", root);
  int64_t fl_mtime = stat_mtime(path, NULL);
  snprintf(path, sizeof(path), "%s/fakelib2", root);
  int64_t fl2_mtime = stat_mtime(path, NULL);
  if(fl2_mtime > fl_mtime) fl_mtime = fl2_mtime;
  else if(fl2_mtime >= 0) fl_mtime += 1;

  mods_cache_t *c = NULL;
  for(int i = 0; i < g_mods_cached; i++)
    if(!strcmp(g_mods_cache[i].title_id, g->title_id)) { c = &g_mods_cache[i]; break; }
  if(c && !strcmp(c->source, root) && c->eboot_mtime == eb_mtime && c->eboot_size == eb_size && c->fakelib_mtime == fl_mtime) {
    *m = c->mods;
  } else {
    memset(m, 0, sizeof(*m));
    m->state = MODS_CHECKED;
    snprintf(path, sizeof(path), "%s/dlc_emu.ini", root);
    const int dlc_ini = stat(path, &st) == 0;
    snprintf(path, sizeof(path), "%s/fakelib2", root);
    DIR *d = opendir(path);
    if(d) m->fakelib2 = 1;
    else {
      snprintf(path, sizeof(path), "%s/fakelib", root);
      d = opendir(path);
    }
    if(d) {
      struct dirent *e;
      while((e = readdir(d)) != NULL)
        if(!kraken_own_lib(e->d_name, dlc_ini)) fakelib_add(m, e->d_name);
      closedir(d);
    }
    if(m->nlibs + m->more_libs > 0) m->bp_from = 1;
    m->eboot_sdk = eboot_sdk(root);
    if(!c && g_mods_cached < LIBRARY_MAX) c = &g_mods_cache[g_mods_cached++];
    if(c) {
      memset(c, 0, sizeof(*c));
      snprintf(c->title_id, sizeof(c->title_id), "%s", g->title_id);
      snprintf(c->source, sizeof(c->source), "%s", root);
      c->eboot_mtime   = eb_mtime;
      c->eboot_size    = eb_size;
      c->fakelib_mtime = fl_mtime;
      c->mods          = *m;
    }
  }
  uint32_t eb = (m->eboot_sdk >> 16) & 0xFFFF;
  uint32_t pj = (uint32_t)(g->param_sdk >> 48) & 0xFFFF;
  m->backport = m->extra_libs > 0 || (eb && pj && eb < pj);
}


/* Real, current size on disk. The database's own "size" is only the local
   part for a title kept elsewhere (see the file header) — a placeholder set
   once at registration, not the live size. One stat() for a single-file
   image; summed recursively for a folder, the same judgement gamecopy.c and
   gameconvert.c already make before moving or converting one.

   -1 whenever the answer would be a guess: a read error half way (a drive
   pulled during the walk), a tree deeper than any game, a folder that is gone.
   A partial sum is worse than none — a 280 GB game would show as 12. */
/* Time budget for the folder walks of one refresh (audit 11.11.2026, F-03): 0 = none. A walk that runs past it gives -1
   ("not known"), real_size() then keeps the last size it had, and what was finished stays cached for the next round. */
static uint64_t g_walk_deadline_ms;

static int64_t
dir_size(const char *path, int depth) {
  if(depth > 32) return -1;
  if(g_walk_deadline_ms && ps5tm_mono_ms() > g_walk_deadline_ms) return -1;
  if(ps5tm_usbeject_active()) return -1;           /* a drive is being cut off (or just was): the walk ends at once, the eject waits for it (drivegate.c) */
  DIR *d = opendir(path);
  if(!d) return -1;
  int64_t total = 0;
  struct dirent *e;
  char child[600];
  for(;;) {
    errno = 0;
    e = readdir(d);
    if(!e) {
      if(errno != 0) total = -1;               /* an error, not the end */
      break;
    }
    if(!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    if(snprintf(child, sizeof(child), "%s/%s", path, e->d_name) >= (int)sizeof(child)) continue;
    if(g_walk_deadline_ms && ps5tm_mono_ms() > g_walk_deadline_ms) { total = -1; break; }
    struct stat st;
    if(lstat(child, &st) != 0) {
      if(errno == ENOENT) continue;            /* gone since readdir: fine */
      total = -1;
      break;
    }
    if(S_ISDIR(st.st_mode)) {
      int64_t sub = dir_size(child, depth + 1);
      if(sub < 0) { total = -1; break; }
      total += sub;
    } else if(S_ISREG(st.st_mode)) {
      total += (int64_t)st.st_size;
    }
  }
  closedir(d);
  return total;
}

/* A single file (an image) is one stat(). A folder is walked, at most once per
   SIZE_TTL_MS; when the walk fails — the drive is gone — the last size known
   still beats the database's, which is only the local part. Called from
   refresh(), with g_refresh_lock held. */
static int64_t
real_size(const char *path, int is_folder) {
  /* a drive that is being ejected is not walked (22.11.2026); the size last known stays */
  if(!is_folder && ps5tm_usbeject_settling(path)) return -1;
  if(!is_folder) {
    struct stat st;
    return stat(path, &st) == 0 ? (int64_t)st.st_size : -1;
  }

  size_cache_t *c = NULL, *oldest = NULL;
  for(int i = 0; i < g_sizes_cached; i++) {
    if(!strcmp(g_size_cache[i].path, path)) { c = &g_size_cache[i]; break; }
    if(!oldest || g_size_cache[i].ms < oldest->ms) oldest = &g_size_cache[i];
  }
  uint64_t now = ps5tm_mono_ms();
  if(c && now - c->ms < c->ttl_ms) return c->size;
  if(ps5tm_usbeject_settling(path)) return c ? c->size : -1;

  int64_t sz = dir_size(path, 0);
  if(sz < 0) return c ? c->size : -1;

  if(!c) {
    if(g_sizes_cached < LIBRARY_MAX) c = &g_size_cache[g_sizes_cached++];
    else c = oldest;
  }
  if(c) {
    snprintf(c->path, sizeof(c->path), "%s", path);
    c->size   = sz;
    c->ms     = now;
    c->ttl_ms = SIZE_TTL_MS;
    c->wall_s = (int64_t)(ps5tm_now_ms() / 1000);
  }
  return sz;
}

/* Where a title's data really lies, and in what form.
 *
 * ShadowMountPlus knows best where it has one (smp.c): the real image file
 * or folder, and the image's filesystem. On the test console (29.09.2026)
 * the extensions and its image types matched one to one — .exfat exfatfs,
 * .ffpkg ufs, .ffpfs pfs, .ffpfsc pfsc — so the extension decides and the
 * image type fills in for an unusual name. Without it: a mount.lnk into
 * /mnt/shadowmnt is some image, one anywhere else a folder, and no mount.lnk
 * but an app.pkg is an installed package. Called from refresh(). */
static void
detect_storage(lib_game_t *g) {
  const char *fmt = "";
  ps5tm_smp_game_t s;
  if(ps5tm_smp_find(g->title_id, &s) == 0) {
    g->smp           = 1;
    g->smp_mounted   = s.mounted;
    g->smp_available = s.available;
    g->smp_can_move   = s.available && ps5tm_smp_can("move_game_source");
    g->smp_can_unpack = s.available && ps5tm_smp_can("unpack_game_image");
    snprintf(g->real_path, sizeof(g->real_path), "%s", s.path);
    const char *ext = strrchr(s.path, '.');
    const char *sl  = strrchr(s.path, '/');
    if(ext && sl && ext < sl) ext = NULL;
    if(!strcmp(s.source_type, "folder"))                fmt = "folder";
    else if(!strcmp(s.source_type, "pkg"))              fmt = "pkg";      /* ShadowMountPlus 1.7-beta4+ lists installed packages */
    else if(ext && !strcasecmp(ext, ".pkg"))            fmt = "pkg";      /* installed package (app.pkg), not an image */
    else if(ext && !strcasecmp(ext, ".exfat"))          fmt = "exfat";
    else if(ext && !strcasecmp(ext, ".ffpkg"))          fmt = "ffpkg";
    else if(ext && !strcasecmp(ext, ".ffpfs"))          fmt = "ffpfs";
    else if(ext && !strcasecmp(ext, ".ffpfsc"))         fmt = "ffpfsc";
    else if(!strcmp(s.image_type, "exfatfs"))           fmt = "exfat";
    else if(!strcmp(s.image_type, "ufs"))               fmt = "ffpkg";
    else if(!strcmp(s.image_type, "pfs"))               fmt = "ffpfs";
    else if(!strcmp(s.image_type, "pfsc"))              fmt = "ffpfsc";
    else                                                fmt = "image";
    if(!strcmp(fmt, "pkg") && sl) g->real_path[sl - s.path] = 0;       /* an installed package: its folder, like the branch below */
  } else if(g->kraken_held) {
    /* Kraken Mount plays it (kraken_source set real_path): a folder, or the image file, whose format its name tells */
    const char *ext = strrchr(g->real_path, '.'), *sl = strrchr(g->real_path, '/');
    if(ext && sl && ext < sl) ext = NULL;
    if(!strcmp(g->real_path, g->source))      fmt = "folder";
    else if(ext && !strcasecmp(ext, ".exfat"))  fmt = "exfat";
    else if(ext && !strcasecmp(ext, ".ffpkg"))  fmt = "ffpkg";
    else if(ext && !strcasecmp(ext, ".ffpfs"))  fmt = "ffpfs";
    else if(ext && !strcasecmp(ext, ".ffpfsc")) fmt = "ffpfsc";
    else                                        fmt = "image";
  } else if(g->source[0] && strncmp(g->source, "/mnt/shadowmnt", 14)) {
    snprintf(g->real_path, sizeof(g->real_path), "%s", g->source);
    fmt = "folder";
  } else if(g->source[0]) {
    fmt = "image";                          /* mounted from a file unknown */
  } else {
    static const char *const roots[] = {
      "/user/app/", "/mnt/ext0/user/app/", "/mnt/ext1/user/app/"
    };
    for(size_t i = 0; i < sizeof(roots) / sizeof(roots[0]); i++) {
      char path[80];
      struct stat st;
      snprintf(path, sizeof(path), "%s%s/app.pkg", roots[i], g->title_id);
      if(stat(path, &st) != 0) continue;
      /* /user/app/<TID>/app.pkg as a link: Kraken Mount's PS4 fake install (0.5.0), not an installed game (review 14.12.2026) */
      /* An old PS4Mount game still mounted (app update, console not restarted yet) has a link there too: it stays "pkg" with its
         PS4Mount label and hand-over hint, as in v2.13.0 (review 14.12.2026) */
      if(i == 0 && (lstat(path, &st) != 0 || !S_ISREG(st.st_mode)) && !ps4m_title_managed(g->title_id)) continue;
      snprintf(g->real_path, sizeof(g->real_path), "%s%s", roots[i], g->title_id);
      fmt = "pkg";
      break;
    }
  }
  snprintf(g->format, sizeof(g->format), "%s", fmt);
  /* A PS4Mount game looks like any installed package (an app.pkg in /user/app), but plays from the USB drive: the
     list says so, so it is not taken for one the package installer put on the console. The format stays "pkg", the
     same things may (not) be done with it. */
  g->ps4mount = !strcmp(fmt, "pkg") && ps4m_title_managed(g->title_id);

  if(g->real_path[0] == '/' && strcmp(fmt, "pkg")) {
    int64_t sz = real_size(g->real_path, !strcmp(fmt, "folder"));
    if(sz >= 0) g->size = sz;
  }
}


/* ---- the cache folder (libcache.c): seeded before the first scan, written after each ---- */

static mods_cache_t *
mods_find(const char *tid) {
  for(int i = 0; i < g_mods_cached; i++)
    if(!strcmp(g_mods_cache[i].title_id, tid)) return &g_mods_cache[i];
  return NULL;
}

static size_cache_t *
sizes_find(const char *path) {
  for(int i = 0; i < g_sizes_cached; i++)
    if(!strcmp(g_size_cache[i].path, path)) return &g_size_cache[i];
  return NULL;
}

static int g_cache_seeded;                  /* refresh() only, under g_refresh_lock */

/* What the metas of an earlier run knew goes into the memory caches — once, and only the
   slow parts: the mods answer (judged afterwards against the keys of eboot.bin and fakelib
   like any other entry) and the size of a folder (good for SIZE_SEED_TTL_MS from the day it
   was measured; an older one is kept as a fallback for a drive that is gone, and measured
   again). Called from refresh(). */
static void
cache_seed(void) {
  if(g_cache_seeded) return;
  g_cache_seeded = 1;
  ps5tm_libmeta_t *v = calloc(LIBRARY_MAX, sizeof(*v));
  if(!v) return;
  unsigned n = ps5tm_libcache_load(v, LIBRARY_MAX);
  int64_t  now_s = (int64_t)(ps5tm_now_ms() / 1000);
  uint64_t mono  = ps5tm_mono_ms();
  for(unsigned i = 0; i < n; i++) {
    const ps5tm_libmeta_t *m = &v[i];
    if(m->mods_checked && m->source[0] && !mods_find(m->title_id) && g_mods_cached < LIBRARY_MAX) {
      mods_cache_t *c = &g_mods_cache[g_mods_cached++];
      memset(c, 0, sizeof(*c));
      snprintf(c->title_id, sizeof(c->title_id), "%s", m->title_id);
      snprintf(c->source, sizeof(c->source), "%s", m->source);
      c->eboot_mtime   = m->eboot_mtime;
      c->eboot_size    = m->eboot_size;
      c->fakelib_mtime = m->fakelib_mtime;
      lib_mods_t *md = &c->mods;
      md->state      = MODS_CHECKED;
      md->backport   = m->backport;
      md->ampr       = m->ampr;
      md->playgo     = m->playgo;
      md->lz4        = m->lz4;
      md->zstd       = m->zstd;
      md->fakelib2   = m->fakelib2;
      md->extra_libs = m->extra_libs;
      md->eboot_sdk  = m->eboot_sdk;
      md->more_libs  = m->more_libs;
      md->nlibs      = m->nlibs < MOD_LIB_NAMES ? m->nlibs : MOD_LIB_NAMES;
      for(int k = 0; k < md->nlibs; k++) snprintf(md->libs[k], sizeof(md->libs[k]), "%s", m->libs[k]);
    }
    if(!strcmp(m->format, "folder") && m->size_path[0] == '/' && m->size >= 0 && !sizes_find(m->size_path) &&
       g_sizes_cached < LIBRARY_MAX) {
      size_cache_t *c = &g_size_cache[g_sizes_cached++];
      int64_t age_s = now_s - m->size_at;
      uint64_t age_ms = age_s > 0 ? (uint64_t)age_s * 1000 : 0;
      int fresh = m->size_at > 0 && age_s >= 0 && age_ms < SIZE_SEED_TTL_MS;
      memset(c, 0, sizeof(*c));
      snprintf(c->path, sizeof(c->path), "%s", m->size_path);
      c->size   = m->size;
      c->wall_s = m->size_at;
      /* What is left of its life, counted from now: the monotonic clock may have run for less time than
         the size is old (a console that has just started), so it cannot be counted back from. An older
         size counts no more at all; it is what a drive that is gone leaves to show. */
      c->ms     = mono;
      c->ttl_ms = fresh ? (uint32_t)(SIZE_SEED_TTL_MS - age_ms) : 0;
    }
  }
  free(v);
}

/* The cover as the database names it, else where the system keeps covers. 0 and the path, or -1. */
static int
cover_source(const char *db_path, const char *tid, char *path, size_t path_len) {
  struct stat st;
  if(db_path[0] && stat(db_path, &st) == 0) {
    snprintf(path, path_len, "%s", db_path);
    return 0;
  }
  static const char *const fallback[] = {
    "/user/appmeta/%s/icon0.png",
    "/user/app/%s/sce_sys/icon0.png",
  };
  for(size_t i = 0; i < sizeof(fallback) / sizeof(fallback[0]); i++) {
    snprintf(path, path_len, fallback[i], tid);
    if(stat(path, &st) == 0) return 0;
  }
  path[0] = 0;
  return -1;
}

/* After a scan: the finished list goes to the cache folder (only titles whose record changed
   are written), and every cover gets its copy. Called from refresh(), g_lock not held. */
static void
cache_save(const lib_game_t *list, int n) {
  if(n <= 0) return;
  ps5tm_libmeta_t *v = calloc((size_t)n, sizeof(*v));
  if(!v) return;
  for(int i = 0; i < n; i++) {
    const lib_game_t *g = &list[i];
    ps5tm_libmeta_t  *m = &v[i];
    snprintf(m->title_id, sizeof(m->title_id), "%s", g->title_id);
    snprintf(m->content_id, sizeof(m->content_id), "%s", g->content_id);
    snprintf(m->name, sizeof(m->name), "%s", g->name);
    snprintf(m->version, sizeof(m->version), "%s", g->version);
    snprintf(m->source, sizeof(m->source), "%s", g->source);
    snprintf(m->format, sizeof(m->format), "%s", g->format);
    snprintf(m->real_path, sizeof(m->real_path), "%s", g->real_path);
    m->platform = g->platform;
    m->size     = -1;
    const mods_cache_t *mc = g->mods.state == MODS_CHECKED ? mods_find(g->title_id) : NULL;
    if(mc) {
      /* what was found in the game itself, as the keys below say it: g->mods carries the backport folder's files on top (overlay_backports), and those
         came back as the game's own after a restart, also when the folder was gone (review 16.12.2026) */
      const lib_mods_t *md = &mc->mods;
      m->mods_checked  = 1;
      m->backport      = md->backport;
      m->ampr          = md->ampr;
      m->playgo        = md->playgo;
      m->lz4           = md->lz4;
      m->zstd          = md->zstd;
      m->fakelib2      = md->fakelib2;
      m->extra_libs    = md->extra_libs;
      m->eboot_sdk     = md->eboot_sdk;
      m->more_libs     = md->more_libs;
      m->nlibs         = md->nlibs;
      for(int k = 0; k < md->nlibs && k < MOD_LIB_NAMES; k++) snprintf(m->libs[k], sizeof(m->libs[k]), "%s", md->libs[k]);
      m->eboot_mtime   = mc->eboot_mtime;
      m->eboot_size    = mc->eboot_size;
      m->fakelib_mtime = mc->fakelib_mtime;
    }
    if(!strcmp(g->format, "folder") && g->real_path[0] == '/') {
      const size_cache_t *sc = sizes_find(g->real_path);
      if(sc && sc->size >= 0) {
        snprintf(m->size_path, sizeof(m->size_path), "%s", g->real_path);
        m->size    = sc->size;
        m->size_at = sc->wall_s;
      }
    }
  }
  ps5tm_libcache_save(v, (unsigned)n);
  free(v);

  for(int i = 0; i < n; i++) {
    char src[200];
    if(cover_source(list[i].cover, list[i].title_id, src, sizeof(src)) == 0)
      ps5tm_libcache_cover_put(list[i].title_id, list[i].cover_ts, src);
  }
}


/* The whole file in one read. The shell rewrites it in place (rollback
   journal, journal_mode delete), so a read can catch it halfway. Two guards:
   no read while a journal says a write is under way — except on the last
   try, in case a crash left one behind — and the header's change counter
   must be the same before and after. */
static unsigned char *
read_appdb(size_t *size_out, char *err, size_t err_len) {
  for(int attempt = 0; attempt < 5; attempt++) {
    if(attempt) usleep(120 * 1000);
    struct stat js;
    if(attempt < 4 && stat(APPDB_JOURNAL, &js) == 0 && js.st_size > 0) {
      snprintf(err, err_len, "Die Konsole schreibt gerade in ihre App-Datenbank.");
      continue;
    }

    int fd = open(APPDB_PATH, O_RDONLY);
    if(fd < 0) {
      snprintf(err, err_len, "Die App-Datenbank der Konsole ist nicht lesbar.");
      return NULL;
    }
    struct stat st;
    if(fstat(fd, &st) != 0 || st.st_size < 512 ||
       (uint64_t)st.st_size > APPDB_MAX_BYTES) {
      close(fd);
      snprintf(err, err_len, "Die App-Datenbank hat eine unerwartete Größe.");
      return NULL;
    }
    size_t n = (size_t)st.st_size;
    unsigned char *buf = malloc(n);
    if(!buf) {
      close(fd);
      snprintf(err, err_len, "Kein Speicher für die App-Datenbank.");
      return NULL;
    }
    size_t got = 0;
    while(got < n) {
      ssize_t r = read(fd, buf + got, n - got);
      if(r <= 0) break;
      got += (size_t)r;
    }
    unsigned char again[4];
    int same = got == n && lseek(fd, 24, SEEK_SET) == 24 &&
               read(fd, again, 4) == 4 && memcmp(again, buf + 24, 4) == 0;
    close(fd);
    /* The counter in the header changes with the first page of a write, so a
       writer that began after the first look and is still busy with the later
       pages passes the comparison above. Its journal gives it away. */
    if(same && attempt < 4 && stat(APPDB_JOURNAL, &js) == 0 && js.st_size > 0)
      same = 0;
    if(same) { *size_out = n; return buf; }
    free(buf);
    snprintf(err, err_len, "Die App-Datenbank änderte sich beim Lesen.");
  }
  return NULL;
}


typedef struct {
  lib_game_t *list;
  int         count;
  int c_tid, c_cid, c_name, c_size, c_inst, c_icon, c_plat, c_disp, c_json;
  int c_link;
  int truncated;                  /* the table has more rows than fit */
} content_ctx_t;

/* What a tile press opens. Games carry "psgm:play?id=<their id>"; a homebrew
   tile may point at a local web page instead (the game compressor:
   "http://127.0.0.1:5910/"). Anything else is not passed on — the link ends
   up in a notification button. */
static void
tile_link(const char *in, const char *tid, char *out, size_t out_len) {
  char want[32];
  snprintf(want, sizeof(want), "psgm:play?id=%s", tid);
  out[0] = 0;
  if(!strcmp(in, want) ||
     ((!strncmp(in, "http://127.0.0.1:", 17) || !strncmp(in, "http://localhost:", 17))
      && !strpbrk(in, "\"\\ <>")))
    snprintf(out, out_len, "%s", in);
  else if(!strncmp(tid, "PPSA", 4) || !strncmp(tid, "CUSA", 4))
    snprintf(out, out_len, "%s", want);
}

static int
content_row(void *ctx, const sqlro_table_t *t, const sqlro_row_t *r) {
  content_ctx_t *c = ctx;
  (void)t;
  if(c->count >= LIBRARY_SCAN_MAX) { c->truncated = 1; return 1; }

  lib_game_t *g = &c->list[c->count];
  memset(g, 0, sizeof(*g));
  if(sqlro_text(r, c->c_tid, g->title_id, sizeof(g->title_id)) != 0 ||
     !is_title_id(g->title_id))
    return 0;
  sqlro_text(r, c->c_cid, g->content_id, sizeof(g->content_id));
  sqlro_text(r, c->c_name, g->name, sizeof(g->name));

  int64_t v;
  g->size     = sqlro_int(r, c->c_size, &v) == 0 && v >= 0 ? v : -1;
  g->platform = sqlro_int(r, c->c_plat, &v) == 0 && (v == 0 || v == 1)
                  ? (int)v : -1;
  g->disp     = sqlro_int(r, c->c_disp, &v) == 0 ? (int)v : -1;
  g->played_s = -1;

  char tmp[200];
  if(sqlro_text(r, c->c_inst, tmp, sizeof(tmp)) == 0)
    iso_time(tmp, g->installed, sizeof(g->installed));

  tmp[0] = 0;
  sqlro_text(r, c->c_link, tmp, sizeof(tmp));
  tile_link(tmp, g->title_id, g->deeplink, sizeof(g->deeplink));

  /* "/user/app/PPSA20396/sce_sys/icon0.png?ts=1790453939" */
  if(sqlro_text(r, c->c_icon, tmp, sizeof(tmp)) == 0) {
    char *q = strchr(tmp, '?');
    if(q) {
      *q = 0;
      /* Digits only: it goes into the cover's URL. */
      size_t k = 0;
      if(!strncmp(q + 1, "ts=", 3))
        for(const char *d = q + 4;
            *d >= '0' && *d <= '9' && k + 1 < sizeof(g->cover_ts); d++)
          g->cover_ts[k++] = *d;
      g->cover_ts[k] = 0;
    }
    if(cover_ok(tmp, g->title_id))
      snprintf(g->cover, sizeof(g->cover), "%s", tmp);
  }

  /* AppInfoJson: the title's param.json or param.sfo as the system keeps it. */
  if(c->c_json >= 0 && c->c_json < r->ncols &&
     r->kind[c->c_json] == SQLRO_TEXT && r->len[c->c_json] > 2) {
    cJSON *j = cJSON_ParseWithLength((const char *)r->data[c->c_json],
                                     r->len[c->c_json]);
    if(j) {
      if(g->platform < 0) {
        const cJSON *pl = cJSON_GetObjectItem(j, "_ps_platform");
        if(cJSON_IsNumber(pl) && (pl->valueint == 0 || pl->valueint == 1))
          g->platform = pl->valueint;
      }
      const cJSON *ver = cJSON_GetObjectItem(j, "CONTENT_VERSION");
      if(!cJSON_IsString(ver)) ver = cJSON_GetObjectItem(j, "APP_VER");
      if(cJSON_IsString(ver))
        snprintf(g->version, sizeof(g->version), "%s", ver->valuestring);
      system_version(j, g->platform, g->system_ver, sizeof(g->system_ver));
      /* "0x0500000000000000" — the SDK the title was built with, which a
         backport leaves in param.json while it patches eboot.bin. */
      const cJSON *sdk = cJSON_GetObjectItem(j, "SDK_VERSION");
      if(cJSON_IsString(sdk))
        g->param_sdk = strtoull(sdk->valuestring, NULL, 0);
      else if(cJSON_IsNumber(sdk) && sdk->valuedouble > 0 &&
              sdk->valuedouble < 1.8e19)
        g->param_sdk = (uint64_t)sdk->valuedouble;
      cJSON_Delete(j);
    }
  }
  if(g->platform < 0) {
    if(!strncmp(g->title_id, "PPSA", 4)) g->platform = 0;
    else if(!strncmp(g->title_id, "CUSA", 4)) g->platform = 1;
  }

  c->count++;
  return 0;
}


typedef struct {
  lib_game_t *list;
  int        *count;
  int        *truncated;
  int         seen;
  int c_tid, c_name, c_cid, c_vis, c_disp, c_played, c_time, c_order;
} tile_ctx_t;

static int
tile_row(void *ctx, const sqlro_table_t *t, const sqlro_row_t *r) {
  tile_ctx_t *c = ctx;
  (void)t;
  int64_t vis = 0, disp = 0, v;
  if(sqlro_int(r, c->c_vis, &vis) != 0 || vis != 1) return 0;
  if(sqlro_int(r, c->c_disp, &disp) != 0 || disp != ROW_GAMES) return 0;

  char tid[12];
  if(sqlro_text(r, c->c_tid, tid, sizeof(tid)) != 0 || !is_title_id(tid))
    return 0;
  c->seen++;

  lib_game_t *g = NULL;
  for(int i = 0; i < *c->count; i++)
    if(!strcmp(c->list[i].title_id, tid)) { g = &c->list[i]; break; }
  if(!g) {
    /* A tile without an installed-content row: keep what the tile knows. When
       there is no room left this one is skipped, not the rest of the scan —
       the tiles behind it may well be on the list already. */
    if(*c->count >= LIBRARY_SCAN_MAX) { *c->truncated = 1; return 0; }
    g = &c->list[(*c->count)++];
    memset(g, 0, sizeof(*g));
    snprintf(g->title_id, sizeof(g->title_id), "%s", tid);
    sqlro_text(r, c->c_cid, g->content_id, sizeof(g->content_id));
    g->size     = -1;
    g->platform = !strncmp(tid, "PPSA", 4) ? 0 : !strncmp(tid, "CUSA", 4) ? 1 : -1;
    tile_link("", tid, g->deeplink, sizeof(g->deeplink));
  }
  if(!g->name[0]) sqlro_text(r, c->c_name, g->name, sizeof(g->name));

  char tmp[40];
  if(sqlro_text(r, c->c_played, tmp, sizeof(tmp)) == 0)
    iso_time(tmp, g->last_played, sizeof(g->last_played));
  g->played_s = sqlro_int(r, c->c_time, &v) == 0 && v >= 0 ? v : -1;
  g->order    = sqlro_int(r, c->c_order, &v) == 0 ? v : 0;
  g->picked   = 1;
  return 0;
}


static int
by_recent(const void *a, const void *b) {
  const lib_game_t *x = a, *y = b;
  if(x->order != y->order) return x->order < y->order ? 1 : -1;
  return strcmp(x->title_id, y->title_id);
}

/* Keeps only the titles of the list just read (audit F-257): the check cache never gave up an entry, and a full one (256) made every new title unreadable
   for the image reader and sent it to the mount fallback again and again. Called from refresh(), with g_refresh_lock held. */
static void
mods_prune(const lib_game_t *list, int n) {
  int k = 0;
  for(int i = 0; i < g_mods_cached; i++) {
    int keep = 0;
    for(int j = 0; j < n && !keep; j++) keep = !strcmp(list[j].title_id, g_mods_cache[i].title_id);
    if(!keep) continue;
    if(k != i) g_mods_cache[k] = g_mods_cache[i];
    k++;
  }
  memset(&g_mods_cache[k], 0, (size_t)(g_mods_cached - k) * sizeof(g_mods_cache[0]));      /* no stale copies behind the list: a new entry starts clean (review 18.11.) */
  g_mods_cached = k;
}

/* Set by ps5tm_library_forget() and by a read an eject cut short (described below, at ensure_fresh). */
static int g_dirty;

/* Reads the database and replaces the cache. Called with g_refresh_lock held
   and g_lock NOT held: everything slow happens before g_lock is taken, once,
   to publish the finished list. */
static void
refresh(void) {
  char err[160] = "";
  size_t size = 0;
  g_walk_deadline_ms = ps5tm_mono_ms() + 20000;    /* folder walks of this round: at most 20 s (F-03) */
  unsigned char *file = read_appdb(&size, err, sizeof(err));
  lib_game_t    *list = calloc(LIBRARY_SCAN_MAX, sizeof(lib_game_t));       /* 1,26 MB of heap, freed at the end (audit F-253) */
  sqlro_table_t *tab  = malloc(sizeof(sqlro_table_t));
  sqlro_db_t     db;
  int count = 0, user_matched = 0, from_tiles = 0, ok = 0, truncated = 0;
  int cache_on = ps5tm_libcache_enabled();
  /* the change counter of exactly this copy of app.db, published with the list (ensure_fresh compares it) */
  const int counter_ok = file && size >= 28;
  const uint32_t counter = counter_ok ? ((uint32_t)file[24] << 24) | ((uint32_t)file[25] << 16) |
                                        ((uint32_t)file[26] << 8) | file[27] : 0;
  if(cache_on) cache_seed();

  if(!file || !list || !tab) {
    if(!err[0]) snprintf(err, sizeof(err), "Kein Speicher für die Spieleliste.");
    goto done;
  }
  if(sqlro_open_mem(&db, file, size) != 0) {
    snprintf(err, sizeof(err), "Die App-Datenbank hat ein unbekanntes Format.");
    goto done;
  }

  if(sqlro_find_table(&db, "tbl_contentinfo", tab) != 0) {
    snprintf(err, sizeof(err), "In der App-Datenbank fehlt tbl_contentinfo.");
    goto done;
  }
  content_ctx_t cc = {
    list, 0,
    sqlro_col(tab, "titleId"), sqlro_col(tab, "contentId"),
    sqlro_col(tab, "titleName"), sqlro_col(tab, "size"),
    sqlro_col(tab, "installTime"), sqlro_col(tab, "icon0Info"),
    sqlro_col(tab, "platform"), sqlro_col(tab, "dispLocation"),
    sqlro_col(tab, "AppInfoJson"), sqlro_col(tab, "pprDeeplinkUri"),
    0,
  };
  if(cc.c_tid < 0 || sqlro_scan(&db, tab, content_row, &cc) < 0) {
    snprintf(err, sizeof(err), "tbl_contentinfo ließ sich nicht lesen.");
    goto done;
  }
  count     = cc.count;
  truncated = cc.truncated;

  /* The foreground user's tiles; failing that, any user's. */
  char name[40] = "";
  int uid = -1;
  if(ps5tm_user_service_active_user(&uid) == 0 && uid > 0) {
    snprintf(name, sizeof(name), "tbl_iconinfo_%010u", (unsigned)uid);
    user_matched = sqlro_find_table(&db, name, tab) == 0;
  }
  int have_tiles = user_matched;
  if(!have_tiles &&
     sqlro_find_table_prefix(&db, "tbl_iconinfo_", name, sizeof(name)) == 0)
    have_tiles = sqlro_find_table(&db, name, tab) == 0;

  if(have_tiles) {
    tile_ctx_t tc = {
      list, &count, &truncated, 0,
      sqlro_col(tab, "titleId"), sqlro_col(tab, "titleName"),
      sqlro_col(tab, "contentId"), sqlro_col(tab, "visible"),
      sqlro_col(tab, "dispLocation"), sqlro_col(tab, "lastPlayedDate"),
      sqlro_col(tab, "playedTimeOnConsole"), sqlro_col(tab, "lastAccessIndex"),
    };
    if(tc.c_tid >= 0 && tc.c_vis >= 0 && tc.c_disp >= 0 &&
       sqlro_scan(&db, tab, tile_row, &tc) >= 0)
      from_tiles = 1;
  }
  if(!from_tiles) {
    /* No tile table to go by: the games row as the content table files it. */
    for(int i = 0; i < count; i++) list[i].picked = list[i].disp == ROW_GAMES;
  }

  int n = 0;
  for(int i = 0; i < count; i++) {
    if(!list[i].picked) continue;
    if(n != i) list[n] = list[i];
    n++;
  }
  qsort(list, (size_t)n, sizeof(lib_game_t), by_recent);        /* by_recent reads only the order and the title id */
  if(n > LIBRARY_MAX) { n = LIBRARY_MAX; truncated = 1; }       /* the most recently used stay (audit F-253): the rows read were not only games */
  int cut_off = 0;
  ps5tm_kraken_game_t *krg = calloc(PS5TM_KRAKEN_MAX, sizeof(*krg));   /* 170 KB, heap: Kraken Mount's list for kraken_source (one ask, 10 s cache) */
  const int krn = krg ? ps5tm_kraken_games(krg, PS5TM_KRAKEN_MAX) : 0;
  for(int i = 0; i < n; i++) {                                  /* the slow checks only for the games that stay on the list */
    /* These checks look at the drives (a stat, a walk down a game's folder). Through the gate (drivegate.c, 21.11.2026): a game's checks that have begun are
       waited for by an eject, and when an eject comes the pass ends here and the last good list stays - a list with half of its games unchecked would show
       them as plain for a minute. */
    int gate = ps5tm_drive_enter_any();
    if(gate == 0) { cut_off = 1; break; }
    read_mount_source(list[i].title_id, list[i].source, sizeof(list[i].source));
    kraken_source(&list[i], krg, krn);                          /* before the mods: they are read from the live source */
    detect_mods(&list[i]);
    detect_storage(&list[i]);
    kraken_pkg_mark(&list[i], krg, krn);
    kraken_cache_mods(&list[i]);                                /* after the storage: only for a game with no folder, image or package */
    ps5tm_drive_leave(gate);
  }
  free(krg);
  if(cut_off) {
    snprintf(err, sizeof(err), "Ein Laufwerk wird gerade ausgeworfen; die Spieleliste bleibt, wie sie war.");
    pthread_mutex_lock(&g_lock);
    g_dirty = 1;                                 /* read again once the drive has settled: a forget that came before is not lost (F8) */
    pthread_mutex_unlock(&g_lock);
    goto done;
  }
  count = n;
  mods_prune(list, n);
  ok = 1;

done:
  pthread_mutex_lock(&g_lock);
  if(ok) {
    memcpy(g_games, list, (size_t)count * sizeof(lib_game_t));
    g_count        = count;
    g_truncated    = truncated;
    g_state        = 1;
    g_error[0]     = 0;
    g_user_matched = user_matched;
    g_from_tiles   = from_tiles;
    g_db_counter    = counter;
    g_db_counter_ok = counter_ok;
  } else {
    /* A failed read keeps the last good list; only a first read fails loud. */
    if(g_state != 1) g_state = -1;
    snprintf(g_error, sizeof(g_error), "%s", err);
  }
  g_read_ms = ps5tm_mono_ms();
  pthread_mutex_unlock(&g_lock);
  if(ok && cache_on) cache_save(list, count);

  /* Said once per spell, not at every read: the page asks every few seconds,
     and a log that repeats itself pushes out everything else. refresh() runs
     one at a time, so these two need no lock of their own. */
  static char last_err[160];
  static int  warned_truncated;
  if(!ok) {
    if(strcmp(last_err, err)) {
      snprintf(last_err, sizeof(last_err), "%s", err);
      PS5TM_WARN("library_read_failed", "Spieleliste: %s", err);
    }
  } else {
    last_err[0] = 0;
  }
  if(ok && truncated && !warned_truncated)
    PS5TM_WARN("library_truncated",
               "Die App-Datenbank nennt mehr als %d Spiele; die am längsten "
               "nicht benutzten erscheinen nicht in der Spieleliste.", LIBRARY_MAX);
  if(ok) warned_truncated = truncated;
  free(tab);
  free(list);
  free(file);
}

/* Brings the list up to date when it is older than its TTL — or reads it for
   the first time — without holding g_lock while it does. One thread reads at a
   time; a caller that finds a read already under way takes the list as it is
   rather than queue behind a drive, except for the very first read, which has
   nothing to fall back on and is waited for. */
/* Set by ps5tm_library_forget(): something changed on disk (a move, an unpack, a delete). The next caller reads afresh
   whatever it asks for, and waits for that read: a job must not be planned against the list from before the change
   (review 19.10.2026: single-title lookups skipped the TTL and kept the old list until the games page asked). Declared above refresh(). */

/* Waits for a mutex for at most `ms` (polling: no timed lock is needed anywhere else). 0 = got it. */
static int
lock_bounded(pthread_mutex_t *m, unsigned ms) {
  uint64_t end = ps5tm_mono_ms() + ms;
  for(;;) {
    if(pthread_mutex_trylock(m) == 0) return 0;
    if(ps5tm_mono_ms() >= end) return -1;
    usleep(20 * 1000);
  }
}

#define LIBRARY_WAIT_MS 20000u   /* the longest a caller queues behind a read (audit F-03): then it goes on with the list it has */

/* The change counter of app.db now: 4 bytes of the header, without any lock of the database. 0 = read. */
static int
appdb_counter(uint32_t *out) {
  int fd = open(APPDB_PATH, O_RDONLY);
  if(fd < 0) return -1;
  unsigned char b[4];
  int ok = pread(fd, b, 4, 24) == 4;
  close(fd);
  if(!ok) return -1;
  *out = ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
  return 0;
}

static void
ensure_fresh(int ttl_applies) {
  pthread_mutex_lock(&g_lock);
  int first = (g_state == 0), dirty = g_dirty;
  int stale = first || dirty || (ttl_applies && ps5tm_mono_ms() - g_read_ms >= LIBRARY_TTL_MS);
  const int recheck = !stale && ttl_applies && g_db_counter_ok && ps5tm_mono_ms() - g_read_ms >= LIBRARY_RECHECK_MS;
  const uint32_t known = g_db_counter;
  pthread_mutex_unlock(&g_lock);
  /* app.db changed since the last read (a title was registered or removed): read it now, as after a forget */
  if(recheck) {
    uint32_t now_counter;
    if(appdb_counter(&now_counter) == 0 && now_counter != known) {
      pthread_mutex_lock(&g_lock);
      if(g_db_counter_ok && g_db_counter == known) g_dirty = 1;   /* nobody has read it meanwhile */
      dirty = g_dirty;
      pthread_mutex_unlock(&g_lock);
      stale = dirty;
      /* ShadowMountPlus registers a game by writing app.db: its own list (asked at most every 10 s) may not have it yet, and the game
         would be read as "not ShadowMountPlus's" until the next read (Slim, 11.12.2026: the delete plan said "installed" for one). */
      if(stale) ps5tm_smp_forget();
    }
  }
  if(!stale) return;

  /* Who waits for a read under way: the very first read (nothing to fall back on) and a job that is planned against
     the list (ttl_applies = 0, must not see the list from before a change) - both for a bounded time, never for good.
     Pages asking with a TTL take the list as it is, also after a change: the next caller reads afresh. */
  if(first || (dirty && !ttl_applies)) {
    if(lock_bounded(&g_refresh_lock, LIBRARY_WAIT_MS) != 0) {
      static int warned;
      if(!warned) {
        warned = 1;
        PS5TM_WARN("library_wait_timeout",
                   "Die Spieleliste wird seit über %u s neu gelesen (Laufwerk oder ShadowMountPlus langsam); "
                   "diese Anfrage arbeitet mit der bisherigen Liste weiter.", LIBRARY_WAIT_MS / 1000);
      }
      return;
    }
  } else if(pthread_mutex_trylock(&g_refresh_lock) != 0) return;

  /* The thread ahead of us may just have finished the very read we came for. */
  const int ejecting = ps5tm_usbeject_active();   /* asked before g_lock (the eject has a lock of its own) */
  pthread_mutex_lock(&g_lock);
  /* A read an eject cut short (g_dirty) is redone once the drive has settled, not at every poll of a page in between: each try would read
     the whole app database and stop at the gate again (review of 21.11.2026, R3). The list from before stays meanwhile. */
  const int hold = ejecting && g_dirty && g_state != 0;
  int need = !hold && ((g_state == 0) || g_dirty ||
             (ttl_applies && ps5tm_mono_ms() - g_read_ms >= LIBRARY_TTL_MS));
  if(!hold) g_dirty = 0;                         /* a forget from now on asks for the read after this one */
  pthread_mutex_unlock(&g_lock);
  if(need) refresh();
  pthread_mutex_unlock(&g_refresh_lock);
}

void
ps5tm_library_forget_at(const char *where) {
  ps5tm_reqstats_forget(where);
  pthread_mutex_lock(&g_lock);
  g_read_ms = 0;
  g_dirty = 1;
  g_forget_gen++;
  pthread_mutex_unlock(&g_lock);
}

/* A short mark that changes when the games list may have changed (12.12.2026): app.db's change counter (a title registered or removed), a
   forget of the app's own jobs, and the times of ShadowMountPlus's two folders on the internal SSD (a game folder copied in, shown as
   "pending"). The pages ask it every few seconds - a read of 4 bytes and two stat calls - and load the whole list only when it changed,
   instead of once a minute. No drive is touched. */
void
ps5tm_library_stamp(char *out, size_t n) {
  uint32_t c = 0;
  const int ok = appdb_counter(&c) == 0;
  pthread_mutex_lock(&g_lock);
  const unsigned gen = g_forget_gen;
  pthread_mutex_unlock(&g_lock);
  struct stat a, b;
  const long long ta = stat("/data/homebrew", &a) == 0 ? (long long)(a.st_mtime > a.st_ctime ? a.st_mtime : a.st_ctime) : 0;
  const long long tb = stat("/data/etaHEN/games", &b) == 0 ? (long long)(b.st_mtime > b.st_ctime ? b.st_mtime : b.st_ctime) : 0;
  snprintf(out, n, "%s%u-%u-%lld-%lld", ok ? "" : "x", ok ? c : 0u, gen, ta, tb);
}


/* Every title id the app database lists as installed (tbl_contentinfo), read
   afresh: the games list's cache is not consulted, and the games row is not
   the limit — a tile in the media row counts as much as a game. */
typedef struct {
  char (*ids)[12];
  int    max, count, c_tid;
} ids_ctx_t;

static int
ids_row(void *ctx, const sqlro_table_t *t, const sqlro_row_t *r) {
  ids_ctx_t *c = ctx;
  (void)t;
  char tid[12];
  if(sqlro_text(r, c->c_tid, tid, sizeof(tid)) != 0 || !tid[0]) return 0;
  if(c->count < c->max) snprintf(c->ids[c->count], sizeof(c->ids[0]), "%s", tid);
  c->count++;
  return 0;
}

int
ps5tm_library_installed_ids(char (*ids)[12], int max) {
  char err[160] = "";
  size_t size = 0;
  unsigned char *file = read_appdb(&size, err, sizeof(err));
  sqlro_table_t *tab  = malloc(sizeof(sqlro_table_t));
  sqlro_db_t     db;
  int rc = -1;

  if(file && tab && sqlro_open_mem(&db, file, size) == 0 &&
     sqlro_find_table(&db, "tbl_contentinfo", tab) == 0) {
    ids_ctx_t c = { ids, max, 0, sqlro_col(tab, "titleId") };
    if(c.c_tid >= 0 && sqlro_scan(&db, tab, ids_row, &c) >= 0) rc = c.count;
  }
  if(rc < 0) {
    /* a page may ask once a second while it is open (as the tab of PS4Mount did): said once a minute, else it would wash the log ring empty */
    static uint64_t last_ms;
    uint64_t now = ps5tm_mono_ms(), last = __atomic_load_n(&last_ms, __ATOMIC_RELAXED);
    if(!last || now - last >= 60000) {
      __atomic_store_n(&last_ms, now, __ATOMIC_RELAXED);
      PS5TM_WARN("appdb_ids_failed", "App-Datenbank nicht auswertbar: %s",
                 err[0] ? err : "tbl_contentinfo fehlt oder ist unlesbar");
    }
  }
  free(tab);
  free(file);
  return rc;
}


/* A lookup that could not read the database: said in the log, but only once a minute (an installation asks several
   times, and so does the page). */
static void
lookup_failed(const char *what, const char *why) {
  static uint64_t last_ms;
  uint64_t now = ps5tm_mono_ms();
  uint64_t last = __atomic_load_n(&last_ms, __ATOMIC_RELAXED);
  if(last && now - last < 60000) return;
  __atomic_store_n(&last_ms, now, __ATOMIC_RELAXED);
  PS5TM_WARN("appdb_lookup_failed", "App-Datenbank: %s ließ sich nicht abfragen (%.100s).", what, why && why[0] ? why : "Datei oder Tabelle nicht lesbar");
}

/* One title of the app database, for checking an installation: 1 when it is listed (ver gets the version its
   AppInfoJson names, "" when it names none), 0 when it is not, -1 when the database cannot be read. */
typedef struct {
  const char *tid;
  char       *ver;
  size_t      ver_len;
  int         found, c_tid, c_json;
} tinfo_ctx_t;

static int
tinfo_row(void *ctx, const sqlro_table_t *t, const sqlro_row_t *r) {
  tinfo_ctx_t *c = ctx;
  (void)t;
  char tid[24];
  if(sqlro_text(r, c->c_tid, tid, sizeof(tid)) != 0 || strcmp(tid, c->tid) != 0) return 0;
  c->found = 1;
  if(c->c_json >= 0 && c->c_json < r->ncols && r->kind[c->c_json] == SQLRO_TEXT && r->len[c->c_json] > 2) {
    cJSON *j = cJSON_ParseWithLength((const char *)r->data[c->c_json], r->len[c->c_json]);
    if(j) {
      const cJSON *ver = cJSON_GetObjectItem(j, "CONTENT_VERSION");
      if(!cJSON_IsString(ver)) ver = cJSON_GetObjectItem(j, "APP_VER");
      if(cJSON_IsString(ver) && c->ver && c->ver_len) snprintf(c->ver, c->ver_len, "%s", ver->valuestring);
      cJSON_Delete(j);
    }
  }
  return 0;
}

int
ps5tm_library_title_info(const char *title_id, char *ver, size_t ver_len) {
  if(ver && ver_len) ver[0] = 0;
  if(!title_id || !title_id[0]) return -1;
  char err[160] = "";
  size_t size = 0;
  unsigned char *file = read_appdb(&size, err, sizeof(err));
  sqlro_table_t *tab  = malloc(sizeof(sqlro_table_t));
  sqlro_db_t     db;
  int rc = -1;
  if(file && tab && sqlro_open_mem(&db, file, size) == 0 && sqlro_find_table(&db, "tbl_contentinfo", tab) == 0) {
    tinfo_ctx_t c = { title_id, ver, ver_len, 0, sqlro_col(tab, "titleId"), sqlro_col(tab, "AppInfoJson") };
    if(c.c_tid >= 0 && sqlro_scan(&db, tab, tinfo_row, &c) >= 0) rc = c.found ? 1 : 0;
  }
  free(tab);
  free(file);
  if(rc < 0) lookup_failed("die Version eines Titels", err);
  return rc;
}

/* The games of the app database for the game updates (updates.c, 19.10.2026, as PatchDL 0.3.0 reads them in
   patchdl_appdb.c): titleId, titleName, contentId, and from AppInfoJson CONTENT_VERSION (APP_VER for PS4) and
   VERSION_FILE_URI (Sony pads it with spaces). */
typedef struct {
  ps5tm_libupd_t *out;
  int             max, n;
  int             c_tid, c_name, c_cid, c_json;
} updrows_ctx_t;

static int
updrows_row(void *ctx, const sqlro_table_t *t, const sqlro_row_t *r) {
  updrows_ctx_t *c = ctx;
  (void)t;
  if(c->n >= c->max) return 1;
  char tid[24];
  if(sqlro_text(r, c->c_tid, tid, sizeof(tid)) != 0 || strlen(tid) != 9 || (strncmp(tid, "PPSA", 4) && strncmp(tid, "CUSA", 4))) return 0;
  for(int i = 4; i < 9; i++)
    if(tid[i] < '0' || tid[i] > '9') return 0;
  for(int i = 0; i < c->n; i++)
    if(!strcmp(c->out[i].title_id, tid)) return 0;
  ps5tm_libupd_t *e = &c->out[c->n];
  memset(e, 0, sizeof(*e));
  snprintf(e->title_id, sizeof(e->title_id), "%s", tid);
  if(c->c_name >= 0) sqlro_text(r, c->c_name, e->name, sizeof(e->name));
  if(c->c_cid >= 0) sqlro_text(r, c->c_cid, e->content_id, sizeof(e->content_id));
  if(c->c_json >= 0 && c->c_json < r->ncols && r->kind[c->c_json] == SQLRO_TEXT && r->len[c->c_json] > 2) {
    cJSON *j = cJSON_ParseWithLength((const char *)r->data[c->c_json], r->len[c->c_json]);
    if(j) {
      const cJSON *ver = cJSON_GetObjectItem(j, "CONTENT_VERSION");
      if(!cJSON_IsString(ver)) ver = cJSON_GetObjectItem(j, "APP_VER");
      if(cJSON_IsString(ver)) snprintf(e->version, sizeof(e->version), "%s", ver->valuestring);
      const cJSON *u = cJSON_GetObjectItem(j, "VERSION_FILE_URI");
      if(cJSON_IsString(u) && !strncmp(u->valuestring, "https://", 8)) {
        snprintf(e->ver_uri, sizeof(e->ver_uri), "%s", u->valuestring);
        size_t l = strlen(e->ver_uri);
        while(l && (e->ver_uri[l - 1] == ' ' || e->ver_uri[l - 1] == '\t' || e->ver_uri[l - 1] == '\r' || e->ver_uri[l - 1] == '\n')) e->ver_uri[--l] = 0;
      }
      cJSON_Delete(j);
    }
  }
  if(!e->name[0]) snprintf(e->name, sizeof(e->name), "%s", tid);
  c->n++;
  return 0;
}

/* The older form (firmware before 12): the update address sits in tbl_appbrowse, one row per title, in a column of its own
   (or in an AppInfoJson there). Only fills titles whose address the new form did not give. */
typedef struct {
  ps5tm_libupd_t *out;
  int             n;
  int             c_tid, c_uri, c_json;
} browse_ctx_t;

static void
uri_clean(char *s) {
  size_t l = strlen(s);
  while(l && (s[l - 1] == ' ' || s[l - 1] == '\t' || s[l - 1] == '\r' || s[l - 1] == '\n')) s[--l] = 0;
}

static int
browse_row(void *ctx, const sqlro_table_t *t, const sqlro_row_t *r) {
  browse_ctx_t *c = ctx;
  (void)t;
  char tid[24], uri[256] = "";
  if(sqlro_text(r, c->c_tid, tid, sizeof(tid)) != 0) return 0;
  ps5tm_libupd_t *e = NULL;
  for(int i = 0; i < c->n; i++)
    if(!strcmp(c->out[i].title_id, tid)) { e = &c->out[i]; break; }
  if(!e || e->ver_uri[0]) return 0;
  if(c->c_uri >= 0) sqlro_text(r, c->c_uri, uri, sizeof(uri));
  if(!uri[0] && c->c_json >= 0 && c->c_json < r->ncols && r->kind[c->c_json] == SQLRO_TEXT && r->len[c->c_json] > 2) {
    cJSON *j = cJSON_ParseWithLength((const char *)r->data[c->c_json], r->len[c->c_json]);
    const cJSON *u = j ? cJSON_GetObjectItem(j, "VERSION_FILE_URI") : NULL;
    if(cJSON_IsString(u)) snprintf(uri, sizeof(uri), "%s", u->valuestring);
    cJSON_Delete(j);
  }
  uri_clean(uri);
  if(!strncmp(uri, "https://", 8)) snprintf(e->ver_uri, sizeof(e->ver_uri), "%s", uri);
  return 0;
}

int
ps5tm_library_update_titles(ps5tm_libupd_t *out, int max) {
  if(!out || max <= 0) return -1;
  char err[160] = "";
  size_t size = 0;
  unsigned char *file = read_appdb(&size, err, sizeof(err));
  sqlro_table_t *tab  = malloc(sizeof(sqlro_table_t));
  sqlro_db_t     db;
  int rc = -1;
  if(file && tab && sqlro_open_mem(&db, file, size) == 0 && sqlro_find_table(&db, "tbl_contentinfo", tab) == 0) {
    updrows_ctx_t c = { out, max, 0, sqlro_col(tab, "titleId"), sqlro_col(tab, "titleName"), sqlro_col(tab, "contentId"), sqlro_col(tab, "AppInfoJson") };
    if(c.c_tid >= 0 && sqlro_scan(&db, tab, updrows_row, &c) >= 0) rc = c.n;
    if(rc > 0 && sqlro_find_table(&db, "tbl_appbrowse", tab) == 0) {
      browse_ctx_t b = { out, rc, sqlro_col(tab, "titleId"), sqlro_col(tab, "VERSION_FILE_URI"), sqlro_col(tab, "AppInfoJson") };
      if(b.c_uri < 0) b.c_uri = sqlro_col(tab, "versionFileUri");
      if(b.c_tid >= 0 && (b.c_uri >= 0 || b.c_json >= 0)) sqlro_scan(&db, tab, browse_row, &b);
    }
  }
  free(tab);
  free(file);
  if(rc < 0) lookup_failed("die Spiele für die Updates", err);
  return rc;
}

/* Is the title one the games page lists (a game tile, not YouTube or a homebrew tool)? 1, 0, or -1 when the list is unknown. */
int
ps5tm_library_is_game(const char *title_id) {
  if(!title_id) return -1;
  ensure_fresh(1);
  pthread_mutex_lock(&g_lock);
  int rc = g_state == 1 ? 0 : -1;
  for(int i = 0; rc == 0 && i < g_count; i++)
    if(!strcmp(g_games[i].title_id, title_id)) rc = 1;
  pthread_mutex_unlock(&g_lock);
  return rc;
}

/* The same from the list as it is now, never waiting for a read of it (the probe thread asks while it must not stand still; audit 17.11.2026):
   -1 when the list has not been read yet. */
int
ps5tm_library_is_game_known(const char *title_id) {
  if(!title_id) return -1;
  pthread_mutex_lock(&g_lock);
  int rc = g_state == 1 ? 0 : -1;
  for(int i = 0; rc == 0 && i < g_count; i++)
    if(!strcmp(g_games[i].title_id, title_id)) rc = 1;
  pthread_mutex_unlock(&g_lock);
  return rc;
}

/* Is a content id (a DLC's, for one) listed in the app database? 1, 0, or -1 when the database cannot be read. */
typedef struct { const char *cid; int found, c_cid; } cinfo_ctx_t;

static int
cinfo_row(void *ctx, const sqlro_table_t *t, const sqlro_row_t *r) {
  cinfo_ctx_t *c = ctx;
  (void)t;
  char cid[64];
  if(sqlro_text(r, c->c_cid, cid, sizeof(cid)) == 0 && !strcmp(cid, c->cid)) { c->found = 1; return 1; }
  return 0;
}

int
ps5tm_library_content_listed(const char *content_id) {
  if(!content_id || !content_id[0]) return -1;
  char err[160] = "";
  size_t size = 0;
  unsigned char *file = read_appdb(&size, err, sizeof(err));
  sqlro_table_t *tab  = malloc(sizeof(sqlro_table_t));
  sqlro_db_t     db;
  int rc = -1;
  if(file && tab && sqlro_open_mem(&db, file, size) == 0 && sqlro_find_table(&db, "tbl_contentinfo", tab) == 0) {
    cinfo_ctx_t c = { content_id, 0, sqlro_col(tab, "contentId") };
    if(c.c_cid >= 0 && sqlro_scan(&db, tab, cinfo_row, &c) >= 0) rc = c.found;
  }
  free(tab);
  free(file);
  if(rc < 0) lookup_failed("ein Zusatzinhalt", err);
  return rc;
}


static const char *
platform_name(int p) {
  return p == 0 ? "PS5" : p == 1 ? "PS4" : "";
}

/* Disc, install state, DLC and dumps of one title (dump_lib.c), as fields of its entry in the games list. */
static void
add_marks(cJSON *e, const char *title_id) {
  ps5tm_title_marks_t m;
  ps5tm_title_marks(title_id, &m);
  if(m.disc) cJSON_AddStringToObject(e, "disc", m.disc == 2 ? "in" : "out");
  if(m.install_pct >= 0 && m.install_pct < 100) {
    cJSON *o = cJSON_AddObjectToObject(e, "install");
    cJSON_AddNumberToObject(o, "pct", m.install_pct);
    cJSON_AddBoolToObject(o, "pending", m.install_pending);
    if(m.pg_chunks) {
      cJSON_AddNumberToObject(o, "chunks", m.pg_chunks);
      cJSON_AddNumberToObject(o, "wanted", m.pg_wanted);
      cJSON_AddNumberToObject(o, "here", m.pg_here);
    }
  }
  if(m.dlc_count) {
    cJSON *a = cJSON_AddArrayToObject(e, "dlc");
    for(unsigned i = 0; i < m.dlc_count; i++) {
      cJSON *d = cJSON_CreateObject();
      cJSON_AddStringToObject(d, "label", m.dlc[i]);
      cJSON_AddNumberToObject(d, "bytes", (double)m.dlc_bytes[i]);
      cJSON_AddItemToArray(a, d);
    }
  }
  if(m.dump) cJSON_AddStringToObject(e, "dump", m.dump == 1 ? "done" : "unfinished");
  if(!strncmp(title_id, "PPSA", 4) || !strncmp(title_id, "CUSA", 4)) cJSON_AddBoolToObject(e, "dump_mounted", ps5tm_dump_mounted(title_id));
}

/* Game folders that ShadowMountPlus has not registered yet (11.12.2026, suggestion after the test at the Slim: it took 14 s, and the list said
   nothing meanwhile). Only its folders on the internal SSD (no drive is touched: a USB drive may be on its way out), only folders changed in the
   last PENDING_WINDOW_S (an old folder it will not take is not "on its way" forever), and only while ShadowMountPlus answers. The console's
   own list is read only when there is such a folder, to leave out what is registered (also titles the list hides, as the app's tiles). */
#define PENDING_MAX      8
#define PENDING_WINDOW_S 600

typedef struct { char tid[12], name[96], path[200]; long long age; } pending_t;

static int
pending_param(const char *dir, char *tid, size_t tn, char *name, size_t nn) {
  char p[260];
  snprintf(p, sizeof(p), "%s/sce_sys/param.json", dir);
  struct stat st;
  if(lstat(p, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > 256 * 1024) return 0;
  int fd = open(p, O_RDONLY);
  if(fd < 0) return 0;
  char *b = malloc((size_t)st.st_size);
  ssize_t n = b ? read(fd, b, (size_t)st.st_size) : -1;
  close(fd);
  cJSON *j = n > 0 ? cJSON_ParseWithLength(b, (size_t)n) : NULL;
  free(b);
  if(!j) return 0;
  tid[0] = name[0] = 0;
  const cJSON *t = cJSON_GetObjectItem(j, "titleId");
  if(cJSON_IsString(t)) snprintf(tid, tn, "%.9s", t->valuestring);
  const cJSON *lp = cJSON_GetObjectItem(j, "localizedParameters");
  const cJSON *dl = lp ? cJSON_GetObjectItem(lp, "defaultLanguage") : NULL;
  const cJSON *loc = cJSON_IsString(dl) ? cJSON_GetObjectItem(lp, dl->valuestring) : NULL;
  const cJSON *tn2 = loc ? cJSON_GetObjectItem(loc, "titleName") : NULL;
  if(cJSON_IsString(tn2)) snprintf(name, nn, "%s", tn2->valuestring);
  cJSON_Delete(j);
  return is_title_id(tid);
}

static void
add_pending(cJSON *root) {
  if(!ps5tm_smp_answered_recently(120000)) return;
  static const char *const roots[] = { "/data/homebrew", "/data/etaHEN/games" };
  pending_t *pend = calloc(PENDING_MAX, sizeof(*pend));
  if(!pend) return;
  int np = 0;
  const long long now = (long long)time(NULL);
  for(size_t r = 0; r < sizeof(roots) / sizeof(roots[0]) && np < PENDING_MAX; r++) {
    DIR *d = opendir(roots[r]);
    if(!d) continue;
    struct dirent *e;
    while(np < PENDING_MAX && (e = readdir(d)) != NULL) {
      if(e->d_name[0] == '.' || !strcmp(e->d_name, "backports")) continue;
      char dir[200];
      if(snprintf(dir, sizeof(dir), "%s/%s", roots[r], e->d_name) >= (int)sizeof(dir)) continue;
      struct stat st;
      if(lstat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
      const long long changed = (long long)(st.st_ctime > st.st_mtime ? st.st_ctime : st.st_mtime);
      if(changed < now - PENDING_WINDOW_S || changed > now + 60) continue;
      pending_t *p = &pend[np];
      if(!pending_param(dir, p->tid, sizeof(p->tid), p->name, sizeof(p->name))) continue;
      snprintf(p->path, sizeof(p->path), "%s", dir);
      p->age = now > changed ? now - changed : 0;
      np++;
    }
    closedir(d);
  }
  if(np) {
    char (*ids)[12] = calloc(4096, sizeof(*ids));
    const int n = ids ? ps5tm_library_installed_ids(ids, 4096) : -1;
    if(n >= 0) {
      cJSON *arr = NULL;
      for(int i = 0; i < np; i++) {
        int known = 0;
        for(int k = 0; k < n && !known; k++) known = !strcmp(ids[k], pend[i].tid);
        for(int k = 0; k < i && !known; k++) known = !strcmp(pend[k].tid, pend[i].tid);   /* the same title twice: once */
        if(known) continue;
        if(!arr) arr = cJSON_AddArrayToObject(root, "pending");
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "title_id", pend[i].tid);
        cJSON_AddStringToObject(o, "name", pend[i].name[0] ? pend[i].name : pend[i].tid);
        cJSON_AddStringToObject(o, "path", pend[i].path);
        cJSON_AddNumberToObject(o, "age_s", (double)pend[i].age);
        cJSON_AddItemToArray(arr, o);
      }
    }
    free(ids);
  }
  free(pend);
}

struct cJSON *
ps5tm_library_json(void) {
  ensure_fresh(1);
  /* Asked before the library's lock is taken: ps5tm_smp_can may have ShadowMountPlus's list read again (up to 5 s of HTTP), and everything
     that needs the lock would wait for that. */
  const int smp_can_remount = ps5tm_smp_can("mount_game") && ps5tm_smp_can("unmount_game");
  /* Also before the lock: whether a job of the app works asks the job modules (and ShadowMountPlus's storage status over HTTP). */
  const int hold_paused = ps5tm_smphold_count() > 0 && ps5tm_smphold_paused();
  /* And the games Kraken Mount (KrakenMount) lists - a copy kept for 10 s, an HTTP question to it when that is older (17.11.2026): a title among
     them that is neither ShadowMountPlus's nor PS4Mount's carries the mark "fpkgmount", as a PS4Mount game carries "ps4mount". */
  ps5tm_kraken_game_t *kraken = calloc(PS5TM_KRAKEN_MAX, sizeof(*kraken));          /* 120 KB: not on a thread's stack */
  const int kraken_n = kraken ? ps5tm_kraken_games(kraken, PS5TM_KRAKEN_MAX) : 0;
  pthread_mutex_lock(&g_lock);

  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "ok", g_state == 1);
  if(g_state != 1) {
    cJSON_AddStringToObject(root, "code", "library_unavailable");
    cJSON_AddStringToObject(root, "message", g_error);
    pthread_mutex_unlock(&g_lock);
    free(kraken);
    return root;
  }
  cJSON_AddStringToObject(root, "source", "app.db");
  cJSON_AddBoolToObject  (root, "from_home_screen", g_from_tiles);
  cJSON_AddBoolToObject  (root, "user_matched", g_user_matched);
  cJSON_AddNumberToObject(root, "age_s",
                          (double)((ps5tm_mono_ms() - g_read_ms) / 1000));
  if(g_error[0]) cJSON_AddStringToObject(root, "last_error", g_error);
  cJSON_AddNumberToObject(root, "count", g_count);
  if(g_truncated) cJSON_AddBoolToObject(root, "truncated", 1);
  /* For the page to compare each title's required system software with. */
  char fw[32];
  ps5tm_platform_firmware_text(ps5tm_platform_firmware(), fw, sizeof(fw));
  cJSON_AddStringToObject(root, "console_fw", fw);

  cJSON *arr = cJSON_AddArrayToObject(root, "games");
  /* the marks (disc, install state, DLC, dumps) read files: they are added after the lock is let go */
  cJSON **mark_obj = calloc((size_t)(g_count ? g_count : 1), sizeof(*mark_obj));
  char (*mark_id)[12] = calloc((size_t)(g_count ? g_count : 1), sizeof(*mark_id));
  for(int i = 0; i < g_count; i++) {
    const lib_game_t *g = &g_games[i];
    cJSON *e = cJSON_CreateObject();
    if(mark_obj && mark_id) { mark_obj[i] = e; snprintf(mark_id[i], 12, "%s", g->title_id); }
    cJSON_AddStringToObject(e, "title_id", g->title_id);
    cJSON_AddStringToObject(e, "name", g->name[0] ? g->name : g->title_id);
    if(g->content_id[0]) cJSON_AddStringToObject(e, "content_id", g->content_id);
    if(g->platform >= 0) cJSON_AddStringToObject(e, "platform", platform_name(g->platform));
    if(g->version[0])    cJSON_AddStringToObject(e, "version", g->version);
    if(g->system_ver[0]) cJSON_AddStringToObject(e, "system_ver", g->system_ver);
    if(g->size >= 0)     cJSON_AddNumberToObject(e, "size_bytes", (double)g->size);
    if(g->installed[0])  cJSON_AddStringToObject(e, "installed", g->installed);
    if(g->last_played[0]) cJSON_AddStringToObject(e, "last_played", g->last_played);
    if(g->played_s >= 0) cJSON_AddNumberToObject(e, "played_s", (double)g->played_s);
    if(g->source[0])     cJSON_AddStringToObject(e, "source", g->source);
    char v[8];
    if(g->param_sdk) {
      snprintf(v, sizeof(v), "%x.%02x", (unsigned)(g->param_sdk >> 56) & 0xFF,
               (unsigned)(g->param_sdk >> 48) & 0xFF);
      cJSON_AddStringToObject(e, "sdk", v);
    }
    /* Kraken Mount's entry for a game it plays from a .pkg (KrakenMount): a game ShadowMountPlus holds as an image or a folder stays what it
       is, and so does a PS4Mount game (17.11.2026) */
    const ps5tm_kraken_game_t *kg = NULL;
    if(!g->ps4mount && (g->kraken_held || !g->format[0] || !strcmp(g->format, "pkg")))
      for(int k = 0; k < kraken_n; k++)
        if(!strcmp(kraken[k].title_id, g->title_id)) { kg = &kraken[k]; break; }
    if(g->mods.state == MODS_UNREACHABLE) {
      cJSON *m = cJSON_AddObjectToObject(e, "mods");
      cJSON_AddStringToObject(m, "state", "unreachable");
      cJSON_AddStringToObject(m, "reason",
          !strncmp(g->source, "/mnt/shadowmnt/", 15)
            ? "Das Abbild ist gerade nicht eingehängt."
            : "Der Spielordner ist gerade nicht erreichbar.");
    } else if(g->mods.state == MODS_CHECKED) {
      const lib_mods_t *md = &g->mods;
      lib_mods_t kmd;
      if(kg && kg->backport[0]) {                   /* Kraken Mount names the backport folder it applies (23.11.2026) */
        kmd = g->mods;
        kmd.backport = 1;
        if(kmd.bp_from != 3) kmd.bp_from = 2;     /* both together stays (0.6.3 on) */
        md = &kmd;
      }
      cJSON *m = cJSON_AddObjectToObject(e, "mods");
      cJSON_AddStringToObject(m, "state", "checked");
      cJSON_AddBoolToObject  (m, "backport", md->backport);
      cJSON_AddBoolToObject  (m, "ampr_emu", md->ampr);
      cJSON_AddBoolToObject  (m, "playgo", md->playgo);
      cJSON_AddBoolToObject  (m, "ampr_index", md->ampr_index);
      cJSON_AddBoolToObject  (m, "playgo_log", md->playgo_log);
      cJSON_AddBoolToObject  (m, "lz4", md->lz4);
      cJSON_AddBoolToObject  (m, "zstd", md->zstd);
      cJSON_AddNumberToObject(m, "backport_libs", md->extra_libs);
      cJSON_AddBoolToObject  (m, "fakelib2", md->fakelib2);
      cJSON_AddStringToObject(m, "libs_from", md->bp_from == 3 ? "both" : md->bp_from == 2 ? "folder" : md->bp_from == 1 ? "game" : "");
      if(md->eboot_sdk) {
        snprintf(v, sizeof(v), "%x.%02x", (unsigned)(md->eboot_sdk >> 24) & 0xFF,
                 (unsigned)(md->eboot_sdk >> 16) & 0xFF);
        cJSON_AddStringToObject(m, "eboot_sdk", v);
      }
      cJSON *libs = cJSON_AddArrayToObject(m, "fakelib");
      for(int k = 0; k < md->nlibs; k++)
        cJSON_AddItemToArray(libs, cJSON_CreateString(md->libs[k]));
      if(md->more_libs) cJSON_AddNumberToObject(m, "fakelib_more", md->more_libs);
    }
    cJSON_AddBoolToObject(e, "can_launch", g->deeplink[0] != 0);
    if(g->deeplink[0]) cJSON_AddStringToObject(e, "launch_url", g->deeplink);

    /* Where it lies and in what form (detect_storage), and what may be done
       with it: a folder or a known image file the app copies itself
       (gamecopy.c); moving and unpacking only through ShadowMountPlus
       (gamemove.c), for titles it manages. */
    if(g->format[0])    cJSON_AddStringToObject(e, "format", g->format);
    if(g->real_path[0]) cJSON_AddStringToObject(e, "path", g->real_path);
    int is_file = strcmp(g->format, "folder") && strcmp(g->format, "pkg") &&
                  strcmp(g->format, "image") && g->format[0];
    cJSON_AddBoolToObject(e, "smp", g->smp);
    if(g->smp) cJSON_AddBoolToObject(e, "mounted", g->smp_mounted);
    /* "mounted" only says that /system_ex/app/<id> holds a game: ShadowMountPlus's own set-up and Kraken Mount's registration do
       that too, and neither blocks another start. The place that does is taken by what the app mounted itself and nobody started
       (smphold.c); only that is worth a warning (console test 14.11.2026). */
    if(g->smp) {
      const int held = g->smp_mounted && ps5tm_smphold_is_held(g->title_id);
      cJSON_AddBoolToObject(e, "app_mounted", held);
      if(held && hold_paused) cJSON_AddBoolToObject(e, "hold_paused", 1);   /* its 30 s wait for a job: the pages ask rarely meanwhile */
    }
    /* Taken out and put back through ShadowMountPlus (smpremount.c): its folders and images, not installed packages. */
    cJSON_AddBoolToObject(e, "can_remount", g->smp && strcmp(g->format, "pkg") && smp_can_remount);
    if(g->ps4mount) cJSON_AddBoolToObject(e, "ps4mount", 1);
    /* Kraken Mount registers the game with the system and plays it from the .pkg: no app.pkg of the package installer lies in /user/app (the
       format is empty), or one does (pkg). A game ShadowMountPlus holds as an image or a folder stays what it is. */
    if(kg) cJSON_AddBoolToObject(e, "fpkgmount", 1);
    cJSON_AddBoolToObject(e, "can_copy", g->real_path[0] == '/' &&
                          (!strcmp(g->format, "folder") || is_file));
    cJSON_AddBoolToObject(e, "can_move", g->smp_can_move && strcmp(g->format, "pkg"));
    cJSON_AddBoolToObject(e, "can_unpack", g->smp_can_unpack && is_file);
    /* Converting is the app's own (gameconvert.c): a folder becomes .exfat
       or .ffpfsc, an uncompressed image .ffpfsc. */
    cJSON_AddBoolToObject(e, "can_convert", g->real_path[0] == '/' &&
                          (!strcmp(g->format, "folder") || !strcmp(g->format, "exfat") ||
                           !strcmp(g->format, "ffpkg") || !strcmp(g->format, "ffpfs")));
    char url[64];
    snprintf(url, sizeof(url), "/api/v1/library/cover?id=%s%s%s", g->title_id,
             g->cover_ts[0] ? "&ts=" : "", g->cover_ts);
    cJSON_AddStringToObject(e, "cover", url);
    cJSON_AddItemToArray(arr, e);
  }
  int nmarks = g_count;
  pthread_mutex_unlock(&g_lock);
  free(kraken);
  for(int i = 0; mark_obj && mark_id && i < nmarks; i++) add_marks(mark_obj[i], mark_id[i]);
  free(mark_obj);
  free(mark_id);
  add_pending(root);
  return root;
}


/* Starting a title directly. Measured on 29.09.2026, FW 12.00, with two
 * throwaway test payloads under this app's own identity (authid
 * 0x4801000000000013), touching no process but their own:
 *
 *   sceLncUtilLaunchApp(id, NULL, &param)       accepted, app id 0x6018 —
 *                                               but the game stayed behind
 *                                               the home screen
 *   sceSystemServiceLaunchApp(id, NULL, &ctx)   accepted, app id 0x8018, and
 *                                               in front. The Homebrew
 *                                               Launcher's route (websrv,
 *                                               src/ps5/sys.c), same block
 *   either one without a parameter block        0x80940005, "param value is
 *                                               false"
 *   the title already running                   0x80940010
 *
 * ps5upload's notes say the launcher takes calls from ShellUI alone on these
 * firmwares; on this console that did not hold. The Homebrew Launcher also
 * closes a running game first — this never does. The same title already
 * running is brought forward through its tile link (ps5tm_library_hand_over
 * below); a different one gets the notification with a start button
 * (notify.c), and the tile link behind it leaves the decision to the shell
 * and the person at the console. */
typedef struct {
  uint32_t structsize;
  uint32_t user_id;
  uint32_t app_opt;
  uint64_t crash_report;
  uint32_t check_flag;
} launch_ctx_t;

int sceSystemServiceLaunchApp(const char *title_id, char **argv,
                              launch_ctx_t *ctx) __attribute__((weak));

int
ps5tm_library_start(const char *title_id) {
  if(!title_id || !is_title_id(title_id)) return -1;
#ifdef PS5TM_HOST_TEST
  return -1;
#else
  if(!sceSystemServiceLaunchApp) return -1;
  int uid = -1;
  if(ps5tm_user_service_active_user(&uid) != 0 || uid <= 0) return -1;

  /* A game the app mounted through ShadowMountPlus and nobody started would make the console refuse this start ("Device busy");
     it goes first (smphold.c), so no start from the app fails for that. Nothing happens when the app holds nothing. */
  ps5tm_smphold_release_for_start(title_id);
  ps5tm_smp_game_t sg;
  if(ps5tm_smp_find(title_id, &sg) == 0 && !sg.mounted && sg.path[0] == '/') (void)ps5tm_image_rest(sg.path);   /* an image changed a moment ago (imgundo.c) */

  launch_ctx_t ctx;
  memset(&ctx, 0, sizeof(ctx));
  ctx.user_id = (uint32_t)uid;
  ps5tm_sony_api_lock();
  int rc = sceSystemServiceLaunchApp(title_id, NULL, &ctx);
  ps5tm_sony_api_unlock();
  return rc;                                   /* >= 0: the new app id */
#endif
}


/* Closing the console's own browser after a start from it.
 *
 * Started from the PS5's browser, a game comes up behind it: the shell does
 * not take the screen from the page in front (measured 29.09.2026). And the
 * browser cannot be closed the way a game is. It is not an application of
 * its own but part of SceShellUI — process SceNKWebProcess, title NPXS40087,
 * spawned by the shell when the tile opens its link — so closing it like an
 * app would close the system's user interface.
 *
 * The shell is asked instead, through its own helper library, the way
 * ps5-unified-autoloader closes the browser (src/app_killer.c):
 *
 *   1. "pshomeui:navigateToHome?bootCondition=psButton": home, as if the PS
 *      button had been pressed; the shell closes the browser on the way
 *   2. the tile's own link, psgm:play?id=<title>: the shell brings the game
 *      that is already running to the front
 *
 * Measured 29.09.2026 with a throwaway payload under this app's identity:
 * Tetris started behind the browser, the controller focus stayed with the
 * shell (0x7); 0.5 s after step 1 the browser process was gone; after step 2
 * the focus was Tetris' own (0x2018). Both calls returned 0. Step 2 waits for
 * the browser to go, in the order that was measured.
 *
 * The browser goes as soon as the start has been accepted — the user asked
 * for no wait (29.09.2026; the test had waited 2 s). The short delay only
 * lets the page's answer leave first. The launch itself takes about 0.8 s,
 * so the browser is gone roughly a second and a half after "Starten".
 *
 * That held for a game the launcher accepts at once. For one that ShadowMountPlus
 * has to mount first, and for a switch from another game (the old one is closed
 * first), the launch took seconds and the browser stood in front of them all that
 * time (13.10.2026: "the web page closes very late"). So the page is now closed
 * FIRST, as if the PS button had been pressed at the tap: ps5tm_library_close_browser()
 * runs at once when the request comes from the console's browser, the launch goes
 * on in the meantime, and the front request follows when the game is there
 * (ps5tm_library_hand_over with close_browser 0). What the page would have said
 * afterwards (a refusal, an offer) is told by a notification of the console. The
 * browser cannot be kept open in the background: the shell's only way to take it
 * off the screen closes it (measured 29.09.2026), and a game started behind it
 * stays behind it.
 *
 * libSceShellUIUtil.sprx is linked, not loaded at run time — see the Makefile,
 * and tile.c on sceKernelLoadStartModule. The calls run on a thread of their
 * own: the shell may take its time, and the request must not wait for it. */
typedef struct {
  unsigned int size;
  uint32_t     user_id;
} shellui_uri_param_t;

int sceShellUIUtilInitialize(void) __attribute__((weak));
int sceShellUIUtilLaunchByUri(const char *uri, shellui_uri_param_t *param)
    __attribute__((weak));

#define HOME_URI           "pshomeui:navigateToHome?bootCondition=psButton"
#define BROWSER_PROCESS    "SceNKWebProcess"
#define HANDOVER_DELAY_MS  200
#define BROWSER_CLOSE_MS   3000

#ifndef PS5TM_HOST_TEST
typedef struct {
  char     title_id[12];
  uint32_t user_id;
  int      close_browser;
} handover_t;

static int g_handover_busy;             /* one hand-over at a time         */
#define HANDOVER_WAIT_MS 4000           /* a request for the front waits this long for the one before it */
static int g_shellui_ready;             /* only the one who holds g_handover_busy touches it */

static void *
handover_thread(void *arg) {
  handover_t h = *(handover_t *)arg;
  free(arg);

  usleep(HANDOVER_DELAY_MS * 1000);

  if(!g_shellui_ready) {
    int rc = sceShellUIUtilInitialize();
    if(rc != 0)
      PS5TM_WARN("shellui_init", "sceShellUIUtilInitialize ergab 0x%08X.",
                 (unsigned)rc);
    else g_shellui_ready = 1;           /* a failed set-up is tried again at the next hand-over, not taken as done for the rest of the run (review 19.12.2026) */
  }

  shellui_uri_param_t prm = { sizeof(prm), h.user_id };
  int home = 0, closed_ms = -1;
  if(!h.title_id[0]) {                  /* only the browser: closed now, the front request follows later */
    home = sceShellUIUtilLaunchByUri(HOME_URI, &prm);
    for(int t = 0; t <= BROWSER_CLOSE_MS; t += 100) {
      if(ps5tm_procmgr_pid_by_name(BROWSER_PROCESS) == -1) { closed_ms = t; break; }
      usleep(100 * 1000);
    }
    if(closed_ms >= 0)
      PS5TM_INFO("library_browser_closed", "Browser der Konsole nach %d ms geschlossen (0x%08X), noch vor dem Start.", closed_ms, (unsigned)home);
    else
      PS5TM_WARN("library_browser_closed", "Browser der Konsole nach %d ms noch offen (0x%08X).", BROWSER_CLOSE_MS, (unsigned)home);
    __atomic_store_n(&g_handover_busy, 0, __ATOMIC_RELEASE);
    return NULL;
  }
  if(h.close_browser) {
    home = sceShellUIUtilLaunchByUri(HOME_URI, &prm);
    for(int t = 0; t <= BROWSER_CLOSE_MS; t += 100) {
      if(ps5tm_procmgr_pid_by_name(BROWSER_PROCESS) == -1) { closed_ms = t; break; }
      usleep(100 * 1000);
    }
  }

  char link[32];
  snprintf(link, sizeof(link), "psgm:play?id=%s", h.title_id);
  int front = sceShellUIUtilLaunchByUri(link, &prm);

  if(h.close_browser && closed_ms >= 0)
    PS5TM_INFO("library_handover", "Browser der Konsole nach %d ms geschlossen "
               "(0x%08X), %s nach vorn geholt (0x%08X).", closed_ms,
               (unsigned)home, h.title_id, (unsigned)front);
  else if(h.close_browser)
    PS5TM_WARN("library_handover", "Browser der Konsole nach %d ms noch offen "
               "(0x%08X), %s nach vorn geholt (0x%08X).", BROWSER_CLOSE_MS,
               (unsigned)home, h.title_id, (unsigned)front);
  else
    PS5TM_INFO("library_handover", "%s nach vorn geholt (0x%08X).",
               h.title_id, (unsigned)front);

  __atomic_store_n(&g_handover_busy, 0, __ATOMIC_RELEASE);
  return NULL;
}

/* The hand-overs run one at a time; one that finds another running waits for it a few seconds (the browser close that began
   before the launch is gone in about half a second) instead of being refused. */
static int
handover_claim(void) {
  for(int t = 0; t <= HANDOVER_WAIT_MS; t += 50) {
    if(!__atomic_exchange_n(&g_handover_busy, 1, __ATOMIC_ACQ_REL)) return 0;
    usleep(50 * 1000);
  }
  return -1;
}
#endif


static int handover_spawn(const char *title_id, int close_browser);

/* A link of the console's own menu for the person at the TV, as a tap in the menu sends it (webfull.c). 0 = accepted. */
int
ps5tm_library_open_link(const char *uri) {
#ifdef PS5TM_HOST_TEST
  (void)uri;
  return -1;
#else
  if(!uri || !sceShellUIUtilInitialize || !sceShellUIUtilLaunchByUri) return -1;
  int uid = -1;
  if(ps5tm_user_service_active_user(&uid) != 0 || uid <= 0) return -1;
  if(handover_claim() != 0) return -1;                /* a game is just being brought to the front, the browser closed for it */
  if(!g_shellui_ready) {
    int rc = sceShellUIUtilInitialize();
    if(rc != 0) PS5TM_WARN("shellui_init", "sceShellUIUtilInitialize ergab 0x%08X.", (unsigned)rc);
    else g_shellui_ready = 1;
  }
  shellui_uri_param_t prm = { sizeof(prm), (uint32_t)uid };
  const int rc = sceShellUIUtilLaunchByUri(uri, &prm);
  __atomic_store_n(&g_handover_busy, 0, __ATOMIC_RELEASE);
  if(rc != 0) PS5TM_WARN("shellui_link", "Das Menü der Konsole hat einen Link nicht angenommen (0x%08X).", (unsigned)rc);
  return rc == 0 ? 0 : -1;
#endif
}

/* The console's browser opened on the web UI, for the starter app (starter/, a tile that starts this payload and then asks for the
   page). 0 = asked, -1 = no way to ask. */
int
ps5tm_open_ui(const char *url) {
#ifdef PS5TM_HOST_TEST
  (void)url;
  return -1;
#else
  typedef int (*fn_init_t)(void *);
  typedef int (*fn_browser_t)(const char *, void *);
  static int user_ready;
  fn_browser_t browser = (fn_browser_t)ps5tm_dynsym("libSceSystemService.sprx", "sceSystemServiceLaunchWebBrowser");
  if(!browser) return -1;
  if(!user_ready) {
    fn_init_t init = (fn_init_t)ps5tm_dynsym("libSceUserService.sprx", "sceUserServiceInitialize");
    if(init) init(NULL);
    user_ready = 1;
  }
  return browser(url, NULL) == 0 ? 0 : -1;
#endif
}

/* The console's browser closed now, before anything else (see the comment above): 0 when it is on its way, -1 when nothing could
   be asked (no shell library, no user, another hand-over still running). */
int
ps5tm_library_close_browser(void) {
  return handover_spawn("", 1);
}

int
ps5tm_library_hand_over(const char *title_id, int close_browser) {
  if(!title_id || !is_title_id(title_id)) return -1;
  return handover_spawn(title_id, close_browser);
}

static int
handover_spawn(const char *title_id, int close_browser) {
#ifdef PS5TM_HOST_TEST
  (void)title_id; (void)close_browser;
  return -1;
#else
  if(!sceShellUIUtilInitialize || !sceShellUIUtilLaunchByUri) return -1;
  int uid = -1;
  if(ps5tm_user_service_active_user(&uid) != 0 || uid <= 0) return -1;

  if(handover_claim() != 0) return -1;

  handover_t *h = calloc(1, sizeof(*h));
  if(!h) {
    __atomic_store_n(&g_handover_busy, 0, __ATOMIC_RELEASE);
    return -1;
  }
  snprintf(h->title_id, sizeof(h->title_id), "%s", title_id);
  h->user_id       = (uint32_t)uid;
  h->close_browser = close_browser;

  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_t th;
  int rc = pthread_create(&th, &attr, handover_thread, h);
  pthread_attr_destroy(&attr);
  if(rc != 0) {
    free(h);
    __atomic_store_n(&g_handover_busy, 0, __ATOMIC_RELEASE);
    return -1;
  }
  return 0;
#endif
}


/* For the start button: the name and the tile's own link, for a title on the
   list only — the link ends up in a notification button on the console. */
int
ps5tm_library_launch_info(const char *title_id, char *name, size_t name_len,
                          char *link, size_t link_len) {
  if(!title_id || !is_title_id(title_id) || !name || !link) return -1;
  ensure_fresh(0);
  pthread_mutex_lock(&g_lock);
  int rc = -1;
  for(int i = 0; i < g_count; i++) {
    const lib_game_t *g = &g_games[i];
    if(strcmp(g->title_id, title_id)) continue;
    if(g->deeplink[0]) {
      snprintf(name, name_len, "%s", g->name[0] ? g->name : g->title_id);
      snprintf(link, link_len, "%s", g->deeplink);
      rc = 0;
    }
    break;
  }
  pthread_mutex_unlock(&g_lock);
  return rc;
}


/* For copying: the name and the folder the title runs from, for a title on
   the list only. The folder never comes from the request. */
int
ps5tm_library_copy_info(const char *title_id, char *name, size_t name_len,
                        char *source, size_t source_len) {
  if(!title_id || !is_title_id(title_id) || !name || !source) return -1;
  ensure_fresh(0);
  pthread_mutex_lock(&g_lock);
  int rc = -1;
  for(int i = 0; i < g_count; i++) {
    const lib_game_t *g = &g_games[i];
    if(strcmp(g->title_id, title_id)) continue;
    if(g->real_path[0] == '/' && strcmp(g->format, "pkg") &&
       strcmp(g->format, "image")) {
      snprintf(name, name_len, "%s", g->name[0] ? g->name : g->title_id);
      snprintf(source, source_len, "%s", g->real_path);
      rc = 0;
    }
    break;
  }
  pthread_mutex_unlock(&g_lock);
  return rc;
}

int
ps5tm_library_is_ps4(const char *title_id) {
  if(!title_id || !is_title_id(title_id)) return 0;
  ensure_fresh(0);
  pthread_mutex_lock(&g_lock);
  int ps4 = 0;
  for(int i = 0; i < g_count; i++)
    if(!strcmp(g_games[i].title_id, title_id)) { ps4 = g_games[i].platform == 1; break; }
  pthread_mutex_unlock(&g_lock);
  return ps4;
}


/* For deleting (gamedelete.c): what the title is and where it lies, for a title on the list only. format as on
   the list ("pkg" for what the system installed), smp when ShadowMountPlus mounts it (then path is its image or
   folder), size -1 when not known. */
int
/* "2026-12-11T21:22:27Z" as seconds since 1970 (UTC), 0 when it is not that shape. Days from the civil date as in H. Hinnant's
   days_from_civil: the payload has no timegm. */
static long long
iso_utc_seconds(const char *s) {
  int y, mo, d, h, mi, se;
  if(!s || sscanf(s, "%4d-%2d-%2dT%2d:%2d:%2d", &y, &mo, &d, &h, &mi, &se) != 6 || mo < 1 || mo > 12 || d < 1 || d > 31) return 0;
  y -= mo <= 2;
  const long long era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153u * (unsigned)(mo + (mo > 2 ? -3 : 9)) + 2u) / 5u + (unsigned)d - 1u;
  const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
  const long long days = era * 146097 + (long long)doe - 719468;
  return days * 86400 + h * 3600 + mi * 60 + se;
}

int
ps5tm_library_delete_info(const char *title_id, ps5tm_libdel_t *out) {
  if(!title_id || !is_title_id(title_id) || !out) return -1;
  memset(out, 0, sizeof(*out));
  ensure_fresh(0);
  pthread_mutex_lock(&g_lock);
  int rc = -1;
  for(int i = 0; i < g_count; i++) {
    const lib_game_t *g = &g_games[i];
    if(strcmp(g->title_id, title_id)) continue;
    snprintf(out->name, sizeof(out->name), "%s", g->name[0] ? g->name : g->title_id);
    snprintf(out->format, sizeof(out->format), "%s", g->format);
    snprintf(out->path, sizeof(out->path), "%s", g->real_path);
    snprintf(out->version, sizeof(out->version), "%s", g->version);
    out->smp = g->smp;
    out->size = g->size;
    out->kraken_pkg = g->kraken_pkg;
    out->kraken_held = g->kraken_held;
    const long long at = iso_utc_seconds(g->installed), now = (long long)time(NULL);
    out->new_title = at > 0 && now >= at - 60 && now - at < 300;
    rc = 0;
    break;
  }
  pthread_mutex_unlock(&g_lock);
  return rc;
}


#define IMG_PARAM_MAX (64u * 1024)   /* sce_sys/param.json is a few KB; this is generous, not a size limit worth enforcing */

/* What the title's own sce_sys/param.json says, read where the data lies without unpacking or mounting anything: inside an
   image (imgread.c: exfat, ffpkg, ffpfs, ffpfsc) or in a dump folder. For an SMP-managed title app.db only holds what
   ShadowMountPlus reported, so the file itself is the better source: its real version, and versionFileUri, the address of
   Sony's update list (game-specific, not derivable; tried first, app.db is the fallback). ver/uri set to "" when param.json
   has no such key; 0 when param.json was read, -1 when not (the caller keeps what app.db said). */
int
ps5tm_library_param_info(const char *path, const char *format, char *ver, size_t ver_len, char *uri, size_t uri_len) {
  if(!path || !*path || !format || !ver || ver_len < 2 || !uri || uri_len < 2) return -1;
  ver[0] = uri[0] = 0;
  char *buf = malloc(IMG_PARAM_MAX);
  if(!buf) return -1;
  long n = -1;
  if(!strcmp(format, "folder")) {
    char pp[512];
    snprintf(pp, sizeof(pp), "%s/sce_sys/param.json", path);
    FILE *f = fopen(pp, "rb");
    if(f) { n = (long)fread(buf, 1, IMG_PARAM_MAX, f); fclose(f); }
  } else if(!strcmp(format, "exfat") || !strcmp(format, "ffpkg") || !strcmp(format, "ffpfs") || !strcmp(format, "ffpfsc")) {
    char err[160];
    imgr_t *r = imgr_open(path, err, sizeof(err));
    if(r) { n = imgr_pread(r, "/sce_sys/param.json", 0, buf, IMG_PARAM_MAX); imgr_close(r); }
  }
  if(n <= 0) { free(buf); return -1; }
  cJSON *j = cJSON_ParseWithLength(buf, (size_t)n);
  free(buf);
  if(!j) return -1;
  static const char *const vkeys[] = { "contentVersion", "CONTENT_VERSION", "appVersion", "APP_VER", NULL };
  for(int i = 0; vkeys[i] && !ver[0]; i++) {
    const cJSON *v = cJSON_GetObjectItem(j, vkeys[i]);
    if(cJSON_IsString(v)) snprintf(ver, ver_len, "%s", v->valuestring);
  }
  const cJSON *u = cJSON_GetObjectItem(j, "versionFileUri");
  if(!cJSON_IsString(u)) u = cJSON_GetObjectItem(j, "VERSION_FILE_URI");
  if(cJSON_IsString(u)) {
    char t[256];
    snprintf(t, sizeof(t), "%s", u->valuestring);
    size_t l = strlen(t);
    while(l && (t[l - 1] == ' ' || t[l - 1] == '\t' || t[l - 1] == '\r' || t[l - 1] == '\n')) t[--l] = 0;
    if(!strncmp(t, "https://", 8) && l > 12 && !strcasecmp(t + l - 4, ".xml")) snprintf(uri, uri_len, "%s", t);
  }
  cJSON_Delete(j);
  return 0;
}

/* The cover as the database names it, else where the system keeps covers. 0 and the path, or -1. */
/* The cover as the database names it, else where the system keeps covers — or, with the cache
   on, the copy libcache.c made of it, which is there when the system's file is not.
   Only titles on the list: the route serves nothing else. */
int
ps5tm_library_cover(const char *title_id, char *path, size_t path_len) {
  if(!title_id || !is_title_id(title_id) || !path || path_len < 64) return -1;
  path[0] = 0;

  ensure_fresh(0);
  char db_path[sizeof(g_games[0].cover)] = "", ts[sizeof(g_games[0].cover_ts)] = "";
  pthread_mutex_lock(&g_lock);
  int found = 0;
  for(int i = 0; i < g_count; i++) {
    if(strcmp(g_games[i].title_id, title_id)) continue;
    found = 1;
    snprintf(db_path, sizeof(db_path), "%s", g_games[i].cover);
    snprintf(ts, sizeof(ts), "%s", g_games[i].cover_ts);
    break;
  }
  pthread_mutex_unlock(&g_lock);
  if(!found) return -1;

  int cache_on = ps5tm_libcache_enabled();
  if(cache_on && ps5tm_libcache_cover_get(title_id, ts, path, path_len) == 0) return 0;
  path[0] = 0;

  int rc = cover_source(db_path, title_id, path, path_len);
  if(rc == 0 && cache_on) ps5tm_libcache_cover_put(title_id, ts, path);
  return rc;
}


/* ------------------------------------------------------------------ image probe
 *
 * ShadowMountPlus 1.7 keeps an image mounted only while its game starts or runs (persistent_image_mounts=0, the default),
 * so detect_mods() finds the folder of an image game unreachable. This thread asks ShadowMountPlus itself to mount such a
 * title read-only (POST /games/mount), reads eboot.bin and fakelib exactly as detect_mods() does, and releases the title
 * again (POST /games/unmount) — one title at a time, a few seconds each.
 *
 * Careful by design: it runs only when ShadowMountPlus offers both calls, no game is up, and none of this app's own jobs
 * is working on a drive; the first refusal of ShadowMountPlus (up to 1.7beta9 it answered EBUSY while any game was active; since 1.7beta10
 * only for the running title's own sources — and while it scans or while another mount is going on) ends the round, and the next one comes half an hour later — never a retry in a loop.
 * Before a mount the title's id is written to a small file, removed after the release; one that is still there at the
 * start means the last run ended with the image mounted, and it is released first. */

#define PROBE_MARK       PS5TM_DATA_DIR "/probe-hold.txt"
#define PROBE_DIR        PS5TM_DATA_DIR "/covers_and_more"      /* next to the cover copies */
#define PROBE_SAVED      PROBE_DIR "/image-probe.json"
#define PROBE_FIRST_MS   20000u
#define PROBE_EVERY_MS   (10u * 60u * 1000u)
#define PROBE_MAX_TITLES 40

static pthread_mutex_t g_probe_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_probe_cv;                             /* made in ps5tm_library_probe_start; waits on the monotonic clock (as in log.c) */
static clockid_t       g_probe_clock = CLOCK_REALTIME;
static int             g_probe_started;
static int             g_probe_want;

static int
probe_post(const char *route, const char *tid, int with_mode, char *err, size_t err_len) {
  cJSON *b = cJSON_CreateObject();
  cJSON_AddStringToObject(b, "title_id", tid);
  if(with_mode) cJSON_AddStringToObject(b, "mode", "ro");
  cJSON *a = ps5tm_smp_call(route, b, 90000, err, err_len);
  cJSON_Delete(b);
  if(!a) return -1;
  cJSON_Delete(a);
  return 0;
}

/* The same reading as detect_mods() makes of a reachable folder, stored in the same cache. */
static int
probe_read_into_cache(const char *tid, const char *source) {
  struct stat st;
  if(stat(source, &st) != 0 || !S_ISDIR(st.st_mode)) return -1;
  lib_mods_t m;
  memset(&m, 0, sizeof(m));
  m.state = MODS_CHECKED;
  scan_fakelib(source, &m);
  m.eboot_sdk = eboot_sdk(source);
  char    path[192];
  int64_t eb_size = -1;
  snprintf(path, sizeof(path), "%s/eboot.bin", source);
  int64_t eb_mtime = stat_mtime(path, &eb_size);
  snprintf(path, sizeof(path), "%s/fakelib", source);
  int64_t fl_mtime = stat_mtime(path, NULL);
  snprintf(path, sizeof(path), "%s/fakelib2", source);
  int64_t fl2_mtime = stat_mtime(path, NULL);
  if(fl2_mtime > fl_mtime) fl_mtime = fl2_mtime;
  else if(fl2_mtime >= 0) fl_mtime += 1;
  snprintf(path, sizeof(path), "%s/ampr_assets.index", source);
  m.lz4 = stat(path, &st) == 0;                         /* AMPR packs (17.11.2026) */
  snprintf(path, sizeof(path), "%s/ampr_zstd.index", source);
  m.zstd = stat(path, &st) == 0;
  pthread_mutex_lock(&g_refresh_lock);
  mods_cache_t *c = NULL;
  for(int i = 0; i < g_mods_cached; i++)
    if(!strcmp(g_mods_cache[i].title_id, tid)) { c = &g_mods_cache[i]; break; }
  if(!c && g_mods_cached < LIBRARY_MAX) c = &g_mods_cache[g_mods_cached++];
  if(c) {
    snprintf(c->title_id, sizeof(c->title_id), "%s", tid);
    snprintf(c->source, sizeof(c->source), "%s", source);
    c->eboot_mtime   = eb_mtime;
    c->eboot_size    = eb_size;
    c->fakelib_mtime = fl_mtime;
    c->mods          = m;
  }
  pthread_mutex_unlock(&g_refresh_lock);
  return c ? 0 : -1;
}

/* What the probe found stays: a start without a new game then mounts nothing. Only image games (a source under
   /mnt/shadowmnt) are written. */
static void
probe_save(void) {
  cJSON *arr = cJSON_CreateArray();
  pthread_mutex_lock(&g_refresh_lock);
  for(int i = 0; i < g_mods_cached; i++) {
    const mods_cache_t *c = &g_mods_cache[i];
    if((strncmp(c->source, "/mnt/shadowmnt/", 15) && c->img_size <= 0) || c->mods.state != MODS_CHECKED) continue;
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "title_id", c->title_id);
    cJSON_AddStringToObject(o, "source", c->source);
    cJSON_AddNumberToObject(o, "img_size", (double)c->img_size);
    cJSON_AddNumberToObject(o, "img_mtime", (double)c->img_mtime);
    cJSON_AddNumberToObject(o, "eboot_sdk", (double)c->mods.eboot_sdk);
    cJSON_AddNumberToObject(o, "ampr", c->mods.ampr);
    cJSON_AddNumberToObject(o, "playgo", c->mods.playgo);
    cJSON_AddNumberToObject(o, "lz4", c->mods.lz4);
    cJSON_AddNumberToObject(o, "zstd", c->mods.zstd);
    cJSON_AddNumberToObject(o, "packs", 1);                  /* the result knows the packs; an older file does not (probe_load reads it again) */
    cJSON_AddNumberToObject(o, "extra_libs", c->mods.extra_libs);
    cJSON_AddNumberToObject(o, "more_libs", c->mods.more_libs);
    cJSON_AddNumberToObject(o, "fakelib2", c->mods.fakelib2);
    cJSON *libs = cJSON_AddArrayToObject(o, "libs");
    for(int k = 0; k < c->mods.nlibs; k++) cJSON_AddItemToArray(libs, cJSON_CreateString(c->mods.libs[k]));
    cJSON_AddItemToArray(arr, o);
  }
  pthread_mutex_unlock(&g_refresh_lock);
  char *txt = cJSON_PrintUnformatted(arr);
  cJSON_Delete(arr);
  if(!txt) return;
  mkdir(PS5TM_DATA_DIR, 0755);
  mkdir(PROBE_DIR, 0755);
  char tmp[sizeof(PROBE_SAVED) + 8];
  snprintf(tmp, sizeof(tmp), "%s.tmp", PROBE_SAVED);
  FILE *f = fopen(tmp, "w");
  if(f) {
    int ok = fputs(txt, f) >= 0;
    ok = (fclose(f) == 0) && ok;
    if(ok) rename(tmp, PROBE_SAVED); else remove(tmp);
  }
  free(txt);
}

static void
probe_load(void) {
  FILE *f = fopen(PROBE_SAVED, "r");
  if(!f) return;
  char *buf = malloc(256 * 1024);
  if(!buf) { fclose(f); return; }
  size_t n = fread(buf, 1, 256 * 1024 - 1, f);
  fclose(f);
  buf[n] = 0;
  cJSON *arr = cJSON_Parse(buf);
  free(buf);
  if(!cJSON_IsArray(arr)) { cJSON_Delete(arr); return; }
  pthread_mutex_lock(&g_refresh_lock);
  const cJSON *o;
  cJSON_ArrayForEach(o, arr) {
    const cJSON *tid = cJSON_GetObjectItem(o, "title_id"), *src = cJSON_GetObjectItem(o, "source");
    if(!cJSON_IsString(tid) || !cJSON_IsString(src)) continue;
    if(src->valuestring[0] && strncmp(src->valuestring, "/mnt/shadowmnt/", 15)) continue;
    int have = 0;
    for(int i = 0; i < g_mods_cached; i++)
      if(!strcmp(g_mods_cache[i].title_id, tid->valuestring)) { have = 1; break; }
    if(have || g_mods_cached >= LIBRARY_MAX) continue;
    mods_cache_t *c = &g_mods_cache[g_mods_cached++];
    memset(c, 0, sizeof(*c));
    snprintf(c->title_id, sizeof(c->title_id), "%s", tid->valuestring);
    snprintf(c->source, sizeof(c->source), "%s", src->valuestring);
    const cJSON *isz = cJSON_GetObjectItem(o, "img_size"), *imt = cJSON_GetObjectItem(o, "img_mtime");
    c->img_size  = cJSON_IsNumber(isz) ? (int64_t)isz->valuedouble : 0;
    c->img_mtime = cJSON_IsNumber(imt) ? (int64_t)imt->valuedouble : 0;
    lib_mods_t *m = &c->mods;
    m->state      = MODS_CHECKED;
    m->eboot_sdk  = (uint32_t)ps5tm_num_u32(cJSON_GetObjectItem(o, "eboot_sdk") ? cJSON_GetObjectItem(o, "eboot_sdk")->valuedouble : 0);
    m->ampr       = cJSON_IsNumber(cJSON_GetObjectItem(o, "ampr")) && cJSON_GetObjectItem(o, "ampr")->valuedouble != 0;
    m->playgo     = cJSON_IsNumber(cJSON_GetObjectItem(o, "playgo")) && cJSON_GetObjectItem(o, "playgo")->valuedouble != 0;
    m->fakelib2   = cJSON_IsNumber(cJSON_GetObjectItem(o, "fakelib2")) && cJSON_GetObjectItem(o, "fakelib2")->valuedouble != 0;
    m->lz4        = cJSON_IsNumber(cJSON_GetObjectItem(o, "lz4")) && cJSON_GetObjectItem(o, "lz4")->valuedouble != 0;
    m->zstd       = cJSON_IsNumber(cJSON_GetObjectItem(o, "zstd")) && cJSON_GetObjectItem(o, "zstd")->valuedouble != 0;
    /* A result saved before the packs were read (no "packs"): its image counts as not read yet, the next round reads it again. */
    if(!cJSON_IsNumber(cJSON_GetObjectItem(o, "packs"))) c->img_size = 0;
    const cJSON *el = cJSON_GetObjectItem(o, "extra_libs"), *ml = cJSON_GetObjectItem(o, "more_libs");
    m->extra_libs = cJSON_IsNumber(el) ? (int)ps5tm_num_u32(el->valuedouble) : 0;
    m->more_libs  = cJSON_IsNumber(ml) ? (int)ps5tm_num_u32(ml->valuedouble) : 0;
    const cJSON *libs = cJSON_GetObjectItem(o, "libs"), *l;
    cJSON_ArrayForEach(l, libs)
      if(cJSON_IsString(l) && m->nlibs < MOD_LIB_NAMES) snprintf(m->libs[m->nlibs++], sizeof(m->libs[0]), "%s", l->valuestring);
  }
  pthread_mutex_unlock(&g_refresh_lock);
  cJSON_Delete(arr);
}

static void
probe_mark_set(const char *tid) {
  mkdir(PS5TM_DATA_DIR, 0755);
  FILE *f = fopen(PROBE_MARK, "w");
  if(f) { fprintf(f, "%s\n", tid); fclose(f); }
}

static void
probe_recover(void) {
  FILE *f = fopen(PROBE_MARK, "r");
  if(!f) return;
  char tid[16] = {0};
  if(fgets(tid, sizeof(tid), f)) tid[strcspn(tid, "\r\n")] = 0;
  fclose(f);
  if(tid[0]) {
    /* Only a mount that is still there and that nobody has taken over since: the person may have mounted the title himself in the
       meantime (the app then holds it, smphold.c), and an unmount here would take it out from under him. */
    ps5tm_smp_game_t sg;
    if(ps5tm_smp_find(tid, &sg) != 0 || !sg.mounted || ps5tm_smphold_is_held(tid)) {
      remove(PROBE_MARK);
      return;
    }
    char err[200];
    if(probe_post("/games/unmount", tid, 0, err, sizeof(err)) == 0)
      PS5TM_INFO("image_probe_recovered", "Abbild von %s, das beim letzten Mal eingehängt geblieben war, wurde freigegeben.", tid);
    else
      PS5TM_WARN("image_probe_recover_failed", "Das Abbild von %s ließ sich nicht freigeben: %s", tid, err);
  }
  remove(PROBE_MARK);
  ps5tm_smp_forget();
}

/* What imgread.c finds in an image, stored like the folder check stores it. 0 when the image was read. */
static long
rd_img_eboot(void *ctx, uint64_t off, void *buf, size_t n) {
  return imgr_pread((imgr_t *)ctx, "/eboot.bin", off, buf, n);
}

static int
probe_fakelib_cb(const char *name, int is_dir, void *ctx) {
  if(!is_dir) fakelib_add((lib_mods_t *)ctx, name);
  return 0;
}

/* The two files that say "this game lies in AMPR packs", found in the root of the image (17.11.2026). Looked for in the listing of the root, not by reading
   them: a read that fails (a drive that hangs) and a file that is not there both answer -1 from imgr_pread, and "no packs" saved for the image from a failed
   read would stay until the image changes. A listing that fails is a failed read: nothing is saved. */
typedef struct { int lz4, zstd, fakelib, fakelib2; } packs_scan_t;

static int
packs_cb(const char *name, int is_dir, void *ctx) {
  packs_scan_t *x = ctx;
  if(is_dir) {
    if(!strcasecmp(name, "fakelib")) x->fakelib = 1;               /* the folder is found without regard to case, as imgr_list(r, "/fakelib") finds it */
    else if(!strcasecmp(name, "fakelib2")) x->fakelib2 = 1;
    return 0;
  }
  if(!strcasecmp(name, "ampr_zstd.index")) x->zstd = 1;
  else if(!strcasecmp(name, "ampr_assets.index")) x->lz4 = 1;
  return 0;
}

static int
probe_read_image_file(const char *tid, const char *image_path, int64_t img_size, int64_t img_mtime) {
  char err[160];
  imgr_t *r = imgr_open(image_path, err, sizeof(err));
  if(!r) return -1;
  lib_mods_t m;
  memset(&m, 0, sizeof(m));
  m.state = MODS_CHECKED;
  /* The root first (17.11.2026): what is in it says what is there to read, so that a folder that is there and cannot be read is a failed read and not "no
     fakelib", and the same for the AMPR packs. A root that cannot be listed: nothing is saved, the image is read again later. */
  packs_scan_t ps = { 0, 0, 0, 0 };
  if(imgr_list(r, "/", packs_cb, &ps) != 0) { imgr_close(r); return -1; }
  m.lz4 = ps.lz4;
  m.zstd = ps.zstd;
  if(ps.fakelib2) {                                                            /* fakelib2 replaces fakelib */
    if(imgr_list(r, "/fakelib2", probe_fakelib_cb, &m) != 0) { imgr_close(r); return -1; }
    m.fakelib2 = 1;
  } else if(ps.fakelib) {
    if(imgr_list(r, "/fakelib", probe_fakelib_cb, &m) != 0) { imgr_close(r); return -1; }
  }
  m.eboot_sdk = eboot_sdk_rd(rd_img_eboot, r);
  imgr_close(r);
  pthread_mutex_lock(&g_refresh_lock);
  mods_cache_t *c = NULL;
  for(int i = 0; i < g_mods_cached; i++)
    if(!strcmp(g_mods_cache[i].title_id, tid)) { c = &g_mods_cache[i]; break; }
  if(!c && g_mods_cached < LIBRARY_MAX) c = &g_mods_cache[g_mods_cached++];
  if(c) {
    snprintf(c->title_id, sizeof(c->title_id), "%s", tid);
    c->source[0]      = 0;
    c->eboot_mtime    = -1;
    c->eboot_size     = -1;
    c->fakelib_mtime  = -1;
    c->img_size       = img_size;
    c->img_mtime      = img_mtime;
    c->mods           = m;
  }
  pthread_mutex_unlock(&g_refresh_lock);
  return c ? 0 : -1;
}

static int
probe_idle(void) {
  ps5tm_gamestate_t gs;
  ps5tm_gamestate_get(&gs);
  if(gs.title_id[0]) return 0;                                   /* a game is up, even a paused one */
  /* nothing is mounted while a drive is ejected or settles after it: the register counts the eject, not the settling (review 08.12.2026, K-13) */
  if(ps5tm_usbeject_active()) return 0;
  /* every job of the app: the one list of usbeject.c (ps5tm_app_job_running) instead of a copy of it here, so that a new job is added in one place */
  return !ps5tm_jobs_busy_except(-1, PS5TM_JOBS_READERS, NULL, 0);
}

/* Titles whose image the reader could not open: for them (and only them) the mount is the way. */
static char g_probe_failed[PROBE_MAX_TITLES][12];
static int  g_probe_nfailed;

static int
probe_reader_failed(const char *tid) {
  for(int i = 0; i < g_probe_nfailed; i++)
    if(!strcmp(g_probe_failed[i], tid)) return 1;
  return 0;
}

static void
probe_note_failed(const char *tid) {
  if(probe_reader_failed(tid) || g_probe_nfailed >= PROBE_MAX_TITLES) return;
  snprintf(g_probe_failed[g_probe_nfailed++], sizeof(g_probe_failed[0]), "%s", tid);
}

/* Image files the direct reader could not read, by title, size and time (probefail.h, 18.11.2026): such an image is left alone while the file is the same
   - for six hours at most, and not at all after "Prüfung anfordern" (POST /api/v1/library/probe) - and says so in the log once, not every round. Used by
   the probe thread alone. The list above (g_probe_failed) is another thing: it is what the mount fallback works from, and it stays as it was. */
static ps5tm_pfail_t g_probe_bad;
static ps5tm_pfail_t g_probe_mount_bad;   /* titles the mount fallback could not read: again after PS5TM_PFAIL_RETRY_MS or on request (audit F-255) */

/* Part one: read every image game's own file, nothing mounted, no call to ShadowMountPlus. A title is read again only when
   its image file has another size or time than the one the saved result was read from. Returns how many were read. */
/* A title whose image the direct reader took the app down with is not read again after the restart: before every read its id goes into a
   small file, removed afterwards; one that is still there at the next start means the app ended inside the read (audit 11.11.2026, F-21;
   until then every start read the same image again 20 s later, and the app ended again). One leftover can also be an ordinary end (a new
   ELF was sent, the console was switched off), so the first one only makes the title a suspect (PROBE_SUSPECT); a second one for the same
   title, with no good read in between, puts it on PROBE_SKIP and it is left alone. Deleting that file (Dateimanager) allows it again. */
#define PROBE_READMARK PS5TM_DATA_DIR "/probe-read.txt"
#define PROBE_SUSPECT  PS5TM_DATA_DIR "/probe-suspect.txt"
#define PROBE_SKIP     PS5TM_DATA_DIR "/probe-skip.txt"

static void
probe_mark_reading(const char *tid) {
  if(!tid) { (void)unlink(PROBE_READMARK); return; }
  FILE *f = fopen(PROBE_READMARK, "w");              /* no fsync: the mark has to survive the end of the process, not a power cut */
  if(!f) return;
  fprintf(f, "%s\n", tid);
  fclose(f);
}

static int
list_has(const char *path, const char *tid) {
  FILE *f = fopen(path, "r");
  if(!f) return 0;
  char line[32];
  int hit = 0;
  while(!hit && fgets(line, sizeof(line), f)) {
    line[strcspn(line, "\r\n")] = 0;
    hit = !strcmp(line, tid);
  }
  fclose(f);
  return hit;
}

static void
list_add(const char *path, const char *tid) {
  FILE *f = fopen(path, "a");
  if(!f) return;
  fprintf(f, "%s\n", tid);
  fclose(f);
}

static void
list_remove(const char *path, const char *tid) {
  FILE *f = fopen(path, "r");
  if(!f) return;
  char tmp[160], line[32], keep[16][12];
  int n = 0;
  while(n < 16 && fgets(line, sizeof(line), f)) {
    line[strcspn(line, "\r\n")] = 0;
    if(line[0] && strcmp(line, tid) && strlen(line) < sizeof(keep[0])) snprintf(keep[n++], sizeof(keep[0]), "%s", line);
  }
  fclose(f);
  snprintf(tmp, sizeof(tmp), "%s.tmp", path);
  FILE *o = fopen(tmp, "w");
  if(!o) return;
  for(int i = 0; i < n; i++) fprintf(o, "%s\n", keep[i]);
  fclose(o);
  if(rename(tmp, path) != 0) unlink(tmp);
}

static int
probe_skipped(const char *tid) {
  return list_has(PROBE_SKIP, tid);
}

static void
probe_after_crash(void) {
  FILE *f = fopen(PROBE_READMARK, "r");
  if(!f) return;
  char tid[32] = "";
  if(fgets(tid, sizeof(tid), f)) tid[strcspn(tid, "\r\n")] = 0;
  fclose(f);
  (void)unlink(PROBE_READMARK);
  if(strlen(tid) != 9 || probe_skipped(tid)) return;
  if(!list_has(PROBE_SUSPECT, tid)) {
    list_add(PROBE_SUSPECT, tid);
    PS5TM_INFO("image_probe_interrupted", "Das Lesen des Abbilds von %s wurde unterbrochen (die App wurde beendet). Passiert das noch einmal, wird es nicht mehr direkt gelesen.", tid);
    return;
  }
  list_add(PROBE_SKIP, tid);
  list_remove(PROBE_SUSPECT, tid);
  PS5TM_WARN("image_probe_crash", "Beim Lesen des Abbilds von %s ist die App zweimal beendet worden. Es wird nicht mehr direkt gelesen (Liste: %s; Datei löschen erlaubt es wieder).",
             tid, PROBE_SKIP);
}

static int
probe_read_images(void) {
  struct probe_img { char tid[12]; char path[256]; } *img = malloc(LIBRARY_MAX * sizeof(*img));   /* 68 KB: heap, not the thread's stack of 256 KB (audit F-260) */
  int n = 0;
  probe_after_crash();
  if(!img) return 0;
  pthread_mutex_lock(&g_lock);
  for(int i = 0; i < g_count && n < LIBRARY_MAX; i++) {
    const lib_game_t *g = &g_games[i];
    if(g->platform != 0 || g->real_path[0] != '/' || !strcmp(g->format, "folder") || !strcmp(g->format, "pkg") || !g->format[0]) continue;
    snprintf(img[n].tid, sizeof(img[n].tid), "%s", g->title_id);
    snprintf(img[n].path, sizeof(img[n].path), "%s", g->real_path);
    n++;
  }
  pthread_mutex_unlock(&g_lock);

  int done = 0, tried = 0;
  for(int i = 0; i < n && tried < PROBE_MAX_TITLES; i++) {                          /* at most 40 reads a round, out of all image games (audit F-260) */
    struct stat st;
    int g1 = ps5tm_drive_enter(img[i].path);                                       /* through the gate: a drive that is being ejected is not read, and one that is read is waited for (21.11.2026) */
    if(g1 == 0) continue;
    int there = stat(img[i].path, &st) == 0 && S_ISREG(st.st_mode);
    ps5tm_drive_leave(g1);
    if(!there) continue;                                                           /* the drive is not there now */
    int have = 0;
    pthread_mutex_lock(&g_refresh_lock);
    for(int k = 0; k < g_mods_cached; k++) {
      const mods_cache_t *c = &g_mods_cache[k];
      if(!strcmp(c->title_id, img[i].tid) && c->mods.state == MODS_CHECKED && c->img_size == (int64_t)st.st_size &&
         c->img_mtime == (int64_t)st.st_mtime) { have = 1; break; }
    }
    pthread_mutex_unlock(&g_refresh_lock);
    if(have) continue;
    if(probe_skipped(img[i].tid)) continue;                    /* the reader crashed on it before: left alone until the list is deleted */
    if(ps5tm_pfail_skip(&g_probe_bad, img[i].tid, (int64_t)st.st_size, (int64_t)st.st_mtime, ps5tm_mono_ms())) continue;   /* could not be read, the file is the same */
    int g2 = ps5tm_drive_enter(img[i].path);
    if(g2 == 0) continue;                                      /* an eject began meanwhile: not a failure of this image, it is read another time */
    tried++;
    probe_mark_reading(img[i].tid);                            /* a crash inside the reader leaves this mark behind (audit F-21) */
    int rd = probe_read_image_file(img[i].tid, img[i].path, (int64_t)st.st_size, (int64_t)st.st_mtime);
    probe_mark_reading(NULL);
    ps5tm_drive_leave(g2);
    if(rd == 0) {
      list_remove(PROBE_SUSPECT, img[i].tid);                  /* read well: no longer a suspect */
      ps5tm_pfail_forget(&g_probe_bad, img[i].tid);
      done++;
    } else {
      probe_note_failed(img[i].tid);
      if(ps5tm_pfail_note(&g_probe_bad, img[i].tid, (int64_t)st.st_size, (int64_t)st.st_mtime, ps5tm_mono_ms()))
        PS5TM_INFO("image_probe_unread", "Das Abbild von %s ließ sich nicht direkt lesen (unbekanntes Format?); falls möglich wird es kurz eingehängt. Der Versuch wird erst nach 6 Stunden, bei geänderter Datei oder auf Anforderung wiederholt.", img[i].tid);
    }
  }
  if(done) {
    probe_save();
    ps5tm_library_forget();                                 /* the next list is made with what was found */
    PS5TM_INFO("image_probe_read", "Anpassungen der Abbilder gelesen: %d Spiel(e), ohne etwas einzuhängen.", done);
  }
  free(img);
  return done;
}

static void
probe_round(void) {
  ensure_fresh(1);
  probe_read_images();

  /* The fallback: a title whose image the reader does not know is mounted for a moment through ShadowMountPlus (see above). */
  if(g_probe_nfailed == 0) return;
  if(!ps5tm_smp_available(NULL, 0) || !ps5tm_smp_can("mount_game") || !ps5tm_smp_can("unmount_game")) return;
  if(!probe_idle()) return;                                          /* a game plays or a job works: not even the blind unmount of an old mark */
  probe_recover();

  struct { char tid[12]; char source[128]; } todo[PROBE_MAX_TITLES];
  int n = 0;
  pthread_mutex_lock(&g_lock);
  for(int i = 0; i < g_count && n < PROBE_MAX_TITLES; i++) {
    const lib_game_t *g = &g_games[i];
    if(g->platform != 0 || !g->smp || !g->smp_available || g->mods.state != MODS_UNREACHABLE) continue;
    if(strncmp(g->source, "/mnt/shadowmnt/", 15) || !probe_reader_failed(g->title_id)) continue;
    snprintf(todo[n].tid, sizeof(todo[n].tid), "%s", g->title_id);
    snprintf(todo[n].source, sizeof(todo[n].source), "%s", g->source);
    n++;
  }
  pthread_mutex_unlock(&g_lock);
  if(n == 0) return;

  PS5TM_INFO("image_probe_start", "Anpassungen prüfen durch kurzes Einhängen: %d Spiel(e), jedes gleich wieder freigegeben.", n);
  int done = 0;
  for(int i = 0; i < n; i++) {
    if(!probe_idle()) {
      PS5TM_INFO("image_probe_stop", "Prüfung der Abbilder angehalten: ein Spiel oder ein anderer Vorgang läuft. %d von %d geprüft.", done, n);
      return;
    }
    if(ps5tm_pfail_skip(&g_probe_mount_bad, todo[i].tid, 0, 0, ps5tm_mono_ms())) continue;      /* mounted and not readable a short while ago (audit F-255) */
    {                                                             /* an image a change left half written is not mounted by the app (imgundo.c, 17.12.2026) */
      ps5tm_libdel_t li;
      const int known = ps5tm_library_delete_info(todo[i].tid, &li) == 0;
      const int gate = known ? ps5tm_drive_enter(li.path) : -1;
      const int half = known && gate != 0 && ps5tm_image_undo_there(li.path);
      ps5tm_drive_leave(gate);
      if(half || gate == 0) continue;
    }
    char err[200];
    probe_mark_set(todo[i].tid);
    if(probe_post("/games/mount", todo[i].tid, 1, err, sizeof(err)) != 0) {
      remove(PROBE_MARK);
      PS5TM_INFO("image_probe_refused", "ShadowMountPlus hängt %s gerade nicht ein (%s); die Prüfung wird später erneut versucht. %d von %d geprüft.",
                 todo[i].tid, err, done, n);
      return;
    }
    ps5tm_smp_forget();
    int read_ok = -1;
    for(int w = 0; w < 40 && read_ok != 0; w++) {                   /* up to 10 s for the mount point */
      read_ok = probe_read_into_cache(todo[i].tid, todo[i].source);
      if(read_ok != 0) usleep(250 * 1000);
    }
    {
      ps5tm_gamestate_t gs;
      ps5tm_gamestate_get(&gs);
      /* the game state is measured every 4 s (and is empty when that is switched off): the kernel is asked as well (review 18.11.) */
      if(!strcmp(gs.title_id, todo[i].tid) || ps5tm_procmgr_title_running(todo[i].tid) == 1) {   /* the person started this very title in the meantime: it is theirs now (audit F-255) */
        remove(PROBE_MARK);
        ps5tm_smp_forget();
        PS5TM_INFO("image_probe_stop", "Prüfung der Abbilder angehalten: %s wurde inzwischen gestartet.", todo[i].tid);
        return;
      }
    }
    if(probe_post("/games/unmount", todo[i].tid, 0, err, sizeof(err)) == 0) {
      remove(PROBE_MARK);
    } else {
      PS5TM_WARN("image_probe_unmount_failed", "Das Abbild von %s ließ sich nicht wieder freigeben: %s. Beim nächsten Start wird es noch einmal versucht.",
                 todo[i].tid, err);
      ps5tm_smp_forget();
      return;
    }
    ps5tm_smp_forget();
    if(read_ok == 0) { done++; probe_save(); }
    else if(ps5tm_pfail_note(&g_probe_mount_bad, todo[i].tid, 0, 0, ps5tm_mono_ms()))
      PS5TM_INFO("image_probe_unread", "Das Abbild von %s war eingehängt, ließ sich aber nicht lesen.", todo[i].tid);
    sleep(3);
  }
  if(done) ps5tm_library_forget();
  PS5TM_INFO("image_probe_done", "Anpassungen der Abbilder geprüft: %d von %d.", done, n);
}

static void *
probe_thread(void *arg) {
  (void)arg;
  uint64_t wait_ms = PROBE_FIRST_MS;
  for(;;) {
    struct timespec ts;
    clock_gettime(g_probe_clock, &ts);
    uint64_t ns = (uint64_t)ts.tv_nsec + (wait_ms % 1000) * 1000000ull;
    ts.tv_sec += (time_t)(wait_ms / 1000 + ns / 1000000000ull);
    ts.tv_nsec = (long)(ns % 1000000000ull);
    pthread_mutex_lock(&g_probe_lock);
    while(!g_probe_want) {
      if(pthread_cond_timedwait(&g_probe_cv, &g_probe_lock, &ts) != 0) break;
    }
    const int asked = g_probe_want;                 /* a person asked for the check (POST /api/v1/library/probe): nothing is left alone this time */
    g_probe_want = 0;
    pthread_mutex_unlock(&g_probe_lock);
    if(asked) { ps5tm_pfail_clear(&g_probe_bad); ps5tm_pfail_clear(&g_probe_mount_bad); }
    probe_round();
    wait_ms = PROBE_EVERY_MS;
  }
  return NULL;
}

void
ps5tm_library_probe_start(void) {
  pthread_mutex_lock(&g_probe_lock);
  if(!g_probe_started) {
    static int made;
    if(!made) {
      pthread_condattr_t ca;
      pthread_condattr_init(&ca);
      if(pthread_condattr_setclock(&ca, CLOCK_MONOTONIC) == 0) g_probe_clock = CLOCK_MONOTONIC;
      pthread_cond_init(&g_probe_cv, &ca);
      pthread_condattr_destroy(&ca);
      made = 1;
    }
    probe_load();
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 256 * 1024);
    if(pthread_create(&th, &attr, probe_thread, NULL) == 0) g_probe_started = 1;
    pthread_attr_destroy(&attr);
  }
  pthread_mutex_unlock(&g_probe_lock);
}

int
ps5tm_library_probe_now(void) {
  pthread_mutex_lock(&g_probe_lock);
  int up = g_probe_started;
  if(up) { g_probe_want = 1; pthread_cond_signal(&g_probe_cv); }
  pthread_mutex_unlock(&g_probe_lock);
  return up ? 0 : -1;
}
