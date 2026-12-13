/* PS5 Cooling & System Center - Pro: a USB drive ejected safely, through ShadowMountPlus (29.10.2026) or, when it does not run, by the app itself
 * (03.12.2026).
 *
 * ShadowMountPlus 1.7beta10 can eject a USB drive (POST /api/v1/storage/eject, capability storage_eject). It checks
 * its own mounts, images and the running game, but knows nothing of this app's jobs: an eject in the middle of a copy,
 * a conversion or a backup would cut it off. Here the app asks it only when none of its own jobs runs and no folder of
 * the drive is mounted elsewhere (a PS4Mount game that is played from the drive is asked of the module itself: its mounts only
 * link to the pkgs; cutting the drive off leaves the tile of a running game without its data). The eject from ShadowMountPlus's own
 * page cannot be held back: its checks
 * look only at its own registry (sm_api_service.c usb_eject_block_reason / check_usb_eject_mount).
 *
 * The user's rule (04.12.2026): a drive is ejected THROUGH ShadowMountPlus. Only when ShadowMountPlus does not run does the app eject, and then the way
 * ShadowMountPlus does, one to one.
 *
 * Without ShadowMountPlus (no process "shadowmountplus.elf") the app does what ShadowMountPlus 1.7beta12 does (handle_storage_eject and
 * run_usb_eject_job), step by step: the look at the live volume when the eject is asked for (statfs, its sm_usb_check_mount); its checks (the console is
 * not leaving for rest mode, a game that runs from the drive or is being started, the mount still the one that was looked at, no other partition of the
 * disk mounted, no image of the drive attached); the same checks a second time right before the request; the console's own eject over IPMI (usbipmi.c,
 * a port of its sm_usb.c); and its look every 100 ms (statfs again, at most 5 s) until the mount is gone. What cannot be the same: ShadowMountPlus asks
 * its own registry which title mounts and images are its own; when it is gone nobody knows, so every mount out of the drive and every image left below
 * /mnt/shadowmnt holds the eject back.
 * Everything the app does before (its jobs, the gate, PS4Mount, Kraken Mount, the drive temperature, sync, the marker) is the same on both ways.
 * A ShadowMountPlus that runs but is older than 1.7beta10, or does not answer, is not gone round: its scanner watches the drives, and only its own
 * eject closes those watchers first.
 *
 * One eject at a time; a thread follows the eject until the drive is gone or the eject failed. */
#include "ntfsvol.h"
#include "ps4m.h"
#include "ps5tm.h"
#include "titleid.h"
#include "third_party/cJSON.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <unistd.h>

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
  int      running;
  char     mount[16];
  char     source[96];          /* what the drive was mounted from when the eject began ("/dev/da1s1"), "" not known: for the search for NTFS disks (settle) */
  char     state[12];           /* "" never, running, done, failed */
  char     message[640];        /* the longest refusals (a program holding files, Kraken Mount's images) name a path: whole, or the translation finds no key */
  uint64_t at_ms;
} g_job;

/* 1 while a drive is being ejected, from the first claim to the end (audit 11.11.2026, F-06): the jobs of the app do not start in that
   window (they list this next to the other busy functions), as the eject does not start beside them. */
int
ps5tm_usbeject_busy(void) {
  pthread_mutex_lock(&g_lock);
  int b = g_job.running;
  pthread_mutex_unlock(&g_lock);
  return b;
}

/* 1 while a drive is being ejected and `path` is that drive or lies below it. The file manager asks it before it reads anything (a list, a view,
   a size, a download): ShadowMountPlus cuts the drive off while the eject runs, and a read still under way on it was the one gap between the button
   of the file manager and the one under System, which read nothing from the drive (21.11.2026). */
int
ps5tm_usbeject_covers(const char *path) {
  if(!path) return 0;
  pthread_mutex_lock(&g_lock);
  int hit = 0;
  if(g_job.running && g_job.mount[0]) {
    size_t ml = strlen(g_job.mount);
    hit = !strncmp(path, g_job.mount, ml) && (path[ml] == '/' || path[ml] == 0);
  }
  pthread_mutex_unlock(&g_lock);
  return hit;
}

/* A drive whose eject ShadowMountPlus took: for this long after it, the app's scanners keep away from it (see ps5tm.h). Kept per drive (usb0..usb7, ext0),
   so that the eject of a second drive does not end the quiet time of the first (F-356), and on the monotonic clock, which a change of the time of day does
   not move (F-357). */
#define SETTLE_MS 30000
#define SETTLE_SLOTS 9
static uint64_t g_settle_until[SETTLE_SLOTS];     /* 0: not settling; else ps5tm_mono_ms() until which it is */

/* usb0..usb7 -> 0..7, ext0 -> 8, the drive `path` lies on (or is); -1 for anything else. */
static int
slot_of(const char *path) {
  return ps5tm_drive_slot(path);                       /* drivegate.c: the one place that names the drives */
}

int
ps5tm_usbeject_settling(const char *path) {
  if(!path) return 0;
  pthread_mutex_lock(&g_lock);
  int hit = 0;
  if(g_job.running && g_job.mount[0]) {
    size_t ml = strlen(g_job.mount);
    hit = !strncmp(path, g_job.mount, ml) && (path[ml] == '/' || path[ml] == 0);
  }
  int s = slot_of(path);
  if(!hit && s >= 0 && g_settle_until[s] && ps5tm_mono_ms() < g_settle_until[s]) hit = 1;
  pthread_mutex_unlock(&g_lock);
  return hit;
}

/* Any drive: the PS4Mount worker puts off what it does on the drives (a restore, an update or add-on choice, adding a game again) while this is 1. */
int
ps5tm_usbeject_active(void) {
  pthread_mutex_lock(&g_lock);
  int a = g_job.running;
  uint64_t now = ps5tm_mono_ms();
  for(int i = 0; i < SETTLE_SLOTS && !a; i++) a = g_settle_until[i] && now < g_settle_until[i];
  pthread_mutex_unlock(&g_lock);
  return a;
}

int
ps5tm_usbeject_quiet(void) {
  pthread_mutex_lock(&g_lock);
  int q = g_job.running;
  uint64_t now = ps5tm_mono_ms();
  for(int i = 0; i < SETTLE_SLOTS && !q; i++) q = g_settle_until[i] && now < g_settle_until[i] + PS5TM_USBEJECT_QUIET_MS;
  pthread_mutex_unlock(&g_lock);
  return q;
}

/* f_mntfromname without the "<above>:" in front that a unionfs layer shows (ShadowMountPlus's and Kraken Mount's backport overlays): the folder it takes is
   the part after it, and that may be on the drive (03.12.2026; before, such a layer of the drive was not seen). */
static const char *
mnt_from(const char *from) {
  static const char above[] = "<above>:";
  return strncmp(from, above, sizeof(above) - 1) ? from : from + sizeof(above) - 1;
}

/* ShadowMountPlus took the eject of `mount` (or may have): the drive is left alone for SETTLE_MS. Not for a refusal that came before anything was cut off
   (a game runs from it, it is in use): there the drive never went away, and it would only vanish from the lists for nothing. */
static void
settle(const char *mount) {
  int s = slot_of(mount);
  if(s < 0) return;
  char source[96] = "";
  pthread_mutex_lock(&g_lock);
  g_settle_until[s] = ps5tm_mono_ms() + SETTLE_MS;
  if(!strcmp(g_job.mount, mount)) snprintf(source, sizeof(source), "%s", g_job.source);
  pthread_mutex_unlock(&g_lock);
  /* The disk has no mount any more, and the search for NTFS drives opens every whole disk the console has not mounted (ntfsvol.c): an ejected disk that is
     still plugged in is left alone until it is pulled or announces itself anew (04.12.2026). */
  if(source[0]) ps5tm_ntfs_console_ejected(source);
}

/* The marker of an eject that did not come back (ejectmark.c, 21.11.2026): the eject stays off after a crash until the person allows it again. */
void
ps5tm_usbeject_init(void) { ps5tm_ejectmark_init(); }

int
ps5tm_usbeject_blocked(void) { return ps5tm_ejectmark_blocked(); }

int
ps5tm_usbeject_rearm(void) { return ps5tm_ejectmark_rearm(); }

void
ps5tm_usbeject_shutdown(void) { ps5tm_ejectmark_shutdown(); }

/* /mnt/usb0../mnt/usb7 and /mnt/ext0: what ShadowMountPlus calls ejectable (the M.2 drive /mnt/ext1 is not). Nothing is offered while the eject is blocked. */
int
ps5tm_usbeject_path_ok(const char *mount) {
  if(!mount) return 0;
  if(ps5tm_usbeject_blocked()) return 0;
  if(!strcmp(mount, "/mnt/ext0")) return 1;
  return !strncmp(mount, "/mnt/usb", 8) && mount[8] >= '0' && mount[8] <= '7' && !mount[9];
}

/* The app's own jobs, any of them: most read or write USB drives, and which drive a job uses is not always known
   beforehand (a copy from the SSD to usb1, a backup, the file manager). 1 with what runs. Also asked before a game is
   mounted or unmounted (smpremount.c). */
int
ps5tm_app_job_running(char *why, size_t n) {
  return ps5tm_jobs_busy_except(PS5TM_JOB_USBEJECT, PS5TM_JOBS_READERS, why, n);
}

/* The same, with an eject that runs counted too: for the questions asked from outside the eject (/api/v1/jobs/active - the tile replaces the app only when
   it says no -, mounting over ShadowMountPlus, the hold guard). ps5tm_app_job_running leaves the eject out because the eject asks it itself (review of
   21.11.2026, F3). */
int
ps5tm_any_job_running(char *why, size_t n) {
  return ps5tm_jobs_busy_except(-1, PS5TM_JOBS_READERS, why, n);
}

/* The title a mount point belongs to when it lies in a title's sandbox ("/mnt/sandbox/PPSA38500_000/mnt/usb1" -> "PPSA38500"): 1 and the id in tid, 0 for
   any other place. The console names a sandbox <title id>_<three digits>; its other folders there (download, pfsmnt) have no such name. */
static int
sandbox_title(const char *on, char *tid, size_t n) {
  static const char root[] = "/mnt/sandbox/";
  if(strncmp(on, root, sizeof(root) - 1)) return 0;
  const char *id = on + sizeof(root) - 1;
  for(int i = 0; i < 9; i++)
    if(!isupper((unsigned char)id[i]) && !isdigit((unsigned char)id[i])) return 0;
  if(id[9] != '_') return 0;
  snprintf(tid, n, "%.9s", id);
  return 1;
}

/* A folder of the drive mounted somewhere else (PS4Mount's games, a ShadowMountPlus title), or the whole drive in the sandbox of a running game or
   program: 1 with the reason.

   The second (04.12.2026): the console itself mounts every USB drive whole into the sandboxes of its own programs (NPXS40087, NPXS40091: every eject shows
   them, and they come to no harm), which is why a mount of the whole drive was passed over here, and why ShadowMountPlus passes it over too
   (usb_shadowmount_title_mount: "their USB mappings must reach the native eject request without guessing ownership"). The one eject in a tester's log
   that the console did not survive (firmware 4.03, 03.12.2026 15:45, through ShadowMountPlus 1.7beta12) was the one where a game ran and had the drive
   in its sandbox as well: "/mnt/usb1 auf /mnt/sandbox/PPSA38500_000/mnt/usb1 (nullfs)", two payloads had been sent into the game a minute after its start.
   The same drive went out without harm three and a half hours later, with no game running. That mount is ShadowMountPlus's own: for a game it gives
   a fakelib or backport session it mounts /data, the fonts and every storage root (/mnt/usb0-7, /mnt/ext*, /mnt/disc) into the game's sandbox as
   nullfs "aliases" (1.7beta12 sm_fakelib.c, mount_sandbox_storage_roots). It takes an alias away only after its scanner has seen the drive go
   (sm_fakelib_game_on_usb_mount_change), and its eject pauses that scanner and counts no alias as a blocker (sm_fakelib_source_is_in_use looks at the
   fakelib source alone): the console cuts the drive off underneath a nullfs mount a running game still has. A Slim with firmware 12.00 showed the same
   aliases for a running game (CUSA41353, 04.12.2026); they were gone again eight minutes later, and the eject made then went through, so that test
   did not meet this state. One case proves no cause; but a drive that a running title has in its own file tree is in use by every measure this
   function has: for the console's own programs (NPXS) and the app's own tiles never, for any other title always. */
static int
drive_in_use(const char *mount, char *why, size_t n) {
  int count = getfsstat(NULL, 0, MNT_NOWAIT);
  if(count <= 0) return 0;
  struct statfs *list = malloc(sizeof(*list) * (size_t)(count + 16));
  if(!list) return 0;
  count = getfsstat(list, (long)(sizeof(*list) * (size_t)(count + 16)), MNT_NOWAIT);
  size_t ml = strlen(mount);
  int ps4 = 0, other = 0, boxed = 0;
  char box_tid[16] = "", box_on[96] = "";
  int unknown = 0;       /* per call: it was a thread-local whose reset never ran, so one refused lock held every later question of the same thread back (core audit 01.12.2026) */
  char first[64] = "";
  for(int i = 0; i < count; i++) {
    const char *from = mnt_from(list[i].f_mntfromname), *on = list[i].f_mntonname;
    /* The built-in PS4Mount: a game is a nullfs mount of its own hold folder in the system data, which only links to the pkgs, so the
       mount table never names the drive. The module knows which drive a game's pkgs are on, and whether it is played (ps4m_core.c). */
    if(!strncmp(on, "/user/app/CUSA", 14) && strlen(on) == 19 && !strncmp(from, "/system_data/ps4mount/", 22)) {
      /* -1, not to be known: held back. Once the module's lock was not to be had, the others are not asked again (1.5 s each). */
      int r = unknown ? -1 : ps4m_game_running_from(on + 10, mount);
      if(r < 0) unknown = 1;
      if(r != 0 && !ps4++) snprintf(first, sizeof(first), "%s", on + 10);
      continue;
    }
    if(!strcmp(from, mount) && strcmp(on, mount)) {
      /* the whole drive, somewhere else: in the sandbox of a title that is neither the console's own nor a tile of the app */
      char tid[16];
      if(sandbox_title(on, tid, sizeof(tid)) && strncmp(tid, "NPXS", 4) && !ps5tm_is_own_tile(tid) && !boxed++) {
        snprintf(box_tid, sizeof(box_tid), "%s", tid);
        snprintf(box_on, sizeof(box_on), "%s", on);
      }
      continue;
    }
    if(strncmp(from, mount, ml) || from[ml] != '/' || !strcmp(on, mount)) continue;
    if(!strncmp(on, "/user/app/CUSA", 14) && strstr(from, "/ps4/")) {
      if(!ps4++) snprintf(first, sizeof(first), "%s", on + 10);
    } else if(!other++ && !first[0]) {
      snprintf(first, sizeof(first), "%s", on);
    }
  }
  free(list);
  if(ps4) {
    snprintf(why, n, "Alte PS4Mount-Spiele sind noch von diesem Laufwerk eingehängt (%d, zum Beispiel %s). Auswerfen würde ihnen "
             "die Daten nehmen; erst im Reiter KrakenMount an Kraken Mount übergeben oder die Konsole neu starten.", ps4, first);
    return 1;
  }
  if(other) {
    snprintf(why, n, "Ein Ordner dieses Laufwerks ist an anderer Stelle eingehängt (%s). Erst das Spiel oder Programm "
             "dahinter beenden.", first);
    return 1;
  }
  if(boxed) {
    snprintf(why, n, "Das laufende Spiel oder Programm %s hat dieses Laufwerk eingehängt (%s). Erst beenden, dann auswerfen.", box_tid, box_on);
    return 1;
  }
  return 0;
}

/* A game of Kraken Mount (KrakenMount) that runs, also paused, from this drive (audit F-254). drive_in_use sees the nullfs of the .pkg's folder in the game's
   sandbox, but not a .pkg that lies in the drive's root (that mount names the drive itself, as the nullfs of the whole drive does in every sandbox). Asked of
   the kernel (the eboot.bin of that title), not of the game state; -1, not to be known: held back, as with PS4Mount. */
static int
kraken_game_on(const char *mount) {
  ps5tm_kraken_game_t *kg = calloc(PS5TM_KRAKEN_MAX, sizeof(*kg));     /* ~80 KB: not on the stack */
  if(!kg) return 0;
  int k = ps5tm_kraken_games(kg, PS5TM_KRAKEN_MAX), hit = 0;
  size_t ml = strlen(mount);
  for(int i = 0; i < k && !hit; i++) {
    /* a duplicate is the copy Kraken Mount does not play (and since 0.4.3 does not even attach): the title running from elsewhere does not hold
       this drive (audit 30.11.2026) */
    if(kg[i].duplicate) continue;
    const char *src = kg[i].image[0] ? kg[i].image : kg[i].path;      /* an image game (0.4.2): its image file is on the drive, its path in Kraken Mount's mount */
    if(strncmp(src, mount, ml) || src[ml] != '/') continue;
    /* an id that the kernel way never judges (not PPSA/CUSA, not the app's tile) would count as "not to be known" for ever: skipped (review 18.11.) */
    if(!ps5tm_is_game_title_id(kg[i].title_id) && !ps5tm_is_own_tile(kg[i].title_id)) continue;
    hit = ps5tm_procmgr_title_running(kg[i].title_id) != 0;
  }
  free(kg);
  return hit;
}

/* Kraken Mount 0.4.2 mounts game images (.exfat, .ffpkg, .ffpfs, .ffpfsc) itself: attached to /dev/lvdN and mounted read-only on /mnt/krakenmount/<name>,
   with /data/krakenmount/images/<name> = "<unit>\n<image path>" (its src/image.rs). Such a mount names no path of the drive (drive_in_use does not
   see it), it outlives a stop of Kraken Mount (a later copy takes it over), and ShadowMountPlus's eject releases only its own images: the console would cut the
   drive off under it. Kraken Mount's own unmount of the drive releases them first. How many of its image mounts are of an image on this drive, the first
   one in `first`. A mount without a readable record is not counted: which drive it is on is not to be known (27.11.2026). */
#define KR_IMAGE_BASE  "/mnt/krakenmount/"
#ifndef KR_IMAGE_STATE                            /* the host test (test/usbeject) points it at a folder of its own */
#define KR_IMAGE_STATE "/data/krakenmount/images/"
#endif
static int
kraken_images_on(const char *mount, char *first, size_t n) {
  int count = getfsstat(NULL, 0, MNT_NOWAIT);
  if(count <= 0) return 0;
  struct statfs *list = malloc(sizeof(*list) * (size_t)(count + 16));
  if(!list) return 0;
  count = getfsstat(list, (long)(sizeof(*list) * (size_t)(count + 16)), MNT_NOWAIT);
  const size_t ml = strlen(mount), bl = strlen(KR_IMAGE_BASE);
  int hits = 0;
  for(int i = 0; i < count; i++) {
    const char *on = list[i].f_mntonname, *name = on + bl;
    if(strncmp(on, KR_IMAGE_BASE, bl) || !name[0] || strchr(name, '/') || !strcmp(name, ".") || !strcmp(name, "..")) continue;
    char rec[sizeof(KR_IMAGE_STATE) + sizeof(list[0].f_mntonname)];
    if(snprintf(rec, sizeof(rec), KR_IMAGE_STATE "%s", name) >= (int)sizeof(rec)) continue;
    int fd = open(rec, O_RDONLY | O_NONBLOCK);
    if(fd < 0) continue;
    char buf[1100];
    ssize_t got = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if(got <= 0) continue;
    buf[got] = 0;
    char *img = strchr(buf, '\n');                   /* line 1: the unit; line 2: the image file */
    if(!img) continue;
    img++;
    img[strcspn(img, "\r\n")] = 0;
    if(strncmp(img, mount, ml) || img[ml] != '/') continue;
    if(!hits++) snprintf(first, n, "%s", img);
  }
  free(list);
  return hits;
}

/* ShadowMountPlus's refusal codes (docs/api.md of 1.7beta10) in words. */
static const char *
reason_text(const char *r) {
  static const struct { const char *code, *text; } k[] = {
    { "rest_mode",             "Die Konsole geht gerade in den Ruhemodus oder schaltet ab." },
    { "game_active",           "Ein laufendes Spiel nutzt dieses Laufwerk." },
    { "runtime_prepared",      "Ein Spiel wird gerade gestartet oder beendet." },
    { "runtime_busy",          "Ein Spiel wird gerade gestartet oder beendet." },
    { "scanner_busy",          "ShadowMountPlus sucht gerade nach Spielen; gleich noch einmal versuchen." },
    { "usb_mount_busy",        "Ein Spiel oder Programm nutzt einen Ordner dieses Laufwerks." },
    { "usb_partition_busy",    "Eine andere Partition dieses Laufwerks ist noch eingehängt." },
    { "usb_image_busy",        "Ein Abbild auf diesem Laufwerk ist eingehängt." },
    { "usb_disk_busy",         "Das Laufwerk wird noch benutzt." },
    { "usb_mount_changed",     "Das Laufwerk hat sich geändert oder wurde abgezogen." },
    { "usb_eject_unconfirmed", "Die Konsole hat das Auswerfen angenommen, das Laufwerk ist aber noch da. Angeschlossen lassen und später nachsehen." },
    { "usb_eject_failed",      "Die Konsole hat das Auswerfen abgelehnt." },
  };
  for(size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++)
    if(r && !strcmp(r, k[i].code)) return k[i].text;
  return NULL;
}

/* The refusal codes of ShadowMountPlus that come from its checks before it touches the drive: nothing was cut off then. The two others
   (usb_eject_failed, usb_eject_unconfirmed) are after the detach was tried, the drive may be gone or half gone. */
static int
refused_before_detach(const char *r) {
  static const char *const k[] = { "rest_mode", "game_active", "runtime_prepared", "runtime_busy", "scanner_busy", "usb_mount_busy", "usb_partition_busy",
                                   "usb_image_busy", "usb_disk_busy", "usb_mount_changed" };
  for(size_t i = 0; r && i < sizeof(k) / sizeof(k[0]); i++)
    if(!strcmp(r, k[i])) return 1;
  return 0;
}

static void
finish(const char *state, const char *msg) {
  pthread_mutex_lock(&g_lock);
  g_job.running = 0;
  snprintf(g_job.state, sizeof(g_job.state), "%s", state);
  snprintf(g_job.message, sizeof(g_job.message), "%s", msg);
  g_job.at_ms = ps5tm_now_ms();
  pthread_mutex_unlock(&g_lock);
}

/* The message of an eject that went through, the same for both ways. Ejecting only detaches the drive by software: left plugged in, some drives announce
   themselves again after a few seconds and the console mounts them anew (kernel log of the Pro, 21.11.2026: da1 detached, attached, mounted at /mnt/usb0),
   others only after they are plugged in again (the Pro's usb1, the same day). */
static void
ejected_text(char *msg, size_t n, const char *label) {
  snprintf(msg, n, "%s ist ausgeworfen und kann abgezogen werden. Manche Laufwerke meldet die Konsole nach einigen Sekunden von selbst wieder an, andere erst nach erneutem Einstecken.", label);
}

/* The end of an eject, the same for both ways: `before` = refused before anything was cut off (the drive never went away). */
static void
conclude(const char *mount, int ok, int before, const char *msg) {
  ps5tm_kraken_scan_release_after(before ? 0 : SETTLE_MS + PS5TM_USBEJECT_QUIET_MS);   /* Kraken Mount looks at the drives again after the quiet time */
  if(!before) settle(mount);
  if(before) ps5tm_ejectmark_clear_now();                      /* nothing was cut off: no crash can be blamed on this one */
  else ps5tm_ejectmark_clear_later();                          /* cut off (or may be): the marker stays through the re-announce window of the drive */
  finish(ok ? "done" : "failed", msg);                      /* first: a notification that hangs must not keep the eject claimed (F11) */
  PS5TM_INFO(ok ? "usb_ejected" : "usb_eject_refused", "%s", msg);
  ps5tm_notify_plain("%s", msg);
}

typedef struct { double job_id; char mount[16], label[24]; } follow_t;

static void *
follow(void *arg) {
  follow_t *f = arg;
  char msg[240];
  for(int misses = 0, rounds = 0; misses < 20 && rounds < 120; rounds++) {
    usleep(1000 * 1000);
    char err[160];
    cJSON *s = ps5tm_smp_call("/games/storage/status", NULL, 4000, err, sizeof(err));
    if(!s) { misses++; continue; }
    misses = 0;
    const cJSON *id = cJSON_GetObjectItem(s, "job_id");
    if(f->job_id > 0 && cJSON_IsNumber(id) && id->valuedouble != f->job_id) {
      cJSON_Delete(s);
      break;
    }
    if(cJSON_IsTrue(cJSON_GetObjectItem(s, "active"))) { cJSON_Delete(s); continue; }
    const cJSON *rs = cJSON_GetObjectItem(s, "result_status");
    const cJSON *rr = cJSON_GetObjectItem(s, "result_error_reason");
    const cJSON *re = cJSON_GetObjectItem(s, "result_error");
    int ok = !cJSON_IsNumber(rs) || rs->valuedouble == 0;
    const char *why = cJSON_IsString(rr) ? reason_text(rr->valuestring) : NULL;
    if(ok) ejected_text(msg, sizeof(msg), f->label);
    else snprintf(msg, sizeof(msg), "%s wurde nicht ausgeworfen: %s", f->label,
                  why ? why : cJSON_IsString(re) && re->valuestring[0] ? re->valuestring : "ShadowMountPlus lehnte ab.");
    const int before = !ok && cJSON_IsString(rr) && refused_before_detach(rr->valuestring);
    cJSON_Delete(s);
    conclude(f->mount, ok, before, msg);
    free(f);
    return NULL;
  }
  snprintf(msg, sizeof(msg), "Vom Auswerfen von %s kam keine Rückmeldung. Unter System nachsehen, ob es noch da ist.", f->label);
  PS5TM_WARN("usb_eject_lost", "%s", msg);
  ps5tm_kraken_scan_release_after(SETTLE_MS + PS5TM_USBEJECT_QUIET_MS);
  settle(f->mount);
  ps5tm_ejectmark_clear_later();
  finish("failed", msg);
  free(f);
  return NULL;
}

/* Does this process, which has a file open on the drive, stop an eject? The console cuts the drive off with a forced unmount and asks nobody (drivegate.c), so
   a process that does not know about it loses what it has open, and whatever that costs the kernel it costs on this console. Not counted: ShadowMountPlus
   (it closes its own watchers right before, sm_scanner_suspend_usb_for_eject), the console's own services (Sce*, NPXS*, mini-syscore: the console's eject takes
   care of them itself), kstuff and the payload loader (kstuff keeps a watcher on /mnt/usbN for good, on every console that runs the fan control).
   Counted: this app itself (a handler or a job that did not close something) and every other payload, FTP server, file manager or tool.
   (Written without having seen the list of a console: GET /api/v1/storage/holders shows it, and which of the names blocks is easily changed here.) */
static int
holder_blocks(const ps5tm_holder_t *h, int *self) {
  *self = h->pid == (int)getpid();
  if(*self) return 1;
  static const char *const ok[] = { "shadowmount", "kstuff", "elfldr", "Sce", "SCE", "NPXS", "mini-syscore", "SceShell", "ps5-payload", "ps5tm", "ps5cc" };
  for(size_t i = 0; i < sizeof(ok) / sizeof(ok[0]); i++)
    if(!strncasecmp(h->name, ok[i], strlen(ok[i]))) return 0;
  return 1;
}

/* One line (and a few more) in the log, written to the file at once: what the state of the app and of the mount table was when the drive was cut off.
   After a crash this is what is left (the app log is on the internal storage and is fsync'ed here). */
static void
snapshot(const char *mount, int nholders, const ps5tm_holder_t *h) {
  int per[9], any = 0;
  ps5tm_drive_counts(per, &any);
  int slot = ps5tm_drive_slot(mount);
  char line[400];
  int o = snprintf(line, sizeof(line), "Vor dem Auswerfen von %s: Leser im Tor %d (alle Laufwerke %d); Dateimanager liest %d; Auftrag der App %d; Prozesse mit offenen Dateien: ",
                   mount, slot >= 0 ? per[slot] : 0, any, ps5tm_filemgr_reading(), ps5tm_app_job_running(NULL, 0));
  if(nholders < 0) o += snprintf(line + o, sizeof(line) - (size_t)o, "nicht ermittelbar");
  else if(nholders == 0) o += snprintf(line + o, sizeof(line) - (size_t)o, "keine");
  for(int i = 0; i < nholders && o < (int)sizeof(line) - 80; i++)
    o += snprintf(line + o, sizeof(line) - (size_t)o, "%s%s(%d)x%d", i ? ", " : "", h[i].name, h[i].pid, h[i].count);
  PS5TM_INFO("usb_eject_state", "%s", line);
  {
    unsigned reads = 0;
    int ago = -1;
    ps5tm_drivetemp_stats(&reads, &ago);
    PS5TM_INFO("usb_eject_state", "Vor dem Auswerfen von %s: Temperaturabfragen an USB-Laufwerke seit dem Start der App: %u, die letzte vor %d s (-1: keine).", mount, reads, ago);
  }
  int count = getfsstat(NULL, 0, MNT_NOWAIT);
  if(count > 0) {
    struct statfs *list = malloc(sizeof(*list) * (size_t)(count + 16));
    if(list) {
      count = getfsstat(list, (long)(sizeof(*list) * (size_t)(count + 16)), MNT_NOWAIT);
      size_t ml = strlen(mount);
      int shown = 0;
      for(int i = 0; i < count && shown < 8; i++) {
        const char *from = mnt_from(list[i].f_mntfromname), *on = list[i].f_mntonname;
        if(strncmp(on, mount, ml) && strncmp(from, mount, ml) && strncmp(from, "/dev/da", 7)) continue;
        PS5TM_INFO("usb_eject_state", "Einhängung: %s auf %s (%s)", list[i].f_mntfromname, on, list[i].f_fstypename);
        shown++;
      }
      free(list);
    }
  }
  ps5tm_log_file_flush();                           /* to the file now: the console may be gone a moment later */
}

/* ------------------------------------------------------------------ without ShadowMountPlus (03.12.2026)
   ShadowMountPlus 1.7beta12's run_usb_eject_job (sm_api_service.c) done by the app: the checks it makes before and after it pauses its scanner, the eject
   over IPMI (usbipmi.c, its sm_usb.c) and the wait until the mount is gone. What ShadowMountPlus checks in its own registry (its title mounts, its image
   cache) is looked up in the mount table here, as nobody else knows it when it is gone. */
#ifndef USBEJECT_FS_ROOT                          /* the host test (test/usbeject) looks for a game's folders in a folder of its own */
#define USBEJECT_FS_ROOT ""
#endif
#define SMP_PROCESS    "shadowmountplus.elf"
#define SMP_IMAGE_BASE "/mnt/shadowmnt/"          /* where ShadowMountPlus mounts its images (its sm_paths.h IMAGE_MOUNT_BASE) */

/* Who ejects: 1 ShadowMountPlus (1.7beta10 and later, it answers), 0 the app itself (no ShadowMountPlus runs), -1 neither (msg says why). The process
   table first: what is known of a ShadowMountPlus that has ended since (stopped under Payloads, crashed) still says it can eject, and the eject would go
   to a port nobody answers on (Slim, 03.12.2026: stopped 10 s before, refused with "ShadowMountPlus antwortet nicht"). Then ShadowMountPlus is asked
   from what is known first: a fresh ask is a stat() of every game's source (21.11.2026). One that runs but cannot eject, or does not answer, is not gone
   round: its scanner watches the drives, and only its own eject closes those watchers before the drive is cut off. */
static int
eject_way(char *msg, size_t n) {
  const int pid = ps5tm_procmgr_pid_by_name(SMP_PROCESS);
  if(pid == -1) {
    ps5tm_smp_forget();                              /* none runs: what was known of one is old */
    return 0;
  }
  if(ps5tm_smp_can_cached("storage_eject") || ps5tm_smp_can("storage_eject")) return 1;
  if(pid < 0) {
    snprintf(msg, n, "Ob ShadowMountPlus läuft, ließ sich nicht feststellen. Gleich noch einmal versuchen.");
    return -1;
  }
  ps5tm_smp_forget();                                /* it runs: perhaps it was started a moment ago, after the last ask */
  if(ps5tm_smp_can("storage_eject")) return 1;
  if(ps5tm_smp_available(NULL, 0))
    snprintf(msg, n, "Diese Fassung von ShadowMountPlus kann keine Laufwerke auswerfen (erst ab 1.7beta10). ShadowMountPlus aktualisieren oder beenden: "
             "Ohne ShadowMountPlus wirft die App das Laufwerk selbst aus.");
  else snprintf(msg, n, "ShadowMountPlus läuft, antwortet aber nicht. Gleich noch einmal versuchen.");
  return -1;
}

/* The mount on `mount` in the mount table, without asking the drive (MNT_NOWAIT; the topmost one, as statfs would see it): 0 with its source, file system
   id and type; ENOENT when nothing is mounted there; EIO when the table could not be read. */
static int
mount_entry(const char *mount, char *source, size_t sn, uint64_t *fsid, char *fstype, size_t fn) {
  int count = getfsstat(NULL, 0, MNT_NOWAIT);
  if(count < 0) return EIO;
  if(count == 0) return ENOENT;
  struct statfs *list = malloc(sizeof(*list) * (size_t)(count + 16));
  if(!list) return EIO;
  count = getfsstat(list, (long)(sizeof(*list) * (size_t)(count + 16)), MNT_NOWAIT);
  int rc = count < 0 ? EIO : ENOENT;
  for(int i = 0; i < count; i++) {
    if(strcmp(list[i].f_mntonname, mount)) continue;
    snprintf(source, sn, "%s", list[i].f_mntfromname);
    snprintf(fstype, fn, "%s", list[i].f_fstypename);
    *fsid = ps5tm_usb_filesystem_id(&list[i]);
    rc = 0;
  }
  free(list);
  return rc;
}

/* "/dev/da0p1" -> 8 ("/dev/da0"): the length of the disk a partition is on (ShadowMountPlus's usb_disk_source_length); 0 for anything that is no USB disk. */
static size_t
disk_len(const char *source) {
  if(strncmp(source, "/dev/da", 7) || !isdigit((unsigned char)source[7])) return 0;
  size_t size = 8;
  while(isdigit((unsigned char)source[size])) ++size;
  return source[size] == '\0' || source[size] == 'p' || source[size] == 's' ? size : 0;
}

/* ShadowMountPlus's check_usb_eject_mount with its dependencies: the mount is still the one that was looked at, and no other partition of the same disk is
   mounted (its title mounts of the drive are drive_in_use's "mounted elsewhere" here). And its image cache: a ShadowMountPlus that is gone may have left
   images mounted below /mnt/shadowmnt, and which file they are of is not to be known - they hold every eject back. 0 free; else the reason in why. */
static int
own_mount_check(const char *mount, const char *source, uint64_t fsid, char *why, size_t n) {
  int count = getfsstat(NULL, 0, MNT_NOWAIT);
  struct statfs *list = count > 0 ? malloc(sizeof(*list) * (size_t)(count + 16)) : NULL;
  if(list) count = getfsstat(list, (long)(sizeof(*list) * (size_t)(count + 16)), MNT_NOWAIT);
  if(!list || count <= 0) {
    free(list);
    snprintf(why, n, "%s", reason_text("usb_mount_changed"));
    return EIO;
  }
  int status = ENOENT;
  for(int i = 0; i < count; i++) {
    if(strcmp(list[i].f_mntonname, mount)) continue;
    status = !strcmp(list[i].f_mntfromname, source) && strcmp(list[i].f_fstypename, "nullfs") && ps5tm_usb_filesystem_id(&list[i]) == fsid ? 0 : ESTALE;
  }
  if(status) snprintf(why, n, "%s", reason_text("usb_mount_changed"));
  const size_t dl = disk_len(source), il = strlen(SMP_IMAGE_BASE);
  for(int i = 0; i < count && !status; i++) {
    const char *from = list[i].f_mntfromname, *on = list[i].f_mntonname;
    if(!strcmp(on, mount)) continue;
    if(dl && disk_len(from) == dl && !strncmp(from, source, dl)) {
      status = EBUSY;
      snprintf(why, n, "%s", reason_text("usb_partition_busy"));
      PS5TM_INFO("usb_eject_blocker", "%s: %s ist auf %s eingehängt.", mount, from, on);
    } else if(!strncmp(on, SMP_IMAGE_BASE, il)) {
      status = EBUSY;
      snprintf(why, n, "Unter /mnt/shadowmnt ist noch ein Abbild eingehängt (%s), ShadowMountPlus läuft aber nicht. Ob es auf diesem Laufwerk liegt, lässt "
               "sich nicht feststellen: ShadowMountPlus wieder starten und dort auswerfen, oder die Konsole neu starten.", on);
    }
  }
  free(list);
  return status;
}

/* ShadowMountPlus's usb_eject_block_reason without ShadowMountPlus: a game that runs (in focus or in the background) and is installed on the drive (its app,
   patch or add-ons below user/ or ps5/user/ of the drive). 1 such a game (its id in tid), 0 none, -1 not to be known (that holds it back, as there). */
static int
game_on_drive(const char *mount, char *tid, size_t n) {
  char ids[8][16];
  const int k = ps5tm_procmgr_games_running(ids, 8);
  if(k < 0) return -1;
  static const char *const trees[] = { "user/app", "ps5/user/app", "user/patch", "ps5/user/patch", "user/addcont", "ps5/user/addcont" };
  for(int g = 0; g < k; g++) {
    for(size_t i = 0; i < sizeof(trees) / sizeof(trees[0]); i++) {
      char p[512];
      const int len = snprintf(p, sizeof(p), "%s%s/%s/%s", USBEJECT_FS_ROOT, mount, trees[i], ids[g]);
      struct stat st;
      if(len < 0 || (size_t)len >= sizeof(p) || stat(p, &st) == 0 || (errno != ENOENT && errno != ENOTDIR)) {
        snprintf(tid, n, "%s", ids[g]);
        return 1;
      }
    }
  }
  return 0;
}

/* ShadowMountPlus's checks of run_usb_eject_job, in its order: the console is not leaving (runtime_mutation_block_reason: rest_mode), no game is being
   started or closed, no running game is on the drive (usb_eject_block_reason), the mount is the one that was looked at and nothing else of the disk is
   mounted, no image is left (check_usb_eject_mount with its dependencies, the image cache). NULL free, else the reason in words. ShadowMountPlus runs
   them twice, before it pauses its scanner and right before the request; so does the app (own_start, own_eject). */
static const char *
own_checks(const char *mount, const char *source, uint64_t fsid, char *why, size_t n) {
  char tid[16] = "";
  const int leaving = ps5tm_usb_console_leaving();
  if(leaving > 0) return reason_text("rest_mode");
  if(leaving < 0) PS5TM_INFO("usb_eject_state_unknown", "%s: Ob die Konsole gerade in den Ruhemodus geht, ließ sich nicht feststellen; es wird trotzdem ausgeworfen.", mount);
  if(ps5tm_game_switching() || ps5tm_procmgr_closing()) return reason_text("runtime_busy");
  const int g = game_on_drive(mount, tid, sizeof(tid));
  if(g > 0) {
    PS5TM_INFO("usb_eject_game", "%s: Das Spiel %s ist auf diesem Laufwerk installiert und läuft.", mount, tid);
    return reason_text("game_active");
  }
  if(g < 0) return "Ob ein laufendes Spiel dieses Laufwerk nutzt, ließ sich nicht feststellen. Gleich noch einmal versuchen.";
  if(own_mount_check(mount, source, fsid, why, n)) return why;
  return NULL;
}

typedef struct { char mount[16], label[24], source[96]; uint64_t fsid; } own_t;

/* The rest of ShadowMountPlus's run_usb_eject_job: its checks once more ("after the watcher handshake, before resolving a live device ID"), the console's
   own eject, then its look every 100 ms (at most 5 s) until the mount is gone, with its own check of the live volume (sm_usb_check_mount, a statfs of the
   mount point): a request the console took may queue work of its own, and "ejected" is said only once the drive is really unmounted. */
static void *
own_eject(void *arg) {
  own_t *o = arg;
  char msg[480], held_why[400] = "";
  int32_t native = 0;
  int asked = 0;
  const char *held = own_checks(o->mount, o->source, o->fsid, held_why, sizeof(held_why));
  if(held) {
    snprintf(msg, sizeof(msg), "%s wurde nicht ausgeworfen: %s", o->label, held);
    PS5TM_INFO("usb_eject_held", "%s", msg);
    conclude(o->mount, 0, 1, msg);                        /* nothing was asked of the console: nothing was cut off */
    free(o);
    return NULL;
  }
  int st = ps5tm_usb_ipmi_eject(o->mount, o->source, o->fsid, &native, &asked);
  const char *why = !st ? NULL : st == ESTALE || st == ENOENT ? "usb_mount_changed" : "usb_eject_failed";
  for(unsigned i = 0; !st && i < 50; ++i) {
    const int mounted = ps5tm_usb_check_mount(o->mount, o->source, o->fsid);
    if(mounted == ENOENT) break;
    if(mounted || i == 49) {
      st = mounted ? mounted : ETIMEDOUT;
      why = "usb_eject_unconfirmed";
      break;
    }
    usleep(100 * 1000);
  }
  if(!why) ejected_text(msg, sizeof(msg), o->label);
  else snprintf(msg, sizeof(msg), "%s wurde nicht ausgeworfen: %s", o->label, reason_text(why));
  conclude(o->mount, !st, !asked, msg);                   /* not asked: nothing was cut off */
  free(o);
  return NULL;
}

/* The rest of the eject without ShadowMountPlus, after everything both ways share. 202 started, else 409 with the reason. */
static int
own_start(const char *mount, const char *label, char *msg, size_t n) {
  char source[96] = "", fs[16] = "", why[400] = "";
  uint64_t fsid = 0;
  /* source and id from the mount table, as ShadowMountPlus's GET /storage hands them out; then its handler's look at the live volume (statfs) */
  int st = mount_entry(mount, source, sizeof(source), &fsid, fs, sizeof(fs));
  if(!st && (!source[0] || !strcmp(fs, "nullfs"))) st = ESTALE;
  if(!st) st = ps5tm_usb_check_mount(mount, source, fsid);
  const char *reason = st ? reason_text("usb_mount_changed") : own_checks(mount, source, fsid, why, sizeof(why));
  if(reason) {
    snprintf(msg, n, "%s wurde nicht ausgeworfen: %s", label, reason);
    PS5TM_INFO("usb_eject_held", "%s", msg);
    ps5tm_kraken_scan_release_after(0);
    finish("failed", msg);
    return 409;
  }
  own_t *o = calloc(1, sizeof(*o));
  if(!o) {
    snprintf(msg, n, "%s wurde nicht ausgeworfen: %s", label, reason_text("usb_eject_failed"));
    ps5tm_kraken_scan_release_after(0);
    finish("failed", msg);
    return 409;
  }
  snprintf(o->mount, sizeof(o->mount), "%s", mount);
  snprintf(o->label, sizeof(o->label), "%s", label);
  snprintf(o->source, sizeof(o->source), "%s", source);
  o->fsid = fsid;
  ps5tm_ejectmark_write(mount);                                 /* from here the drive may be cut off: if the console dies, this stays */
  PS5TM_INFO("usb_eject_ask", "%s: ShadowMountPlus läuft nicht; die App bittet die Konsole selbst, das Laufwerk auszuwerfen.", mount);
  PS5TM_INFO("usb_eject_started", "%s wird von der App ausgeworfen (ShadowMountPlus läuft nicht).", label);
  ps5tm_log_file_flush();
  pthread_t t;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
  const int made = pthread_create(&t, &at, own_eject, o) == 0;
  pthread_attr_destroy(&at);
  if(!made) {
    own_eject(o);                                            /* no thread: here, before the answer (a few seconds) */
    pthread_mutex_lock(&g_lock);
    snprintf(msg, n, "%s", g_job.message);
    pthread_mutex_unlock(&g_lock);
    return 202;
  }
  snprintf(msg, n, "%s wird ausgeworfen … Bitte noch nicht abziehen, bis „ausgeworfen“ erscheint.", label);
  return 202;
}

/* Starts the eject of mount. 202 started, otherwise the HTTP status of the refusal; msg says why or what happens. */
int
ps5tm_usbeject_start(const char *mount, char *msg, size_t n) {
  if(ps5tm_usbeject_blocked()) {
    snprintf(msg, n, "Auswerfen ist gesperrt: Das letzte Auswerfen eines USB-Laufwerks ist nicht zurückgekommen, die App oder die Konsole ist dabei abgestürzt. "
             "Auf der Seite Dateien oder System lässt es sich wieder erlauben.");
    return 409;
  }
  /* the form of the path, not whether it is blocked (asked above) */
  if(!(mount && (!strcmp(mount, "/mnt/ext0") || (!strncmp(mount, "/mnt/usb", 8) && mount[8] >= '0' && mount[8] <= '7' && !mount[9])))) {
    snprintf(msg, n, "Auswerfen geht nur bei USB-Laufwerken.");
    return 400;
  }
  /* who ejects: ShadowMountPlus when it runs (1.7beta10 and later), the app itself when it does not run at all (03.12.2026) */
  const int via_smp = eject_way(msg, n);
  if(via_smp < 0) return 409;
  char label[24];
  if(!strcmp(mount, "/mnt/ext0")) snprintf(label, sizeof(label), "Erweiterter Speicher");
  else snprintf(label, sizeof(label), "usb%d", mount[8] - '0');   /* as the console names it */

  pthread_mutex_lock(&g_lock);
  int busy = g_job.running;
  if(!busy) {
    g_job.running = 1;
    g_job.source[0] = 0;
    snprintf(g_job.mount, sizeof(g_job.mount), "%s", mount);
    snprintf(g_job.state, sizeof(g_job.state), "running");
    /* "not yet" in the text itself: pulled while this shows, the drive is pulled mid-unmount (the eject took 2 to 7 s on
       the test consoles, 21.11.2026); the message that it may be pulled comes only after the console has unmounted it */
    snprintf(g_job.message, sizeof(g_job.message), "%s wird ausgeworfen … Bitte noch nicht abziehen, bis „ausgeworfen“ erscheint.", label);
    g_job.at_ms = ps5tm_now_ms();
  }
  pthread_mutex_unlock(&g_lock);
  if(!busy) ps5tm_filemgr_search_stop(mount);     /* a search of the file manager on this drive ends first (it is a reader; 25.11.2026) */
  if(busy) {
    snprintf(msg, n, "Es wird schon ein Laufwerk ausgeworfen.");
    return 409;
  }
  char why[240];
  if(ps5tm_app_job_running(why, sizeof(why))) {
    snprintf(msg, n, "%s wurde nicht ausgeworfen: %s. Solange ein Auftrag der App läuft, wirft die App kein Laufwerk aus.",
             label, why);
    PS5TM_INFO("usb_eject_held", "%s", msg);
    finish("failed", msg);
    return 409;
  }
  if(drive_in_use(mount, why, sizeof(why))) {
    snprintf(msg, n, "%s wurde nicht ausgeworfen: %s", label, why);
    PS5TM_INFO("usb_eject_held", "%s", msg);
    finish("failed", msg);
    return 409;
  }
  /* Kraken Mount (a payload of its own) walks every drive on its own clock and knows nothing of the eject. Its walk is paused for the time of the
     eject, as ShadowMountPlus pauses its own scanner (sm_scanner_suspend_usb_for_eject); a walk that has begun is waited for. Before its images are
     counted below: a walk may mount one. */
  if(ps5tm_kraken_scan_hold(8000, why, sizeof(why)) != 0) {
    snprintf(msg, n, "%s wurde nicht ausgeworfen: %s", label, why);
    PS5TM_INFO("usb_eject_held", "%s", msg);
    finish("failed", msg);
    return 409;
  }
  if(kraken_game_on(mount)) {
    snprintf(msg, n, "%s wurde nicht ausgeworfen: %s", label, "Ein laufendes Spiel nutzt dieses Laufwerk.");
    PS5TM_INFO("usb_eject_held", "%s", msg);
    ps5tm_kraken_scan_release_after(0);
    finish("failed", msg);
    return 409;
  }
  {
    char img[160] = "";
    const int kn = kraken_images_on(mount, img, sizeof(img));
    if(kn > 0) {
      snprintf(msg, n, "%s wurde nicht ausgeworfen: Kraken Mount hat %d Abbild(er) dieses Laufwerks eingehängt, zum Beispiel %s. Das Auswerfen "
               "gibt sie nicht frei. Erst in Kraken Mount aushängen: Seite KrakenMount, „Seite von Kraken Mount“, beim Laufwerk „Aushängen“ "
               "(läuft Kraken Mount nicht, vorher einschalten).", label, kn, img);
      PS5TM_INFO("usb_eject_held", "%s", msg);
      ps5tm_kraken_scan_release_after(0);
      finish("failed", msg);
      return 409;
    }
  }

  /* The scanners of the app (the PS4Mount worker above all: every 10 s a walk down every drive, up to eight levels) look at no drive that is being
     ejected from now on, as the claim above is made. One that began before it is waited for: the worker holds its lock for the whole of a pass.
     Cutting a drive off under a walk that is still reading it is what the console does not forgive (reports of 21.11.2026: system storage to
     repair after an eject from the file manager, now and then, not every time - the timing of the walk). */
  if(ps4m_wait_drive_free(mount, 10000) != 0) {
    snprintf(msg, n, "%s wurde nicht ausgeworfen: Die Übergabe alter PS4Mount-Spiele an Kraken Mount läuft gerade auf diesem Laufwerk. Nach ihrem Ende noch einmal versuchen.", label);
    PS5TM_INFO("usb_eject_held", "%s", msg);
    ps5tm_kraken_scan_release_after(0);
    finish("failed", msg);
    return 409;
  }

  /* The drive gate (drivegate.c, 21.11.2026): every reader of the app that was on the drive before the claim is WAITED for (the new ones are turned away, as
     they were before). Until now only new reads were refused; one that had begun was cut off with the drive. */
  if(ps5tm_drive_wait_idle(mount, 4000) != 0) {
    snprintf(msg, n, "%s wurde nicht ausgeworfen: Die App liest noch vom Laufwerk. Gleich noch einmal versuchen.", label);
    PS5TM_INFO("usb_eject_held", "%s", msg);
    ps5tm_kraken_scan_release_after(0);
    finish("failed", msg);
    return 409;
  }

  /* The drive temperature (drivetemp.c) sends SCSI and ATA commands straight to the drive through the CAM pass-through. A USB bridge that does not know
     one of them answers late or resets itself, and a reset that is still going on when the console cuts the drive off is the one thing here that reaches
     below the file system (report of 03.12.2026: crash shortly after an eject from the file manager with 2.4.0, the first version that sends such
     commands; the file manager opens the System page, which asks for the drives, and ejects 1.5 s later). From the claim on no drive is asked any more
     (ps5tm_usbeject_quiet); one asked shortly before gets a few seconds to settle. */
  {
    int ago = -1;
    const int waited = ps5tm_drivetemp_wait_quiet(5000, 12000, &ago);
    if(waited < 0) {
      snprintf(msg, n, "%s wurde nicht ausgeworfen: Die App fragt gerade die Temperatur eines Laufwerks ab. Gleich noch einmal versuchen.", label);
      PS5TM_INFO("usb_eject_held", "%s", msg);
      ps5tm_kraken_scan_release_after(0);
      finish("failed", msg);
      return 409;
    }
    if(waited > 0)
      PS5TM_INFO("usb_eject_wait_temp", "%s: Vor %d s wurde die Temperatur eines Laufwerks abgefragt; das Auswerfen wartete %d ms, bis es zur Ruhe kam.",
                 mount, ago, waited);
  }
  /* The watcher of the optical drive (disc.c, when it is switched on) asks over the same layer every 1.5 s: /dev/xpt0 and a pass-through device. From the
     claim on it asks nothing; a question under way (a disc that spins up takes a few seconds) is waited for (04.12.2026: it was the one reader of that
     layer that knew nothing of an eject, and a USB-to-SATA bridge leaves and comes back when it is ejected, which rebuilds the device list it walks). */
  if(ps5tm_disc_cam_wait(8000) != 0) {
    snprintf(msg, n, "%s wurde nicht ausgeworfen: Die App fragt gerade das Disc-Laufwerk ab. Gleich noch einmal versuchen.", label);
    PS5TM_INFO("usb_eject_held", "%s", msg);
    ps5tm_kraken_scan_release_after(0);
    finish("failed", msg);
    return 409;
  }

  /* Who else has a file open: the console's forced unmount takes it away from them (firmware analysis of 21.11.2026). Written to the log whatever the answer. */
  ps5tm_holder_t holders[16];
  int nh = ps5tm_drive_holders(mount, holders, 16);
  for(int i = 0; i < nh; i++) {
    int self = 0;
    int blocks = holder_blocks(&holders[i], &self);
    PS5TM_INFO("usb_eject_holder", "%s: %s (PID %d) hat %d Datei(en) offen, zum Beispiel %s%s", mount, holders[i].name, holders[i].pid, holders[i].count,
               holders[i].sample, blocks ? " – hält das Auswerfen zurück" : "");
    if(blocks) {
      if(self) snprintf(msg, n, "%s wurde nicht ausgeworfen: Die App selbst hat noch eine Datei auf dem Laufwerk offen (%s). Gleich noch einmal versuchen.", label, holders[i].sample);
      else snprintf(msg, n, "%s wurde nicht ausgeworfen: Das Programm „%s“ hat noch %d Datei(en) auf dem Laufwerk offen (zum Beispiel %s). Erst dort schließen oder unter Payloads beenden, "
                    "dann noch einmal. Die Konsole trennt das Laufwerk mit Gewalt und fragt nicht nach.", label, holders[i].name, holders[i].count, holders[i].sample);
      PS5TM_INFO("usb_eject_held", "%s", msg);
      ps5tm_kraken_scan_release_after(0);
      finish("failed", msg);
      return 409;
    }
  }
  if(nh < 0) PS5TM_INFO("usb_eject_holders_unknown", "%s: Welche Programme Dateien auf dem Laufwerk offen haben, ließ sich nicht ermitteln; es wird trotzdem ausgeworfen.", mount);

  /* Everything the app wrote is on the drive before it is cut off (prosperomgr and PS5Upload do the same; ShadowMountPlus does not). Then the gate once more: a
     reader that came in while the flush ran is waited for, too. */
  sync();
  usleep(300 * 1000);
  if(ps5tm_drive_wait_idle(mount, 2000) != 0) {
    snprintf(msg, n, "%s wurde nicht ausgeworfen: Die App liest noch vom Laufwerk. Gleich noch einmal versuchen.", label);
    PS5TM_INFO("usb_eject_held", "%s", msg);
    ps5tm_kraken_scan_release_after(0);
    finish("failed", msg);
    return 409;
  }
  snapshot(mount, nh, holders);
  {
    /* what the drive is mounted from, read from the mount table (the drive is not asked): kept for settle() */
    char src[96] = "", fs[16] = "";
    uint64_t id = 0;
    const int known = mount_entry(mount, src, sizeof(src), &id, fs, sizeof(fs)) == 0;
    pthread_mutex_lock(&g_lock);
    snprintf(g_job.source, sizeof(g_job.source), "%s", known ? src : "");
    pthread_mutex_unlock(&g_lock);
  }
  if(!via_smp) return own_start(mount, label, msg, n);         /* without ShadowMountPlus: its checks and the console's eject, by the app */

  /* the drive as ShadowMountPlus lists it: its source and mount_id go back unchanged */
  char err[160], source[96] = "", mount_id[24] = "";
  cJSON *list = ps5tm_smp_call("/storage", NULL, 6000, err, sizeof(err));
  const cJSON *m = NULL, *mounts = list ? cJSON_GetObjectItem(list, "mounts") : NULL;
  cJSON_ArrayForEach(m, mounts) {
    const cJSON *mp = cJSON_GetObjectItem(m, "mount_point");
    if(!cJSON_IsString(mp) || strcmp(mp->valuestring, mount)) continue;
    const cJSON *src = cJSON_GetObjectItem(m, "source"), *id = cJSON_GetObjectItem(m, "mount_id");
    if(cJSON_IsTrue(cJSON_GetObjectItem(m, "ejectable")) && cJSON_IsString(src) && cJSON_IsString(id)) {
      snprintf(source, sizeof(source), "%s", src->valuestring);
      snprintf(mount_id, sizeof(mount_id), "%s", id->valuestring);
    }
    break;
  }
  int answered = list != NULL;
  cJSON_Delete(list);
  if(!source[0]) {
    snprintf(msg, n, "%s wurde nicht ausgeworfen: %s", label,
             answered ? "ShadowMountPlus kennt das Laufwerk nicht als auswerfbar." : err);
    ps5tm_kraken_scan_release_after(0);
    finish("failed", msg);
    return 409;
  }
  ps5tm_ejectmark_write(mount);                                 /* from here the drive may be cut off: if the console dies, this stays (see above) */
  PS5TM_INFO("usb_eject_ask", "%s: ShadowMountPlus wird gebeten, das Laufwerk auszuwerfen.", mount);
  ps5tm_log_file_flush();
  cJSON *body = cJSON_CreateObject();
  cJSON_AddStringToObject(body, "path", mount);
  cJSON_AddStringToObject(body, "source", source);
  cJSON_AddStringToObject(body, "mount_id", mount_id);
  cJSON *ans = ps5tm_smp_call("/storage/eject", body, 8000, err, sizeof(err));
  cJSON_Delete(body);
  if(!ans) {
    /* no answer in time: ShadowMountPlus may have taken it and be cutting the drive off now (a refusal it answers is one that came before anything was cut: smp.c) */
    if(!strncmp(err, "ShadowMountPlus antwortet nicht", 31)) {
      settle(mount);
      ps5tm_ejectmark_clear_later();
      ps5tm_kraken_scan_release_after(SETTLE_MS + PS5TM_USBEJECT_QUIET_MS);
    } else {
      ps5tm_ejectmark_clear_now();                              /* it was not even asked: nothing was cut off */
      ps5tm_kraken_scan_release_after(0);
    }
    snprintf(msg, n, "%s wurde nicht ausgeworfen: %s", label, err);
    finish("failed", msg);
    return 409;
  }
  const cJSON *id = cJSON_GetObjectItem(ans, "job_id");
  follow_t *f = calloc(1, sizeof(*f));
  if(f) {
    f->job_id = cJSON_IsNumber(id) ? id->valuedouble : 0;
    snprintf(f->mount, sizeof(f->mount), "%s", mount);
    snprintf(f->label, sizeof(f->label), "%s", label);
  }
  cJSON_Delete(ans);
  pthread_t t;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
  if(!f || pthread_create(&t, &at, follow, f) != 0) {
    free(f);
    pthread_attr_destroy(&at);
    settle(mount);                                    /* ShadowMountPlus took it: nobody follows, the drive is still left alone */
    ps5tm_ejectmark_clear_later();
    ps5tm_kraken_scan_release_after(SETTLE_MS + PS5TM_USBEJECT_QUIET_MS);
    snprintf(msg, n, "%s: Auswerfen angestoßen, die App kann es aber nicht verfolgen.", label);
    finish("failed", msg);
    return 202;
  }
  pthread_attr_destroy(&at);
  PS5TM_INFO("usb_eject_started", "%s wird über ShadowMountPlus ausgeworfen.", label);
  snprintf(msg, n, "%s wird ausgeworfen … Bitte noch nicht abziehen, bis „ausgeworfen“ erscheint.", label);
  return 202;
}

/* {"state":"","running":…,"mount":…,"message":…,"at_ms":…}; state "" = never asked since the start of the app. */
cJSON *
ps5tm_usbeject_json(void) {
  cJSON *o = cJSON_CreateObject();
  const int blocked = ps5tm_ejectmark_blocked();            /* asked before g_lock: ejectmark.c has its own lock */
  pthread_mutex_lock(&g_lock);
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddBoolToObject(o, "available", 0);
  cJSON_AddBoolToObject(o, "blocked", blocked);            /* the last eject did not come back: off until it is allowed again (POST {"action":"rearm"}) */
  cJSON_AddStringToObject(o, "state", g_job.state);
  cJSON_AddBoolToObject(o, "running", g_job.running);
  cJSON_AddStringToObject(o, "mount", g_job.mount);
  cJSON_AddStringToObject(o, "message", g_job.message);
  cJSON_AddNumberToObject(o, "at_ms", (double)g_job.at_ms);
  pthread_mutex_unlock(&g_lock);
  /* from what is known while a drive is being cut off: the page asks every 1.5 s then, and a fresh ask of ShadowMountPlus is a stat() of every game's source.
     Without ShadowMountPlus the app ejects itself (03.12.2026): available too, when no process of it runs. */
  int av = !ps5tm_usbeject_blocked() && (ps5tm_smp_can_cached("storage_eject") || (!ps5tm_usbeject_active() && ps5tm_smp_can("storage_eject")) ||
                                         ps5tm_procmgr_pid_by_name(SMP_PROCESS) == -1);
  cJSON_ReplaceItemInObject(o, "available", cJSON_CreateBool(av));
  return o;
}

/* GET /api/v1/storage/holders?mount=/mnt/usb0: read-only; who has a file open on the drive, and whether that would hold an eject back. For a person who wants to
   know why an eject was refused, and for finding out what runs on a console (21.11.2026). */
cJSON *
ps5tm_usbeject_holders_json(const char *mount) {
  cJSON *o = cJSON_CreateObject();
  /* exactly the mount point of a drive (/mnt/usb0 .. /mnt/usb7, /mnt/ext0: nine characters), no path below it */
  if(!mount || strlen(mount) != 9 || ps5tm_drive_slot(mount) < 0) {
    cJSON_AddBoolToObject(o, "ok", 0);
    cJSON_AddStringToObject(o, "error", "mount muss /mnt/usb0 bis /mnt/usb7 oder /mnt/ext0 sein");
    return o;
  }
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "mount", mount);
  ps5tm_holder_t h[32];
  int nh = ps5tm_drive_holders(mount, h, 32);
  cJSON_AddBoolToObject(o, "known", nh >= 0);
  {
    char diag[320];
    ps5tm_drive_holders_diag(diag, sizeof(diag));
    cJSON_AddStringToObject(o, "diag", diag);
  }
  cJSON *arr = cJSON_AddArrayToObject(o, "holders");
  for(int i = 0; i < nh; i++) {
    int self = 0;
    cJSON *e = cJSON_CreateObject();
    cJSON_AddNumberToObject(e, "pid", h[i].pid);
    cJSON_AddStringToObject(e, "name", h[i].name);
    cJSON_AddNumberToObject(e, "files", h[i].count);
    cJSON_AddStringToObject(e, "sample", h[i].sample);
    cJSON_AddBoolToObject(e, "blocks", holder_blocks(&h[i], &self));
    cJSON_AddBoolToObject(e, "self", self);
    cJSON_AddItemToArray(arr, e);
  }
  int per[9], any = 0;
  ps5tm_drive_counts(per, &any);
  int s = ps5tm_drive_slot(mount);
  cJSON *gate = cJSON_AddObjectToObject(o, "gate");
  cJSON_AddNumberToObject(gate, "readers", s >= 0 ? per[s] : 0);
  cJSON_AddNumberToObject(gate, "readers_any", any);
  cJSON_AddNumberToObject(gate, "file_manager_reads", ps5tm_filemgr_reading());
  return o;
}
