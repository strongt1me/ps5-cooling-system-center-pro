/* Network link and connected display.
 *
 * Neither is needed to cool the console; both answer the question "is this
 * thing set up the way I think it is" that people actually ask when they open
 * a dashboard. Everything here is best-effort: a value that does not arrive
 * is left invalid rather than filled with a plausible-looking guess.
 *
 * Every symbol goes through dlsym against what is already loaded. These two
 * libraries are not linked in, so on a console where they are absent from the
 * process the cards simply stay empty — see the note below on why nothing is
 * loaded on demand any more.
 */

/* No module is ever loaded at run time.
 *
 * sceKernelLoadStartModule() takes the runtime linker's lock, and on FW 12.00
 * it does not always come back. That lock is process-wide, so a single stuck
 * call froze every other thread the moment it needed a symbol resolved — the
 * web server answered exactly one request and then went silent. Moving the
 * call to a background thread did not help, because the lock is shared.
 *
 * Only libraries the ELF is linked against are used, and only through dlsym.
 * A symbol that is not there leaves a null pointer and the feature reports
 * nothing, which is a far better failure than a dead dashboard. */

#include <sys/socket.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dynsym.h"
#include "ps5tm.h"
#include "tvname.h"

#ifndef PS5TM_HOST_TEST


/* ── network ─────────────────────────────────────────────────────────── */

/* sceNetCtlGetInfo() fills a union sized for the largest member; the code
   only ever reads the member matching the code it asked for. Sony's union is
   256 bytes, and code 16 was seen writing past 64 (16.10.2026), so the buffer
   is twice Sony's size: a firmware that copies the whole union stays inside. */
typedef union {
  unsigned char raw[512];
  char          str[64];
  uint32_t      u32;
  uint8_t       u8;
} netctl_info_t;

/* Codes are stable across firmware; these are the ones we use.
 *
 * SSID and the signal strength were wrong until 31.07.2026, and the console
 * said so in a way that left no doubt: the SSID came back as the single
 * character "d". That is byte 0x64 — decimal 100 — the signal percentage read
 * as if it were text. We had been asking for code 9 and calling it SSID, when
 * 9 is the RSSI percentage; 12 is the DHCP host name, which is why the
 * strength then read as zero.
 *
 * Sony's order: 1 device, 5 BSSID, 6 SSID, 8 RSSI in dBm, 9 RSSI in percent,
 * 12 DHCP host name, 14 IP address. Device and IP were right all along, which
 * is why the connection type and address always looked correct. */
#define NETCTL_INFO_DEVICE        1   /* 0 = wired, 1 = wireless */
#define NETCTL_INFO_SSID          6
#define NETCTL_INFO_RSSI_PERCENT  9
#define NETCTL_INFO_CHANNEL      10
#define NETCTL_INFO_IP_ADDRESS   14
#define NETCTL_INFO_PRIMARY_DNS  17  /* the DNS servers of the network settings, as text */
#define NETCTL_INFO_SECONDARY_DNS 18
#define NETCTL_STATE_DISCONNECTED 0

typedef int (*fn_netctl_init_t)(void);
typedef int (*fn_netctl_state_t)(int *);
typedef int (*fn_netctl_info_t)(int, netctl_info_t *);
typedef int (*fn_netctl_link_t)(int *);
typedef int (*fn_netctl_wifi_t)(int *);
typedef int (*fn_netctl_nat_t)(void *);

static fn_netctl_init_t  p_net_init  = NULL;
static fn_netctl_state_t p_net_state = NULL;
static fn_netctl_info_t  p_net_info  = NULL;
static fn_netctl_link_t  p_net_link  = NULL;
static fn_netctl_wifi_t  p_net_wifi  = NULL;

/* ── display ─────────────────────────────────────────────────────────── */

typedef int (*fn_vo_open_t)(int, int, int, const void *);
typedef int (*fn_vo_close_t)(int);
typedef int (*fn_vo_resolution_t)(int, void *);
typedef int (*fn_vo_monitor_t)(int, void *);

static fn_vo_open_t       p_vo_open   = NULL;
static fn_vo_close_t      p_vo_close  = NULL;
static fn_vo_resolution_t p_vo_res    = NULL;
static fn_vo_monitor_t    p_vo_mon    = NULL;

static int g_resolved = 0;

/* The monitor block is asked for until it has answered once, and at most three times in a run: a television does not change, and a call that does not
   answer has no business on the display path every five seconds. Measured on the .52 (17.11.2026): the block holds the maker, the product code and the year
   but no name of the display, so the name stays empty (the wish of the user) and the answer is only written to the log, once.
   The call writes exactly PS5TM_EDID_SIZE (1024) bytes; it gets a buffer of four times that on the heap with a guard pattern behind the block, so a
   firmware that writes more is noticed (and the call is never made again) instead of smashing a stack. */
#define MON_TRIES_MAX 3
#define MON_BUF_SIZE  (4 * PS5TM_EDID_SIZE)
#define MON_GUARD     0xA5
#define MON_DISPLAY   0x7000      /* the main output: the display argument of sceVideoOutGetMonitorInfo */
static pthread_mutex_t g_mon_lock = PTHREAD_MUTEX_INITIALIZER;
static int  g_mon_tries = 0;
static int  g_mon_logged = 0;
static char g_mon_name[64] = "";

/* Distinguishable from any Sony error code. */
#define NET_NOT_BOUND 0x7FFFFFFF

/* Weakly bound, never looked up — same reasoning as in sysinfo.c: a Sony
 * export carries a NID, not a name, so only the linker can reach it, and weak
 * keeps a missing one from killing the payload at load time.
 *
 * libSceNetCtl is on the link line (ps5debug-NG links it and runs on FW 12.00,
 * so it is proven safe), which is why these bind. libSceVideoOut deliberately
 * is not: no reference payload links it, and an unproven NEEDED entry is what
 * kills a payload before main().
 *
 * ⚠ The conclusion drawn from that used to be written here — that the four
 * VideoOut functions therefore stay NULL and the display card stays blank.
 * **Measured on 01.08.2026, that is wrong.** ps5tm_dynsym() reaches them
 * anyway (it resolves through the kernel, not only through NEEDED), and the
 * console reported 3840x2160. Only sceVideoOutGetHdmiMonitorInfo failed, so
 * the resolution arrives and the TV's model name did not. Not linking the
 * library is still right; the pessimism about the outcome was not.
 *
 * ⚠ And the reason it failed (16.11.2026, system libraries of 43 firmwares from
 * 1.00 to 12.70, tools/check_fw_imports.py): that name is exported by none of
 * them. The call is sceVideoOutGetMonitorInfo(handle, block), exported by
 * libSceVideoOut in all 41 readable ones (7.00 is encrypted). It is not what it
 * first seemed (read from the libraries 17.11.2026, see tvname.h): the first
 * argument is not the handle of sceVideoOutOpen but the display, 0x7000 for the
 * main output (the Open handle, a large composite value, was refused with
 * 0x80290018 on the first console), and the block it fills is the monitor's
 * EDID without its header, exactly 1024 bytes; measured on the .52 on
 * 17.11.2026: the call answered 0 and the block started with the maker "SAM".
 * The first version of this code gave it 512 bytes on the stack; a successful
 * call would have smashed them. */
#ifndef PS5TM_HOST_TEST
extern int sceNetCtlInit(void)                        __attribute__((weak));
extern int sceNetCtlGetState(int *)                   __attribute__((weak));
extern int sceNetCtlGetInfo(int, netctl_info_t *)     __attribute__((weak));
extern int sceNetCtlGetEtherLinkMode(int *)           __attribute__((weak));
extern int sceNetCtlGetWifiType(int *)                __attribute__((weak));
#endif

static void
resolve(void) {
  if(g_resolved) return;
  g_resolved = 1;

#ifndef PS5TM_HOST_TEST
  p_net_init  = sceNetCtlInit;
  p_net_state = sceNetCtlGetState;
  p_net_info  = sceNetCtlGetInfo;
  p_net_link  = sceNetCtlGetEtherLinkMode;
  p_net_wifi  = sceNetCtlGetWifiType;
#endif

  const char *VOUT = "libSceVideoOut.sprx";

  p_vo_open  = (fn_vo_open_t)      ps5tm_dynsym(VOUT, "sceVideoOutOpen");
  p_vo_close = (fn_vo_close_t)     ps5tm_dynsym(VOUT, "sceVideoOutClose");
  p_vo_res   = (fn_vo_resolution_t)ps5tm_dynsym(VOUT,
                                                "sceVideoOutGetResolutionStatus");
  p_vo_mon   = (fn_vo_monitor_t)   ps5tm_dynsym(VOUT,
                                                "sceVideoOutGetMonitorInfo");

  PS5TM_INFO("netctl_resolved",
             "Netzwerkabfrage: GetState %s, GetInfo %s.",
             p_net_state ? "bereit" : "fehlt",
             p_net_info  ? "bereit" : "fehlt");

  /* The display side gets its own line. It used to report nothing and say
     nothing about why — from outside, "no TV connected", "the call failed"
     and "the function was never reachable" look identical, and that ambiguity
     has already cost a wasted round of testing elsewhere.
     The line settled it immediately: all but the monitor-info call resolve. */
  if(p_vo_open && p_vo_close)
    PS5TM_INFO("videoout_resolved",
               "Bildschirmabfrage bereit (Auflösung %s, Fernsehermodell %s).",
               p_vo_res ? "ja" : "nein", p_vo_mon ? "ja" : "nein");
  else
    PS5TM_INFO("videoout_unavailable",
               "Bildschirmabfrage nicht verfügbar — die Karte „Bildschirm“ "
               "bleibt leer. Die Kühlung ist davon nicht betroffen.");

  /* Measured on 31.07.2026: this returns 0 on FW 12.00, so its result is not
     kept any more. It was worth checking once — an ignored return code is
     exactly the kind of silence that cost four rounds on the ICC counters. */
  if(p_net_init) p_net_init();
}


#ifndef PS5TM_HOST_TEST
static void
net_init_once(void) {
  if(sceNetCtlInit) sceNetCtlInit();
}
#endif

/* Whether the console is connected to a network (sceNetCtlGetState: 3, an address obtained): 1 yes, 0 no, -1 not known. Asked by the
   package installation: without a network the system installer does not read a package from http://127.0.0.1 (ps5-pkg-manager 1.4.1,
   itsPLK), and the package goes to it by its path instead. Its own once: the system pass may not have resolved anything yet. */
int
ps5tm_net_connected(void) {
#ifdef PS5TM_HOST_TEST
  return -1;
#else
  if(!sceNetCtlGetState) return -1;
  static pthread_once_t once = PTHREAD_ONCE_INIT;
  pthread_once(&once, net_init_once);
  int state = -1;
  if(sceNetCtlGetState(&state) != 0) return -1;
  return state == 3 ? 1 : 0;
#endif
}

/* The DNS servers in the console's network settings (codes 17 and 18), for upd_dns.c: when none of the public DNS servers
   answers, the app asks these directly (after Payload Manager 0.6.6, itsPLK, #183/#186: there the system lookup stayed broken
   with 127.0.0.2 as the second server, NanoDNS). Up to two different IPv4 addresses into out; returns how many. */
int
ps5tm_net_dns_servers(char out[2][16]) {
  if(!sceNetCtlGetInfo) return 0;
  static pthread_once_t once = PTHREAD_ONCE_INIT;
  pthread_once(&once, net_init_once);
  static const int codes[2] = { NETCTL_INFO_PRIMARY_DNS, NETCTL_INFO_SECONDARY_DNS };
  int n = 0;
  for(int i = 0; i < 2; i++) {
    netctl_info_t v;   /* 512 bytes: see the union above */
    memset(&v, 0, sizeof v);
    if(sceNetCtlGetInfo(codes[i], &v) != 0) continue;
    v.str[sizeof v.str - 1] = 0;
    struct in_addr a;
    if(inet_pton(AF_INET, v.str, &a) != 1 || a.s_addr == htonl(INADDR_ANY) || a.s_addr == htonl(INADDR_BROADCAST)) continue;
    if(n && !strcmp(out[0], v.str)) continue;
    snprintf(out[n++], 16, "%s", v.str);
  }
  return n;
}

static void
read_network(ps5tm_sysinfo_t *info) {
  /* The step-by-step diagnostic that lived here was removed once it had done
     its job: every call returns 0 and the values are right. What it proved is
     worth keeping in mind, though — "up: false" turned out to mean the probe
     was switched off, not that anything was broken. */
  if(!p_net_state || !p_net_info) return;

  int state = -1;
  if(p_net_state(&state) != 0 || state == NETCTL_STATE_DISCONNECTED) return;
  info->net_up = 1;

  netctl_info_t v;

  memset(&v, 0, sizeof(v));
  if(p_net_info(NETCTL_INFO_DEVICE, &v) == 0)
    info->net_wifi = (v.u32 != 0);

  memset(&v, 0, sizeof(v));
  if(p_net_info(NETCTL_INFO_IP_ADDRESS, &v) == 0) {
    v.str[sizeof(v.str) - 1] = 0;
    snprintf(info->net_ip, sizeof(info->net_ip), "%s", v.str);
  }

  if(info->net_wifi) {
    memset(&v, 0, sizeof(v));
    if(p_net_info(NETCTL_INFO_SSID, &v) == 0) {
      v.str[sizeof(v.str) - 1] = 0;
      snprintf(info->net_ssid, sizeof(info->net_ssid), "%s", v.str);
    }

    memset(&v, 0, sizeof(v));
    if(p_net_info(NETCTL_INFO_RSSI_PERCENT, &v) == 0 && v.u32 <= 100) {
      info->net_rssi_pct   = (int)v.u32;
      info->net_rssi_valid = 1;
    }

    /* The band is derived from the channel, not from sceNetCtlGetWifiType.
     *
     * That call used to decide it, as "0 means 2.4 GHz, anything else means
     * 5 GHz" — a rule nobody had checked. Measured on 31.07.2026 it returned
     * 4 on a network whose name marks it as 2.4 GHz, so the
     * rule is wrong; and one sample is not enough to work out what the number
     * actually means. It may well be the wireless standard rather than a
     * frequency, in which case no two-way split could ever be right.
     *
     * The channel needs no interpretation at all. Channels 1–14 are the
     * 2.4 GHz band and 32 upwards is 5 GHz, by international allocation
     * rather than by anyone's choice — and the channel is the more useful
     * number of the two for someone chasing a poor connection. */
    memset(&v, 0, sizeof(v));
    unsigned channel = (p_net_info(NETCTL_INFO_CHANNEL, &v) == 0) ? v.u32 : 0;

    if(channel >= 1 && channel <= 14) {
      info->net_band_ghz10 = 24;
      info->net_band_valid = 1;
    } else if(channel >= 32) {
      info->net_band_ghz10 = 50;
      info->net_band_valid = 1;
    }

    /* Measured on 01.08.2026: channel 1 on the home Wi-Fi, which the
       rule above turns into 2.4 GHz — matching the router's own name, where
       sceNetCtlGetWifiType had claimed 5 GHz. Code 10 is therefore the
       channel, and the diagnostic that established it has been removed. */
  } else {
    /* Ethernet link mode is a bitfield; the speed lives in the low bits and
       the documented values are 10, 100 and 1000 Mbit. */
    int mode = 0;
    if(p_net_link && p_net_link(&mode) == 0) {
      int mbit = (mode & 0x4) ? 1000 : (mode & 0x2) ? 100 : (mode & 0x1) ? 10 : 0;
      if(mbit) { info->net_link_mbit = mbit; info->net_link_valid = 1; }
    }
  }
}


/* sceVideoOutGetResolutionStatus fills a struct whose first two 32-bit words
   are the full width and height. Only those are read; the rest of the layout
   is not documented well enough to trust. */
/* The resolution is read at most every DISPLAY_EVERY_MS and carried in between: each read opens and closes a video-out handle, and the display
   driver wrote a line under our pid into the kernel log for it, every 5 s of the system pass (live check 30.11.2026, "[dce-ft:1013 ERR]"). */
#define DISPLAY_EVERY_MS  (5ull * 60 * 1000)
#define DISPLAY_RETRY_MS  (30ull * 1000)              /* after a read that gave nothing (HDMI still settling): again soon, then less often */
static uint64_t g_disp_due;                           /* when the next read is due (0: at the next pass) */
static int      g_disp_fails;                         /* reads in a row that gave nothing: the wait doubles, up to DISPLAY_EVERY_MS */
static int      g_disp_w, g_disp_h;

/* Caller holds g_mon_lock. A read that gave nothing: the next one after 30 s, 60 s, 2 min, 4 min, then every 5 min. Without a picture (the TV
   off, or switched to the other console) the open fails every time, and each try writes "[dce-ft:1013 ERR]" under our pid (live check
   30.11.2026: 454 of 1000 kernel-log lines). */
static void
display_failed_locked(uint64_t now) {
  uint64_t wait = DISPLAY_RETRY_MS << (g_disp_fails < 4 ? g_disp_fails : 4);
  if(wait > DISPLAY_EVERY_MS) wait = DISPLAY_EVERY_MS;
  g_disp_fails++;
  g_disp_due = now + wait;
}

static void
read_display(ps5tm_sysinfo_t *info) {
  if(!p_vo_open || !p_vo_close) return;

  pthread_mutex_lock(&g_mon_lock);
  const uint64_t now = ps5tm_mono_ms();
  /* not tied to the monitor's name: without a picture the name is never read, and every pass opened the output again (live check 30.11.2026) */
  const int fresh = g_disp_due && now < g_disp_due;
  if(fresh && g_disp_w > 0) {
    info->tv_width            = g_disp_w;
    info->tv_height           = g_disp_h;
    info->tv_resolution_valid = 1;
  }
  /* the display's name too: the pass clears info each time, and the name was shown only once in 5 minutes (review 30.11.2026) */
  if(fresh && g_mon_name[0]) snprintf(info->tv_name, sizeof(info->tv_name), "%s", g_mon_name);
  /* the next read: in DISPLAY_EVERY_MS, or as display_failed_locked says when this one gives nothing (below) */
  if(!fresh) g_disp_due = now + DISPLAY_EVERY_MS;
  pthread_mutex_unlock(&g_mon_lock);
  if(fresh) return;

  int handle = p_vo_open(0xFF, 0, 0, NULL);
  if(handle < 0) {
    pthread_mutex_lock(&g_mon_lock);
    display_failed_locked(now);
    if(g_mon_name[0]) snprintf(info->tv_name, sizeof(info->tv_name), "%s", g_mon_name);
    pthread_mutex_unlock(&g_mon_lock);
    return;
  }

  if(p_vo_res) {
    uint32_t st[16];
    memset(st, 0, sizeof(st));
    if(p_vo_res(handle, st) == 0 &&
       st[0] >= 640 && st[0] <= 7680 && st[1] >= 480 && st[1] <= 4320) {
      info->tv_width            = (int)st[0];
      info->tv_height           = (int)st[1];
      info->tv_resolution_valid = 1;
      pthread_mutex_lock(&g_mon_lock);
      g_disp_w = (int)st[0];
      g_disp_h = (int)st[1];
      pthread_mutex_unlock(&g_mon_lock);
    }
  }
  pthread_mutex_lock(&g_mon_lock);
  if(!info->tv_resolution_valid) display_failed_locked(now);   /* nothing read: again soon, then less often */
  else g_disp_fails = 0;
  pthread_mutex_unlock(&g_mon_lock);

  /* The monitor's EDID (tvname.h): the name of the display is in it. No EDID header, no name: nothing is reported rather than mojibake. The serial
     number of the display is in the EDID and is never written to the log. */
  pthread_mutex_lock(&g_mon_lock);
  int ask = p_vo_mon && !g_mon_name[0] && g_mon_tries < MON_TRIES_MAX;
  if(ask) g_mon_tries++;
  pthread_mutex_unlock(&g_mon_lock);
  unsigned char *mi = ask ? malloc(MON_BUF_SIZE) : NULL;
  if(mi) {
    memset(mi, 0, PS5TM_EDID_SIZE);
    memset(mi + PS5TM_EDID_SIZE, MON_GUARD, MON_BUF_SIZE - PS5TM_EDID_SIZE);
    int rc = p_vo_mon(MON_DISPLAY, mi);
    int overrun = 0;
    for(size_t i = PS5TM_EDID_SIZE; i < MON_BUF_SIZE; i++)
      if(mi[i] != MON_GUARD) { overrun = 1; break; }
    char name[64] = "", maker[4] = "", desc[48] = "";
    int found = !overrun && rc == 0 && ps5tm_tvname_from_block(mi, PS5TM_EDID_SIZE, name, sizeof(name));
    int at = rc == 0 ? ps5tm_edid_id_at(mi, PS5TM_EDID_SIZE) : -1;       /* 8 with the EDID header, 0 without it (the console's block) */
    unsigned product = 0, year = 0;
    if(at >= 0) {
      ps5tm_edid_maker(mi, PS5TM_EDID_SIZE, maker);
      product = ps5tm_edid_product(mi, PS5TM_EDID_SIZE);
      year = ps5tm_edid_year(mi, PS5TM_EDID_SIZE);
    }
    if(rc == 0) ps5tm_edid_descriptors(mi, PS5TM_EDID_SIZE, desc, sizeof(desc));
    pthread_mutex_lock(&g_mon_lock);
    int say = !g_mon_logged;
    g_mon_logged = 1;
    if(overrun || rc == 0) g_mon_tries = MON_TRIES_MAX;    /* answered (or wrote too much): once is enough */
    if(found) snprintf(g_mon_name, sizeof(g_mon_name), "%s", name);
    pthread_mutex_unlock(&g_mon_lock);
    free(mi);
    if(overrun)
      PS5TM_WARN("videoout_monitor_overrun", "Monitorinfo: Die Konsole hat mehr als %d Byte geschrieben; die Abfrage wird nicht wiederholt.", PS5TM_EDID_SIZE);
    if(say) {
      PS5TM_INFO("videoout_monitor",
                 "Monitorinfo (sceVideoOutGetMonitorInfo, Anzeige 0x%x, Open-Handle %d): Rückgabe 0x%08x, Aufbau %s, Hersteller %s, Produkt 0x%04x, Baujahr %u, Deskriptoren %s, Name %s.",
                 MON_DISPLAY, handle, (unsigned)rc, at == 8 ? "mit EDID-Kopf" : at == 0 ? "ohne Kopf" : "unbekannt", maker[0] ? maker : "-", product, year,
                 desc[0] ? desc : "-", found ? name : "nicht erkannt");
    }
  }
  pthread_mutex_lock(&g_mon_lock);
  if(g_mon_name[0]) snprintf(info->tv_name, sizeof(info->tv_name), "%s", g_mon_name);
  pthread_mutex_unlock(&g_mon_lock);

  p_vo_close(handle);
}


void
ps5tm_netdisp_fill(ps5tm_sysinfo_t *info) {
  resolve();
  read_network(info);

  /* Not while a game has the screen. The game owns the video output then,
     and opening it from here only ever failed — measured on 24.09.2026: the
     resolution arrived on the home screen and never once in 50 minutes of
     play, while the attempt went out every five seconds. Something that
     cannot answer has no business touching the display path of a running
     game; the one time the picture went black that evening was the TV
     renegotiating HDMI for game mode, but there is no reason to be anywhere
     near that when nothing is gained. The card simply stays empty during
     play, as it did before.

     "No game in front" has to be something that was measured. With the game
     probe switched off — the setting used while hunting for whatever freezes
     the console — nothing is ever measured, foreground stays 0 for good, and
     this opened the video output every five seconds during play after all. */
  ps5tm_gamestate_t gs;
  ps5tm_gamestate_get(&gs);
  if(ps5tm_gamestate_measured() && !gs.foreground)
    read_display(info);
}

#else  /* host test */

int
ps5tm_net_dns_servers(char out[2][16]) {
  (void)out;
  return 0;
}

void
ps5tm_netdisp_fill(ps5tm_sysinfo_t *info) {
  info->net_up = 1;
  info->net_wifi = 1;
  snprintf(info->net_ssid, sizeof(info->net_ssid), "Testnetz");
  snprintf(info->net_ip, sizeof(info->net_ip), "127.0.0.1");
  info->net_rssi_pct = 78;   info->net_rssi_valid = 1;
  info->net_band_ghz10 = 50; info->net_band_valid = 1;
  snprintf(info->tv_name, sizeof(info->tv_name), "Testanzeige");
  info->tv_width = 1920; info->tv_height = 1080;
  info->tv_resolution_valid = 1;
}

#endif
