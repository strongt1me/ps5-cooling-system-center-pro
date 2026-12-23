/* PS5 Cooling & System Center - Pro: the tiles of ShadowMountPlus that Kraken Mount still holds for its own (krakensmp.h, 17.12.2026).
 *
 * While ShadowMountPlus does not run, Kraken Mount has its folders too (kraken.c smp_watch_thread) and builds a small cache for every game there,
 * with a stamp (<caches>/<TID>/.done) that names the source - for an image the place where Kraken Mount mounts it, /mnt/krakenmount/<name>. Once
 * ShadowMountPlus runs again that place is gone, the stamp stays, and Kraken Mount takes the game for deleted: after 300 s (its auto_remove_missing)
 * it uninstalls the title - the tile ShadowMountPlus has registered. Seen on the Slim at every start with both (16.12.2026 23:56:26): eight games
 * left the home screen, ShadowMountPlus made them anew half a minute later, and a game started in that moment failed with "Device busy".
 *
 * So the stamp goes when ShadowMountPlus owns the tile and the source is gone. Only the stamp: without it Kraken Mount builds the cache again if it
 * ever gets the game back, and its own games (no mount.lnk) are still taken off the home screen with their file. The caller makes sure that
 * ShadowMountPlus runs. With the folders as parameters, so that a host test can try it on folders of its own (test/krakensmp). */
#ifndef PS5TM_KRAKENSMP_H
#define PS5TM_KRAKENSMP_H

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "third_party/cJSON.h"
#include "titleid.h"

/* A stamp of one of the app's tiles that is there and does not go (ps5tm_krsmp_own_tiles): kraken.c says it in the log. Without a hook
   (the host test) it is only left out of the count. */
#ifndef PS5TM_KRSMP_LEFT
#define PS5TM_KRSMP_LEFT(tile, eno) ((void)(tile), (void)(eno))
#endif

/* Is this source gone? 1 yes, 0 no, -1 not to be said now (a drive being ejected, a read error): then the stamp stays. */
typedef int (*ps5tm_krsmp_gone_fn)(const char *source, void *ctx);

/* A title id as both name their folders: four letters, five digits. */
static inline int
ps5tm_krsmp_tid(const char *t) {
  for(int i = 0; i < 9; i++)
    if(i < 4 ? !(t[i] >= 'A' && t[i] <= 'Z') : !(t[i] >= '0' && t[i] <= '9')) return 0;
  return t[9] == 0;
}

/* The stamp's source when it is one of a folder, an image or a .pkg; malloc'd, NULL otherwise (an installed game, a PS4 package: Kraken Mount never
   takes the first off the home screen, and the second is its own install). */
static inline char *
ps5tm_krsmp_source(const char *stamp) {
  int fd = open(stamp, O_RDONLY | O_NONBLOCK);
  if(fd < 0) return NULL;
  struct stat st;
  char *buf = NULL, *out = NULL;
  ssize_t got = -1;
  if(fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size <= 64 * 1024 && (buf = malloc((size_t)st.st_size)))
    got = read(fd, buf, (size_t)st.st_size);
  close(fd);
  cJSON *j = got > 0 ? cJSON_ParseWithLength(buf, (size_t)got) : NULL;
  free(buf);
  const cJSON *kind = j ? cJSON_GetObjectItem(j, "kind") : NULL, *src = j ? cJSON_GetObjectItem(j, "source") : NULL;
  if(cJSON_IsString(kind) && (!strcmp(kind->valuestring, "folder") || !strcmp(kind->valuestring, "pkg")) &&
     cJSON_IsString(src) && src->valuestring[0] == '/') out = strdup(src->valuestring);
  cJSON_Delete(j);
  return out;
}

/* ShadowMountPlus registered this title: its mount.lnk beside the tile names a path (Kraken Mount writes none). */
static inline int
ps5tm_krsmp_tile(const char *user_app, const char *tid) {
  char p[512];
  if(snprintf(p, sizeof p, "%s/%s/mount.lnk", user_app, tid) >= (int)sizeof p) return 0;
  int fd = open(p, O_RDONLY | O_NONBLOCK);
  if(fd < 0) return 0;
  char c = 0;
  const int yes = read(fd, &c, 1) == 1 && c == '/';
  close(fd);
  return yes;
}

/* Takes the stamps away that would make Kraken Mount remove a tile of ShadowMountPlus. The number of them; names gets their title ids, ", " between
   them (cut at a whole one when there are too many). */
static inline int
ps5tm_krsmp_release(const char *caches, const char *user_app, ps5tm_krsmp_gone_fn gone, void *ctx, char *names, size_t n) {
  if(names && n) names[0] = 0;
  DIR *d = opendir(caches);
  if(!d) return 0;
  int count = 0;
  size_t o = 0;
  for(const struct dirent *e; (e = readdir(d));) {
    char stamp[512];
    if(!ps5tm_krsmp_tid(e->d_name) || snprintf(stamp, sizeof stamp, "%s/%s/.done", caches, e->d_name) >= (int)sizeof stamp) continue;
    if(!ps5tm_krsmp_tile(user_app, e->d_name)) continue;
    char *src = ps5tm_krsmp_source(stamp);
    const int go = src && gone(src, ctx) == 1;
    free(src);
    if(!go || unlink(stamp) != 0) continue;
    count++;
    if(names && o + 12 < n) o += (size_t)snprintf(names + o, n - o, "%s%s", o ? ", " : "", e->d_name);
  }
  closedir(d);
  return count;
}

/* The app's own tiles (titleid.h) are never Kraken Mount's games. While it has /data/homebrew (ShadowMountPlus does not run) it builds a cache with a
 * stamp for them too, and at its start every stamp puts its title into the list of titles it watches. Started while such a tile is open, it then takes
 * the tile's sandbox over (launch.rs adopt) together with its /app0 - the system's own mount - and unmounts that when the tile closes: the console
 * powered off (CE-108262-9, Slim 19.12.2026, twice in a row). A tile it sees starting it leaves alone ("already writable"). So the stamps of the tiles
 * go before the app starts it; only the stamp, as above. The number removed; names as above. */
static inline int
ps5tm_krsmp_own_tiles(const char *caches, char *names, size_t n) {
  static const char *const own[] = { PS5TM_TV_TITLE_ID, PS5TM_BROWSER_TITLE_ID, "PPSA86921", "PPSA86922" };   /* ps5tm_is_own_tile */
  if(names && n) names[0] = 0;
  int count = 0;
  size_t o = 0;
  for(size_t i = 0; i < sizeof own / sizeof *own; i++) {
    char stamp[512];
    if(snprintf(stamp, sizeof stamp, "%s/%s/.done", caches, own[i]) >= (int)sizeof stamp) continue;
    if(unlink(stamp) != 0) {
      /* there, and it does not go: Kraken Mount will take this tile for one of its games, and that is what powered the console off. The
         one line that would explain it was missing (review 22.12.2026). */
      if(errno != ENOENT && errno != ENOTDIR) PS5TM_KRSMP_LEFT(own[i], errno);
      continue;
    }
    count++;
    if(names && o + 12 < n) o += (size_t)snprintf(names + o, n - o, "%s%s", o ? ", " : "", own[i]);
  }
  return count;
}

#endif
