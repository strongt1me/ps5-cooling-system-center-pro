/* KrakenMount: Kraken Mount (quer3q, GPL-3.0, https://github.com/quer3q/kraken-mount) as a game mounter, at first next to PS4Mount (13.11.2026,
 * wish of the user: "(F)PKG games mounted like PS4Mount, but with the kraken payload"); since Kraken Mount 0.5.0 (13.12.2026) it plays the
 * PS4 packages too and PS4Mount is gone (ps4old.c hands its old games over).
 *
 * Kraken Mount is a program of its own (Rust, with a reader for debug FPKGs and its Kraken block decoder), so it is not ported: the
 * app carries the released ELF (third_party/kraken_mount, packed by tools/gen_blob.py), starts it through the loader on
 * 127.0.0.1:9021 and runs the page on top of its interface on 127.0.0.1:8097 (docs/DESIGN of the project: GET /api/state, POST
 * /api/rescan, /api/rebuild/<TID>, /api/rebuild-all, /api/delete/<TID>, /api/quit, GET /icon/<TID>). Nothing of its source is in
 * this app; the app changes none of its settings but its own list of search folders (Kraken-Games, and ShadowMountPlus's folders while that does
 * not run: smp_watch_thread), the rest stays in its own page on port 8097. The tile of its own that the program makes at
 * every start is kept away (keep_tile_away): there is only the page in the app, as with PS4Mount.
 *
 * A newer release comes only when the person presses the button: the release list of the project (api.github.com), the ELF and
 * SHA256SUMS of the release over HTTPS (the app's own client, GitHub's roots only); the file is kept only when its SHA-256
 * matches SHA256SUMS of the same release and it is an ELF that carries the name "krakenmount". The next start then uses it
 * instead of the embedded one. */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

#include "krakenampr.h"
#include "krakenboot.h"
#include "krakenmig.h"
static void own_tile_left(const char *tile, int eno);
#define PS5TM_KRSMP_LEFT(tile, eno) own_tile_left(tile, eno)
#include "krakensmp.h"
#include "lhttp.h"
#include "ntfsvol.h"
#include "titleid.h"
#include "ps5tm.h"
#include "sha256.h"
#include "third_party/cJSON.h"
#include "third_party/libdeflate/libdeflate.h"
#include "upd_http.h"

#define KR_PORT              8097
/* The release v0.6.3 (25.12.2026), unchanged apart from tools/patch_kraken.py (since 0.6.0 also: its NTFS detection off, patch_ntfs). From 13. to
   14.12.2026 the app embedded its own build of v0.5.0 with the M.2 fix and three more (PRs quer3q/kraken-mount#163, #165, #166, #168); v0.5.1 and
   later contain all of them (third_party/kraken_mount/ORIGIN.md). */
#define KR_EMBEDDED_VERSION  "0.6.3"
#define KR_PROJECT           "https://github.com/quer3q/kraken-mount"
#define KR_DIR               PS5TM_DATA_DIR "/kraken"
#define PS5TM_KRAKEN_DATA    "/data/krakenmount"
#define KR_CONFIG_TEXT       PS5TM_KRAKEN_DATA "/appcfg.toml"   /* the name of its settings file in the app's copy (patch_config) */
#define KR_AMPR_DIR          PS5TM_KRAKEN_DATA "/ampr"          /* Kraken Mount copies what is here into every game's fakelib */
#define KR_AMPR              KR_AMPR_DIR "/libSceAmpr.sprx"
#define KR_AMPR_MARK         PS5TM_KRAKEN_DATA "/ampr.bundled"  /* its record of the copy that was written there (krakenampr.h) */
#define KR_AMPR_MAX          (16u * 1024 * 1024)
#define KR_ELF               KR_DIR "/kraken-mount.elf"
#define KR_VER               KR_DIR "/version.txt"
#define KR_BAD               KR_DIR "/bad.txt"        /* a downloaded version that did not answer after its start: not used again */
#define KR_STATE             KR_DIR "/zustand.txt"    /* "an" or "aus": what the person chose in the page; without the file Kraken Mount is off (since 21.11.2026) */
#define KR_OFF               KR_DIR "/aus.txt"        /* the marker of the rule until 21.11.2026 ("switched off"): no longer read, removed when the state is written */
#define KR_PENDING           KR_DIR "/start-pending.txt"  /* written right before the app sends Kraken Mount with itself ("<version> <uptime of the console in seconds>"), gone when it has answered or the app has lived on for a minute */
#define KR_BOOT_DELAY_SEC    5                        /* the app starts Kraken Mount this long after its own start (krakenboot.h) */
#define KR_ELF_MAX           (16u * 1024 * 1024)

extern const unsigned char ps5tm_kraken[];
extern const unsigned long ps5tm_kraken_len;          /* the zlib stream of the ELF (tools/gen_blob.py) */
extern const unsigned long ps5tm_kraken_raw_len;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int             g_busy;                        /* a download runs */
static uint64_t        g_started_ms;                  /* the last start: a second one within 15 s is not sent */
static int             g_boot_pending;                /* the app has not yet had its first look at Kraken Mount (the start with the app): the page says "starts" */
static uint64_t        g_quit_ms;                     /* the last "quit" it accepted: it answers for a few more seconds, the page says "stopping" (17.11.2026) */
static int             g_boot_sending;                /* the start with the app is at the loader just now: a "stop" in these seconds cannot take it back (audit 17.11.2026) */
static uint64_t        g_boot_sent_ms;                /* when the start with the app was handed to the loader (0 = none): Kraken Mount may not be listening yet for a few seconds */
static int             g_pending_active;              /* KR_PENDING was written and has not been taken back yet */
#define KR_QUIT_WINDOW_MS    20000u                   /* so long after the quit an answer still counts as "on the way out" */

/* ------------------------------------------------------------------ loopback client */

/* One request to Kraken Mount on 127.0.0.1:8097 (lhttp.c): the HTTP status, or -1 when nothing answers. */
static int
kr_http(const char *method, const char *path, const char *body, size_t body_len, int timeout_ms, unsigned char **out, size_t *out_len) {
  return ps5tm_lhttp(KR_PORT, method, path, NULL, body, body_len, timeout_ms, out, out_len);
}

/* ------------------------------------------------------------------ files */

static int make_dir(const char *p);
static void add_smp_folders(cJSON *o, const cJSON *set);

/* Kraken Mount is off unless the person switched it on in the page (21.11.2026, wish of the user; from 17.11. it was on unless switched off). The choice is
   kept in a file either way, "an" or "aus", as PS4Mount keeps its enabled= in config.txt: a console without the file has it off. */
static int
kr_is_on(void) {
  char line[16] = "";
  FILE *f = fopen(KR_STATE, "r");
  if(!f) return 0;
  if(!fgets(line, sizeof line, f)) line[0] = 0;
  fclose(f);
  return ps5tm_krakenboot_parse_state(line);
}

/* The choice is written whole under another name and put in place, so that a half-written file never turns a "switched off" into something else. */
static void
kr_set_on(int on) {
  make_dir(KR_DIR);
  FILE *f = fopen(KR_STATE ".tmp", "w");
  int ok = f && fputs(on ? "an\n" : "aus\n", f) >= 0;
  if(f && fclose(f) != 0) ok = 0;
  if(ok && rename(KR_STATE ".tmp", KR_STATE) == 0) {
    unlink(KR_OFF);                                        /* the marker of the old rule: the state file says it now */
    return;
  }
  PS5TM_WARN("kraken_state_marker", "Die Einstellung für Kraken Mount (%s) ließ sich nicht merken (%s): %s", on ? "an" : "aus", KR_STATE, strerror(errno));
  unlink(KR_STATE ".tmp");
}

/* Seconds since the console started (the monotonic clock counts from the boot; it does not move when the clock is set, as the boot time of the system does). */
static unsigned long long
kr_uptime_s(void) {
  return (unsigned long long)(ps5tm_mono_ms() / 1000u);
}

/* The boot time of the system (kern.boottime, seconds since 1970); 0 when it cannot be read. */
static long long
kr_boot_time_s(void) {
  struct timeval bt;
  size_t sz = sizeof(bt);
  if(sysctlbyname("kern.boottime", &bt, &sz, NULL, 0) != 0) return 0;
  return (long long)bt.tv_sec;
}

/* Protection against a start loop (audit 17.11.2026): a Kraken Mount that takes the console down would be sent again at every start of the app, 5 seconds
   after it. Right before the app sends it with itself, the version and the uptime of the console go into KR_PENDING; it is removed when Kraken Mount has
   answered, or when the app has lived on for a minute (a console that went down does not do that). Found at the next start of the app with a SMALLER uptime
   than the one written, the console went down in between (the app starts at about the same time after every boot, a minute or so, and the marker is written
   five seconds after that): a downloaded version then goes to bad.txt (the embedded one takes its place), the embedded one switches the start with the app off -
   the person can switch it on again in the page. */
static void
pending_write(const char *version) {
  make_dir(KR_DIR);
  FILE *f = fopen(KR_PENDING ".tmp", "w");
  int ok = f && fprintf(f, "%s %llu %lld\n", version, kr_uptime_s(), kr_boot_time_s()) > 0;
  /* On the disk before the send: the marker is for the case that the console goes down seconds later, and a file that is only in the cache would be gone. */
  if(f && (fflush(f) != 0 || fsync(fileno(f)) != 0)) ok = 0;
  if(f && fclose(f) != 0) ok = 0;
  if(ok && rename(KR_PENDING ".tmp", KR_PENDING) == 0) {
    __atomic_store_n(&g_pending_active, 1, __ATOMIC_RELAXED);
  } else {
    PS5TM_WARN("kraken_pending", "Die Markierung für den Start von Kraken Mount mit der App ließ sich nicht schreiben (%s): Der Start läuft ohne den Schutz vor einer Startschleife.", strerror(errno));
    unlink(KR_PENDING ".tmp");
  }
}

static void
pending_clear(void) {
  if(__atomic_exchange_n(&g_pending_active, 0, __ATOMIC_RELAXED)) unlink(KR_PENDING);
}

static void
pending_check(void) {
  FILE *f = fopen(KR_PENDING, "r");
  if(!f) return;
  char ver[48] = "";
  unsigned long long bid = 0;
  long long btime = 0;
  int got = fscanf(f, "%47s %llu %lld", ver, &bid, &btime);         /* a marker of an earlier build has no boot time: then the uptime alone says */
  fclose(f);
  unlink(KR_PENDING);
  if(!ps5tm_krakenboot_went_down(got >= 2, bid, kr_uptime_s(), got >= 3 ? btime : 0, kr_boot_time_s())) return;   /* the same boot: the app was only replaced, nothing happened to the console */
  if(strcmp(ver, KR_EMBEDDED_VERSION) != 0) {
    FILE *bf = fopen(KR_BAD ".tmp", "w");
    int wrote = bf && fprintf(bf, "%s\n", ver) >= 0;
    if(bf && fclose(bf) != 0) wrote = 0;
    if(wrote && rename(KR_BAD ".tmp", KR_BAD) == 0) {
      PS5TM_WARN("kraken_start_lost", "Die Konsole ging aus, kurz nachdem die App Kraken Mount %s mit sich gestartet hatte: Diese Fassung wird nicht mehr genommen, die eingebettete startet statt ihrer.", ver);
    } else {
      PS5TM_WARN("kraken_start_lost", "Die Konsole ging aus, kurz nachdem die App Kraken Mount %s mit sich gestartet hatte, und die Fassung ließ sich nicht als unbrauchbar merken (%s).", ver, strerror(errno));
      unlink(KR_BAD ".tmp");
    }
  } else {
    kr_set_on(0);
    if(!kr_is_on())
      PS5TM_WARN("kraken_start_lost", "Die Konsole ging aus, kurz nachdem die App Kraken Mount %s mit sich gestartet hatte: Die App startet es nicht mehr von selbst (Seite KrakenMount, „Einschalten“ schaltet es wieder ein).", ver);
  }
}

static int
read_file(const char *path, unsigned char **out, size_t *len, size_t max) {
  *out = NULL;
  *len = 0;
  FILE *f = fopen(path, "rb");
  if(!f) return -1;
  /* the size of the file, not the limit: a start used to take 16 MiB for a few MiB of program */
  struct stat st;
  size_t want = max;
  if(fstat(fileno(f), &st) == 0 && st.st_size > 0 && (uint64_t)st.st_size < max) want = (size_t)st.st_size;
  unsigned char *b = malloc(want + 1);
  size_t n = b ? fread(b, 1, want + 1, f) : 0;
  fclose(f);
  if(n > want) { free(b); return -1; }                     /* it grew while it was read, or is over the limit */
  if(!b || n == 0 || n > max) { free(b); return -1; }
  *out = b;
  *len = n;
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

static int
has_text(const unsigned char *d, size_t n, const char *t) {
  size_t m = strlen(t);
  for(size_t i = 0; i + m <= n; i++)
    if(d[i] == (unsigned char)t[0] && !memcmp(d + i, t, m)) return 1;
  return 0;
}

/* Kraken Mount v0.2.0 and later wait at start until no process named "shadowmountplus.elf" runs (and mount nothing before). The app runs it next to
   ShadowMountPlus on purpose, so the last byte of that 19-byte name constant is changed in a downloaded copy, as tools/patch_kraken.py does for the
   embedded one ("shadowmountplus.elf" -> "shadowmountplus.elX": no process has that name). Same length, nothing else changes. Number of places changed. */
static int
patch_smp_wait(unsigned char *d, size_t n) {
  static const char name[] = "shadowmountplus.elf";
  const size_t l = sizeof name - 1;
  int changed = 0;
  for(size_t i = 0; i + l <= n; i++)
    if(d[i] == 's' && !memcmp(d + i, name, l)) { d[i + l - 1] = 'X'; changed++; i += l - 1; }
  return changed;
}

/* Kraken Mount v0.3.2 and later ask GitHub at every start for a newer release of themselves, and their page then offers "Update": it sends the
   release ELF, unchanged, to the loader. That copy takes the port over and waits for ShadowMountPlus (no patch_smp_wait), so nothing mounts while
   ShadowMountPlus runs. The first byte of that one URL is changed ("https" -> "xttps"), as tools/patch_kraken.py does: the console's HTTP library
   refuses the scheme at once, no request leaves the console, no update is offered; a newer version comes through the app's button (fetch), which
   makes both changes. The ampr-emu-ng update of Kraken Mount has a URL of its own. Number of places changed. */
static int
patch_self_update(unsigned char *d, size_t n) {
  static const char url[] = "https://api.github.com/repos/quer3q/kraken-mount/releases/latest";
  const size_t l = sizeof url - 1;
  int changed = 0;
  for(size_t i = 0; i + l <= n; i++)
    if(d[i] == 'h' && !memcmp(d + i, url, l)) { d[i] = 'x'; changed++; i += l - 1; }
  return changed;
}

/* Kraken Mount v0.4.1 and later also answer ShadowMountPlus's API on 127.0.0.1:10101. ShadowMountPlus binds 0.0.0.0:10101, and the more precise
   binding takes every connection to 127.0.0.1:10101 - the way the app talks to ShadowMountPlus (smp.c). The port of that listener is the immediate
   of one instruction that stores it into the address on the stack right before the bind ("movw $0x2775, <d>(%rsp)", 66 C7 44 24 <d> 75 27,
   once per stage; <d> was 0x70 up to v0.4.3 and is 0x60 in v0.4.4, so any 8-bit offset is taken); it becomes 18097, a port nothing asks, as
   tools/patch_kraken.py does for the embedded copy (26.11.2026, offset free since 03.12.2026). A later version built otherwise is not found here
   and is not taken (fetch, review 13.12.2026: the app knows its own copy by 18097, kr_app_copy). Number of places changed. */
static int
patch_smp_port(unsigned char *d, size_t n) {
  int changed = 0;
  for(size_t i = 0; i + 7 <= n; i++)
    if(d[i] == 0x66 && d[i + 1] == 0xC7 && d[i + 2] == 0x44 && d[i + 3] == 0x24 && d[i + 5] == 0x75 && d[i + 6] == 0x27) {
      d[i + 5] = 0xB1;
      d[i + 6] = 0x46;
      changed++;
      i += 6;
    }
  return changed;
}

/* Kraken Mount v0.4.3 and later have a Fan tab (src/fan.rs, off by default) that writes the fan target of /dev/icc_fan and, every 15 s, writes it
   again when the read-back differs. The app regulates that same byte (fan.c reads back every 2 s and takes it back), so with the tab on both would
   write in turn. The last byte of the 12-byte device name is changed ("/dev/icc_fan" -> "/dev/icc_faX"), as tools/patch_kraken.py does for the
   embedded copy (29.11.2026): no such device, its open fails, Kraken Mount never touches the fan. Number of places changed. */
static int
patch_fan(unsigned char *d, size_t n) {
  static const char dev[] = "/dev/icc_fan";
  const size_t l = sizeof dev - 1;
  int changed = 0;
  for(size_t i = 0; i + l <= n; i++)
    if(d[i] == '/' && !memcmp(d + i, dev, l)) { d[i + l - 1] = 'X'; changed++; i += l - 1; }
  return changed;
}

/* Kraken Mount reads its settings from /data/krakenmount/config.toml (one text constant, once per stage). The app's copy gets a file of its
   own ("config.toml" -> "appcfg.toml", same length), as tools/patch_kraken.py does for the embedded one (12.12.2026): a copy sent by hand keeps
   config.toml with all of the game folders, and so mounts the app's tiles in /data/homebrew. Number of places changed. */
static int
patch_config(unsigned char *d, size_t n) {
  static const char from[] = "/data/krakenmount/config.toml", to[] = KR_CONFIG_TEXT;
  _Static_assert(sizeof from == sizeof to, "same length");
  const size_t l = sizeof from - 1;
  int changed = 0;
  for(size_t i = 0; i + l <= n; i++)
    if(d[i] == '/' && !memcmp(d + i, from, l)) { memcpy(d + i, to, l); changed++; i += l - 1; }
  return changed;
}

/* Kraken Mount 0.6.0 and later look every 5 s for NTFS drives on /dev/da* that back no mounted file system and mount them writable with their
   own driver (NTFS-3G). The app's file manager does the same with its own (ntfsvol.c): two drivers writing one volume, each with its own picture
   of it in memory, can break the file system on the stick (user, 19.12.2026: Kraken Mount's NTFS off, the app's stays). Kraken Mount knows an
   NTFS boot sector by the 8 bytes "NTFS    " at offset 3; the compiler puts them into the program as the immediate of a movabs, three times per
   stage. The last byte is changed ("NTFS    " -> "NTFS   X"), as tools/patch_kraken.py does for the embedded copy: Kraken Mount finds no NTFS
   volume and never opens one for writing. Number of places changed. */
static int
patch_ntfs(unsigned char *d, size_t n) {
  static const char sig[] = "NTFS    ";
  const size_t l = sizeof sig - 1;
  int changed = 0;
  for(size_t i = 0; i + l <= n; i++)
    if(d[i] == 'N' && !memcmp(d + i, sig, l)) { d[i + l - 1] = 'X'; changed++; i += l - 1; }
  return changed;
}

/* a version that mounts NTFS drives (its paths ntfs://) and still knows an NTFS boot sector: not taken (patch_ntfs found nothing to change) */
static int
ntfs_unpatched(const unsigned char *d, size_t n) {
  return has_text(d, n, "ntfs://") && !has_text(d, n, "NTFS   X");
}

static int
elf_ok(const unsigned char *d, size_t n) {
  return n > 0x1000 && !memcmp(d, "\x7f" "ELF", 4) && has_text(d, n, "krakenmount");
}

/* The version of the downloaded copy ("" when there is none, or it is damaged). */
static void
fetched_version(char *v, size_t n) {
  v[0] = 0;
  struct stat st;
  if(stat(KR_ELF, &st) != 0 || st.st_size < 0x1000) return;
  FILE *f = fopen(KR_VER, "r");
  if(!f) return;
  if(fgets(v, (int)n, f)) {
    size_t l = strlen(v);
    while(l && (v[l - 1] == '\n' || v[l - 1] == '\r' || v[l - 1] == ' ')) v[--l] = 0;
  }
  fclose(f);
  for(const char *c = v; *c; c++)
    if(!((*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || *c == '.' || *c == '-' || *c == '_')) { v[0] = 0; return; }
  /* A version that was marked as not working is as good as not there: the embedded copy starts instead (audit F-68: no way back before). */
  char bad[48] = "";
  FILE *bf = fopen(KR_BAD, "r");
  if(bf) {
    if(fgets(bad, sizeof bad, bf)) {
      size_t l = strlen(bad);
      while(l && (bad[l - 1] == '\n' || bad[l - 1] == '\r' || bad[l - 1] == ' ')) bad[--l] = 0;
    }
    fclose(bf);
    if(bad[0] && !strcmp(bad, v)) v[0] = 0;
  }
  /* Not newer than the embedded copy (a version loaded before an app update): the embedded one starts (audit F-251). */
  if(v[0] && !ps5tm_krakenboot_take_fetched(v, KR_EMBEDDED_VERSION)) v[0] = 0;
}

/* After the start of a downloaded version: it has a minute to answer. If it does not, the version is written to KR_BAD and the next start
   takes the embedded copy (a release that does not run must not leave the page without a working Kraken Mount for good). */
static void *
watch_fetched_start(void *arg) {
  char *ver = arg;
  for(int i = 0; i < 60; i++) {
    sleep(1);
    int st = kr_http("GET", "/api/state", NULL, 0, 1500, NULL, NULL);
    /* "listens but answers late" (a scan, a drive that hangs) is alive: only a program that never listens is bad */
    if(st == 200 || st == LHTTP_NO_ANSWER || st == LHTTP_TOO_BIG) { free(ver); return NULL; }
  }
  FILE *bf = fopen(KR_BAD ".tmp", "w");
  int ok = bf && fprintf(bf, "%s\n", ver) >= 0;
  if(bf && fclose(bf) != 0) ok = 0;
  if(ok && rename(KR_BAD ".tmp", KR_BAD) == 0)
    PS5TM_WARN("kraken_bad_version", "Kraken Mount %s hat nach dem Start nicht geantwortet: die nächsten Starts nehmen die eingebettete Fassung.", ver);
  else unlink(KR_BAD ".tmp");
  free(ver);
  return NULL;
}

/* ------------------------------------------------------------------ state */

static int
valid_tid(const char *t) {
  if(!t || strlen(t) != 9) return 0;
  for(int i = 0; i < 4; i++) if(t[i] < 'A' || t[i] > 'Z') return 0;
  for(int i = 4; i < 9; i++) if(t[i] < '0' || t[i] > '9') return 0;
  return 1;
}

static int store_games(const cJSON *k, uint64_t now);
static int kr_drop_installed(cJSON *k);

/* A source that is one file: an FPKG ("pkg") or, from 0.5.0 on, a PS4 base .pkg it fake-installs ("ps4pkg"); else a folder (or an image). */
static int
kr_file_kind(const cJSON *kd) {
  return cJSON_IsString(kd) && (!strcmp(kd->valuestring, "pkg") || !strcmp(kd->valuestring, "ps4pkg"));
}

/* A drive's name as the app says it everywhere: usb0 as the console does (31.10.2026), the internal SSD and the expansions as on the system page
   (sysinfo.c). 0 for a mount it does not name. */
int
ps5tm_drive_label(const char *mp, char *out, size_t n) {
  if(!mp || !out || !n) return 0;
  if(!strcmp(mp, "/data")) snprintf(out, n, "Interne SSD");
  else if(!strncmp(mp, "/mnt/usb", 8) && mp[8] >= '0' && mp[8] <= '9') snprintf(out, n, "usb%.2s", mp + 8);
  else if(!strcmp(mp, "/mnt/ext0")) snprintf(out, n, "M.2-Erweiterung");
  else if(!strcmp(mp, "/mnt/ext1")) snprintf(out, n, "M.2-Erweiterung 2");
  else return 0;
  return 1;
}

struct cJSON *
ps5tm_kraken_state(void) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "embedded_version", KR_EMBEDDED_VERSION);
  cJSON_AddStringToObject(o, "project", KR_PROJECT);
  char fv[48];
  fetched_version(fv, sizeof fv);
  if(fv[0]) cJSON_AddStringToObject(o, "fetched_version", fv);
  cJSON_AddStringToObject(o, "start_version", fv[0] ? fv : KR_EMBEDDED_VERSION);
  cJSON_AddBoolToObject(o, "autostart", kr_is_on());                   /* the app starts Kraken Mount with itself only when it was switched on in the page (off from the start since 21.11.2026) */
  pthread_mutex_lock(&g_lock);
  cJSON_AddBoolToObject(o, "fetching", g_busy);
  pthread_mutex_unlock(&g_lock);
  unsigned char *body = NULL;
  size_t n = 0;
  int st = kr_http("GET", "/api/state", NULL, 0, 2000, &body, &n);
  cJSON *k = (st == 200 && body) ? cJSON_Parse((char *)body) : NULL;
  free(body);
  if(cJSON_IsObject(k)) {
    cJSON_AddNumberToObject(o, "installed_games", kr_drop_installed(k));   /* Kraken Mount 0.4.0: the console's installed games are not its own */
    store_games(k, ps5tm_mono_ms());                     /* the games of this very answer: the conflict list below and the library need no second ask */
    pending_clear();                                     /* it answers: the start with the app went through */
    cJSON_AddBoolToObject(o, "running", 1);
    /* a Kraken Mount that runs on from before an update is the old version until it is switched off and on again (the app never stops it by itself: a game may
       run from it): the page says so */
    /* It was told to quit and still answers: it is on its way out (the page used to show the switch "on" again for those seconds, 17.11.2026) */
    pthread_mutex_lock(&g_lock);
    const int stopping = g_quit_ms && ps5tm_mono_ms() - g_quit_ms < KR_QUIT_WINDOW_MS;
    pthread_mutex_unlock(&g_lock);
    cJSON_AddBoolToObject(o, "stopping", stopping);
    const cJSON *kv = cJSON_GetObjectItem(k, "version");
    cJSON_AddBoolToObject(o, "restart_needed", cJSON_IsString(kv) && ps5tm_krakenboot_restart_needed(kv->valuestring, fv[0] ? fv : KR_EMBEDDED_VERSION));
    /* It answers on ShadowMountPlus's port: a copy without the app's port change runs (loaded with an older app - 0.4.4 with v2.3.2, whose change
       missed it - or sent by hand). The same version number, so restart_needed says nothing; the app's own start moves the port. Only what smp.c
       saw after the app's last start of Kraken Mount counts (it asks only when a page or a job needs ShadowMountPlus; 03.12.2026). */
    pthread_mutex_lock(&g_lock);
    const uint64_t started_ms = g_started_ms;
    pthread_mutex_unlock(&g_lock);
    cJSON_AddBoolToObject(o, "smp_port_taken", ps5tm_smp_port_kraken_after(started_ms));
    /* Its drive names are its own ("Internal", "USB 1" for usb0, "Extended 2"): the app names them as everywhere else - usb0 as the console does
       (31.10.2026), the internal SSD and the expansions as on the system page (Slim, 14.12.2026: the hand-over card said "USB 1" for /mnt/usb0) */
    cJSON *dl = NULL;
    cJSON_ArrayForEach(dl, cJSON_GetObjectItem(k, "drives")) {
      const cJSON *m = cJSON_GetObjectItem(dl, "mount");
      if(!cJSON_IsString(m)) continue;
      char name[24];
      if(!ps5tm_drive_label(m->valuestring, name, sizeof name)) continue;
      cJSON_DeleteItemFromObject(dl, "label");
      cJSON_AddStringToObject(dl, "label", name);
    }
    cJSON_AddItemToObject(o, "kraken", k);
    /* its settings: the page names the folders it searches (scanpath; empty = its own defaults) */
    st = kr_http("GET", "/api/settings", NULL, 0, 2000, &body, &n);
    cJSON *set = (st == 200 && body) ? cJSON_Parse((char *)body) : NULL;
    free(body);
    add_smp_folders(o, cJSON_IsObject(set) ? set : NULL);   /* ShadowMountPlus's folders while it does not run (28.11.2026) */
    if(cJSON_IsObject(set)) cJSON_AddItemToObject(o, "settings", set);
    else cJSON_Delete(set);
    /* titles ShadowMountPlus or PS4Mount manages too (mounters.c): the page warns about them */
    cJSON_AddItemToObject(o, "conflicts", ps5tm_mounters_conflicts());
  } else {
    cJSON_Delete(k);
    cJSON_AddBoolToObject(o, "running", 0);
    cJSON_AddBoolToObject(o, "stopping", 0);
    pthread_mutex_lock(&g_lock);
    if(st == -1) g_quit_ms = 0;                            /* gone (nothing listens): nothing to wait for any more. A late answer is no reason: it is busy on its way out (audit 17.11.2026) */
    /* "starting" also while the app waits to start it itself (the first seconds after the app's start): the page used to say "off" with a button to start it
       until Kraken Mount was sent, which looked as if it were not on by default (17.11.2026) */
    int starting = (g_started_ms && ps5tm_mono_ms() - g_started_ms < 20000) || g_boot_pending;
    pthread_mutex_unlock(&g_lock);
    cJSON_AddBoolToObject(o, "starting", starting);
    add_smp_folders(o, NULL);                            /* whether ShadowMountPlus runs; its list is not known while it is off */
  }
  return o;
}

/* Does Kraken Mount search this folder? Its settings (GET /api/settings) name the folders under scanpath; empty means its own defaults
   (/data/homebrew, /data/etaHEN/games, <drive>/homebrew), which are not the app's FPKG-Games. 1 yes; 0 it runs and does not; -1 it does not
   answer. The convert check asks it: a debug FPKG put where Kraken Mount does not search is never registered. */
int
ps5tm_kraken_searches(const char *folder) {
  unsigned char *body = NULL;
  size_t n = 0;
  int st = kr_http("GET", "/api/settings", NULL, 0, 2000, &body, &n);
  cJSON *set = (st == 200 && body) ? cJSON_Parse((char *)body) : NULL;
  free(body);
  if(!cJSON_IsObject(set)) { cJSON_Delete(set); return -1; }
  char want[256];
  snprintf(want, sizeof want, "%s", folder);
  for(size_t l = strlen(want); l > 1 && want[l - 1] == '/'; l--) want[l - 1] = 0;
  int found = 0;
  const cJSON *sp = cJSON_GetObjectItem(set, "scanpath"), *p;
  cJSON_ArrayForEach(p, sp) {
    if(!cJSON_IsString(p)) continue;
    char have[256];
    snprintf(have, sizeof have, "%s", p->valuestring);
    for(size_t l = strlen(have); l > 1 && have[l - 1] == '/'; l--) have[l - 1] = 0;
    if(!strcmp(have, want)) { found = 1; break; }
  }
  cJSON_Delete(set);
  return found;
}

/* Kraken Mount's games as a small copy, for mounters.c. One ask of its /api/state every 10 s at most, however often the library or the
   page asks; while it does not answer (switched off), nothing is listed and the next ask waits 5 s. */
static ps5tm_kraken_game_t g_games[PS5TM_KRAKEN_MAX];
static char                g_cache_dir[160] = "/data/krakenmount/caches";   /* cache.path of the last state that named one */
static int                 g_games_n;
static uint64_t            g_games_ms;
static int                 g_merges;                   /* the running one is 0.6.3 or later (ps5tm_kraken_merges_fakelib) */
static int                 g_games_flying;             /* one ask at a time: the others wait for its answer (audit 17.11.2026) */
static pthread_cond_t      g_games_cv = PTHREAD_COND_INITIALIZER;

/* Kraken Mount 0.4.0 lists the games installed on the console too (kind "installed", /user/app and the M.2 drive). It never mounts, rebuilds
   or deletes them (it refuses with "an installed game: uninstall it from the console's menu"); the app's page Spiele shows them already. They
   are taken out of its answer here, so the page KrakenMount, the duplicate warning (mounters.c) and the delete check see Kraken Mount's own
   sources only. The number taken out, for the page. */
static int
kr_drop_installed(cJSON *k) {
  cJSON *games = k ? cJSON_GetObjectItem(k, "games") : NULL;
  if(!cJSON_IsArray(games)) return 0;
  int dropped = 0;
  for(int i = cJSON_GetArraySize(games) - 1; i >= 0; i--) {
    const cJSON *g = cJSON_GetArrayItem(games, i), *kd = cJSON_GetObjectItem(g, "kind"), *t = cJSON_GetObjectItem(g, "title_id");
    if(cJSON_IsString(kd) && !strcmp(kd->valuestring, "installed")) { cJSON_DeleteItemFromArray(games, i); dropped++; }
    /* From 0.5.0 on a PS4 base .pkg it cannot fake-install is a card of its own (status "package", install_only): a package for the console's
       installer, not a game it plays. Like an installed one it is no source of a title here; not counted (it is not on the console). */
    else if(cJSON_IsTrue(cJSON_GetObjectItem(g, "install_only"))) cJSON_DeleteItemFromArray(games, i);
    /* The app's own tiles (FAKE86921, FAKE86922): Kraken Mount registers them like any homebrew in /data/homebrew while it has ShadowMountPlus's
       folders. They are the app, never a game of its page: no "delete", no "rebuild", no duplicate warning (review 28.11.2026). Not counted. */
    else if(cJSON_IsString(t) && ps5tm_is_own_tile(t->valuestring)) cJSON_DeleteItemFromArray(games, i);
  }
  return dropped;
}

static int kr_version_at_least(const char *v, int a, int b, int c);

/* The games out of a parsed /api/state into the small copy (the page's own ask hands it over, so the library does not ask Kraken Mount again
   a moment later). 1 when stored. */
static int
store_games(const cJSON *k, uint64_t now) {
  const cJSON *games = k ? cJSON_GetObjectItem(k, "games") : NULL, *g;
  ps5tm_kraken_game_t *tmp = calloc(PS5TM_KRAKEN_MAX, sizeof(*tmp));     /* 120 KB: not on a thread's stack */
  if(!tmp) return 0;
  int n = 0;
  cJSON_ArrayForEach(g, games) {
    if(n >= PS5TM_KRAKEN_MAX) {
      static int warned;                               /* once: the page asks every 5 s */
      if(!warned) {
        warned = 1;
        PS5TM_WARN("kraken_games", "Kraken Mount meldet mehr als %d Spiele; die weiteren fehlen in der Warnliste für doppelt eingehängte Titel.", PS5TM_KRAKEN_MAX);
      }
      break;
    }
    const cJSON *t = cJSON_GetObjectItem(g, "title_id"), *nm = cJSON_GetObjectItem(g, "title_name"),
                *p = cJSON_GetObjectItem(g, "path"), *kd = cJSON_GetObjectItem(g, "kind"), *bp = cJSON_GetObjectItem(g, "backport"),
                *im = cJSON_GetObjectItem(g, "image"), *stt = cJSON_GetObjectItem(g, "status");
    if(!cJSON_IsString(t) || !valid_tid(t->valuestring)) continue;
    ps5tm_kraken_game_t *e = &tmp[n++];
    memset(e, 0, sizeof(*e));
    snprintf(e->title_id, sizeof(e->title_id), "%s", t->valuestring);
    snprintf(e->name, sizeof(e->name), "%s", cJSON_IsString(nm) ? nm->valuestring : "");
    snprintf(e->path, sizeof(e->path), "%s", cJSON_IsString(p) ? p->valuestring : "");
    snprintf(e->kind, sizeof(e->kind), "%s", kr_file_kind(kd) ? "pkg" : "folder");
    snprintf(e->backport, sizeof(e->backport), "%s", cJSON_IsString(bp) ? bp->valuestring : "");   /* null: none applied */
    snprintf(e->image, sizeof(e->image), "%s", cJSON_IsString(im) ? im->valuestring : "");          /* null or absent (before 0.4.2): no image game */
    e->duplicate = cJSON_IsString(stt) && !strcmp(stt->valuestring, "duplicate");
  }
  const cJSON *kv = k ? cJSON_GetObjectItem(k, "version") : NULL;
  const int merges = cJSON_IsString(kv) && kr_version_at_least(kv->valuestring, 0, 6, 3);
  /* where the caches lie: an absolute path without "..", else the last one stays */
  const cJSON *cache = k ? cJSON_GetObjectItem(k, "cache") : NULL, *cp = cache ? cJSON_GetObjectItem(cache, "path") : NULL;
  char cdir[sizeof(g_cache_dir)] = "";
  if(cp && cJSON_IsString(cp) && cp->valuestring[0] == '/' && !strstr(cp->valuestring, "..") && strlen(cp->valuestring) < sizeof(cdir))
    snprintf(cdir, sizeof(cdir), "%s", cp->valuestring);
  for(size_t l = strlen(cdir); l > 1 && cdir[l - 1] == '/'; l--) cdir[l - 1] = 0;
  pthread_mutex_lock(&g_lock);
  if(g_games_ms && now < g_games_ms) {
    /* a newer answer is stored already (the page's state came in while this ask was under way): the older one does not overwrite it
       (audit 26.11.2026) */
    pthread_mutex_unlock(&g_lock);
    free(tmp);
    return 0;
  }
  if(cdir[0]) memcpy(g_cache_dir, cdir, sizeof(cdir));
  memcpy(g_games, tmp, sizeof(g_games[0]) * (size_t)n);
  g_games_n = n;
  g_games_ms = now;
  g_merges = merges;
  pthread_mutex_unlock(&g_lock);
  free(tmp);
  return 1;
}

int
ps5tm_kraken_games(ps5tm_kraken_game_t *out, int max) {
  pthread_mutex_lock(&g_lock);
  for(;;) {
    uint64_t now = ps5tm_mono_ms();
    int fresh = g_games_ms && now - g_games_ms < (g_games_n > 0 ? 10000u : 5000u);
    if(fresh) break;
    if(g_games_flying) { pthread_cond_wait(&g_games_cv, &g_lock); continue; }       /* somebody asks already: wait for the answer */
    g_games_flying = 1;
    pthread_mutex_unlock(&g_lock);
    unsigned char *body = NULL;
    size_t bn = 0;
    int st = kr_http("GET", "/api/state", NULL, 0, 1500, &body, &bn);
    cJSON *k = (st == 200 && body) ? cJSON_Parse((char *)body) : NULL;
    free(body);
    kr_drop_installed(k);
    if(st == 200 || st == LHTTP_NO_ANSWER || st == LHTTP_TOO_BIG) pending_clear();      /* it is there: the start with the app went through */
    if(st == LHTTP_NO_ANSWER || st == LHTTP_TOO_BIG) {
      /* It listens and is busy (a scan, a rebuild): what was known stays - the mark "KrakenMount" and the warning for titles two mounters want
         must not flicker away for seconds (audit 17.11.2026). The next ask waits for the usual time. */
      pthread_mutex_lock(&g_lock);
      g_games_ms = ps5tm_mono_ms();
      pthread_mutex_unlock(&g_lock);
    } else {
      store_games(k, now);                             /* without a parsed state (switched off): the list is empty, the next ask waits 5 s */
    }
    cJSON_Delete(k);
    pthread_mutex_lock(&g_lock);
    g_games_flying = 0;
    pthread_cond_broadcast(&g_games_cv);
    break;
  }
  int n = g_games_n < max ? g_games_n : max;
  memcpy(out, g_games, sizeof(out[0]) * (size_t)n);
  pthread_mutex_unlock(&g_lock);
  return n;
}

/* Does the running Kraken Mount put the fakelib of a game and that of its backport folder together (0.6.3 on, as ShadowMountPlus 1.7beta14
   does: the backport's file wins)? From the last list, never asking. 0 while it does not run. */
int
ps5tm_kraken_merges_fakelib(void) {
  pthread_mutex_lock(&g_lock);
  const int yes = g_merges;
  pthread_mutex_unlock(&g_lock);
  return yes;
}

void
ps5tm_kraken_cache_dir(char *out, size_t n) {
  pthread_mutex_lock(&g_lock);
  snprintf(out, n, "%s", g_cache_dir);
  pthread_mutex_unlock(&g_lock);
}

int
ps5tm_kraken_icon(const char *id, unsigned char **png, size_t *len) {
  *png = NULL;
  *len = 0;
  if(!valid_tid(id)) return -1;
  char path[40];
  snprintf(path, sizeof path, "/icon/%s", id);
  unsigned char *b = NULL;
  size_t n = 0;
  int st = kr_http("GET", path, NULL, 0, 4000, &b, &n);
  if(st != 200 || !b || n < 8 || memcmp(b, "\x89PNG", 4)) { free(b); return -1; }
  *png = b;
  *len = n;
  return 0;
}

/* ------------------------------------------------------------------ no tile of its own */

/* Kraken Mount puts a home-screen tile of its own (KRKN00001, for its web page) at every start. Here the page KrakenMount is the
   way in, as the page "PS4 PKG von USB" was for PS4Mount, so when THIS app starts it there is to be no tile (user, 13.11.2026). The
   program leaves the title's folder alone when /user/app/KRKN00001 exists and its own marker (/data/krakenmount/tile.ok) does not
   (register.rs ensure_tile), so before the start a plain empty file takes the place of the folder. Only for the start (user, 03.12.2026:
   people who start Kraken Mount on its own want their tile): the file goes again KR_TILE_RELEASE_S seconds after the start and at the next
   start of the app (tilekeep.c), and a tile that exists is left as it is. */
#define KR_TILE_ID      "KRKN00001"
#define KR_TILE_RELEASE_S 150   /* up to 0.4.3 it waited for kstuff first, then registered (0.4.4 only probes it, sooner): well beyond that the empty file is taken away */

static void
keep_tile_away(void) {
  ps5tm_tile_keep_away(KR_TILE_ID, "Kraken Mount");
}

/* ------------------------------------------------------------------ search folders */

/* Kraken Mount searches /data/homebrew, /data/etaHEN/games and the roots of the drives by itself, where ShadowMountPlus searches too:
   every game folder there would be registered twice. The app therefore gives it folders of its own, Kraken-Games on the internal storage
   and on each drive (user, 13.11.2026: "getrennte Ordner, beide laufen"), and writes them into its config when there is none yet.
   An existing config is not changed (the page of Kraken Mount on port 8097 changes it), with one exception: the app's own list under the
   folder's old name FPKG-Games is moved to Kraken-Games, together with the folders (migrate_folders, 27.11.2026). A drive that is not
   there costs nothing. */
/* Since 12.12.2026 the app's copy reads its settings from a file of its own (tools/patch_kraken.py renames "config.toml" in the program): a
   Kraken Mount sent on its own keeps config.toml, and the app's list (Kraken-Games only) no longer keeps that one from homebrew, where the
   app's tiles are (wish of the user: such a copy starts the app too). split_config moves the settings once. */
#define KR_CONFIG      PS5TM_KRAKEN_DATA "/appcfg.toml"
#define KR_CONFIG_SOLO PS5TM_KRAKEN_DATA "/config.toml"
#define KR_FPKG_FOLDER PS5TM_KRAKEN_GAMES

static int make_dir(const char *p);

/* Writes `text` as Kraken Mount's config: into a file of its own and renamed, so that a full disk or a power cut never leaves half a config
   behind (audit 15.11.2026). 0 when done. */
static int
write_config_at(const char *path, const char *text, size_t len) {
  char tmp[96];
  snprintf(tmp, sizeof tmp, "%s.tmp", path);
  FILE *f = fopen(tmp, "wb");                           /* by length: what was read is written back byte for byte (review 28.11.2026) */
  if(!f) { PS5TM_WARN("kraken_config", "%s ließ sich nicht anlegen: %s", path, strerror(errno)); return -1; }
  int ok = fwrite(text, 1, len, f) == len;
  ok = (fflush(f) == 0) && ok;
  if(ok) fsync(fileno(f));
  ok = (fclose(f) == 0) && ok;
  if(!ok || rename(tmp, path) != 0) {
    PS5TM_WARN("kraken_config", "%s ließ sich nicht schreiben: %s", path, strerror(errno));
    unlink(tmp);
    return -1;
  }
  return 0;
}

static int
write_config(const char *text, size_t len) {
  return write_config_at(KR_CONFIG, text, len);
}

/* One old folder <base>/FPKG-Games becomes <base>/Kraken-Games (krakenmig.h); a drive being ejected is not touched (at the next start). */
static void
migrate_folder(const char *base) {
  char from[64];
  snprintf(from, sizeof from, "%s/%s", base, PS5TM_KRAKEN_GAMES_OLD);
  const int tok = ps5tm_drive_enter(from);
  if(tok == 0) return;
  ps5tm_krmig_folder_t r;
  ps5tm_krmig_folder(base, &r);
  ps5tm_drive_leave(tok);
  switch(r.state) {
  case PS5TM_KRMIG_RENAMED:
    PS5TM_INFO("kraken_folder_renamed", "Ordner %s in %s umbenannt.", from, PS5TM_KRAKEN_GAMES);
    break;
  case PS5TM_KRMIG_MERGED:
    PS5TM_INFO("kraken_folder_renamed", "Inhalt von %s nach %s/%s verschoben (%u Einträge), der leere alte Ordner ist weg.", from, base, PS5TM_KRAKEN_GAMES, r.moved);
    break;
  case PS5TM_KRMIG_PARTLY:
    if(r.kept)
      PS5TM_WARN("kraken_folder_rename", "%s: %u Einträge nach %s verschoben, %u blieben (der Name ist dort schon vergeben, zum Beispiel %s).",
                 from, r.moved, PS5TM_KRAKEN_GAMES, r.kept, r.first_kept[0] ? r.first_kept : "?");
    else
      PS5TM_WARN("kraken_folder_rename", "%s: %u Einträge nach %s verschoben, der alte Ordner ließ sich noch nicht entfernen (%s). Beim nächsten Einschalten noch einmal.",
                 from, r.moved, PS5TM_KRAKEN_GAMES, strerror(r.err));
    break;
  case PS5TM_KRMIG_FAILED:
    PS5TM_WARN("kraken_folder_rename", "%s ließ sich nicht in %s umbenennen: %s", from, PS5TM_KRAKEN_GAMES, strerror(r.err));
    break;
  case PS5TM_KRMIG_NOT_DIR:
    PS5TM_WARN("kraken_folder_rename", "%s bleibt: %s/%s ist kein Ordner.", from, base, PS5TM_KRAKEN_GAMES);
    break;
  default:
    break;
  }
}

/* FPKG-Games -> Kraken-Games (krakenmig.h; user, 27.11.2026: "Ordner umbenennen"), right before the app starts Kraken Mount: its own list in the
   config under the old name is rewritten, and the folders on the internal storage and on the drives there now are renamed; with the new list (or no
   config yet, which seed_config then writes) the folders are renamed too, so a drive that was not there last time follows at the next start. A list
   changed by hand is left alone, and so are its folders. */
/* Is it safe to rename now? Kraken Mount must really be gone (alive: the answer of its /api/state; anything but "nothing listens" may be a
   program that is there and busy), none of its image mounts may be left (they outlive a stop, and their records name the old paths), no game
   may run (one of its own would, after a crash of Kraken Mount, still read from the old folder) and no job of the app may work (a copy or a
   conversion into the folder would lose its path). Otherwise it waits for the next start (review 28.11.2026). */
/* 1 only when the connection to Kraken Mount's port is refused: nothing listens. lhttp's -1 also stands for a full backlog, a failed socket or
   an answer that is no HTTP, and a program that hangs must not have its folders renamed under it (review 28.11.2026). */
/* 1 refused, 2 taken, 0 not known (no socket, no answer within 2 s). */
static int
port_state(int port) {
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if(fd < 0) return 0;
  struct sockaddr_in sa;
  memset(&sa, 0, sizeof sa);
  sa.sin_family = AF_INET;
  sa.sin_port = htons((uint16_t)port);
  sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  /* non-blocking with a 2-s wait: SO_SNDTIMEO does not bound connect(), and a full backlog is retried by the kernel for over a minute (review
     28.11.2026) */
  const int fl = fcntl(fd, F_GETFL, 0);
  if(fl < 0 || fcntl(fd, F_SETFL, fl | O_NONBLOCK) != 0) { close(fd); return 0; }
  int state = 0;
  if(connect(fd, (struct sockaddr *)&sa, sizeof sa) != 0) {
    if(errno == ECONNREFUSED) state = 1;
    else if(errno == EINPROGRESS) {
      struct pollfd pf = { fd, POLLOUT, 0 };
      int err = 0;
      socklen_t el = sizeof err;
      if(poll(&pf, 1, 2000) == 1 && getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) == 0) state = err == ECONNREFUSED ? 1 : err == 0 ? 2 : 0;
    }
  } else state = 2;
  close(fd);
  return state;
}

static int
port_refused(void) {
  return port_state(KR_PORT) == 1;
}

/* The Kraken Mount that runs is the app's copy: only that one listens on 18097 (patch_smp_port; a copy sent by hand answers ShadowMountPlus's
   API on 10101). The app changes the search folders of its own copy only, never those of a copy sent on its own (12.12.2026). 1 the app's
   copy, 0 another one (18097 refused), -1 not known (no answer within 2 s): then nothing is changed and nothing called "solo" until the next
   look (review 13.12.2026: a slow answer counted as a copy sent on its own). */
static int
kr_app_copy(void) {
  const int st = port_state(18097);
  return st == 2 ? 1 : st == 1 ? 0 : -1;
}

static int
migrate_safe(int alive) {
  if(alive != -1 || !port_refused()) return 0;
  char why[160];
  if(ps5tm_any_job_running(why, sizeof why)) return 0;
  /* A game: the kernel says it where it can (it does not count the app's own tiles: "Einschalten" is pressed from one); else only a fresh reading
     that says "kein Spiel" counts as none, as smphold.c takes it (a probe switched off or stuck, a title without a name: a game may run) */
  if(ps5tm_procmgr_appinfo_ready()) {
    char t[16] = { 0 };
    if(ps5tm_procmgr_game_title(0, t, sizeof(t)) == 0 && t[0]) return 0;
    /* "none" is also what a process table that could not be read gives: a fresh reading that names a game counts too */
    ps5tm_gamestate_t gs;
    ps5tm_gamestate_get(&gs);
    if(ps5tm_gamestate_measured() && ps5tm_gamestate_age_ms() <= 15000 && gs.title_id[0]) return 0;
  } else {
    if(!ps5tm_gamestate_measured() || ps5tm_gamestate_age_ms() > 15000) return 0;
    ps5tm_gamestate_t gs;
    ps5tm_gamestate_get(&gs);
    if(gs.title_id[0] || !gs.state || strcmp(gs.state, "kein Spiel") != 0) return 0;
  }
  /* An image Kraken Mount still holds out of an old folder (its mounts outlive a stop; /data/krakenmount/images/<name> = "<unit>\n<image>"):
     the folder under it is not renamed. A mount of an image that lies elsewhere does not matter; a record that cannot be read counts as held. */
  int count = getfsstat(NULL, 0, MNT_NOWAIT);
  if(count < 0) return 0;
  if(count == 0) return 1;
  struct statfs *list = malloc(sizeof(*list) * (size_t)(count + 16));
  if(!list) return 0;
  count = getfsstat(list, (long)(sizeof(*list) * (size_t)(count + 16)), MNT_NOWAIT);
  int held = count < 0;
  for(int i = 0; i < count && !held; i++) {
    /* Anything mounted out of an old folder (a game of Kraken Mount, also a homebrew one without a PPSA/CUSA id, is put into its sandbox
       by a nullfs of its folder while it runs): held (review 28.11.2026). */
    const char *from = list[i].f_mntfromname, *hit = strstr(from, "/" PS5TM_KRAKEN_GAMES_OLD);
    if(hit && (hit[sizeof(PS5TM_KRAKEN_GAMES_OLD)] == '/' || hit[sizeof(PS5TM_KRAKEN_GAMES_OLD)] == 0)) { held = 1; break; }
    const char *on = list[i].f_mntonname;
    if(strncmp(on, "/mnt/krakenmount/", 17) || !on[17] || strchr(on + 17, '/')) continue;
    char rec[sizeof(PS5TM_KRAKEN_DATA "/images/") + sizeof(list[0].f_mntonname)], buf[1100];
    snprintf(rec, sizeof rec, PS5TM_KRAKEN_DATA "/images/%s", on + 17);
    int fd = open(rec, O_RDONLY | O_NONBLOCK);
    ssize_t got = fd >= 0 ? read(fd, buf, sizeof(buf) - 1) : -1;
    if(fd >= 0) close(fd);
    if(got <= 0) { held = 1; break; }
    buf[got] = 0;
    held = strstr(buf, "/" PS5TM_KRAKEN_GAMES_OLD "/") != NULL;
  }
  free(list);
  return !held;
}

static void
migrate_folders(int alive) {
  /* a config that is there and cannot be read says nothing: the folders stay (review 28.11.2026: it used to count as "no config") */
  struct stat cst;
  const int sr = stat(KR_CONFIG, &cst);
  if(sr != 0 && errno != ENOENT) return;
  const int have_cfg = sr == 0 && cst.st_size > 0;
  unsigned char *raw = NULL;
  size_t len = 0;
  int kind = PS5TM_KRMIG_CFG_NEW;                        /* no config (or an empty one): seed_config writes the new list */
  if(have_cfg) {
    if(read_file(KR_CONFIG, &raw, &len, 256 * 1024) != 0) return;
    if(memchr(raw, 0, len)) { free(raw); return; }     /* no text: nothing is rewritten, nothing renamed */
    char *out = NULL;
    kind = ps5tm_krmig_config((const char *)raw, len, &out);
    if(kind != PS5TM_KRMIG_CFG_OTHER && !migrate_safe(alive)) {
      static int said;
      if(kind == PS5TM_KRMIG_CFG_OLD && !said++)
        PS5TM_INFO("kraken_folder_wait", "Der Ordner %s wird erst umbenannt, wenn kein Spiel und kein Auftrag läuft und Kraken Mount kein Abbild mehr hält.", PS5TM_KRAKEN_GAMES_OLD);
      free(out);
      free(raw);
      return;
    }
    if(kind == PS5TM_KRMIG_CFG_OLD) {
      if(out && write_config(out, strlen(out)) == 0)
        PS5TM_INFO("kraken_config", "Suchordner von Kraken Mount umgestellt: %s heißt jetzt %s.", PS5TM_KRAKEN_GAMES_OLD, PS5TM_KRAKEN_GAMES);
      else
        kind = PS5TM_KRMIG_CFG_OTHER;                   /* the list still names the old folders: they stay */
    }
    free(out);
    free(raw);
  } else if(!migrate_safe(alive)) {
    return;
  }
  if(kind == PS5TM_KRMIG_CFG_OTHER) return;
  migrate_folder("/data");
  for(int i = 0; i < 8; i++) { char b[16]; snprintf(b, sizeof b, "/mnt/usb%d", i); migrate_folder(b); }
  for(int i = 0; i < 2; i++) { char b[16]; snprintf(b, sizeof b, "/mnt/ext%d", i); migrate_folder(b); }
}

int
ps5tm_kraken_config_old(void) {
  unsigned char *raw = NULL;
  size_t len = 0;
  if(read_file(KR_CONFIG, &raw, &len, 256 * 1024) != 0) return 0;
  const int kind = ps5tm_krmig_config((const char *)raw, len, NULL);
  free(raw);
  return kind == PS5TM_KRMIG_CFG_OLD;
}

static void
seed_config(void) {
  struct stat st;
  if(stat(KR_CONFIG, &st) == 0 && st.st_size > 0) return; /* an empty one is the rest of an interrupted write: written anew */
  make_dir(PS5TM_KRAKEN_DATA);
  make_dir("/data/" KR_FPKG_FOLDER);
  char line[640], buf[900];
  if(ps5tm_krmig_scanpath(KR_FPKG_FOLDER, line, sizeof line) != 0) return;
  if(snprintf(buf, sizeof buf, "# search folders set by the app (page KrakenMount); ShadowMountPlus does not search them\n%s\n", line) >= (int)sizeof buf) return;
  if(write_config(buf, strlen(buf)) != 0) return;
  PS5TM_INFO("kraken_config", "Suchordner für Kraken Mount angelegt: /data/%s und %s auf den Laufwerken.", KR_FPKG_FOLDER, KR_FPKG_FOLDER);
  /* A Kraken Mount sent on its own later reads config.toml: without one it searches its defaults (homebrew, etaHEN/games, the drives), which
     are not Kraken-Games. It gets both, so it plays these games and starts the app's tiles (12.12.2026). One that is there stays. */
  struct stat ss;
  if(stat(KR_CONFIG_SOLO, &ss) == 0 || errno != ENOENT) return;
  char *all = malloc(4096), *txt = malloc(4300);
  if(all && txt && ps5tm_krmig_scanpath_list(KR_FPKG_FOLDER, 1, all, 4096) == 0 &&
     snprintf(txt, 4300, "# search folders set by the app for a Kraken Mount sent on its own (the app's copy reads appcfg.toml)\n%s\n", all) < 4300 &&
     write_config_at(KR_CONFIG_SOLO, txt, strlen(txt)) == 0)
    PS5TM_INFO("kraken_config_solo", "config.toml für ein einzeln gesendetes Kraken Mount angelegt: Kraken-Games, homebrew und etaHEN/games.");
  free(all);
  free(txt);
}

/* Once (12.12.2026): the app's copy reads appcfg.toml, a copy sent on its own config.toml (patch_config). Only while nothing listens on Kraken
   Mount's port: a copy that runs (an older one of the app, from before an update, reads config.toml) keeps its file. config.toml becomes
   appcfg.toml when there is none yet, then the app's list in config.toml (Kraken-Games only, which kept such a copy from homebrew) becomes the
   list with homebrew, etaHEN/games and the drives (krakenmig.h ps5tm_krmig_solo). A list changed by hand stays in both. */
/* The boot thread and a start ("Einschalten" in the first seconds after the app started) both write the settings files over the same temporary
   names: one at a time (review 14.12.2026: a rename could fail, or seed_config could write the default list over the moved settings). */
static pthread_mutex_t g_cfg_mu = PTHREAD_MUTEX_INITIALIZER;

static void
split_config(void) {
  unsigned char *raw = NULL;
  size_t len = 0;
  if(read_file(KR_CONFIG_SOLO, &raw, &len, 256 * 1024) != 0) return;
  if(!len || memchr(raw, 0, len)) { free(raw); return; }
  struct stat st;
  if(stat(KR_CONFIG, &st) != 0 && errno == ENOENT) {
    if(write_config((const char *)raw, len) != 0) { free(raw); return; }   /* without the copy the app's list stays where it is */
    PS5TM_INFO("kraken_config", "Die Einstellungen von Kraken Mount in der App stehen jetzt in appcfg.toml (übernommen aus config.toml).");
  }
  /* Copying into appcfg.toml only reads config.toml and may happen at any time; rewriting config.toml waits until nothing listens on Kraken
     Mount's port (review 13.12.2026: the copy waited too, and seed_config then made a fresh appcfg.toml that never took the person's settings) */
  if(!port_refused()) { free(raw); return; }
  char *out = NULL;
  /* Not while the app's own list still names FPKG-Games (review 13.12.2026): the folders are renamed only when the app starts Kraken Mount
     (migrate_folders); a list with Kraken-Games written now would lose the games of a copy sent by hand. That copy keeps its old list until then,
     and the next start of the app does it with the folders renamed. */
  if(!ps5tm_kraken_config_old() &&
     ps5tm_krmig_solo((const char *)raw, len, &out) == 1 && out && write_config_at(KR_CONFIG_SOLO, out, strlen(out)) == 0)
    PS5TM_INFO("kraken_config_solo", "config.toml: Ein einzeln gesendetes Kraken Mount sucht jetzt auch in homebrew und etaHEN/games (dort liegen die "
               "Kacheln der App) und weiter in Kraken-Games.");
  free(out);
  free(raw);
}

static int
make_dir(const char *p);

/* Writes n bytes to `path` over a temporary file outside Kraken Mount's ampr folder: everything in that folder goes into the games' fakelib. */
static int
put_ampr(const char *path, const uint8_t *d, size_t n) {
  static const char tmp[] = PS5TM_KRAKEN_DATA "/ampr-from-app.tmp";
  int rc = ps5tm_put_lib_file(tmp, d, n);
  if(!rc && rename(tmp, path) != 0) { rc = errno ? errno : EIO; unlink(tmp); }
  return rc;
}

/* Before Kraken Mount is sent: the newest AMPR EMU NG of the app goes into its folder, unless a build of the person's own or a newer one is there
   (krakenampr.h). Kraken Mount brings an older build and fetches a newer one only with a network (wish of the user, 10.12.2026). */
static void
seed_ampr(void) {
  uint8_t *ours = NULL;
  size_t on = 0;
  char ver[24] = "";
  if(ps5tm_amprlib_ng_data(&ours, &on, ver, sizeof ver) != 0) return;
  struct stat st;
  const int exists = stat(KR_AMPR, &st) == 0;
  unsigned char *cur = NULL, *mark = NULL;
  size_t cn = 0, mn = 0;
  /* a file that is there and cannot be read says nothing: it stays */
  if((!exists && errno != ENOENT) || (exists && read_file(KR_AMPR, &cur, &cn, KR_AMPR_MAX) != 0)) { free(ours); return; }
  if(read_file(KR_AMPR_MARK, &mark, &mn, 256) == 0) mark[mn] = 0;           /* read_file leaves room for it */
  const uint32_t our_crc = libdeflate_crc32(0, ours, on);
  const int what = ps5tm_krampr_decide(exists, cn, exists ? libdeflate_crc32(0, cur, cn) : 0, (const char *)mark, ver, on, our_crc);
  free(cur);
  free(mark);
  if(what != PS5TM_KRAMPR_KEEP) {
    int rc = 0;
    if(what == PS5TM_KRAMPR_WRITE) {
      make_dir(PS5TM_KRAKEN_DATA);
      make_dir(KR_AMPR_DIR);
      rc = put_ampr(KR_AMPR, ours, on);
    }
    char line[64];
    if(!rc && ps5tm_krampr_mark(line, sizeof line, ver, on, our_crc) == 0) rc = put_ampr(KR_AMPR_MARK, (const uint8_t *)line, strlen(line));
    if(rc) PS5TM_WARN("kraken_ampr", "AMPR EMU NG ließ sich nicht in den Ordner von Kraken Mount legen: %s", strerror(rc));
    else if(what == PS5TM_KRAMPR_WRITE) PS5TM_INFO("kraken_ampr", "AMPR EMU NG %s in den Ordner von Kraken Mount gelegt.", ver);
  }
  free(ours);
}

/* ------------------------------------------------------------------ ShadowMountPlus's folders while it does not run */

/* Wish of the user (28.11.2026): "wenn ShadowMountPlus nicht aktiv ist bzw. nicht auf der PS5 läuft, soll Kraken Mount auch Spiele im homebrew Ordner
   oder etaHEN/games abspielen können" - automatically. Those folders are Kraken Mount's own defaults (it is made to replace ShadowMountPlus and waits
   at its start while one runs; the app patched that wait away to run both, each with folders of its own). So the app adds them to its own list
   (krakenmig.h ps5tm_krmig_root) only while no process "shadowmountplus.elf" runs, and only once none has run for KR_SMP_GONE_MS: a ShadowMountPlus
   of the autostart comes up a little after the app. When one starts, they are taken out at the next look (KR_SMP_LOOK_SEC). Kraken Mount reads
   its config at every scan pass, and POST /api/settings saves it and scans at once: no restart. A list changed by hand on its page is never
   touched, and every start of Kraken Mount by the app begins with the list without them (smp_folders_reset), so that a start of the console never
   has both search there. Games Kraken Mount registered from there stay registered when ShadowMountPlus comes back (the same tile, ShadowMountPlus
   takes it over); Kraken Mount itself takes its layers of them off /system_ex/app and releases the images it mounted as soon as the folders leave
   its list (seen on the Pro, 28.11.2026: ShadowMountPlus started 09:54:32, all of it let go at 09:54:33). */
#define KR_SMP_PROCESS   "shadowmountplus.elf"
#define KR_SMP_GONE_MS   60000u
#define KR_SMP_LOOK_SEC  5
#define KR_SMP_TILES_MS  60000u                  /* ShadowMountPlus's tiles: looked after once a minute, first a minute after Kraken Mount's start */
#define KR_SMP_CHECK_MS  30000u                  /* while Kraken Mount's list is as wanted: one look at it every 30 s (it may have been restarted) */

enum { KR_LIST_UNKNOWN = 0, KR_LIST_APP, KR_LIST_APP_SMP, KR_LIST_OLD, KR_LIST_HAND, KR_LIST_DEFAULT, KR_LIST_SOLO };

static int      g_smp_runs = -1;                 /* the last look: 1 a process "shadowmountplus.elf" runs, 0 none, -1 not looked yet */
static uint64_t g_smp_gone_ms;                   /* since when none runs (with g_smp_runs 0) */
static int      g_smp_recheck;                   /* the app (re)started Kraken Mount: look at its list at once */
static int      g_smp_list_kind;                 /* the list kind at the watcher's last look (KR_LIST_*) */
static uint64_t g_smp_back_ms;                   /* when the watcher took ShadowMountPlus's folders out again (0: never) */

/* What Kraken Mount's settings (GET /api/settings) say it searches: the app's own list with or without ShadowMountPlus's folders, the app's list under
   the old name, another list (changed by hand on its page, or empty = its defaults), or nothing known (no answer). */
static int
classify_list(const cJSON *set) {
  const cJSON *sp = set ? cJSON_GetObjectItem(set, "scanpath") : NULL;
  if(!cJSON_IsArray(sp)) return KR_LIST_UNKNOWN;
  const int n = cJSON_GetArraySize(sp);
  if(n == 0) return KR_LIST_DEFAULT;                    /* its own defaults: ShadowMountPlus's folders anyway (the page's folder line says so) */
  int app = n == ps5tm_krmig_roots_n(0), smp = n == ps5tm_krmig_roots_n(1), old = app;
  for(int i = 0; i < n && (app || smp || old); i++) {
    const cJSON *p = cJSON_GetArrayItem(sp, i);
    if(!cJSON_IsString(p)) return KR_LIST_HAND;
    char want[64];
    if(app && (ps5tm_krmig_root(PS5TM_KRAKEN_GAMES, 0, i, want, sizeof want) || strcmp(want, p->valuestring))) app = 0;
    if(smp && (ps5tm_krmig_root(PS5TM_KRAKEN_GAMES, 1, i, want, sizeof want) || strcmp(want, p->valuestring))) smp = 0;
    if(old && (ps5tm_krmig_root(PS5TM_KRAKEN_GAMES_OLD, 0, i, want, sizeof want) || strcmp(want, p->valuestring))) old = 0;
  }
  return app ? KR_LIST_APP : smp ? KR_LIST_APP_SMP : old ? KR_LIST_OLD : KR_LIST_HAND;
}

/* One look at the process table. A table that cannot be read changes nothing. */
static void
smp_look(void) {
  const int pid = ps5tm_procmgr_pid_by_name(KR_SMP_PROCESS);
  /* A copy loaded under another process name is still found when it answered on its port in the last minute (smp.c asks whenever a page or a
     job needs it; no question is sent from here). A process table that cannot be read changes nothing (review 28.11.2026). */
  const int answered = ps5tm_smp_answered_recently(60000);
  const uint64_t now = ps5tm_mono_ms();
  pthread_mutex_lock(&g_lock);
  if(pid >= 0 || answered) {
    g_smp_runs = 1;
    g_smp_gone_ms = 0;
  } else if(pid == -1) {
    if(g_smp_runs != 0) g_smp_gone_ms = now;
    g_smp_runs = 0;
  }
  pthread_mutex_unlock(&g_lock);
}

/* 1: ShadowMountPlus's folders belong into the list now, 0: they do not, -1: the list stays as it is (not looked yet, or none has run for less than
   KR_SMP_GONE_MS; *in_ms then says how long that still is). */
static int
smp_folders_wanted(uint64_t *in_ms) {
  pthread_mutex_lock(&g_lock);
  const int runs = g_smp_runs;
  const uint64_t gone = g_smp_gone_ms;
  pthread_mutex_unlock(&g_lock);
  if(in_ms) *in_ms = 0;
  if(runs == 1) return 0;
  if(runs != 0) return -1;
  const uint64_t for_ms = ps5tm_mono_ms() - gone;
  if(for_ms >= KR_SMP_GONE_MS) return 1;
  if(in_ms) *in_ms = KR_SMP_GONE_MS - for_ms;
  return -1;
}

/* Puts the wanted list into Kraken Mount's settings when its list is the app's own and differs. The list kind after the look (KR_LIST_*). */
static int
smp_folders_apply(int want) {
  unsigned char *body = NULL;
  size_t n = 0;
  int st = kr_http("GET", "/api/settings", NULL, 0, 2000, &body, &n);
  cJSON *set = (st == 200 && body) ? cJSON_Parse((char *)body) : NULL;
  free(body);
  const int list = classify_list(set);
  cJSON_Delete(set);
  if(want < 0 || (list != KR_LIST_APP && list != KR_LIST_APP_SMP) || (list == KR_LIST_APP_SMP) == (want == 1)) return list;
  /* a Kraken Mount sent on its own reads config.toml, which the app gives the full list: never changed from here (12.12.2026) */
  const int mine = kr_app_copy();
  if(mine == 0) return KR_LIST_SOLO;
  if(mine < 0) return list;                      /* not known now: the next look decides */
  cJSON *b = cJSON_CreateObject();
  cJSON *arr = b ? cJSON_AddArrayToObject(b, "scanpath") : NULL;
  for(int i = 0; arr && i < ps5tm_krmig_roots_n(want); i++) {
    char r[64];
    if(ps5tm_krmig_root(PS5TM_KRAKEN_GAMES, want, i, r, sizeof r) == 0) cJSON_AddItemToArray(arr, cJSON_CreateString(r));
  }
  char *txt = arr && cJSON_GetArraySize(arr) == ps5tm_krmig_roots_n(want) ? cJSON_PrintUnformatted(b) : NULL;
  cJSON_Delete(b);
  if(!txt) return list;
  st = kr_http("POST", "/api/settings", txt, strlen(txt), 5000, NULL, NULL);
  free(txt);
  if(st == 204 || st == 200) {
    if(!want) {
      pthread_mutex_lock(&g_lock);
      g_smp_back_ms = ps5tm_mono_ms();
      pthread_mutex_unlock(&g_lock);
    }
    if(want) PS5TM_INFO("kraken_smp_folders", "ShadowMountPlus läuft nicht: Kraken Mount sucht jetzt auch in homebrew und etaHEN/games (intern, USB, M.2).");
    else PS5TM_INFO("kraken_smp_folders", "ShadowMountPlus läuft: Kraken Mount sucht wieder nur in Kraken-Games; homebrew und etaHEN/games gehören ShadowMountPlus.");
    return want ? KR_LIST_APP_SMP : KR_LIST_APP;
  }
  static uint64_t warned_ms;
  const uint64_t now = ps5tm_mono_ms();
  if(!warned_ms || now - warned_ms > 600000u) {         /* once in ten minutes: it is tried every few seconds */
    warned_ms = now;
    if(want) PS5TM_WARN("kraken_smp_folders", "Die Suchordner von Kraken Mount ließen sich nicht um homebrew und etaHEN/games ergänzen (Antwort %d).", st);
    else PS5TM_WARN("kraken_smp_folders", "Die Suchordner von Kraken Mount ließen sich nicht auf Kraken-Games zurückstellen (Antwort %d).", st);
  }
  return list;
}

typedef struct { struct statfs *list; int count; } kr_mounts_t;

/* Is the source of a stamp gone? (ps5tm_krsmp_gone_fn) What Kraken Mount has mounted is there, and nothing looks into it; a path on a drive goes
   through the gate. */
static int
kr_source_gone(const char *source, void *ctx) {
  const kr_mounts_t *m = ctx;
  if(!strncmp(source, "/mnt/krakenmount/", 17))
    for(int i = 0; i < m->count; i++) {
      const size_t n = strlen(m->list[i].f_mntonname);
      if(n > 17 && !strncmp(source, m->list[i].f_mntonname, n) && (source[n] == 0 || source[n] == '/')) return 0;
    }
  const int tok = ps5tm_drive_enter(source);
  if(tok == 0) return -1;
  struct stat st;
  const int gone = lstat(source, &st) == 0 ? 0 : (errno == ENOENT || errno == ENOTDIR) ? 1 : -1;
  ps5tm_drive_leave(tok);
  return gone;
}

/* A stamp of one of the app's tiles that would not go (krakensmp.h). Asked again at every look while ShadowMountPlus runs beside it:
   said every ten minutes at most. */
static void
own_tile_left(const char *tile, int eno) {
  static int64_t said_s;
  const int64_t now = (int64_t)(ps5tm_now_ms() / 1000);
  const int64_t was = __atomic_load_n(&said_s, __ATOMIC_RELAXED);
  if(was && now - was < 600) return;
  __atomic_store_n(&said_s, now, __ATOMIC_RELAXED);
  PS5TM_WARN("kraken_own_tile_stamp", "Kraken Mount: Der Eintrag für die Kachel %s ließ sich nicht entfernen (%s). Bitte die Kachel schließen, bevor Kraken Mount läuft.", tile, strerror(eno));
}

/* The app's tiles out of Kraken Mount's list (krakensmp.h ps5tm_krsmp_own_tiles, 19.12.2026): before every start by the app, and while
   ShadowMountPlus runs beside it (a start the app does not make then finds none either). Kraken Mount 0.6.1 no longer takes over a /app0 it did not mount
   itself (quer3q/kraken-mount#182, from this project), which was what powered the console off. This stays for the older ones: one that still runs after an
   update of the app, and one fetched or sent by hand. */
static void
own_tiles_keep(void) {
  char dir[sizeof(g_cache_dir)], names[64];
  ps5tm_kraken_cache_dir(dir, sizeof dir);
  if(ps5tm_krsmp_own_tiles(dir, names, sizeof names))
    PS5TM_INFO("kraken_own_tiles", "Einträge von Kraken Mount für die Kacheln der App entfernt (%s). Sonst übernimmt es eine offene Kachel beim Start und hängt beim Schließen ihren Programmordner aus; die Konsole schaltete sich dabei ab.", names);
}

/* ShadowMountPlus runs beside the app's Kraken Mount: the stamps of games Kraken Mount had while ShadowMountPlus did not run go, before it takes
   those games for deleted and removes ShadowMountPlus's tiles (krakensmp.h, 17.12.2026). */
static void
smp_tiles_keep(void) {
  if(kr_app_copy() != 1) return;                         /* one sent on its own waits while ShadowMountPlus runs */
  own_tiles_keep();
  kr_mounts_t m = { NULL, getfsstat(NULL, 0, MNT_NOWAIT) };
  if(m.count <= 0 || !(m.list = malloc(sizeof(*m.list) * (size_t)(m.count + 16)))) return;
  m.count = getfsstat(m.list, (long)(sizeof(*m.list) * (size_t)(m.count + 16)), MNT_NOWAIT);
  if(m.count > 0) {
    char dir[sizeof(g_cache_dir)], names[400];
    ps5tm_kraken_cache_dir(dir, sizeof dir);
    const int n = ps5tm_krsmp_release(dir, "/user/app", kr_source_gone, &m, names, sizeof names);
    if(n) PS5TM_INFO("kraken_smp_tiles", "ShadowMountPlus läuft: alte Einträge von Kraken Mount entfernt, damit es die Kacheln dieser Spiele nicht vom Startbildschirm nimmt: %d (%s).", n, names);
  }
  free(m.list);
}

/* "0.6.0" is at least a.b.c (a version that cannot be read is not) */
static int
kr_version_at_least(const char *v, int a, int b, int c) {
  int x = 0, y = 0, z = 0;
  if(!v || sscanf(v, "%d.%d.%d", &x, &y, &z) < 2) return 0;
  return x != a ? x > a : y != b ? y > b : z >= c;
}

/* NTFS drives and a Kraken Mount sent by hand (19.12.2026). Kraken Mount 0.6.0 and later mount NTFS sticks with a driver of their own. The
   app's copy has that switched off (patch_ntfs); one sent by hand (its port 8097 answers, the app's 18097 does not, kr_app_copy) has not, and
   then the file manager leaves its NTFS drives to it (ntfsvol.c ps5tm_ntfs_yield): two drivers writing one stick can break its file system. Its
   version is asked once per run and again every minute; in the first 20 s after the app started its own copy nothing changes (18097 may not
   listen yet). Called by the watcher every few seconds. */
static void
ntfs_foreign_look(void) {
  static int yielding;
  static char ver[24];
  static uint64_t ver_ms;
  const uint64_t now = ps5tm_mono_ms();
  pthread_mutex_lock(&g_lock);
  const int own_start = g_started_ms && now - g_started_ms < 20000;
  pthread_mutex_unlock(&g_lock);
  if(own_start) return;
  /* 1 one sent by hand that mounts NTFS, 0 none such, -1 not known. Only what is known changes anything: "no answer within 2 s" stood for
     "it is gone" before, and a Kraken Mount busy with a scan got the sticks taken up again beside it, writable, until the next look
     (review 22.12.2026; port_state and kr_app_copy say themselves that no answer is not "off"). */
  int foreign;
  const int taken = port_state(KR_PORT), app = taken == 2 ? kr_app_copy() : 0;
  if(taken == 1 || (taken == 2 && app == 1)) {    /* nothing listens there, or it is the app's own copy */
    foreign = 0;
    ver[0] = 0;
  } else if(taken != 2 || app < 0) {
    foreign = -1;
  } else {
    int st = 1;
    if(!ver[0] || now - ver_ms >= 60000u) {
      char v[24];
      st = ps5tm_kraken_running_version(v, sizeof v);
      if(st == 1) { snprintf(ver, sizeof ver, "%s", v[0] ? v : "?"); ver_ms = now; }   /* no version: older than 0.5.0, no NTFS ("?") */
    }
    /* it listens and gave no answer that can be read: with a version known from before, that one still counts (asked again at the next
       look); busy with its first scan and no version known yet: taken as one with NTFS, the safe side; else not known */
    foreign = st == 1 || ver[0] ? kr_version_at_least(ver, 0, 6, 0) : st == -2 ? 1 : -1;
  }
  if(foreign < 0) return;
  /* The job that writes is stopped after the drives are refused to new steps too: only before it, a job that became
     visible between the two calls kept writing until the next look (review 22.12.2026; start_job asks ps5tm_ntfs_yielding for the
     same reason). A job writing to an NTFS drive stops at once (a copy off one reads to its end): the stick is mostly free before the
     other program mounts it, seen 17 s after this look on the Slim (19.12.2026). */
  /* Asked twice: the yield can wait for a drive that is being mounted, and the job already seen must not write that long. */
  if(foreign) (void)ps5tm_filemgr_ntfs_taken();
  if(foreign || yielding) ps5tm_ntfs_yield(foreign);
  if(foreign) (void)ps5tm_filemgr_ntfs_taken();
  yielding = foreign;
}

static void *
smp_watch_thread(void *arg) {
  (void)arg;
  int last_want = -2, last_list = KR_LIST_UNKNOWN;
  uint64_t checked_ms = 0, up_ms = 0, tiles_ms = 0;
  for(;;) {
    smp_look();
    const int want = smp_folders_wanted(NULL);
    pthread_mutex_lock(&g_lock);
    const int recheck = g_smp_recheck;
    g_smp_recheck = 0;
    pthread_mutex_unlock(&g_lock);
    const uint64_t now = ps5tm_mono_ms();
    /* Kraken Mount is asked when something changed, while it did not answer (off: refused at once), and every 30 s otherwise */
    if(want >= 0 && (want != last_want || recheck || last_list == KR_LIST_UNKNOWN || now - checked_ms >= KR_SMP_CHECK_MS)) {
      last_list = smp_folders_apply(want);
      checked_ms = now;
      /* the app's own list, and still not the wanted one (the POST failed or Kraken Mount was busy): again at the next look, not in 30 s - while
         ShadowMountPlus runs, both would search the same folders meanwhile (review 28.11.2026) */
      if((last_list == KR_LIST_APP || last_list == KR_LIST_APP_SMP) && (last_list == KR_LIST_APP_SMP) != (want == 1)) checked_ms = 0;
      pthread_mutex_lock(&g_lock);
      g_smp_list_kind = last_list;
      pthread_mutex_unlock(&g_lock);
    }
    last_want = want;
    /* Only once Kraken Mount has answered for a minute: it mounts its images at its start, and before that every one of them looks gone. Its own
       timer runs 300 s from its first full pass, so this comes in time (17.12.2026). */
    if(recheck || last_list == KR_LIST_UNKNOWN) up_ms = 0;
    if(last_list != KR_LIST_UNKNOWN && !up_ms) up_ms = now;
    if(want == 0 && up_ms && now - up_ms >= KR_SMP_TILES_MS && (!tiles_ms || now - tiles_ms >= KR_SMP_TILES_MS)) {
      tiles_ms = now;
      smp_tiles_keep();
    }
    ntfs_foreign_look();                                 /* NTFS sticks and a Kraken Mount sent by hand (19.12.2026) */
    sleep(KR_SMP_LOOK_SEC);
  }
  return NULL;
}

/* Every start of Kraken Mount by the app begins without ShadowMountPlus's folders (it does not run here: the start looked); the watcher adds them
   once none has run for long enough. Only the app's own list is changed. */
static void
smp_folders_reset(void) {
  pthread_mutex_lock(&g_lock);
  g_smp_recheck = 1;
  pthread_mutex_unlock(&g_lock);
  /* only when nothing listens on its port: a Kraken Mount that hangs or answers too much may still save its config (review 28.11.2026) */
  if(!port_refused()) return;
  unsigned char *raw = NULL;
  size_t len = 0;
  if(read_file(KR_CONFIG, &raw, &len, 256 * 1024) != 0) return;
  char *from = malloc(2048), *to = malloc(1024), *out = NULL;
  if(!memchr(raw, 0, len) && from && to && ps5tm_krmig_scanpath_list(PS5TM_KRAKEN_GAMES, 1, from, 2048) == 0 &&
     ps5tm_krmig_scanpath_list(PS5TM_KRAKEN_GAMES, 0, to, 1024) == 0 && ps5tm_krmig_swap((const char *)raw, len, from, to, &out) == 1 && out &&
     write_config(out, strlen(out)) == 0)
    PS5TM_INFO("kraken_smp_folders", "Kraken Mount startet zuerst nur mit Kraken-Games; homebrew und etaHEN/games bekommt es, wenn ShadowMountPlus eine Minute lang nicht läuft.");
  free(out);
  free(from);
  free(to);
  free(raw);
}

int
ps5tm_kraken_smp_handover(void) {
  pthread_mutex_lock(&g_lock);
  const int yes = (g_smp_runs == 1 && g_smp_list_kind == KR_LIST_APP_SMP) || (g_smp_back_ms && ps5tm_mono_ms() - g_smp_back_ms < 60000u);
  pthread_mutex_unlock(&g_lock);
  return yes;
}

/* For the page: whether ShadowMountPlus runs and what Kraken Mount's list is (its settings as the page's own ask got them). */
static void
add_smp_folders(cJSON *o, const cJSON *set) {
  cJSON *sf = cJSON_AddObjectToObject(o, "smp_folders");
  if(!sf) return;
  pthread_mutex_lock(&g_lock);
  const int runs = g_smp_runs;
  pthread_mutex_unlock(&g_lock);
  uint64_t in_ms = 0;
  const int want = smp_folders_wanted(&in_ms);
  int list = classify_list(set);
  /* a copy sent on its own with the list the app gave config.toml: not the app's to change, the page says nothing about handing folders over */
  if(set && (list == KR_LIST_APP || list == KR_LIST_APP_SMP) && kr_app_copy() == 0) list = KR_LIST_SOLO;
  static const char *const names[] = { "unknown", "app", "app_smp", "old", "hand", "default", "solo" };
  cJSON_AddStringToObject(sf, "smp", runs == 1 ? "running" : runs == 0 ? "gone" : "unknown");
  cJSON_AddStringToObject(sf, "list", names[list]);
  cJSON_AddBoolToObject(sf, "active", list == KR_LIST_APP_SMP);
  if(runs == 0 && want < 0 && list == KR_LIST_APP) cJSON_AddNumberToObject(sf, "in_s", (double)((in_ms + 999) / 1000));
}

/* ------------------------------------------------------------------ actions */

/* by_person: the button "Einschalten" (it also takes the "off" marker away: wanted on, the next start of the app starts it, too); 0: the start with the app,
   which respects the marker up to the moment before it sends (audit 17.11.2026: it used to take the marker away itself and so overrode a "Ausschalten" given in
   the first seconds). */
static int
start_kraken(char *msg, size_t n, int by_person) {
  if(by_person) kr_set_on(1);
  int alive = kr_http("GET", "/api/state", NULL, 0, 1500, NULL, NULL);
  if(alive == 200) {
    pthread_mutex_lock(&g_lock);
    const int stopping = g_quit_ms && ps5tm_mono_ms() - g_quit_ms < KR_QUIT_WINDOW_MS;
    pthread_mutex_unlock(&g_lock);
    if(stopping) { snprintf(msg, n, "Kraken Mount wird gerade beendet. Bitte in einigen Sekunden wieder einschalten."); return 409; }
    snprintf(msg, n, "Kraken Mount läuft schon.");
    return 409;
  }
  /* It listens but does not answer: it is busy (a scan, a drive that hangs), not gone. A second copy would only send the first one away. */
  if(alive == LHTTP_NO_ANSWER) { snprintf(msg, n, "Kraken Mount antwortet gerade nicht (es arbeitet vermutlich). Bitte gleich noch einmal versuchen."); return 409; }
  pthread_mutex_lock(&g_lock);
  uint64_t now = ps5tm_mono_ms();
  int again = g_started_ms && now - g_started_ms < 15000;
  if(!again) { g_started_ms = now; g_quit_ms = 0; }
  pthread_mutex_unlock(&g_lock);
  if(again) { snprintf(msg, n, "Kraken Mount wird gerade gestartet. Das dauert einige Sekunden."); return 409; }
  keep_tile_away();
  pthread_mutex_lock(&g_cfg_mu);
  split_config();                                        /* its own settings file, config.toml for a copy sent on its own (12.12.2026) */
  smp_folders_reset();                                   /* without ShadowMountPlus's folders at first (28.11.2026) */
  migrate_folders(alive);                                /* FPKG-Games -> Kraken-Games, while it does not run (27.11.2026) */
  seed_config();
  pthread_mutex_unlock(&g_cfg_mu);
  seed_ampr();                                           /* its AMPR EMU NG: the app's newest (10.12.2026) */
  own_tiles_keep();                                      /* the app's tiles are never its games: it does not take an open one over (19.12.2026) */
  unsigned char *elf = NULL;
  size_t elf_len = 0;
  char fv[48];
  fetched_version(fv, sizeof fv);
  const char *which = KR_EMBEDDED_VERSION;
  if(fv[0] && read_file(KR_ELF, &elf, &elf_len, KR_ELF_MAX) == 0 && elf_ok(elf, elf_len)) {
    which = fv;
    /* A copy fetched by an older app lacks the changes that came later (the fan device since 0.4.3): all four are made again here, in memory
       before it is sent. Each finds nothing the second time, so a copy that has them already stays as it is (audit 30.11.2026). */
    const int p1 = patch_smp_wait(elf, elf_len), p2 = patch_self_update(elf, elf_len), p3 = patch_smp_port(elf, elf_len), p4 = patch_fan(elf, elf_len);
    const int p5 = patch_config(elf, elf_len), p6 = patch_ntfs(elf, elf_len);
    if(p1 || p2 || p3 || p4 || p5 || p6)
      PS5TM_INFO("kraken_patch", "Kraken Mount %s aus dem Ordner der App: beim Start noch %d Änderung(en) nachgeholt (Prozessname %d, Update-Abfrage %d, Port %d, Lüfter %d, Einstellungsdatei %d, NTFS %d).",
                 fv, p1 + p2 + p3 + p4 + p5 + p6, p1, p2, p3, p4, p5, p6);
    /* a copy whose settings file the app cannot move would read config.toml again, and a copy sent by hand would lose homebrew (12.12.2026) */
    if(!has_text(elf, elf_len, KR_CONFIG_TEXT)) {
      PS5TM_WARN("kraken_config", "Kraken Mount %s legt seine Einstellungen anders ab, als die App es kennt: Sie startet die eingebaute Fassung %s.", fv, KR_EMBEDDED_VERSION);
      free(elf);
      elf = NULL;
      which = KR_EMBEDDED_VERSION;
    } else if(ntfs_unpatched(elf, elf_len)) {
      /* it would write to NTFS sticks beside the app's file manager (19.12.2026) */
      PS5TM_WARN("kraken_ntfs_unpatched", "Kraken Mount %s erkennt NTFS-Laufwerke anders, als die App es kennt: Sie startet die eingebaute Fassung %s.", fv, KR_EMBEDDED_VERSION);
      free(elf);
      elf = NULL;
      which = KR_EMBEDDED_VERSION;
    }
  } else { free(elf); elf = NULL; }
  if(!elf) {
    elf = ps5tm_blob_inflate(ps5tm_kraken, ps5tm_kraken_len, ps5tm_kraken_raw_len, &elf_len);
    if(!elf) {
      pthread_mutex_lock(&g_lock); g_started_ms = 0; pthread_mutex_unlock(&g_lock);
      ps5tm_tile_release(KR_TILE_ID);                    /* no start, no blocker file */
      snprintf(msg, n, "Kraken Mount ließ sich nicht entpacken (zu wenig Speicher).");
      return 500;
    }
  }
  if(!by_person) {
    /* The last look at the "off" marker, under the lock the "stop" of the page takes it under: from here on a "stop" is told that the start is under way. */
    pthread_mutex_lock(&g_lock);
    if(!kr_is_on()) {
      g_started_ms = 0;
      pthread_mutex_unlock(&g_lock);
      free(elf);
      ps5tm_tile_release(KR_TILE_ID);                    /* no start, no blocker file */
      snprintf(msg, n, "Kraken Mount wurde ausgeschaltet, bevor die App es gesendet hat.");
      return 409;
    }
    g_boot_sending = 1;
    pthread_mutex_unlock(&g_lock);
    pending_write(which);
  }
  const char *why = NULL;
  /* No label for it in the process list: from 0.4.5 on it names its process "kraken-mount.elf" itself, and every copy sent from here is at least
     the embedded one. A naming job would take the next new "payload.elf" for it instead (Dump Forge, sent a moment later). */
  int rc = ps5tm_loader_inject_mem(elf, (unsigned long)elf_len, &why);
  free(elf);
  if(!by_person) { pthread_mutex_lock(&g_lock); g_boot_sending = 0; if(rc == 0) g_boot_sent_ms = ps5tm_mono_ms(); pthread_mutex_unlock(&g_lock); }
  if(rc != 0) {
    pthread_mutex_lock(&g_lock); g_started_ms = 0; pthread_mutex_unlock(&g_lock);
    if(!by_person) pending_clear();
    ps5tm_tile_release(KR_TILE_ID);                      /* no start, no blocker file */
    snprintf(msg, n, "%s", why ? why : "Kraken Mount ließ sich nicht senden.");
    return 502;
  }
  PS5TM_INFO("kraken_start", "Kraken Mount %s an den Payload-Lader gesendet.", which);
  ps5tm_tile_release_later(KR_TILE_ID, KR_TILE_RELEASE_S);   /* it has made (or left) its tile by then; started on its own later it makes the tile (03.12.2026) */
  if(which == fv) {
    char *ver = strdup(fv);
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 128 * 1024);
    if(!ver || pthread_create(&th, &at, watch_fetched_start, ver) != 0) free(ver);
    pthread_attr_destroy(&at);
  }
  snprintf(msg, n, "Kraken Mount %s wird gestartet. Das dauert einige Sekunden.", which);
  return 200;
}

static int
stop_kraken(char *msg, size_t n) {
  int st = kr_http("POST", "/api/quit", "shutdown", 8, 5000, NULL, NULL);
  if(st == 204 || st == 200) {
    kr_set_on(0);                                          /* switched off in the page: the app does not start it again with itself */
    pthread_mutex_lock(&g_lock);
    g_quit_ms = ps5tm_mono_ms();
    pthread_mutex_unlock(&g_lock);
    snprintf(msg, n, "Kraken Mount wird beendet.");
    PS5TM_INFO("kraken_stop", "Kraken Mount beendet (Seite KrakenMount).");
    return 200;
  }
  /* 409: a game runs, or (from 0.4.0) an install of its own runs or waits, or (from 0.4.4) a job of its Files tab runs.
     Kraken Mount counts an open tile of the app as a running game (seen 03.12.2026 with the fullscreen app): "a game runs"
     would send the person looking for a game that is not there. */
  if(st == 409) {
    char tile[16], game[16];
    if(ps5tm_procmgr_own_tile_running(tile, sizeof(tile)) && ps5tm_procmgr_game_title(0, game, sizeof(game)) != 0) {
      if(!strcmp(tile, PS5TM_BROWSER_TITLE_ID) || !strcmp(tile, "PPSA86922"))
        snprintf(msg, n, "Kraken Mount hält die offene Browser-Kachel für ein laufendes Spiel und lässt sich nicht beenden, solange sie offen ist. Browser-Kachel schließen und Kraken Mount am Handy oder PC in der Weboberfläche beenden.");
      else
        snprintf(msg, n, "Kraken Mount hält die offene Vollbild-App für ein laufendes Spiel und lässt sich nicht beenden, solange sie offen ist. Vollbild-App schließen und Kraken Mount am Handy oder PC in der Weboberfläche beenden.");
    } else {
      snprintf(msg, n, "Ein Spiel läuft gerade, oder Kraken Mount installiert ein Spiel oder arbeitet an Dateien (Reiter „Files“). Es lässt sich erst danach beenden.");
    }
    return 409;
  }
  if(st == LHTTP_NO_ANSWER) { snprintf(msg, n, "Kraken Mount antwortet gerade nicht (es arbeitet vermutlich). Bitte gleich noch einmal versuchen."); return 409; }
  if(st < 0) {
    pthread_mutex_lock(&g_lock);
    kr_set_on(0);
    int pending = g_boot_pending;                          /* switched off while the app was still waiting to start it: that is what the person asked for */
    /* ... but the start is at the loader right now, or was sent a few seconds ago and Kraken Mount is not listening yet (the same 20 s the page says "starts" for) */
    int sending = g_boot_sending || (g_boot_sent_ms && ps5tm_mono_ms() - g_boot_sent_ms < 20000);
    g_boot_pending = 0;
    pthread_mutex_unlock(&g_lock);
    if(sending) {
      snprintf(msg, n, "Kraken Mount wird gerade mit der App gesendet und startet noch. Ab dem nächsten Start der App bleibt es aus; zum Beenden den Schalter in einigen Sekunden noch einmal ausschalten.");
      return 409;
    }
    if(pending) { snprintf(msg, n, "Kraken Mount wird nicht mit der App gestartet."); return 200; }
    snprintf(msg, n, "Kraken Mount läuft nicht.");
    return 409;
  }
  snprintf(msg, n, "Kraken Mount hat das Beenden abgelehnt (%d).", st);
  return 502;
}

/* Is there a game with this title id and this path in Kraken Mount's list? Then the delete may go on. */
static int
game_known(const char *id, const char *path) {
  unsigned char *body = NULL;
  size_t bn = 0;
  int st = kr_http("GET", "/api/state", NULL, 0, 3000, &body, &bn);
  cJSON *k = (st == 200 && body) ? cJSON_Parse((char *)body) : NULL;
  free(body);
  kr_drop_installed(k);                                    /* an installed game is never deleted from here (Kraken Mount refuses it too) */
  int found = 0;
  const cJSON *games = k ? cJSON_GetObjectItem(k, "games") : NULL, *g;
  cJSON_ArrayForEach(g, games) {
    const cJSON *t = cJSON_GetObjectItem(g, "title_id"), *p = cJSON_GetObjectItem(g, "path");
    if(cJSON_IsString(t) && cJSON_IsString(p) && !strcmp(t->valuestring, id) && !strcmp(p->valuestring, path)) { found = 1; break; }
  }
  cJSON_Delete(k);
  return found;
}

static int
simple_post(const char *path, const char *body, const char *ok_msg, char *msg, size_t n) {
  unsigned char *reply = NULL;
  size_t rn = 0;
  int st = kr_http("POST", path, body, body ? strlen(body) : 0, 20000, &reply, &rn);
  int rc;
  if(st == 204 || st == 200) { snprintf(msg, n, "%s", ok_msg); rc = 200; }
  /* A delete of a big game folder takes longer than the time: Kraken Mount is not gone, it is working. */
  else if(st == LHTTP_NO_ANSWER) { snprintf(msg, n, "Keine Antwort in der Frist: Kraken Mount arbeitet vermutlich noch. Bitte später in der Liste nachsehen."); rc = 409; }
  else if(st < 0) { snprintf(msg, n, "Kraken Mount läuft nicht."); rc = 409; }
  else {
    /* Kraken Mount's own reason, when it gave one (a short line of text) */
    char why[160] = "";
    if(reply && rn && rn < sizeof why) {
      snprintf(why, sizeof why, "%s", (char *)reply);
      for(char *c = why; *c; c++) if((unsigned char)*c < 0x20) *c = ' ';
    }
    if(st == 404) snprintf(msg, n, "Kraken Mount kennt dieses Spiel nicht (mehr).");
    else if(st == 409) snprintf(msg, n, "Kraken Mount kann das gerade nicht: Es arbeitet oder ein Spiel läuft.%s%s", why[0] ? " " : "", why);
    else snprintf(msg, n, "Kraken Mount hat das abgelehnt (%d)%s%s.", st, why[0] ? ": " : "", why);
    rc = st == 404 ? 404 : st == 409 ? 409 : 502;
  }
  free(reply);
  return rc;
}

/* The hand-over of old PS4Mount games (ps4old.c, 13.12.2026): 1 when Kraken Mount answers, its version in out ("" when it does not say);
   -2 when it listens and does not answer in time (busy with a scan: running, not off; review 13.12.2026); 0 when nothing answers. */
int
ps5tm_kraken_running_version(char *out, size_t n) {
  if(out && n) out[0] = 0;
  unsigned char *body = NULL;
  size_t len = 0;
  const int st = kr_http("GET", "/api/state", NULL, 0, 2000, &body, &len);
  if(st != 200) {
    free(body);
    return st == LHTTP_NO_ANSWER ? -2 : 0;
  }
  cJSON *k = body ? cJSON_ParseWithLength((const char *)body, len) : NULL;
  const cJSON *v = cJSON_GetObjectItem(k, "version");
  if(out && n && cJSON_IsString(v)) snprintf(out, n, "%s", v->valuestring);
  cJSON_Delete(k);
  free(body);
  return 1;
}

int
ps5tm_kraken_alive(void) {
  return ps5tm_kraken_running_version(NULL, 0) != 0;     /* busy is running too */
}

int
ps5tm_kraken_rescan(void) {
  char m[200];
  return simple_post("/api/rescan", NULL, "", m, sizeof m) == 200 ? 0 : -1;
}

/* ------------------------------------------------------------------ a game of Kraken Mount deleted from the page Spiele (28.11.2026) */

/* The page Spiele used to delete a game of Kraken Mount as an installed one: the console uninstalled the tile, the data stayed, and Kraken Mount
   (0.4.2) registered the title again at its next pass. gamedelete.c asks here instead, and Kraken Mount deletes it as its own page does (unmount,
   source, tile, cache). */

/* GET /api/state for a delete: the parsed answer, or NULL and *how -1 when nothing listens (switched off), -2 when it listens and does not answer
   in time or answers something unreadable: busy with a scan or a rebuild. "Busy" used to read as "off" (review 28.11.2026). */
static cJSON *
state_for_delete(int *how) {
  unsigned char *body = NULL;
  size_t bn = 0;
  const int st = kr_http("GET", "/api/state", NULL, 0, 5000, &body, &bn);
  cJSON *k = (st == 200 && body) ? cJSON_Parse((char *)body) : NULL;
  free(body);
  if(cJSON_IsObject(k)) { *how = 1; return k; }
  cJSON_Delete(k);
  *how = st == -1 && port_refused() ? -1 : -2;
  return NULL;
}

static void
entry_from(const cJSON *g, const char *tid, ps5tm_kraken_entry_t *out) {
  const cJSON *nm = cJSON_GetObjectItem(g, "title_name"), *p = cJSON_GetObjectItem(g, "path"), *kd = cJSON_GetObjectItem(g, "kind"),
              *im = cJSON_GetObjectItem(g, "image");
  snprintf(out->title_id, sizeof(out->title_id), "%s", tid);
  snprintf(out->name, sizeof(out->name), "%s", cJSON_IsString(nm) ? nm->valuestring : "");
  const char *path = cJSON_IsString(p) ? p->valuestring : "", *image = cJSON_IsString(im) ? im->valuestring : "";
  /* Kraken Mount's own page takes a path up to 1000 bytes; a longer one is not cut here, it is named too long (review 28.11.2026: a cut path
     never matched its list again) */
  out->too_long = strlen(path) >= 1000 || strlen(image) >= 1000;
  snprintf(out->path, sizeof(out->path), "%s", out->too_long ? "" : path);
  snprintf(out->image, sizeof(out->image), "%s", out->too_long ? "" : image);
  snprintf(out->kind, sizeof(out->kind), "%s", kr_file_kind(kd) ? "pkg" : "folder");
}

/* Kraken Mount's entry of this title (not a duplicate, not an installed game, not one of the app's tiles), asked afresh: 1 found, 0 it answers and
   does not list it, -1 switched off, -2 busy. */
int
ps5tm_kraken_game_of(const char *tid, ps5tm_kraken_entry_t *out) {
  memset(out, 0, sizeof(*out));
  if(!valid_tid(tid)) return 0;
  int how = 0;
  cJSON *k = state_for_delete(&how);
  if(!k) return how;
  kr_drop_installed(k);
  int found = 0;
  const cJSON *games = cJSON_GetObjectItem(k, "games"), *g;
  cJSON_ArrayForEach(g, games) {
    const cJSON *t = cJSON_GetObjectItem(g, "title_id"), *p = cJSON_GetObjectItem(g, "path"), *stt = cJSON_GetObjectItem(g, "status");
    if(!cJSON_IsString(t) || strcmp(t->valuestring, tid) || !cJSON_IsString(p) || !p->valuestring[0]) continue;
    if(cJSON_IsString(stt) && !strcmp(stt->valuestring, "duplicate")) continue;     /* the copy it does not play */
    entry_from(g, tid, out);
    found = 1;
    break;
  }
  cJSON_Delete(k);
  return found;
}

/* Is this file or folder (src) a source of the title in Kraken Mount's list - the one it plays or a duplicate? 1 and kpath = the path its list
   names (for an image: the folder in its mount), which its delete takes; 0 no; -1 switched off; -2 busy; -3 named with a path too long. For the
   original of a game after a copy
   or a conversion (gamedelete.c run_orig), while Kraken Mount has ShadowMountPlus's folders (review 28.11.2026). */
int
ps5tm_kraken_find_source(const char *tid, const char *src, char *kpath, size_t n) {
  kpath[0] = 0;
  if(!valid_tid(tid) || !src || !src[0]) return 0;
  int how = 0;
  cJSON *k = state_for_delete(&how);
  if(!k) return how;
  kr_drop_installed(k);
  int found = 0;
  const cJSON *games = cJSON_GetObjectItem(k, "games"), *g;
  cJSON_ArrayForEach(g, games) {
    const cJSON *t = cJSON_GetObjectItem(g, "title_id"), *p = cJSON_GetObjectItem(g, "path"), *im = cJSON_GetObjectItem(g, "image");
    if(!cJSON_IsString(t) || strcmp(t->valuestring, tid) || !cJSON_IsString(p) || !p->valuestring[0]) continue;
    if(strcmp(p->valuestring, src) && !(cJSON_IsString(im) && !strcmp(im->valuestring, src))) continue;
    if(strlen(p->valuestring) < n) { snprintf(kpath, n, "%s", p->valuestring); found = 1; }
    else found = -3;                                     /* named, but its path does not fit: not deleted by guess */
    break;
  }
  cJSON_Delete(k);
  return found;
}

/* Kraken Mount deletes the title (POST /api/delete/<TID>, body = the path its list names: for an image game the folder in its mount; a duplicate's
   path deletes only that copy). It answers when it is done; a big folder takes a while, so the wait is long. 200 when deleted; else an HTTP-like
   code and msg. */
int
ps5tm_kraken_delete_game(const char *tid, const char *path, char *msg, size_t n) {
  msg[0] = 0;
  if(!valid_tid(tid) || !path || !path[0] || strlen(path) > 1000) { snprintf(msg, n, "Titel-ID oder Pfad fehlen."); return 400; }
  int how = 0;
  cJSON *k = state_for_delete(&how);
  if(!k) {
    if(how == -1) snprintf(msg, n, "Kraken Mount läuft nicht. Es wurde nichts gelöscht.");
    else snprintf(msg, n, "Kraken Mount antwortet gerade nicht (es sucht oder baut auf). Bitte gleich noch einmal versuchen.");
    return 409;
  }
  kr_drop_installed(k);                                    /* an installed game or one of the app's tiles is never deleted from here */
  int known = 0;
  const cJSON *games = cJSON_GetObjectItem(k, "games"), *g;
  cJSON_ArrayForEach(g, games) {
    const cJSON *t = cJSON_GetObjectItem(g, "title_id"), *p = cJSON_GetObjectItem(g, "path");
    if(cJSON_IsString(t) && cJSON_IsString(p) && !strcmp(t->valuestring, tid) && !strcmp(p->valuestring, path)) { known = 1; break; }
  }
  cJSON_Delete(k);
  if(!known) { snprintf(msg, n, "Kraken Mount führt das Spiel nicht (mehr) so. Es wurde nichts gelöscht."); return 409; }
  char route[40];
  snprintf(route, sizeof route, "/api/delete/%s", tid);
  unsigned char *reply = NULL;
  size_t rn = 0;
  const int st = kr_http("POST", route, path, strlen(path), 30 * 60 * 1000, &reply, &rn);
  char why[160] = "";
  if(reply && rn && rn < sizeof why) {
    snprintf(why, sizeof why, "%s", (char *)reply);
    for(char *c = why; *c; c++) if((unsigned char)*c < 0x20) *c = ' ';
  }
  free(reply);
  if(st == 204 || st == 200) { PS5TM_INFO("kraken_delete", "Spiel %s über Kraken Mount gelöscht: %s", tid, path); return 200; }
  /* no answer in time, an answer cut off or too long, a connection that broke while it worked: what happened is not known (review 28.11.2026) */
  if(st == LHTTP_NO_ANSWER || st == LHTTP_TOO_BIG) snprintf(msg, n, "Kraken Mount hat das Löschen nicht bestätigt (keine Antwort). Bitte in der Liste nachsehen, ob das Spiel weg ist.");
  else if(st < 0) snprintf(msg, n, "Kraken Mount läuft nicht. Es wurde nichts gelöscht.");
  else if(st == 409) snprintf(msg, n, "Kraken Mount kann das Spiel gerade nicht löschen (es arbeitet oder ein Spiel läuft).%s%s", why[0] ? " " : "", why);
  else snprintf(msg, n, "Kraken Mount hat das Löschen abgelehnt (%d)%s%s.", st, why[0] ? ": " : "", why);
  return st == 409 || st == LHTTP_NO_ANSWER || st == LHTTP_TOO_BIG ? 409 : 502;
}

/* The source Kraken Mount's cache stamp names for this title (<cache dir>/<TID>/.done, {"kind", "source"}), when the title is one of its own (not
   an installed game: the stamp's kind, a source in /user/app, or a copy of the title installed on the console) and the source is still there.
   1 and out filled, else 0. While Kraken Mount is off, busy or has not listed the title yet, a delete refuses then: the console's uninstall alone
   would be undone at its next pass. */
int
ps5tm_kraken_source_of(const char *tid, char *out, size_t n) {
  out[0] = 0;
  if(!valid_tid(tid)) return 0;
  struct stat st;
  char inst[64];
  /* installed on the console (as Kraken Mount's installed.rs looks): not Kraken Mount's, whatever an old stamp says (review 28.11.2026) */
  static const char *const app[] = { "/user/app/%s/app.pkg", "/mnt/ext0/user/app/%s", "/mnt/ext1/user/app/%s" };
  for(size_t i = 0; i < sizeof(app) / sizeof(app[0]); i++) {
    snprintf(inst, sizeof inst, app[i], tid);
    /* /user/app/<TID>/app.pkg as a link is Kraken Mount's own PS4 fake install (0.5.0: the nullfs of its hold dir), not an install (review 14.12.2026) */
    /* the extended storage through the drive gate: while it is ejected (or just was) nothing reads it, and it counts as not there, as it did when
       the lstat failed on the gone drive; the hold dir and the stamp below are still looked at (review of 6df3ed1d, 14.12.2026: returning 0 here
       let a delete in those 30 s take the console's own way for a Kraken Mount title, undone at its next pass) */
    const int tok = ps5tm_drive_enter(inst);
    if(tok == 0) continue;
    const int there = lstat(inst, &st) == 0 && (i != 0 || S_ISREG(st.st_mode));
    ps5tm_drive_leave(tok);
    if(there) return 0;
  }
  /* its PS4 fake install (0.5.0): the hold dir names the package by a link; its own, whether or not a stamp is there (review 14.12.2026) */
  char hold[96];
  snprintf(hold, sizeof hold, "/system_data/krakenmount/app/%s/app.pkg", tid);
  if(lstat(hold, &st) == 0) {
    char to[512];
    ssize_t k = S_ISLNK(st.st_mode) ? readlink(hold, to, sizeof to - 1) : -1;
    if(k > 0 && to[0] == '/') { to[k] = 0; snprintf(out, n, "%s", to); }
    else snprintf(out, n, "%s", hold);
    return 1;
  }
  char dir[sizeof(g_cache_dir)], stamp[sizeof(g_cache_dir) + 32];
  ps5tm_kraken_cache_dir(dir, sizeof dir);
  snprintf(stamp, sizeof stamp, "%s/%s/.done", dir, tid);
  unsigned char *raw = NULL;
  size_t len = 0;
  if(read_file(stamp, &raw, &len, 64 * 1024) != 0) return 0;
  cJSON *j = cJSON_ParseWithLength((const char *)raw, len);
  free(raw);
  const cJSON *kd = j ? cJSON_GetObjectItem(j, "kind") : NULL, *src = j ? cJSON_GetObjectItem(j, "source") : NULL;
  int ok = cJSON_IsString(src) && src->valuestring[0] == '/' && !(cJSON_IsString(kd) && !strcmp(kd->valuestring, "installed")) &&
           strncmp(src->valuestring, "/user/app/", 10);
  if(ok) {                                                  /* the source on a drive: through the gate; refused = not there, as on a gone drive */
    const int stok = ps5tm_drive_enter(src->valuestring);
    ok = stok != 0 && lstat(src->valuestring, &st) == 0;
    ps5tm_drive_leave(stok);
  }
  /* Kraken Mount gets ShadowMountPlus's folders (homebrew, etaHEN/games) only while that does not run: with ShadowMountPlus answering, an old
     stamp for a game there is a leftover, not Kraken Mount's game (Slim, 11.12.2026: a test copy in /data/homebrew could not be deleted -
     "Kraken Mount ist gerade aus" - because of a stamp from an earlier test under the same title id). Its own folder Kraken-Games stays its. */
  if(ok && !strstr(src->valuestring, "/Kraken-Games/") && ps5tm_smp_answered_recently(120000)) ok = 0;
  if(ok) snprintf(out, n, "%s", src->valuestring);
  cJSON_Delete(j);
  return ok;
}

/* After the app deleted the game at `source` (11.12.2026): Kraken Mount's stamp for the title that names exactly that source goes too, so that a
   later game under the same title id is not taken for Kraken Mount's (Slim, 11.12.2026: such a leftover stopped a delete). Only the stamp
   (.done): without it Kraken Mount builds its cache for the title again if it ever gets it; the rest of the folder is its own. */
void
ps5tm_kraken_forget_source(const char *tid, const char *source) {
  if(!valid_tid(tid) || !source || source[0] != '/') return;
  char dir[sizeof(g_cache_dir)], stamp[sizeof(g_cache_dir) + 32];
  ps5tm_kraken_cache_dir(dir, sizeof dir);
  if(!dir[0]) return;
  snprintf(stamp, sizeof stamp, "%s/%s/.done", dir, tid);
  unsigned char *raw = NULL;
  size_t len = 0;
  if(read_file(stamp, &raw, &len, 64 * 1024) != 0) return;
  cJSON *j = cJSON_ParseWithLength((const char *)raw, len);
  free(raw);
  const cJSON *src = j ? cJSON_GetObjectItem(j, "source") : NULL;
  if(cJSON_IsString(src) && !strcmp(src->valuestring, source)) {
    if(unlink(stamp) == 0) PS5TM_INFO("kraken_stamp_forget", "Kraken Mount: Eintrag zu %s (Quelle %.150s) mit dem Spiel entfernt.", tid, source);
  }
  cJSON_Delete(j);
}

/* 1 when Kraken Mount has this image file mounted now: a record /data/krakenmount/images/<name> = "<unit>\n<image>" names it and
   /mnt/krakenmount/<name> is a mount point (as usbeject.c reads them). For setting an image aside (dupimg.c), review 28.11.2026. */
int
ps5tm_kraken_image_held(const char *path) {
  return ps5tm_kraken_image_state(path) > 0;
}

/* The same question with the third answer, for whoever is about to write into the image (imgundo.c): 1 held, 0 not held, -1 not to be known - the
   list of mounts could not be read, or Kraken Mount has an image mounted whose record cannot be read, so it could be this one. Until 19.12.2026 each
   of these was "not held", and an interrupted change was taken back inside an image a game might be running from. A record that spells the path
   another way is the same file all the same (device and file number), as smp.c compares. */
int
ps5tm_kraken_image_state(const char *path) {
  if(!path || path[0] != '/') return 0;
  int count = getfsstat(NULL, 0, MNT_NOWAIT);
  if(count < 0) return -1;
  if(count == 0) return 0;
  struct statfs *list = malloc(sizeof(*list) * (size_t)(count + 16));
  if(!list) return -1;
  count = getfsstat(list, (long)(sizeof(*list) * (size_t)(count + 16)), MNT_NOWAIT);
  if(count < 0) { free(list); return -1; }
  int held = 0, unknown = 0;
  struct stat want;
  int have = -1;                                         /* -1: not asked yet (only when a record names another spelling) */
  for(int i = 0; i < count && !held; i++) {
    const char *on = list[i].f_mntonname;
    if(strncmp(on, "/mnt/krakenmount/", 17) || !on[17] || strchr(on + 17, '/')) continue;
    char rec[sizeof(PS5TM_KRAKEN_DATA "/images/") + sizeof(list[0].f_mntonname)], buf[1100];
    snprintf(rec, sizeof rec, PS5TM_KRAKEN_DATA "/images/%s", on + 17);
    int fd = open(rec, O_RDONLY | O_NONBLOCK);
    ssize_t got = fd >= 0 ? read(fd, buf, sizeof(buf) - 1) : -1;
    if(fd >= 0) close(fd);
    if(got <= 0) { unknown = 1; continue; }
    buf[got] = 0;
    char *img = strchr(buf, '\n');
    if(!img) { unknown = 1; continue; }
    img++;
    for(size_t l = strlen(img); l && (img[l - 1] == '\n' || img[l - 1] == '\r' || img[l - 1] == ' '); l--) img[l - 1] = 0;
    held = !strcmp(img, path);
    if(!held && img[0] == '/') {
      struct stat st;
      int gate = ps5tm_drive_enter(path);
      if(gate != 0) {
        if(have < 0) have = lstat(path, &want) == 0;
        ps5tm_drive_leave(gate);
      }
      gate = have > 0 ? ps5tm_drive_enter(img) : 0;
      if(gate != 0) {
        held = lstat(img, &st) == 0 && st.st_dev == want.st_dev && st.st_ino == want.st_ino;
        ps5tm_drive_leave(gate);
      }
    }
  }
  free(list);
  return held ? 1 : unknown ? -1 : 0;
}

/* ------------------------------------------------------------------ download of a newer release */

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
  r.total_ms = 3 * 60 * 1000;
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

static int
make_dir(const char *p) {
  return mkdir(p, 0777) == 0 || errno == EEXIST ? 0 : -1;
}

static int
fetch_release(char *msg, size_t n) {
  char why[300] = "";
  char *rel = NULL, *sums = NULL, *elf = NULL;
  size_t rel_n = 0, sums_n = 0, elf_n = 0;
  int rc = 502;
  cJSON *j = NULL;
  if(fetch_url("https://api.github.com/repos/quer3q/kraken-mount/releases/latest", 512 * 1024, &rel, &rel_n, why, sizeof why, "Die Release-Liste von Kraken Mount")) goto done;
  j = cJSON_Parse(rel);
  const cJSON *tag = j ? cJSON_GetObjectItem(j, "tag_name") : NULL, *assets = j ? cJSON_GetObjectItem(j, "assets") : NULL, *a;
  if(!cJSON_IsString(tag) || strlen(tag->valuestring) > 40) { snprintf(why, sizeof why, "Die Antwort von GitHub war nicht lesbar."); goto done; }
  char ver[48];
  snprintf(ver, sizeof ver, "%s", tag->valuestring[0] == 'v' ? tag->valuestring + 1 : tag->valuestring);
  for(const char *c = ver; *c; c++)
    if(!((*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || *c == '.' || *c == '-' || *c == '_')) { snprintf(why, sizeof why, "Der Versionsname der Veröffentlichung ist ungewöhnlich."); goto done; }
  char fv[48];
  fetched_version(fv, sizeof fv);
  if(!strcmp(ver, fv) || (!fv[0] && !strcmp(ver, KR_EMBEDDED_VERSION))) {
    snprintf(msg, n, "Die neueste Fassung (%s) ist schon da.", ver);
    rc = 200;
    goto done;
  }
  if(!ps5tm_krakenboot_take_fetched(ver, KR_EMBEDDED_VERSION)) {            /* not newer than what the app brings: nothing to load (audit F-251) */
    snprintf(msg, n, "Die neueste Fassung (%s) ist nicht neuer als die eingebettete (%s). Die eingebettete wird genommen.", ver, KR_EMBEDDED_VERSION);
    rc = 200;
    goto done;
  }
  {
    /* the version that was marked as not working is not loaded again and again (the marker stays until a different one comes) */
    char badv[48] = "";
    FILE *bf = fopen(KR_BAD, "r");
    if(bf) {
      if(fgets(badv, sizeof badv, bf)) {
        size_t l = strlen(badv);
        while(l && (badv[l - 1] == '\n' || badv[l - 1] == '\r' || badv[l - 1] == ' ')) badv[--l] = 0;
      }
      fclose(bf);
    }
    if(badv[0] && !strcmp(badv, ver)) {
      snprintf(msg, n, "Die neueste Fassung (%s) hat nach dem Start nicht geantwortet und wird nicht noch einmal geladen. Die eingebettete Fassung wird genommen.", ver);
      rc = 200;
      goto done;
    }
  }
  char elf_url[400] = "", sums_url[400] = "";
  cJSON_ArrayForEach(a, assets) {
    const cJSON *nm = cJSON_GetObjectItem(a, "name"), *u = cJSON_GetObjectItem(a, "browser_download_url");
    if(!cJSON_IsString(nm) || !cJSON_IsString(u) || strlen(u->valuestring) >= 400) continue;
    if(!strcmp(nm->valuestring, "kraken-mount.elf")) snprintf(elf_url, sizeof elf_url, "%s", u->valuestring);
    else if(!strcmp(nm->valuestring, "SHA256SUMS")) snprintf(sums_url, sizeof sums_url, "%s", u->valuestring);
  }
  if(!elf_url[0] || !sums_url[0]) { snprintf(why, sizeof why, "Die Veröffentlichung %s hat nicht die erwarteten Dateien.", ver); goto done; }
  if(fetch_url(sums_url, 4096, &sums, &sums_n, why, sizeof why, "SHA256SUMS")) goto done;
  char want[65] = "";
  for(const char *p = sums; *p;) {
    const char *e = strchr(p, '\n');
    size_t l = e ? (size_t)(e - p) : strlen(p);
    if(l >= 66 && strstr(p, "kraken-mount.elf") && strstr(p, "kraken-mount.elf") < p + l) {
      int ok = 1;
      for(int i = 0; i < 64; i++) if(!((p[i] >= '0' && p[i] <= '9') || (p[i] >= 'a' && p[i] <= 'f'))) ok = 0;
      if(ok) { memcpy(want, p, 64); want[64] = 0; }
    }
    if(!e) break;
    p = e + 1;
  }
  if(!want[0]) { snprintf(why, sizeof why, "In SHA256SUMS steht keine Prüfsumme für kraken-mount.elf."); goto done; }
  if(fetch_url(elf_url, KR_ELF_MAX, &elf, &elf_n, why, sizeof why, "kraken-mount.elf")) goto done;
  char got[65];
  sha_hex((const unsigned char *)elf, elf_n, got);
  if(strcmp(got, want)) { snprintf(why, sizeof why, "Die Prüfsumme von kraken-mount.elf passt nicht zu SHA256SUMS. Die Datei wurde verworfen."); goto done; }
  if(!elf_ok((const unsigned char *)elf, elf_n)) { snprintf(why, sizeof why, "kraken-mount.elf ist keine Datei von Kraken Mount."); goto done; }
  if(make_dir(KR_DIR) != 0) { snprintf(why, sizeof why, "Der Ordner %s ließ sich nicht anlegen: %s", KR_DIR, strerror(errno)); goto done; }
  int smp_places = patch_smp_wait((unsigned char *)elf, elf_n);
  if(smp_places) PS5TM_INFO("kraken_patch", "Kraken Mount %s: Prozessname von ShadowMountPlus an %d Stelle(n) geändert (kein Warten auf ShadowMountPlus).", ver, smp_places);
  int upd_places = patch_self_update((unsigned char *)elf, elf_n);
  if(upd_places) PS5TM_INFO("kraken_patch", "Kraken Mount %s: eigene Update-Abfrage an %d Stelle(n) abgeschaltet (neue Fassungen nur über die App).", ver, upd_places);
  int port_places = patch_smp_port((unsigned char *)elf, elf_n);
  if(port_places) PS5TM_INFO("kraken_patch", "Kraken Mount %s: Schnittstelle auf dem Port von ShadowMountPlus an %d Stelle(n) auf 18097 verlegt.", ver, port_places);
  /* Without that change the copy would answer on ShadowMountPlus's port, where the app talks to ShadowMountPlus, and the app would no longer
     know it as its own (kr_app_copy): such a version is not taken, as one whose settings file is not found below (review 13.12.2026; every
     version since 0.4.1 has that listener, and only the newest release is fetched). */
  else {
    snprintf(why, sizeof why, "Kraken Mount %s öffnet seine Schnittstelle anders, als die App es kennt. Die Datei wurde verworfen; die App bleibt bei %s.", ver,
             KR_EMBEDDED_VERSION);
    goto done;
  }
  int fan_places = patch_fan((unsigned char *)elf, elf_n);
  if(fan_places) PS5TM_INFO("kraken_patch", "Kraken Mount %s: eigene Lüftersteuerung an %d Stelle(n) abgeschaltet (den Lüfter regelt die App).", ver, fan_places);
  else if(has_text((const unsigned char *)elf, elf_n, "fan_on") && !has_text((const unsigned char *)elf, elf_n, "/dev/icc_faX"))
    /* a version that opens the fan in another way: said, not hidden (audit 30.11.2026) */
    PS5TM_WARN("kraken_fan_unpatched", "Kraken Mount %s hat eine eigene Lüftersteuerung, die App fand aber die Stelle zum Abschalten nicht. Den Reiter "
               "„Fan“ von Kraken Mount bitte ausgeschaltet lassen: Beide würden den Lüfter abwechselnd stellen.", ver);
  int cfg_places = patch_config((unsigned char *)elf, elf_n);
  if(cfg_places) PS5TM_INFO("kraken_patch", "Kraken Mount %s: eigene Einstellungsdatei appcfg.toml an %d Stelle(n) (config.toml bleibt einem einzeln gesendeten Kraken Mount).", ver, cfg_places);
  else { snprintf(why, sizeof why, "Kraken Mount %s legt seine Einstellungen anders ab, als die App es kennt. Die Datei wurde verworfen; die App bleibt bei %s.", ver, KR_EMBEDDED_VERSION); goto done; }
  int ntfs_places = patch_ntfs((unsigned char *)elf, elf_n);
  if(ntfs_places) PS5TM_INFO("kraken_patch", "Kraken Mount %s: eigene NTFS-Erkennung an %d Stelle(n) abgeschaltet (NTFS-Laufwerke bleiben beim Dateimanager der App).", ver, ntfs_places);
  /* two NTFS drivers writing one stick can break its file system: a version whose NTFS check is not found is not taken (19.12.2026) */
  if(ntfs_unpatched((const unsigned char *)elf, elf_n)) {
    snprintf(why, sizeof why, "Kraken Mount %s erkennt NTFS-Laufwerke anders, als die App es kennt. Die Datei wurde verworfen; die App bleibt bei %s.", ver, KR_EMBEDDED_VERSION);
    goto done;
  }
  int e =ps5tm_put_lib_file(KR_ELF, (const unsigned char *)elf, elf_n);
  if(e) { snprintf(why, sizeof why, "Die Datei ließ sich nicht ablegen: %s", strerror(e)); goto done; }
  unlink(KR_BAD);                                  /* a newer release gets its chance */
  /* the version file is written to a file of its own and renamed (a start at the same moment never reads half of it) */
  FILE *vf = fopen(KR_VER ".tmp", "w");
  int vok = vf && fprintf(vf, "%s\n", ver) >= 0;
  if(vf && fclose(vf) != 0) vok = 0;
  if(!vok || rename(KR_VER ".tmp", KR_VER) != 0) { unlink(KR_VER ".tmp"); remove(KR_ELF); snprintf(why, sizeof why, "Die Versionsdatei ließ sich nicht schreiben."); goto done; }
  PS5TM_INFO("kraken_fetched", "Kraken Mount %s geladen (%zu Bytes, SHA-256 geprüft).", ver, elf_n);
  snprintf(msg, n, "Kraken Mount %s ist geladen. Der nächste Start nimmt diese Fassung.", ver);
  rc = 200;
done:
  if(rc != 200 || why[0]) {
    if(why[0]) {
      PS5TM_WARN("kraken_fetch", "%s", why);
      snprintf(msg, n, "%s", why);
    }
  }
  cJSON_Delete(j);
  free(rel); free(sums); free(elf);
  return rc;
}

/* ------------------------------------------------------------------ entry */

int
ps5tm_kraken_action(const struct cJSON *b, char *msg, size_t n) {
  msg[0] = 0;
  const cJSON *ja = cJSON_GetObjectItem(b, "action"), *jid = cJSON_GetObjectItem(b, "id"), *jp = cJSON_GetObjectItem(b, "path");
  if(!cJSON_IsString(ja)) { snprintf(msg, n, "Es fehlt die Aktion."); return 400; }
  const char *a = ja->valuestring;
  const char *id = cJSON_IsString(jid) ? jid->valuestring : "";
  if(!strcmp(a, "start")) return start_kraken(msg, n, 1);
  if(!strcmp(a, "stop")) return stop_kraken(msg, n);
  if(!strcmp(a, "rescan")) return simple_post("/api/rescan", NULL, "Kraken Mount sucht neu.", msg, n);
  if(!strcmp(a, "rebuild_all")) return simple_post("/api/rebuild-all", NULL, "Kraken Mount baut alle Spiele neu auf.", msg, n);
  if(!strcmp(a, "rebuild")) {
    if(!valid_tid(id)) { snprintf(msg, n, "Die Titel-ID ist ungültig."); return 400; }
    char path[40];
    snprintf(path, sizeof path, "/api/rebuild/%s", id);
    return simple_post(path, NULL, "Das Spiel wird neu aufgebaut.", msg, n);
  }
  /* the PlayGo stub of one game (Kraken Mount 0.3.1, POST /api/playgo/<TID>, body "on" or "off"); an older Kraken Mount has no such route (its games carry no
     "playgo_off": the pages show no switch then) */
  if(!strcmp(a, "playgo")) {
    const cJSON *joff = cJSON_GetObjectItem(b, "off");
    if(!valid_tid(id) || !cJSON_IsBool(joff)) { snprintf(msg, n, "Titel-ID oder Wert fehlen."); return 400; }
    char path[48];
    snprintf(path, sizeof path, "/api/playgo/%s", id);
    const int off = cJSON_IsTrue(joff);
    return simple_post(path, off ? "off" : "on", off ? "Der PlayGo-Stub ist für dieses Spiel ausgeschaltet." : "Der PlayGo-Stub ist für dieses Spiel eingeschaltet.", msg, n);
  }
  if(!strcmp(a, "delete")) {
    if(!valid_tid(id) || !cJSON_IsString(jp) || !jp->valuestring[0] || strlen(jp->valuestring) > 1000) { snprintf(msg, n, "Titel-ID oder Pfad fehlen."); return 400; }
    if(!game_known(id, jp->valuestring)) { snprintf(msg, n, "Dieses Spiel steht nicht (mehr) in der Liste von Kraken Mount. Bitte „Aktualisieren“ drücken."); return 409; }
    char path[40];
    snprintf(path, sizeof path, "/api/delete/%s", id);
    int rc = simple_post(path, jp->valuestring, "Das Spiel ist gelöscht.", msg, n);
    if(rc == 200) PS5TM_INFO("kraken_delete", "Spiel %s über Kraken Mount gelöscht: %s", id, jp->valuestring);
    return rc;
  }
  if(!strcmp(a, "fetch")) {
    pthread_mutex_lock(&g_lock);
    if(g_busy) { pthread_mutex_unlock(&g_lock); snprintf(msg, n, "Kraken Mount wird gerade schon geladen."); return 409; }
    g_busy = 1;
    pthread_mutex_unlock(&g_lock);
    int rc = fetch_release(msg, n);
    pthread_mutex_lock(&g_lock);
    g_busy = 0;
    pthread_mutex_unlock(&g_lock);
    return rc;
  }
  snprintf(msg, n, "Diese Aktion kennt die App nicht.");
  return 400;
}

/* ------------------------------------------------------------------ the eject of a USB drive (03.12.2026) */

/* Kraken Mount walks the drives every 10 s (scan_interval_secs, depth 2) and knows nothing of an eject through ShadowMountPlus. From 0.4.4 its scanning can
   be switched off and on (POST /api/scanning "off"/"on", in memory until it restarts; the loop then idles with busy false). The app switches it off for the
   time of an eject and on again after the drive has settled. A marker file says the app did it, so that a crash of the app in between does not leave
   Kraken Mount without its scan: the next start of the app switches it on again. Scanning that the person switched off in Kraken Mount's own page
   (scan_off already true) is left alone. */
#define KR_SCAN_HOLD KR_DIR "/suche-angehalten.txt"

static pthread_mutex_t g_hold_mu = PTHREAD_MUTEX_INITIALIZER;   /* the two below; held across the POST "on" (a hold waits for it, see scan_release) */
static unsigned        g_hold_gen = 1;                           /* counts the holds: a release that waits is dropped when a newer hold came (never 0: 0 is "any") */
static int             g_hold_on;                                /* the app switched the scanning off and has not switched it on again */

/* One look at /api/state: 1 busy (or no answer in time: a pass may hold what the answer needs), 0 idle, -1 nothing listens. *off: its scanning is off. */
static int
kr_scan_state(int *off) {
  unsigned char *body = NULL;
  size_t bn = 0;
  *off = 0;
  const int st = kr_http("GET", "/api/state", NULL, 0, 2000, &body, &bn);
  if(st != 200) {
    free(body);
    return st == LHTTP_NO_ANSWER || st == LHTTP_TOO_BIG || st >= 0 ? 1 : -1;
  }
  cJSON *k = body ? cJSON_Parse((char *)body) : NULL;
  free(body);
  if(!k) return 1;
  *off = cJSON_IsTrue(cJSON_GetObjectItem(k, "scan_off"));
  const int busy = cJSON_IsTrue(cJSON_GetObjectItem(k, "busy"));
  cJSON_Delete(k);
  return busy;
}

static void
hold_marker(int on) {
  if(!on) { unlink(KR_SCAN_HOLD); return; }
  make_dir(KR_DIR);
  FILE *f = fopen(KR_SCAN_HOLD, "w");
  if(!f) return;
  fputs("aus\n", f);
  fflush(f);
  fsync(fileno(f));                                          /* the console may go down right after it: then the marker must be on the disk */
  fclose(f);
}

/* Switches Kraken Mount's scanning on again, when the app switched it off and no newer hold came (gen 0: whatever the hold). A few tries while it does not
   answer in time; nothing listening counts as done (a new start of Kraken Mount scans anyway). */
static void
scan_release(unsigned gen) {
  for(int tries = 0; tries < 5; tries++) {
    if(tries) sleep(2);
    pthread_mutex_lock(&g_hold_mu);
    if(!g_hold_on || (gen && g_hold_gen != gen)) { pthread_mutex_unlock(&g_hold_mu); return; }
    const int st = kr_http("POST", "/api/scanning", "on", 2, 3000, NULL, NULL);
    const int done = st >= 0 || (st != LHTTP_NO_ANSWER && st != LHTTP_TOO_BIG);
    if(done) { g_hold_on = 0; hold_marker(0); }
    pthread_mutex_unlock(&g_hold_mu);
    if(done) {
      if(st == 200 || st == 204) PS5TM_INFO("kraken_scan_on", "Kraken Mount sucht wieder nach Spielen.");
      return;
    }
  }
  PS5TM_WARN("kraken_scan_on_failed", "Kraken Mount ließ sich nicht wieder auf Suche schalten; die App versucht es bei ihrem nächsten Start.");
}

typedef struct { unsigned gen, ms; } kr_release_t;

static void *
release_thread(void *arg) {
  kr_release_t r = *(kr_release_t *)arg;
  free(arg);
  for(unsigned slept = 0; slept < r.ms; slept += 500) {
    usleep(500 * 1000);
    pthread_mutex_lock(&g_hold_mu);
    const int stale = g_hold_gen != r.gen || !g_hold_on;
    pthread_mutex_unlock(&g_hold_mu);
    if(stale) return NULL;
  }
  scan_release(r.gen);
  return NULL;
}

/* Scanning on again now, before this returns (the hand-over asks for a new pass right after it, review 13.12.2026) */
void
ps5tm_kraken_scan_release_now(void) {
  pthread_mutex_lock(&g_hold_mu);
  const int on = g_hold_on;
  const unsigned gen = g_hold_gen;
  pthread_mutex_unlock(&g_hold_mu);
  if(on) scan_release(gen);
}

void
ps5tm_kraken_scan_release_after(unsigned ms) {
  pthread_mutex_lock(&g_hold_mu);
  const int on = g_hold_on;
  const unsigned gen = g_hold_gen;
  pthread_mutex_unlock(&g_hold_mu);
  if(!on) return;
  kr_release_t *r = malloc(sizeof(*r));
  pthread_t th;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
  pthread_attr_setstacksize(&at, 64 * 1024);
  if(r) { r->gen = gen; r->ms = ms; }
  if(!r || pthread_create(&th, &at, release_thread, r) != 0) {
    free(r);
    scan_release(gen);                                       /* no thread: on again now, rather than never */
  }
  pthread_attr_destroy(&at);
}

int
ps5tm_kraken_scan_hold(unsigned max_ms, char *msg, size_t n) {
  return ps5tm_kraken_scan_hold_ex(max_ms, msg, n, NULL);
}

int
ps5tm_kraken_scan_hold_ex(unsigned max_ms, char *msg, size_t n, int *really_off) {
  if(really_off) *really_off = 0;
  if(msg && n) msg[0] = 0;
  pthread_mutex_lock(&g_hold_mu);                            /* waits for a POST "on" under way: it cannot overtake the "off" below */
  g_hold_gen++;                                              /* a release that waits is dropped: this hold takes it over */
  const int ours = g_hold_on || access(KR_SCAN_HOLD, F_OK) == 0;   /* switched off by the app (this run or the last): not the person's choice */
  pthread_mutex_unlock(&g_hold_mu);
  const uint64_t start = ps5tm_mono_ms();
  int off = 0;
  int s = kr_scan_state(&off);
  if(s < 0) {                                                /* nothing listens: Kraken Mount does not run */
    if(really_off) *really_off = 1;
    if(ours) {
      pthread_mutex_lock(&g_hold_mu);
      g_hold_on = 0;
      hold_marker(0);
      pthread_mutex_unlock(&g_hold_mu);
    }
    return 0;
  }
  if(really_off) *really_off = off;                        /* switched off already (by the person, or by us before) */
  if(!off || ours) {
    /* the marker first: a crash between the two leaves at worst a needless "on" for the next start */
    pthread_mutex_lock(&g_hold_mu);
    hold_marker(1);
    pthread_mutex_unlock(&g_hold_mu);
    int st = kr_http("POST", "/api/scanning", "off", 3, 3000, NULL, NULL);
    if(st == LHTTP_NO_ANSWER) st = kr_http("POST", "/api/scanning", "off", 3, 3000, NULL, NULL);
    pthread_mutex_lock(&g_hold_mu);
    if(st == 200 || st == 204) g_hold_on = 1;
    else if(!ours) hold_marker(0);                           /* an older Kraken Mount without the switch (404): its pass is only waited for */
    const int now_on = g_hold_on;
    pthread_mutex_unlock(&g_hold_mu);
    if(really_off) *really_off = st == 200 || st == 204 || off;   /* this call's answer: an older hold's g_hold_on says nothing after a restart of
                                                                     Kraken Mount (review of 6df3ed1d, 14.12.2026) */
    if(now_on && !ours) PS5TM_INFO("kraken_scan_off", "Kraken Mount sucht vorübergehend nicht nach Spielen (ein Laufwerk wird ausgeworfen oder alte PS4Mount-Spiele werden übergeben).");
  }
  /* a pass that has begun runs to its end: waited for, at most max_ms */
  for(;;) {
    if(s == 0 || s < 0) return 0;
    if(ps5tm_mono_ms() - start >= max_ms) break;
    usleep(400 * 1000);
    s = kr_scan_state(&off);
  }
  ps5tm_kraken_scan_release_after(0);
  if(msg && n) snprintf(msg, n, "Kraken Mount durchsucht gerade die Laufwerke. Gleich noch einmal versuchen.");
  return -1;
}

void
ps5tm_kraken_scan_release_stale(void) {
  if(access(KR_SCAN_HOLD, F_OK) != 0) return;
  PS5TM_INFO("kraken_scan_stale", "Die App hatte die Suche von Kraken Mount angehalten (Auswerfen oder Übergabe) und nicht wieder eingeschaltet; das wird jetzt nachgeholt.");
  /* the last run of the app switched it off and did not get to switch it on: the hold is this run's now. An eject in the next seconds takes it over (a
     newer hold drops this release, and its own release switches the scanning on); without that it is switched on after the delay of the start */
  pthread_mutex_lock(&g_hold_mu);
  g_hold_on = 1;
  pthread_mutex_unlock(&g_hold_mu);
  ps5tm_kraken_scan_release_after(KR_BOOT_DELAY_SEC * 1000u);
}

/* ------------------------------------------------------------------ start with the app */

/* Kraken Mount runs on when the app is replaced or restarted, and is gone after a restart of the console: the app starts it by itself (17.11.2026, wish of the
   user: switched on by default) unless the person switched it off in the page. One look after 5 s, then at most three more every 45 s when the loader does not
   take it (nothing is sent while it is there, busy or not: krakenboot.h). The page's "Einschalten" and "Ausschalten" write and remove the marker. */
static void
boot_pending_done(void) {
  pthread_mutex_lock(&g_lock);
  g_boot_pending = 0;
  pthread_mutex_unlock(&g_lock);
}

/* After the start with the app: the marker goes when Kraken Mount has answered (even late: busy is alive) or, at the latest, a minute after the send - the app has
   lived on, so the console did not go down because of it. A console that does go down in these seconds never gets here, and the marker stays. */
static void
pending_confirm(void) {
  for(int i = 0; i < 60; i++) {
    sleep(1);
    int st = kr_http("GET", "/api/state", NULL, 0, 1500, NULL, NULL);
    if(st == 200 || st == LHTTP_NO_ANSWER || st == LHTTP_TOO_BIG) break;
  }
  pending_clear();
}

static void *
boot_thread(void *arg) {
  (void)arg;
  for(int tries = 0; tries < 4; tries++) {
    sleep(tries == 0 ? KR_BOOT_DELAY_SEC : 45);
    int alive = kr_http("GET", "/api/state", NULL, 0, 1500, NULL, NULL);
    /* also when the app does not start it: a Kraken Mount sent on its own after this finds config.toml with homebrew (12.12.2026) */
    if(tries == 0 && alive == -1) {
      pthread_mutex_lock(&g_cfg_mu);
      split_config();
      pthread_mutex_unlock(&g_cfg_mu);
    }
    if(!ps5tm_krakenboot_should_start(!kr_is_on(), alive, LHTTP_NO_ANSWER)) {
      boot_pending_done();
      if(tries == 0 && alive == 200) PS5TM_INFO("kraken_boot", "Kraken Mount läuft schon: die App startet es nicht noch einmal.");
      else if(!kr_is_on()) PS5TM_INFO("kraken_boot", "Kraken Mount ist nicht eingeschaltet (Vorgabe, oder in der Seite ausgeschaltet): die App startet es nicht.");
      return NULL;
    }
    char msg[200];
    int rc = start_kraken(msg, sizeof msg, 0);             /* sets the time of the start: the page goes on saying "starts" from there */
    boot_pending_done();
    PS5TM_INFO("kraken_boot", "Kraken Mount mit der App gestartet (Versuch %d): %d, %s", tries + 1, rc, msg);
    if(rc == 200) { pending_confirm(); return NULL; }
  }
  PS5TM_WARN("kraken_boot_failed", "Kraken Mount ließ sich mit der App nicht starten: auf der Seite KrakenMount „Einschalten“ drücken.");
  return NULL;
}

void
ps5tm_kraken_boot(void) {
  /* main() calls this in its bind loop, which runs again after rest mode or a new network: once per start of the app. A second run took away the
     marker of a start still under way (the guard against a start loop) and could send a second copy (review of 23.11.2026). */
  static int booted;
  if(booted) return;
  booted = 1;
  pending_check();                                         /* a start with the app that the console did not survive: no second one (before the marker is looked at) */
  ps5tm_kraken_scan_release_stale();                       /* an eject the last run did not finish: Kraken Mount's scanning on again */
  if(kr_is_on()) {
    pthread_mutex_lock(&g_lock);
    g_boot_pending = 1;
    pthread_mutex_unlock(&g_lock);
  }
  pthread_t th;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
  pthread_attr_setstacksize(&at, 128 * 1024);
  if(pthread_create(&th, &at, boot_thread, NULL) != 0) {
    boot_pending_done();
    PS5TM_WARN("kraken_boot_thread", "Kraken Mount lässt sich nicht mit der App starten: der Faden ließ sich nicht anlegen.");
  }
  /* the folders of ShadowMountPlus while it does not run (28.11.2026): the watcher looks also while Kraken Mount is off, so that the minute without
     ShadowMountPlus counts from the app's start */
  if(pthread_create(&th, &at, smp_watch_thread, NULL) != 0)
    PS5TM_WARN("kraken_smp_folders", "Die App kann nicht beobachten, ob ShadowMountPlus läuft: Kraken Mount bekommt homebrew und etaHEN/games nicht von selbst.");
  pthread_attr_destroy(&at);
}
