/* Host test of src/sandboxrest.c. The mount lines are those of the console (Slim, FW 12.00, 17.12.2026): the rests as `mount` showed them, the running
 * title as ShadowMountPlus and Kraken Mount logged its mounts. */
#include "sandboxrest.h"
#include "ps5tm.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static int fails, checks;
#define CHECK(c) do { checks++; if(!(c)) { fails++; printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while(0)

static char done[4096];                    /* what was unmounted (U) and removed (R), in order */
static int  umount_errno, rmdir_errno;
static const char *rmdir_bad = "";
static const char *alive_id = "";
static int  alive_unknown, asked;
static int  logs;

void ps5tm_log(const char *level, const char *code, const char *fmt, ...) {
  (void)level; (void)code; (void)fmt;
  logs++;
}
int sr_test_alive(const char *id) { asked++; return alive_unknown ? -1 : !strcmp(id, alive_id); }
int sr_test_unmount(const char *p) {
  if(umount_errno) { errno = umount_errno; strcat(done, "x "); return -1; }
  strcat(done, "U"); strcat(done, p); strcat(done, " ");
  return 0;
}
int sr_test_rmdir(const char *p) {
  if(!strcmp(p, rmdir_bad)) { errno = rmdir_errno; return -1; }
  strcat(done, "R"); strcat(done, p); strcat(done, " ");
  return 0;
}
void ps5tm_sandboxrest_test_reset(void);

#define LIB "/system/common/lib"
#define REST(f, x) { LIB, "/mnt/sandbox/" f "/" x "/common/lib", "nullfs" }
static const ps5tm_sr_mount_t k_console = { LIB, "/mnt/sandbox/NPXS40087_000/fwiumRuDYu/common/lib", "nullfs" };

static void
fresh(void) {
  ps5tm_sandboxrest_test_reset();
  done[0] = 0; umount_errno = 0; rmdir_errno = 0; rmdir_bad = ""; alive_id = ""; alive_unknown = 0; asked = 0; logs = 0;
}

/* looks every two seconds from t0 to t1 */
static void
looks(const ps5tm_sr_mount_t *m, int n, unsigned t0, unsigned t1) {
  for(unsigned t = t0; t <= t1; t += 2000) ps5tm_sandboxrest_step(t, m, n);
}

int
main(void) {
  static const char gone1[] = "U/mnt/sandbox/PPSA01763_002/3IQpDtbo1x/common/lib R/mnt/sandbox/PPSA01763_002/3IQpDtbo1x/common/lib "
                              "R/mnt/sandbox/PPSA01763_002/3IQpDtbo1x/common R/mnt/sandbox/PPSA01763_002/3IQpDtbo1x R/mnt/sandbox/PPSA01763_002 ";
  /* the rest of a finished game goes, not before its time */
  { const ps5tm_sr_mount_t m[] = { k_console, REST("PPSA01763_002", "3IQpDtbo1x") };
    fresh(); looks(m, 2, 10000, 12000); CHECK(!done[0]);
    ps5tm_sandboxrest_step(14000, m, 2); CHECK(!strcmp(done, gone1)); CHECK(logs == 1);
    ps5tm_sandboxrest_step(16000, m, 1); CHECK(!strcmp(done, gone1)); }
  /* several rests: one per look, each once */
  { const ps5tm_sr_mount_t m[] = { REST("PPSA01763_000", "nA6LAiOlkb"), REST("FAKE86922_009", "barqxmvVcA"), REST("CUSA41353_000", "abc") };
    fresh(); looks(m, 3, 10000, 12000); CHECK(!done[0]);
    ps5tm_sandboxrest_step(14000, m, 3); CHECK(strstr(done, "PPSA01763_000") && !strstr(done, "FAKE86922"));
    done[0] = 0; ps5tm_sandboxrest_step(16000, m + 1, 2); CHECK(strstr(done, "FAKE86922_009") && !strstr(done, "CUSA41353") && !strstr(done, "PPSA"));
    done[0] = 0; ps5tm_sandboxrest_step(18000, m + 2, 1); CHECK(strstr(done, "CUSA41353_000")); }
  /* a title that starts, runs or is being ended has more in its folder: hands off, whatever the process list says */
  { const ps5tm_sr_mount_t m[] = { REST("PPSA01763_002", "x"), { "/system_ex/app/PPSA01763", "/mnt/sandbox/PPSA01763_002/app0", "nullfs" } };
    fresh(); looks(m, 2, 10000, 60000); CHECK(!done[0]); CHECK(asked == 0); }
  { const ps5tm_sr_mount_t m[] = { { "/mnt/usb1", "/mnt/sandbox/PPSA01763_002/mnt/usb1", "nullfs" }, REST("PPSA01763_002", "x") };
    fresh(); looks(m, 2, 10000, 60000); CHECK(!done[0]); }
  /* Kraken Mount's own layer still on it (its line names the same place), and a mount on the folder itself */
  { const ps5tm_sr_mount_t m[] = { REST("PPSA01763_002", "x"), { "<above>:/data/krakenmount/caches/PPSA01763/fakelib", "/mnt/sandbox/PPSA01763_002/x/common/lib", "unionfs" } };
    fresh(); looks(m, 2, 10000, 60000); CHECK(!done[0]); }
  { const ps5tm_sr_mount_t m[] = { { "tmpfs", "/mnt/sandbox/PPSA01763_002", "tmpfs" }, REST("PPSA01763_002", "x") };
    fresh(); looks(m, 2, 10000, 60000); CHECK(!done[0]); }
  /* the rest of an earlier start goes while nothing of that title lives; another folder of it does not count as "more in the folder" */
  { const ps5tm_sr_mount_t m[] = { REST("PPSA01763_000", "x"), { "/system_ex/app/PPSA01763", "/mnt/sandbox/PPSA01763_001/app0", "nullfs" }, REST("PPSA01763_001", "y") };
    fresh(); alive_id = "PPSA01763"; looks(m, 3, 10000, 60000); CHECK(!done[0]); CHECK(asked > 0);
    alive_id = ""; looks(m, 3, 62000, 64000); CHECK(!done[0]);                         /* the time starts with the end of the process */
    ps5tm_sandboxrest_step(66000, m, 3); CHECK(strstr(done, "PPSA01763_000") && !strstr(done, "PPSA01763_001")); }
  /* the kernel cannot be asked: nothing */
  { const ps5tm_sr_mount_t m[] = { REST("PPSA01763_002", "x") };
    fresh(); alive_unknown = 1; looks(m, 1, 10000, 60000); CHECK(!done[0]); }
  /* seen, gone, back: the time starts anew */
  { const ps5tm_sr_mount_t m[] = { REST("PPSA01763_002", "x") };
    fresh(); looks(m, 1, 10000, 12000); ps5tm_sandboxrest_step(13000, m, 0); looks(m, 1, 14000, 16000); CHECK(!done[0]);
    ps5tm_sandboxrest_step(18000, m, 1); CHECK(done[0]); }
  /* none of these is a rest */
  { const ps5tm_sr_mount_t m[] = {
      k_console, { "/system_ex/common_ex/lib", "/mnt/sandbox/PPSA01763_002/x/common/lib", "nullfs" }, { "/data/x", "/mnt/sandbox/PPSA01764_002/x/common/lib", "nullfs" },
      { LIB, "/mnt/sandbox/PPSA01765_002/x/y/common/lib", "nullfs" }, { LIB, "/mnt/sandbox/PPSA01766_002/common/lib", "nullfs" },
      { LIB, "/mnt/sandbox/PPSA01767_002/x/common/lib2", "nullfs" }, { LIB, "/mnt/sandbox/PPSA01768_002/x/common/lib", "unionfs" },
      { LIB, "/mnt/sandbox/PPSA01769/x/common/lib", "nullfs" }, { LIB, "/mnt/sandbox/PPSA01770_02/x/common/lib", "nullfs" },
      { LIB, "/mnt/sandbox/download/x/common/lib", "nullfs" }, { LIB, "/mnt/sandbox/", "nullfs" }, { LIB, "/mnt/sandbox/P", "nullfs" },
      { LIB, "/mnt/sandbox/PPSA01771_002", "nullfs" }, { LIB, "/mnt/sandbox/PPSA01772_002/", "nullfs" }, { LIB, "/mnt/other/PPSA01773_002/x/common/lib", "nullfs" },
      { LIB, "/mnt/sandbox/PPSA01774_002//common/lib", "nullfs" },
      { LIB, "/mnt/sandbox/PPSA01775_002/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/common/lib", "nullfs" } };
    fresh(); looks(m, (int)(sizeof(m) / sizeof(m[0])), 10000, 60000); CHECK(!done[0]); CHECK(asked == 0); }
  /* in use: five tries with growing pauses, then it stays; two lines in the log, no folder is touched */
  { const ps5tm_sr_mount_t m[] = { REST("PPSA01763_002", "x") };
    fresh(); umount_errno = EBUSY; looks(m, 1, 10000, 600000); CHECK(!strcmp(done, "x x x x x ")); CHECK(logs == 2);
    umount_errno = 0; looks(m, 1, 602000, 700000); CHECK(!strcmp(done, "x x x x x ")); }
  { const ps5tm_sr_mount_t m[] = { REST("PPSA01763_002", "x") };
    fresh(); umount_errno = EBUSY; looks(m, 1, 10000, 14000); umount_errno = 0; looks(m, 1, 16000, 22000); CHECK(!strcmp(done, "x "));
    looks(m, 1, 24000, 24000); CHECK(strstr(done, "R/mnt/sandbox/PPSA01763_002 ")); }
  /* a folder that is not empty stays, and those above it are not tried */
  { const ps5tm_sr_mount_t m[] = { REST("PPSA01763_002", "x") };
    fresh(); rmdir_bad = "/mnt/sandbox/PPSA01763_002/x"; rmdir_errno = ENOTEMPTY; looks(m, 1, 10000, 14000);
    CHECK(strstr(done, "R/mnt/sandbox/PPSA01763_002/x/common ") && !strstr(done, "R/mnt/sandbox/PPSA01763_002 ")); CHECK(logs == 1); }
  /* more rests than places: all go in the end */
  { static char on[100][64]; static ps5tm_sr_mount_t m[100];
    for(int i = 0; i < 100; i++) { snprintf(on[i], sizeof(on[i]), "/mnt/sandbox/PPSA01763_%03d/x/common/lib", i); m[i] = (ps5tm_sr_mount_t){ LIB, on[i], "nullfs" }; }
    fresh(); int left = 100; unsigned t = 10000;
    for(; left && t < 600000; t += 2000) { done[0] = 0; ps5tm_sandboxrest_step(t, m + 100 - left, left); if(done[0]) left--; }
    CHECK(left == 0); }

  printf("%d Prüfungen, %d Fehler\n", checks, fails);
  return fails != 0;
}
