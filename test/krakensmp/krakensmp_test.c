/* Host test of src/krakensmp.h: which of Kraken Mount's stamps go so that it does not remove ShadowMountPlus's tiles (test/krakensmp/run.sh). */
#include <errno.h>

#include "krakensmp.h"

static int g_n, g_fail;
#define CHECK(c) do { g_n++; if(!(c)) { g_fail++; printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #c); } } while(0)

static char g_root[256], g_caches[300], g_app[300];

static void
put(const char *path, const char *text) {
  char p[600];
  snprintf(p, sizeof p, "%s", path);
  for(char *s = p + 1; (s = strchr(s, '/')); s++) { *s = 0; mkdir(p, 0755); *s = '/'; }
  FILE *f = fopen(path, "wb");
  if(!f) { printf("cannot write %s\n", path); exit(2); }
  fwrite(text, 1, strlen(text), f);
  fclose(f);
}

/* a title: its stamp and, when lnk is set, ShadowMountPlus's mount.lnk */
static void
title(const char *tid, const char *kind, const char *source, const char *lnk) {
  char p[600], t[900];
  snprintf(p, sizeof p, "%s/%s/.done", g_caches, tid);
  snprintf(t, sizeof t, "{\"backport\":null,\"fakelib\":null,\"kind\":\"%s\",\"size\":1,\"source\":\"%s\",\"v\":3}", kind, source);
  put(p, t);
  snprintf(p, sizeof p, "%s/%s/.built", g_caches, tid);
  put(p, "fakelib\n");
  if(!lnk) return;
  snprintf(p, sizeof p, "%s/%s/mount.lnk", g_app, tid);
  put(p, lnk);
}

static int
stamped(const char *tid) {
  char p[600];
  struct stat st;
  snprintf(p, sizeof p, "%s/%s/.done", g_caches, tid);
  return lstat(p, &st) == 0;
}

static int g_asked;

static int
gone(const char *source, void *ctx) {
  g_asked++;
  if(ctx && strstr(source, (const char *)ctx)) return -1;        /* on a drive that is being ejected */
  struct stat st;
  return lstat(source, &st) == 0 ? 0 : errno == ENOENT ? 1 : -1;
}

int
main(void) {
  const char *tmp = getenv("TMPDIR");
  snprintf(g_root, sizeof g_root, "%s/krakensmp-XXXXXX", tmp && tmp[0] ? tmp : "/tmp");
  if(!mkdtemp(g_root)) return 2;
  snprintf(g_caches, sizeof g_caches, "%s/caches", g_root);
  snprintf(g_app, sizeof g_app, "%s/app", g_root);
  char there[400], p[600], names[400];
  snprintf(there, sizeof there, "%s/homebrew/PPSA10002", g_root);
  snprintf(p, sizeof p, "%s/eboot.bin", there);
  put(p, "x");

  title("PPSA10001", "folder", "/mnt/krakenmount/Dirt5_64f44685", "/mnt/shadowmnt/Dirt 5_64f44685");          /* the case of the Slim: goes */
  title("PPSA10002", "folder", there, there);                                                                  /* its folder is there: stays */
  title("PPSA10003", "folder", "/mnt/krakenmount/Own_00000001", NULL);                                         /* Kraken Mount's own tile: stays */
  title("PPSA10004", "folder", "/mnt/usb0/homebrew/PPSA10004", "/mnt/usb0/homebrew/PPSA10004");                /* not to be said now: stays */
  title("PPSA10005", "installed", "/user/app/PPSA10005-not-there", "/mnt/shadowmnt/x");                        /* an installed game: not touched */
  title("CUSA10006", "ps4pkg", "/mnt/none/Kraken-Games/x.pkg", "/mnt/shadowmnt/x");                            /* its PS4 install: not touched */
  title("PPSA10007", "pkg", "/mnt/none/Kraken-Games/y.pkg", "/mnt/shadowmnt/y");                               /* a deleted .pkg, ShadowMountPlus has it too: goes */
  title("PPSA10008", "folder", "/mnt/krakenmount/Empty_1", "");                                                /* an empty mount.lnk is none */
  title("CUSA10009", "folder", "/mnt/krakenmount/Raven_1", "/mnt/shadowmnt/Raven [CUSA10009]_1\n");            /* a PS4 image: goes */
  /* not a stamp Kraken Mount wrote */
  title("PPSA10010", "folder", "relative/path", "/mnt/shadowmnt/z");
  snprintf(p, sizeof p, "%s/PPSA10011/.done", g_caches); put(p, "{\"kind\":\"folder\",\"sou");
  snprintf(p, sizeof p, "%s/PPSA10011/mount.lnk", g_app); put(p, "/mnt/shadowmnt/z");
  snprintf(p, sizeof p, "%s/not-a-title/.done", g_caches); put(p, "{\"kind\":\"folder\",\"source\":\"/mnt/krakenmount/q\"}");
  snprintf(p, sizeof p, "%s/not-a-title/mount.lnk", g_app); put(p, "/mnt/shadowmnt/q");

  CHECK(ps5tm_krsmp_release(g_caches, g_app, gone, "/usb0/", names, sizeof names) == 3);
  CHECK(!stamped("PPSA10001") && !stamped("PPSA10007") && !stamped("CUSA10009"));
  CHECK(strstr(names, "PPSA10001") && strstr(names, "PPSA10007") && strstr(names, "CUSA10009") && strlen(names) == 3 * 9 + 2 * 2);
  CHECK(stamped("PPSA10002"));
  CHECK(stamped("PPSA10003"));
  CHECK(stamped("PPSA10004"));
  CHECK(stamped("PPSA10005"));
  CHECK(stamped("CUSA10006"));
  CHECK(stamped("PPSA10008"));
  CHECK(stamped("PPSA10010"));
  CHECK(stamped("PPSA10011"));
  snprintf(p, sizeof p, "%s/not-a-title/.done", g_caches);
  CHECK(access(p, F_OK) == 0);
  CHECK(g_asked == 5);                                           /* only for ShadowMountPlus's tiles with a stamp of a folder, an image or a .pkg */
  /* the rest of the cache stays */
  snprintf(p, sizeof p, "%s/PPSA10001/.built", g_caches);
  CHECK(access(p, F_OK) == 0);

  /* a second look finds nothing more; once the drive is known to be gone its stamp goes too */
  CHECK(ps5tm_krsmp_release(g_caches, g_app, gone, "/usb0/", names, sizeof names) == 0 && names[0] == 0);
  CHECK(ps5tm_krsmp_release(g_caches, g_app, gone, NULL, names, sizeof names) == 1 && !strcmp(names, "PPSA10004"));

  /* a short list is cut at a whole title id; without one, and without the folder of the caches */
  title("PPSA20001", "folder", "/mnt/krakenmount/a", "/mnt/shadowmnt/a");
  title("PPSA20002", "folder", "/mnt/krakenmount/b", "/mnt/shadowmnt/b");
  char shortn[20];
  CHECK(ps5tm_krsmp_release(g_caches, g_app, gone, NULL, shortn, sizeof shortn) == 2 && strlen(shortn) == 9);
  title("PPSA20001", "folder", "/mnt/krakenmount/a", "/mnt/shadowmnt/a");
  CHECK(ps5tm_krsmp_release(g_caches, g_app, gone, NULL, NULL, 0) == 1);
  snprintf(p, sizeof p, "%s/none", g_root);
  CHECK(ps5tm_krsmp_release(p, g_app, gone, NULL, names, sizeof names) == 0 && names[0] == 0);

  /* the app's own tiles: their stamps always go, the rest of their caches stays; no other title is touched (19.12.2026) */
  title(PS5TM_TV_TITLE_ID, "folder", "/data/homebrew/FAKE86921", NULL);
  title(PS5TM_BROWSER_TITLE_ID, "folder", "/data/homebrew/FAKE86922", NULL);
  title("PPSA86922", "folder", "/data/homebrew/PPSA86922", NULL);
  title("FAKE86923", "folder", "/data/homebrew/FAKE86923", NULL);
  title("PPSA30001", "folder", "/data/homebrew/PPSA30001", NULL);
  CHECK(ps5tm_krsmp_own_tiles(g_caches, names, sizeof names) == 3);
  CHECK(!strcmp(names, "FAKE86921, FAKE86922, PPSA86922"));
  CHECK(!stamped(PS5TM_TV_TITLE_ID) && !stamped(PS5TM_BROWSER_TITLE_ID) && !stamped("PPSA86922"));
  CHECK(stamped("FAKE86923") && stamped("PPSA30001") && stamped("PPSA10002"));
  snprintf(p, sizeof p, "%s/%s/.built", g_caches, PS5TM_TV_TITLE_ID);
  CHECK(access(p, F_OK) == 0);
  for(const char *const *t = (const char *const[]){ PS5TM_TV_TITLE_ID, PS5TM_BROWSER_TITLE_ID, "PPSA86921", "PPSA86922", NULL }; *t; t++)
    CHECK(ps5tm_is_own_tile(*t));                                 /* the list in krakensmp.h is the one of titleid.h */
  CHECK(ps5tm_krsmp_own_tiles(g_caches, names, sizeof names) == 0 && names[0] == 0);
  title(PS5TM_TV_TITLE_ID, "folder", "/data/homebrew/FAKE86921", NULL);
  CHECK(ps5tm_krsmp_own_tiles(g_caches, NULL, 0) == 1);
  snprintf(p, sizeof p, "%s/none", g_root);
  CHECK(ps5tm_krsmp_own_tiles(p, names, sizeof names) == 0 && names[0] == 0);

  char cmd[400];
  snprintf(cmd, sizeof cmd, "rm -rf '%s'", g_root);
  if(system(cmd) != 0) printf("note: %s stays\n", g_root);
  printf("krakensmp: %d checks, %d failed\n", g_n, g_fail);
  return g_fail ? 1 : 0;
}
