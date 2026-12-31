/* PS5 Temperature Manager — shared types and module interfaces.
 *
 * Homebrew payload: reads the console's thermal sensors and drives the ICC
 * fan controller from a user-defined curve, with a web UI on the LAN.
 */
#ifndef PS5TM_H
#define PS5TM_H

#include <pthread.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "cvpack.h"

/* Every thread of the app gets a small signal stack of its own (fanguard.c, review 31.10.2026): the crash handler that
 * hands the fan back to the console must also run after a stack overflow, and an alternate signal stack is set per
 * thread. pthread_create is routed through ps5tm_thread_create, which installs it and then calls the start routine. */
int ps5tm_thread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start)(void *), void *arg);
#ifndef PS5TM_NO_THREAD_WRAP
#define pthread_create(t, a, f, x) ps5tm_thread_create((t), (a), (f), (x))
#endif

#define PS5TM_APP_NAME    "PS5 Cooling & System Center - Pro"
#define PS5TM_APP_TAGLINE "Advanced Cooling & Thermal Management for PlayStation 5"

/* ⚠ The data directory below is NOT renamed with the app.
 *
 * It holds the settings, the reading history and the multi-week cooling-health
 * record. Renaming it would orphan all three: the legacy lookup migrates the
 * settings file only, so the history and the week counter would silently start
 * from zero — and the cooling verdict needs four weeks of ordinary use.
 *
 * A directory is a storage location, not a label. It has no reason to follow a
 * display name. */

#define PS5TM_VERSION        "2.17.8"
/* Raised to 4 so the port migration below runs once more: the removed
   fallback had written its own choice into the config, and that value would
   otherwise outlive the code that made it. */
#define PS5TM_SCHEMA_VERSION 4

/* The home-screen tile deeplinks to http://127.0.0.1:<this>/, and that URL is
   baked into the PKG at build time, so the app and the tile have to agree.
   Chosen by the user; pkg/tile/sce_sys/param.json carries the same number. */
#define PS5TM_DEFAULT_HTTP_PORT 8086

/* The address baked into the home-screen tile's param.json as its deeplink.
   It cannot follow a changed setting — the package would have to be rebuilt
   and reinstalled — so a port that differs from this one silently costs the
   tile. The app says so rather than letting it be discovered by clicking. */
#define PS5TM_TILE_DEEPLINK_PORT 8086

/* Overridable so the host test harness can run against a scratch directory.
   No spaces on purpose: this path gets typed into FTP clients, shells and
   file managers, and a quoted path is one more thing to get wrong. */
#ifndef PS5TM_DATA_DIR
#define PS5TM_DATA_DIR    "/data/PS5-Cooling-Center"
#endif
#define PS5TM_CONFIG_PATH PS5TM_DATA_DIR "/config.json"
#ifndef PS5TM_SMB_FILE
#define PS5TM_SMB_FILE    PS5TM_DATA_DIR "/files-network.json"       /* the network connections with their passwords (smbvol.c); filemgr.c gives it to nobody */
#endif

/* Earlier homes of the settings file, newest first. They are read once, in
   order, so an existing install keeps its configuration across a rename
   instead of silently reverting to defaults. */
#ifndef PS5TM_LEGACY_DATA_DIR
#define PS5TM_LEGACY_DATA_DIR    "/data/PS5 Cooling Center"
#endif
#define PS5TM_LEGACY_CONFIG_PATH "/data/ps5-temperature-manager/config.json"

/* Threshold range the app itself uses (the controller, the pinned value of the
   observe mode, the curve). The top is 91 °C since 07.10.2026 (it was 80): that
   is the value the firmware sets itself at every change of state (measured
   24.09.2026, FW 12.00) and the highest one ShadowMountPlus offers for its
   fan_target_temperature (50..91), so the hardware takes it. 91 is "as quiet
   as the console is without this app". Below 45 the fan is pointlessly loud. */
#define PS5TM_THRESHOLD_MIN_C 45
#define PS5TM_THRESHOLD_MAX_C 91

/* The top of the range up to 1.49.x. Where the threshold rests for targets up
   to 70 °C (see rest_threshold_c in fan.c) and the anchor of the rough
   duty <-> threshold seeds, which the servo corrects anyway; keeping both where
   they were leaves the behaviour for the usual targets exactly as tested. */
#define PS5TM_THRESHOLD_BASE_C 80

/* A fan that has nothing to do rests this far above the target (limited to
   PS5TM_THRESHOLD_BASE_C..PS5TM_THRESHOLD_MAX_C): the firmware raises the fan
   in proportion to how far the die is above the threshold and keeps a little
   extra speed within about 20 °C below it, so a resting threshold just at the
   target would never be as quiet as the console can be. */
#define PS5TM_REST_ABOVE_TARGET_C 10

/* Size of the block both ICC fan ioctls exchange, and where the threshold
   sits inside it. Not a guess: the command number encodes the size
   (0xC01C8F07/08, length field 0x1C = 28), and the offset is confirmed from
   both directions — written there since the beginning, read back as 0x50 = 80
   on FW 12.00 on 07.09.2026. Declared here rather than next to the platform
   functions because the channel recording sizes a buffer with it. */
#define PS5TM_ICC_FAN_CONFIG_SIZE   28
#define PS5TM_ICC_FAN_TARGET_OFFSET 5

#define PS5TM_CURVE_MAX 8

/* Re-apply the threshold at least this often: the firmware resets ICC fan
   state at every change of state — a game starting or ending, rest mode —
   silently dropping our setting (to 91 °C on FW 12.00, measured 24.09.2026).
   Only used where the controller cannot be read back; see fan.c. */
#define PS5TM_REAPPLY_SEC 15
#define PS5TM_REAPPLY_MIN_SEC 1
#define PS5TM_REAPPLY_MAX_SEC 300

/* Written once when automatic control is switched off.
 *
 * Simply stopping would leave whatever the controller last set in the ICC
 * register — the firmware does not restore anything by itself before its next
 * change of state, so switching off during heavy cooling would keep the fan
 * loud until then.
 *
 * The value handed back is the firmware's own. Measured 24.09.2026 on FW
 * 12.00: at every change of state — a game starting or ending, rest mode in
 * either direction — the firmware wrote 91 °C, the same all eleven times.
 * Until 1.43.1 this was 65 °C, the "stock-like" figure of the reference
 * payloads, which is a good deal cooler and louder than the console left to
 * itself. Handing back 91 leaves it exactly where it would be without the
 * app. Note that it lies above PS5TM_THRESHOLD_MAX_C on purpose: that is the
 * limit for the controller and the UI, and this is not a setting of ours. */
#define PS5TM_NEUTRAL_THRESHOLD_C 91

/* Optional probes, off unless switched on. */
#define PS5TM_PROBE_GAME    0x01u   /* shell services: which title is running */
#define PS5TM_PROBE_PAD     0x02u   /* controller battery                     */
#define PS5TM_PROBE_NETDISP 0x04u   /* network link and connected display     */
#define PS5TM_PROBE_RISKY   0x08u   /* optional high-risk sensor extras       */
#define PS5TM_PROBE_DRIVE   0x10u   /* optional drive telemetry               */
#define PS5TM_PROBE_FPS     0x20u   /* frame counter of the display engine    */
#define PS5TM_PROBE_USBTEMP 0x40u   /* commands to USB drives for their temperature (drivetemp.c). A switch of its own since 04.12.2026: from v2.4.0 on they went
                                       out with PS5TM_PROBE_DRIVE, which a preset, a diagnosis session or an imported profile turns on, and a tester on
                                       firmware 4.03 has had crashes at the eject of a USB SSD since then. Off after the update; no preset, no diagnosis
                                       session and no imported profile carries the bit. */


/* JSON numbers arrive as doubles, and converting a double that does not fit
 * the integer type is undefined behaviour in C: {"http_port":1e30}, or a plain
 * -5 into an unsigned field, was exactly that — the sanitizer build aborts on
 * it, and on the console the result was whatever the CPU instruction happened
 * to leave behind. These saturate instead, and read NaN as 0. Whether the
 * value is *sensible* stays with the caller (ps5tm_config_clamp and friends);
 * this only guarantees the conversion itself is defined. */
static inline unsigned
ps5tm_num_u32(double v) {
  if(!(v > 0)) return 0;                      /* also catches NaN */
  if(v >= 4294967295.0) return 4294967295u;
  return (unsigned)v;
}

static inline int
ps5tm_num_i32(double v) {
  if(v != v) return 0;
  if(v <= -2147483648.0) return INT32_MIN;
  if(v >= 2147483647.0)  return INT32_MAX;
  return (int)v;
}

/* snprintf("%s") that never cuts a multi-byte character in half: a title in
   Japanese is three bytes a letter, and a name cut in the middle of one is no
   longer valid UTF-8 for the file it is written to or the page that shows it. */
static inline void
ps5tm_copy_utf8(char *dst, size_t size, const char *src) {
  if(!size) return;
  size_t n = 0;
  while(src[n] && n + 1 < size) n++;
  /* src[n] is the first byte that did not fit; a continuation byte there means
     the letter it belongs to would be cut — back up to where it starts. */
  while(n > 0 && src[n] && ((unsigned char)src[n] & 0xC0) == 0x80) n--;
  memcpy(dst, src, n);
  dst[n] = 0;
}

/* True when some component of the path is "..". A plain substring test also
   throws out honest names such as "Edition... Remastered", and the title then
   quietly loses its storage details. */
static inline int
ps5tm_path_has_dotdot(const char *p) {
  size_t i = 0;
  while(p[i]) {
    size_t s = i;
    while(p[i] && p[i] != '/') i++;
    if(i - s == 2 && p[s] == '.' && p[s + 1] == '.') return 1;
    if(p[i]) i++;
  }
  return 0;
}


/* ---------------------------------------------------------------- config */

typedef enum {
  PS5TM_MODE_OBSERVE   = 0,  /* monitor only, never touch the fan */
  PS5TM_MODE_AUTOMATIC = 1   /* hold the target temperature */
} ps5tm_mode_t;

/* Presets that scale how eagerly the controller reacts. */
typedef enum {
  PS5TM_PROFILE_COMFORT  = 0,  /* quietest; slowest to react */
  PS5TM_PROFILE_BALANCED = 1,
  PS5TM_PROFILE_COOL     = 2   /* coolest; still gradual, never abrupt */
} ps5tm_profile_t;

/* Bounds for the user-settable control parameters.
 *
 * The upper bound was 72 until 03.10.2026, when the owner asked for 78, and
 * 78 until 07.10.2026, when he asked for 91 like ShadowMountPlus (a quieter
 * console that runs warmer; 91 is the firmware's own value, see
 * PS5TM_THRESHOLD_MAX_C). Nothing else moves with it by itself — the safety
 * limit follows (target + 4, see ps5tm_config_clamp), while the warning limit
 * (warning_cpu_c, 80 °C unless changed) stays where it is and so lies at or
 * below a high target. */
#define PS5TM_TARGET_MIN_C   50
#define PS5TM_TARGET_MAX_C   91

/* The user's own ceiling for the fan in normal operation (fan_cap_pct); 100 = none. */
#define PS5TM_FAN_CAP_MIN_PCT 30

/* The proportional band: how many degrees above the target the fan needs to
 * go from its floor to full.
 *
 * This is the setting that decides whether the console is bearable. The
 * controller used to have no such notion — it simply added a little speed
 * every cycle for as long as the console was warmer than the target. Against
 * a target the hardware can reach that settles; against one it cannot — 60 °C
 * while a game holds 72 °C — it never stops climbing and ends at full speed,
 * permanently. Classic integral wind-up.
 *
 * With a band the answer is a plain function of temperature: at the target
 * the fan idles, `band` degrees above it runs flat out, and in between it
 * scales linearly. An unreachable target then costs a known, visible fan
 * speed instead of everything the console has. Wide is quiet: 20 °C means a
 * target of 60 reaches full only at 80. */
#define PS5TM_BAND_MIN_C      5
#define PS5TM_BAND_MAX_C     30
#define PS5TM_SAFETY_MIN_C   72
#define PS5TM_SAFETY_MAX_C   95    /* target 91 + 4 */

/* The over-temperature shutdown (overheat_shutdown, fanguard.c, 02.12.2026). Off from the factory: the person switches it on.
 * Two rules, each with its own temperature and time:
 *   fast - the hottest sensor stays at or above overheat_fast_c for overheat_fast_s seconds (a fan that is dead or blocked);
 *   slow - the hottest sensor stays at or above overheat_slow_c for overheat_slow_min minutes although the fan already runs
 *          at full speed (a cooling that cannot keep up: dust, dead paste, a closed cabinet).
 * The ranges are the person's own choices (fast up to 100 °C, slow up to 90 °C, as asked); the lower bounds can be moved
 * for a test build, which has to reach them on a console that idles at 40 °C. */
#ifndef PS5TM_OVERHEAT_FAST_MIN_C
#define PS5TM_OVERHEAT_FAST_MIN_C   90
#endif
#define PS5TM_OVERHEAT_FAST_MAX_C  100
#define PS5TM_OVERHEAT_FAST_DEF_C   95
#define PS5TM_OVERHEAT_FAST_MIN_S   10   /* not below the warning time: the person always has the last seconds */
#define PS5TM_OVERHEAT_FAST_MAX_S   60
#define PS5TM_OVERHEAT_FAST_DEF_S   15
#ifndef PS5TM_OVERHEAT_SLOW_MIN_C
#define PS5TM_OVERHEAT_SLOW_MIN_C   80
#endif
#define PS5TM_OVERHEAT_SLOW_MAX_C   90
#define PS5TM_OVERHEAT_SLOW_DEF_C   85
#define PS5TM_OVERHEAT_SLOW_MIN_MIN  1
#define PS5TM_OVERHEAT_SLOW_MAX_MIN 30
#define PS5TM_OVERHEAT_SLOW_DEF_MIN  5
#define PS5TM_OVERHEAT_WARN_S       10   /* the person is told this long before the console goes off */

typedef struct {
  unsigned temperature_c;
  unsigned duty_pct;
} ps5tm_curve_point_t;

/* A saved setting for one title, applied automatically while it runs. */
#define PS5TM_MAX_GAME_RULES 16

typedef struct {
  char            title_id[16];
  char            title_name[64];   /* only so the UI can label the entry */
  unsigned        target_temp_c;
  ps5tm_profile_t profile;
} ps5tm_game_rule_t;

typedef struct {
  unsigned            schema_version;
  ps5tm_mode_t        mode;
  unsigned            fan_threshold_c;   /* manual pin, used in observe mode */
  unsigned            fan_threshold_pinned; /* 1: fan_threshold_c was set by hand in observe mode and holds there (also after a restart); 0: observe leaves the fan to the console */
   unsigned            fan_reapply_sec;   /* periodic re-send interval (1..300) */
  unsigned            warning_cpu_c;
  unsigned            warning_soc_c;
  unsigned            http_port;
  char                bind_address[64];
  ps5tm_curve_point_t curve[PS5TM_CURVE_MAX];
  unsigned            curve_len;

  /* --- comfort controller ------------------------------------------- */
  unsigned        target_temp_c;       /* temperature to hold  (60..91)  */
  unsigned        control_band_c;      /* degrees above target = full fan */
  unsigned        deadband_c;          /* no action within +/- this      */
  unsigned        control_interval_s;  /* how often the fan may change   */
  unsigned        average_window_s;    /* moving-average length          */
  unsigned        max_step_pct;        /* fan change per control cycle   */
  unsigned        safety_temp_c;       /* above this, comfort is dropped */
  ps5tm_profile_t profile;

  /* Temperature warning escalation helper.
     When the hottest valid sensor stays above a warning limit for this long,
     the UI can surface a countdown and stronger guidance. */
  unsigned        warning_countdown_s;

  /* Long-term telemetry retention for on-disk history files. */
  unsigned        telemetry_retention_days;

  /* Controller lightbar feedback (best effort, may be unavailable on a
     payload context depending on firmware and permissions). */
  unsigned        lightbar_enabled;
  unsigned        lightbar_warn_c;
  unsigned        lightbar_hot_c;

  /* Night mode: inside the window from night_start_min to night_end_min (minutes since midnight of the local time;
     the window may cross midnight, equal values mean "never") the target is night_target_c, a quieter one, unless a
     per-title rule is in force. Local time = the wall clock + the console's own offset (regstats.c, daylight saving included); when the console
     does not name one, + night_tz_offset_min (minutes east of UTC), which the page that saves the schedule supplies. */
  unsigned        night_enabled;
  unsigned        night_start_min;     /* 0..1439 */
  unsigned        night_end_min;       /* 0..1439 */
  unsigned        night_target_c;      /* PS5TM_TARGET_MIN_C..PS5TM_TARGET_MAX_C */
  int             night_tz_offset_min; /* -720..840 */

  /* Upper limit of the fan speed in normal (comfort) operation, in percent: PS5TM_FAN_CAP_MIN_PCT..100, 100 = no
     limit (the default). It lowers comfort_ceiling() in fan.c and nothing else: from the safety limit on, and for the
     watchdog (fanguard.c), the limit does not apply. */
  unsigned        fan_cap_pct;

  /* The over-temperature shutdown (02.12.2026): 0 = off (the default), 1 = on. Limits and meaning: see PS5TM_OVERHEAT_* above.
     The fan loop hands these to the guard (ps5tm_fanguard_publish_overheat) once per pass; the guard never reads the config. */
  unsigned        overheat_shutdown;
  unsigned        overheat_fast_c;
  unsigned        overheat_fast_s;
  unsigned        overheat_slow_c;
  unsigned        overheat_slow_min;

  /* 1 = the CPU warning limit follows the target: it is never lower than the target in force + 2 (the default:
     this is what the app always did in automatic mode; 0 = warning_cpu_c exactly as typed). The one
     reader is ps5tm_config_warning_cpu_c(). */
  unsigned        warning_follows_target;

  /* The language of the fullscreen app (tile FAKE86921): "" follows the console's system language, else one of
     "de", "en", "es", "fr", "it", "ru". The browser keeps its own choice per browser. */
  char            tv_language[4];

  /* The version of ShadowMountPlus the person named (09.11.2026): "auto" (the default) = find out from its
     config.ini, "old" = up to 1.7beta11 (flat file), "v2" = from 1.7beta12 (sections), "" = not asked yet (only an
     explicitly saved empty word: the browser and the full-screen app then ask once). Decides which line of its
     config.ini the app changes when the file itself does not say (smpcfg.c) and what the texts call that line. */
  char            smp_version[8];

  /* Processor temperature and fan speed as a system notification when the
     controller's microphone button is pressed twice in quick succession (at
     most every 5 s) — see micbutton.c. The key keeps its name from 1.45.x,
     when the PS button was the trigger: config files and the API stay
     compatible, and an "off" saved then stays off. */
  unsigned        ps_button_status;

  /* A game that waits in the background is paused through the console's own service as soon as the home screen is in front
     (bgpause.c, 17.11.2026): a tap on a tile of the app then starts it at once, without the failed first start and the
     error message that ShadowMountPlus's clean-up in between used to cause. 1 = on (default). */
  unsigned        bg_pause;

  /* 1 = the browser app fills the whole TV as soon as its tile opens it (webfull.c, 17.12.2026); 0 (default) = it opens in the
     browser's usual window, and the square button or "Vollbild" switches. */
  unsigned        web_fullscreen;

  /* The serial number of the console on the System page and in the full-screen app (21.11.2026): 0 = only the last four
     characters (the default), 1 = the whole number. The whole number leaves the app only while this is 1 (GET /api/v1/system,
     "serial"); the app has no login, so every device on the home network could read it then. */
  unsigned        serial_full;

  /* Look for a newer release of the app on GitHub once a day and only say so (selfupdate.c, 08.12.2026); nothing is installed without
     the person's click. 1 = on (default, decision of the user), 0 = off. */
  unsigned        update_check;

  /* "Covers & Metadaten speichern" on the games page: the list keeps covers and the
     results of its slow checks in /data/PS5-Cooling-Center/covers_and_more and uses
     them at the next scan — see libcache.c. Off until someone switches it on. */
  unsigned        library_cache;

  /* Which optional probes may run — see probe.c. Zero is the safe state and
     the default; each bit is switched on individually while hunting for the
     one that freezes the console. */
  unsigned        probe_mask;

  /* Per-title overrides. When the running game matches, its target and
     profile replace the global ones until it stops. */
  ps5tm_game_rule_t game_rules[PS5TM_MAX_GAME_RULES];
  unsigned          game_rule_count;
} ps5tm_config_t;

extern ps5tm_config_t g_config;

void ps5tm_config_defaults(ps5tm_config_t *cfg);
void ps5tm_config_clamp(ps5tm_config_t *cfg);
void ps5tm_config_apply_profile(ps5tm_config_t *cfg);
/* The CPU warning limit in force, in degrees: warning_cpu_c, or - with warning_follows_target in automatic mode - at
   least target_c + 2 (target_c <= 0 = use cfg->target_temp_c; pass the target in force when a game's rule or the night
   mode changed it). Pure function of its arguments: call it with the config lock held, or on a copy. */
int  ps5tm_config_warning_cpu_c(const ps5tm_config_t *cfg, int target_c);
/* True for a dotted-quad IPv4 address — the only thing bind_address can be. */
int  ps5tm_config_bind_valid(const char *s);
/* True for "" (follow the console) and the languages the fullscreen app has: de, en, es, fr, it, ru. */
int  ps5tm_tv_language_ok(const char *s);
/* True for "" (not asked yet), "auto", "old" and "v2". */
int  ps5tm_smp_version_ok(const char *s);
/* The saved word (smp_version) in out; takes the config lock. */
void ps5tm_config_smp_version(char *out, size_t n);
int  ps5tm_config_load(void);
/* Writes the settings file. Must NOT be called with the config lock held: it
   takes a snapshot under the lock and does the disk I/O — which can wait for
   seconds while a copy job has the drive busy — outside it, so that the fan
   worker, which takes the lock several times a second, never queues behind a
   write. Change g_config under the lock, release it, then save. */
int  ps5tm_config_save(void);
void ps5tm_config_lock(void);
void ps5tm_config_unlock(void);

/* A timed probe session ("Diagnose 2/5/10 Min."): the new mask is in force in
   memory at once, the PREVIOUS one is what reaches the disk, and ps5tm_config_
   tick() puts the previous one back when the time is up — with the page gone,
   the browser closed, or the payload restarted in between (then simply by the
   file). A plain change of probe_mask cancels it. */
void ps5tm_config_probe_revert_arm(unsigned previous_mask, unsigned seconds);
void ps5tm_config_probe_revert_cancel(void);
/* 1 while a revert is pending, with the mask that will come back and the
   seconds left. */
int  ps5tm_config_probe_revert_state(unsigned *mask, unsigned *seconds_left);
void ps5tm_config_tick(void);              /* about once a second */


/* --------------------------------------------------------------- logging */

#define PS5TM_LOG_CAPACITY 256

typedef struct {
  uint64_t timestamp_ms;
  char     level[8];    /* INFO / WARN / ERROR */
  char     code[48];
  char     message[384]; /* room for a path and the reason behind it (was 192: long paths cut off the cause; review 15.10.2026) */
} ps5tm_log_entry_t;

void ps5tm_log_init(void);
void ps5tm_log(const char *level, const char *code, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
/* Copies at most `max` entries (oldest first) into `out`; returns the count. */
unsigned ps5tm_log_snapshot(ps5tm_log_entry_t *out, unsigned max);
/* Starts the thread that appends every entry to PS5TM_APPLOG_PATH, so the log outlives a restart (log.c). Once, after
   the data folder exists; the entries logged before are written too. */
#define PS5TM_APPLOG_PATH     PS5TM_DATA_DIR "/app.log"
#define PS5TM_APPLOG_OLD_PATH PS5TM_DATA_DIR "/app.old.log"
void ps5tm_log_file_start(void);
void ps5tm_log_stamp(uint64_t ms, char *out, size_t n);   /* "2026-12-30 19:10:00" on the console's clock; UTC, with a Z, while its zone is not known */
void ps5tm_log_file_flush(void);                    /* write what is pending now (before something that may end the run) */
void ps5tm_log_file_end(const char *why);           /* pending lines, then the run's end line; nothing more after it */
void ps5tm_log_file_resume(void);                   /* after an end line whose ending did not happen */
void ps5tm_log_file_crash_signal_safe(int sig);     /* the end line from a crash handler */

/* Serializes fragile Sony API calls across multiple worker/request threads. */
void ps5tm_sony_api_lock(void);
/* The same lock without waiting: 1 when taken (release it with ..._unlock), 0
   when another thread holds it. The fan worker only ever uses this one — a
   thread that queues for the lock waits as long as whoever holds it sits in a
   Sony service. */
int  ps5tm_sony_api_trylock(void);
void ps5tm_sony_api_unlock(void);

/* Around every call of the SDK's kernel_... functions: they all read and write through one pair of sockets and one pipe, so that two threads
   at once could write to each other's address (review 17.12.2026). Recursive, held for a moment only, nothing else is waited for under it. */
#if defined(PS5TM_HOST_TEST) && !defined(PS5TM_TEST_KERNEL_LOCK)       /* test/unjail brings its own and checks it */
#define ps5tm_kernel_lock()   ((void)0)
#define ps5tm_kernel_unlock() ((void)0)
#else
void ps5tm_kernel_lock(void);
void ps5tm_kernel_unlock(void);
#endif

#define PS5TM_INFO(code, ...)  ps5tm_log("INFO",  code, __VA_ARGS__)
#define PS5TM_WARN(code, ...)  ps5tm_log("WARN",  code, __VA_ARGS__)
#define PS5TM_ERROR(code, ...) ps5tm_log("ERROR", code, __VA_ARGS__)

/* Wall-clock milliseconds: for timestamps a person reads. */
uint64_t ps5tm_now_ms(void);
/* Milliseconds on a clock that only runs forward. For anything measured as a
   difference — deadlines, TTLs, a job's elapsed time: the wall clock steps
   when the console syncs its time, and a difference taken across such a step
   is garbage (as an unsigned value, an enormous one). */
uint64_t ps5tm_mono_ms(void);


/* ---------------------------------------------------------- notifications */

/* Shows a toast on the console itself. */
void ps5tm_notify(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* The same text through the old plain call (top left, as a payload loader shows its messages). */
void ps5tm_notify_plain(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* A toast with one button that opens action_url (notify.c). 0 = accepted. */
int  ps5tm_notify_action(const char *message, const char *sub,
                         const char *icon_path, const char *action_name,
                         const char *action_url);
/* Writes the console's LAN address into `out`; returns 0 when one was found. */
int  ps5tm_local_ip(char *out, size_t out_len);
/* The text (up to 106 bytes) as an SVG picture of its QR code (qr.c). 0, or -1 when it is too long or out too small. */
int  ps5tm_qr_svg(const char *text, char *out, size_t out_size);
/* The address of the web interface, "http://<address>:<port>/" (api.c): 0, or -1 when the console has no address. */
int  ps5tm_web_url(char *out, size_t n);


/* -------------------------------------------------------------- platform */

/* Adapter states — these strings are understood by the web UI. */
#define PS5TM_ADAPTER_READY        "ready"
#define PS5TM_ADAPTER_UNAVAILABLE  "unavailable"
#define PS5TM_ADAPTER_FAULTED      "faulted"

#define PS5TM_SOC_CHANNELS 8
#define PS5TM_MAX_CORES    8    /* physical cores */
#define PS5TM_MAX_CPUS     16   /* logical CPUs, two per core */

/* The SoC's own power telemetry, read through sceKernelGetSocPowerConsumption
   — see telemetry.c. Eight rails of {mW, mV, mA}. */
#define PS5TM_POWER_RAILS 8

typedef struct {
  int      valid;
  uint32_t mw[PS5TM_POWER_RAILS];
  uint32_t mv[PS5TM_POWER_RAILS];
  uint32_t ma[PS5TM_POWER_RAILS];
  /* The words after the rails. Recorded, not interpreted: the only public
     reading of them carries a question mark on every name. */
  uint8_t  aux_c[4];
  uint32_t aux_word[3];
  uint64_t sampled_ms;
  /* The CPU rails (2 and 3) are a measurement only if they move. On this
     PS5 Pro they did not: 111.4 W for a full hour of play while the GPU rail
     changed at nearly every sample (27.09.2026). Set once they have changed
     three times within a minute — see telemetry.c. */
  int      cpu_live;
} ps5tm_power_t;

/* Live clocks from sceKernelGetSocClock / sceKernelGetCpuCoreClock, as
   opposed to the power-mode table in clocks.c, which only changes when the
   mode does. */
#define PS5TM_SOC_CLOCK_DOMAINS 26

typedef struct {
  int      valid;
  int      gfx_mhz;          /* domain 20 */
  int      gfx_limit_mhz;    /* domain 25 */
  int      uclk_mhz;         /* domain 23 */
  int      fclk_mhz;         /* domain 24 */
  uint32_t domain[PS5TM_SOC_CLOCK_DOMAINS];
  int      cores_valid;
  int      core_mhz[PS5TM_MAX_CORES];
  uint64_t sampled_ms;
} ps5tm_live_clocks_t;

/* Frames per second from the display engine's flip counter (/dev/dce). */
typedef enum {
  PS5TM_FPS_OFF         = 0,   /* probe switched off or not yet tried */
  PS5TM_FPS_OK          = 1,
  PS5TM_FPS_REFUSED     = 2,   /* the device would not open for us */
  PS5TM_FPS_IOCTL_ERROR = 3,
  PS5TM_FPS_NO_GAME     = 4    /* switched on, but no game in front to count */
} ps5tm_fps_state_t;

typedef struct {
  int      valid;            /* a rate over a full interval exists */
  double   fps;
  uint64_t flips;            /* the raw counter */
  int      state;            /* ps5tm_fps_state_t */
  int      last_errno;
} ps5tm_fps_t;

typedef struct {
  int cpu_c,  cpu_valid;
  int soc_c,  soc_valid;    /* hottest of SoC channels 1..7, see platform.c */
  /* Channel 7, the sensor nearest the graphics unit. Read on every console,
     but measured only on a PS5 Pro, so the API names it only there — see
     ps5tm_sysinfo_gpu_channel_known(). Channels 0-2 carried names until
     1.45.1 ("damped", power supply, M.2); the same measurement refuted all
     three, and they are raw channels like the rest now. */
  int gpu_c,  gpu_valid;

  /* Every SoC channel, for the diagnostics view. */
  int soc_raw[PS5TM_SOC_CHANNELS];
  int soc_raw_valid[PS5TM_SOC_CHANNELS];

  /* Mean over every logical CPU that could be measured — all sixteen since
     1.45.0, only 0..7 before. */
  double cpu_load_pct; int cpu_load_valid;
  /* Physical cores: the mean of each core's two logical CPUs. */
  int    core_pct[PS5TM_MAX_CORES];
  int    core_count;

  /* Logical CPUs 0..15, -1 where not measured. The system's share is the set
     this process may run on (0xea00 on FW 12.00: 9, 11, 13, 14, 15); games
     get the rest. */
  int      cpu_pct[PS5TM_MAX_CPUS];
  int      cpu_count;
  unsigned system_cpu_mask;
  double   game_load_pct;   int game_load_valid;
  double   system_load_pct; int system_load_valid;
  /* The pre-1.45.0 figure, the mean of logical CPUs 0..7. Only the long-term
     cooling record uses it: its operating window is defined in these units,
     and weeks already on disk were counted with them. */
  double   cpu_load_legacy_pct; int cpu_load_legacy_valid;

  long   cpu_mhz;      int cpu_mhz_valid;
  int    cpu_mode;     int cpu_mode_valid;
  /* Sum of all power rails, kept under its old name for existing readers. */
  double soc_power_w;  int soc_power_valid;

  ps5tm_power_t       power;
  ps5tm_live_clocks_t live_clocks;
  ps5tm_fps_t         fps;

  /* The PS5 exposes no GPU utilisation counter; this stays invalid rather
     than being invented. */
  double gpu_load_pct; int gpu_load_valid;

  int fan_duty_pct;    int fan_duty_valid;
  /* Tenths of a percent (0-1000 = 0-100%), scaled with ShellCore's 0-1024
     convention: raw * 1000 / 1024.  Gives one decimal place of resolution
     (e.g. 19.5 % instead of 20 %) so small firmware PWM changes become
     visible. fan_duty_pct is derived from this: (fan_duty_pct10 + 5) / 10. */
  int fan_duty_pct10;
  /* Unscaled controller register. The unit is not documented — exposed raw
     so the reading can be interpreted instead of guessed at. */
  int fan_duty_raw;

  /* Diagnostic: first 8 bytes of the scratch buffer that sceKernelGetCurrentFanDuty
     writes alongside the duty register. Content undocumented — recorded to discover
     whether any byte tracks RPM or a finer duty value. */
  uint8_t fan_duty_scratch[8];
  int     fan_duty_scratch_valid;

  /* Diagnostic: raw 6-byte response from the ICC fan ioctl 0xC0068F06
     (icc_fan_get_fan_manual_duty), read directly without going through the kernel
     wrapper. Bytes 0-1 likely hold the same duty as fan_duty_raw; bytes 2-5 unknown.
     -1 in fan_icc_raw_valid means the ioctl is unavailable on this firmware. */
  uint8_t fan_icc_raw[6];
  int     fan_icc_raw_valid;
} ps5tm_sensors_t;


/* ------------------------------------------------------------ system info
 * Slow-moving facts: identity, uptime and storage. Refreshed on a timer
 * rather than with every dashboard poll.
 */

/* Internal SSD, two M.2 slots and eight USB mount points — the most the
   console can present at once. The old limit of 6 silently truncated the
   list before the enumeration below even got that far. */
#define PS5TM_MAX_VOLUMES 12

typedef struct {
  char     label[40];
  char     path[40];
  char     device[64];   /* mount source, used to reject duplicates */
  uint64_t total_bytes;
  uint64_t used_bytes;
  uint64_t free_bytes;
} ps5tm_volume_t;

typedef struct {
  char     model[128];
  char     serial_masked[48];
  char     serial[48];           /* the whole number; handed out only while the setting serial_full is on (api.c handle_system) */
  uint32_t firmware;

  uint64_t uptime_sec;          int uptime_valid;
  /* Betriebsstunden, Startzähler, Einschaltgrund, Sonys Übertemperatur-Melder,
     RAM/VRAM und die Gerätevariante standen hier. Alle am 31.07.2026 entfernt:
     die Aufrufe melden auf FW 12.00 Erfolg und schreiben nichts. Die Messung
     und der Grund stehen über den Symboldeklarationen in sysinfo.c. */

  ps5tm_volume_t volumes[PS5TM_MAX_VOLUMES];
  unsigned       volume_count;

  /* True only when an M.2 expansion drive is really mounted. Until 1.45.1
     this also gated SoC channel 2 as the drive's temperature; that channel
     turned out to sit on the chip (see platform.c), so no temperature is
     attributed to the drive any more. */
  int m2_present;

  /* Firmware as the system itself reports it, next to our own decode of the
     kernel word — when the two disagree, that is worth seeing. */
  char firmware_text[32];   int firmware_text_valid;

  /* The display the console is plugged into. */
  char tv_name[64];
  int  tv_width, tv_height;   int tv_resolution_valid;
  int  tv_refresh_hz;         int tv_refresh_valid;
  int  tv_hdr;                int tv_hdr_valid;

  /* Network, as far as the connection manager will tell us. */
  int  net_up;
  char net_ssid[36];          int net_wifi;      /* 0 = cable, 1 = wireless */
  char net_ip[16];
  int  net_rssi_pct;          int net_rssi_valid;
  int  net_link_mbit;         int net_link_valid;
  int  net_band_ghz10;        int net_band_valid; /* 24 or 50, in tenths     */
  int  net_nat_type;          int net_nat_valid;
} ps5tm_sysinfo_t;

/* Cached; recomputed at most once every few seconds. */
void ps5tm_sysinfo_get(ps5tm_sysinfo_t *out);
/* Background thread only: may block inside a system service. */
void ps5tm_sysinfo_refresh(void);
/* 1 when `path` (a volume of the list above) is a mount right now: the list is read every five seconds (probe.c), a drive that was ejected or pulled
   stays in it for that long, and its mount point is then a plain folder on the small system partition (about 2 MB free). The file manager showed
   such a drive as "usb0 2 MB frei" (21.11.2026). The internal storage and a drive that is being ejected are not asked. */
int  ps5tm_volume_mounted_now(const char *path);
/* 1 when the drive the path lies on (/mnt/usbN, /mnt/extN) is mounted, or the path is on no such drive: asked before folders are made below a
   drive's mount point, which a pulled stick leaves behind as an empty folder of the system partition. */
int  ps5tm_path_drive_present(const char *path);
/* Whether SoC channel 7 may be called the graphics side on this model. */
int  ps5tm_sysinfo_gpu_channel_known(const ps5tm_sysinfo_t *info);

/* Fills the network and display fields above. Separate because it talks to
   two further system libraries that the rest of sysinfo does not need. */
void ps5tm_netdisp_fill(ps5tm_sysinfo_t *info);
/* 1 connected to a network (an address obtained), 0 not, -1 not known (netdisp.c). */
int  ps5tm_net_connected(void);
/* The DNS servers in the console's network settings, up to two IPv4 addresses as text; returns how many (netdisp.c). */
int  ps5tm_net_dns_servers(char out[2][16]);


/* ------------------------------------------------------------- game state */

typedef struct {
  char        title_id[16];    /* e.g. "PPSA01650"; empty when nothing runs */
  char        title_name[128]; /* display name, falls back to the id        */
  char        title_version[16];/* from the title's own metadata, may be "" */
  unsigned    app_id;
  unsigned    game_app_id;     /* the application id the kernel names for the game's process (0 when not asked or not found) */
  unsigned    focus_id;
  int         focus_remembered;/* focus_id is from an earlier pass: its line
                                  has scrolled out of the kernel buffer      */
  int         foreground;      /* the game currently owns the controller    */
  int         suspended;       /* paused in the background                  */
  int         home_scene;      /* the shell's last scene change went to the home screen (not an overlay, not an app) */
  const char *state;           /* short label for the dashboard             */
  /* Which route produced this reading, so a wrong answer can be traced to
     its source instead of guessed at: "bigapp", "msgbuf" or "none". */
  const char *source;
} ps5tm_gamestate_t;

void ps5tm_gamestate_get(ps5tm_gamestate_t *out);
/* 1 once a refresh has produced a reading. Before that — and for good while
   the game probe is switched off — ps5tm_gamestate_get() answers "wird
   ermittelt" with foreground 0, which is not the same as "no game in front". */
int  ps5tm_gamestate_measured(void);
/* How long ago the last reading was taken, in milliseconds on the monotonic
   clock; UINT64_MAX before the first one. A game probe that is stuck leaves
   its last answer in place, and whoever acts on that answer has to be able to
   tell that it is old. */
uint64_t ps5tm_gamestate_age_ms(void);
/* The title of a game: out of one param.json (or param.sfo, by the ending), or from the system's records of installed and
   registered titles by its id. 0 when found (gamestate.c; for the file manager, 25.11.2026). */
int ps5tm_title_from_param(const char *path, char *name, size_t name_len);
int ps5tm_title_installed(const char *title_id, char *name, size_t name_len);
int ps5tm_saves_title_name(const char *title_id, char *name, size_t name_len);   /* savebackup.c: also games not installed now */

/* The games on the home screen, read from the system's app database — see
   library.c. The JSON is the caller's to free; the cover path is one of the
   title's own metadata files, or the call fails. */
struct cJSON *ps5tm_library_json(void);
/* The list is stale the moment a job has moved, copied or converted something:
   the next ps5tm_library_json() reads again instead of waiting out its TTL. The macro hands on the calling line, which
   GET /api/v1/diag/requests counts (12.12.2026: why the list's mark changed without a job). */
void          ps5tm_library_forget_at(const char *where);
#define PS5TM_STR2_(x) #x
#define PS5TM_STR_(x)  PS5TM_STR2_(x)
#define ps5tm_library_forget() ps5tm_library_forget_at(__FILE__ ":" PS5TM_STR_(__LINE__))
/* Counts for GET /api/v1/diag/requests (src/reqstats.c, 12.12.2026): each /api/ request, and each forget of the games list by source line. */
void          ps5tm_reqstats_note(const char *method, const char *path, const char *peer, const char *agent);
void          ps5tm_reqstats_forget(const char *where);
struct cJSON *ps5tm_reqstats_json(void);
/* A short mark that changes when the games list may have changed (app.db counter, forgets, ShadowMountPlus's folders); GET /api/v1/library/stamp. */
void          ps5tm_library_stamp(char *out, size_t n);
/* Image probe (library.c): a background thread that, a little after the start and then now and then, mounts each image game
   whose adaptations are unknown (ShadowMountPlus mounts images only while a game runs), reads them and releases the image
   again. probe_now() asks for a round at once; 0 when one was requested, -1 when the thread is not running. */
void          ps5tm_library_probe_start(void);
int           ps5tm_library_probe_now(void);
/* Every title id the app database lists as installed (tbl_contentinfo), read
   afresh. Writes up to `max` of them into `ids` and returns how many there are
   — more than `max` means the list is incomplete — or -1 when the database
   cannot be read, in which case nothing is known. */
int           ps5tm_library_installed_ids(char (*ids)[12], int max);
/* One title of the app database, for checking an installation: 1 when it is listed (ver gets the version its
   AppInfoJson names, "" when it names none), 0 when it is not, -1 when the database cannot be read. */
int           ps5tm_library_title_info(const char *title_id, char *ver, size_t ver_len);
/* Every PS5 (PPSA) and PS4 (CUSA) game of the app database with its version
   (CONTENT_VERSION, APP_VER for PS4), content id, name and Sony's update list (VERSION_FILE_URI, PS5). How many, or -1. */
typedef struct {
  char title_id[12];
  char name[128];
  char content_id[40];
  char version[16];
  char ver_uri[256];
} ps5tm_libupd_t;
int           ps5tm_library_update_titles(ps5tm_libupd_t *out, int max);
/* 1 when the games page lists the title, 0 for apps and homebrew tiles (YouTube...), -1 when the list is unknown. */
int           ps5tm_library_is_game(const char *title_id);
int           ps5tm_library_is_game_known(const char *title_id);   /* the same without waiting for a read of the list: -1 when it is not read yet */
/* Is a content id (a DLC's, for one) listed in the app database? 1, 0, or -1 when it cannot be read. */
int           ps5tm_library_content_listed(const char *content_id);
int           ps5tm_library_cover(const char *title_id, char *path,
                                  size_t path_len);
int           ps5tm_library_launch_info(const char *title_id,
                                        char *name, size_t name_len,
                                        char *link, size_t link_len);
/* Starts the title in front, as the Homebrew Launcher does. >= 0 is the new
   app id; < 0 the launcher's refusal (0x80940010: already running). */
int           ps5tm_library_start(const char *title_id);
/* After a start from the console's own browser: a background thread asks the
   shell to go home, which closes the browser, then brings the title forward
   through its tile link. close_browser 0 skips the first step. Returns 0
   when the thread was started. */
int           ps5tm_library_hand_over(const char *title_id, int close_browser);
/* The console's browser closed at once, before the game is launched (a thread of its own); 0 when it is on its way. A hand-over with
   close_browser 0 then only brings the game to the front. */
int           ps5tm_library_close_browser(void);
/* Opens the console's browser on url (the starter app asks for it over POST /api/v1/open-ui); 0 = asked. */
int           ps5tm_open_ui(const char *url);
/* A link of the console's menu for the person at the TV; 0 = accepted (webfull.c). */
int           ps5tm_library_open_link(const char *uri);
/* The name and where a title's data really lies — a folder, or the image
   file ShadowMountPlus mounts — for a title on the list with either.
   Returns 0 on success. */
int           ps5tm_library_copy_info(const char *title_id,
                                      char *name, size_t name_len,
                                      char *source, size_t source_len);
/* 1 when the list has the title as a PS4 game (its param.json or param.sfo says so), 0 when not or not listed. */
int           ps5tm_library_is_ps4(const char *title_id);

/* For deleting a game (gamedelete.c): what the title is and where it lies. */
typedef struct {
  char    name[128];
  char    format[8];       /* as on the list; "pkg" is what the system installed */
  char    path[256];       /* the app folder, or the image/folder ShadowMountPlus mounts */
  char    version[16];
  int     smp;             /* ShadowMountPlus manages it */
  int64_t size;            /* bytes, -1 when not known */
  int     kraken_pkg;      /* Kraken Mount plays it (format and path then empty): 1 from a .pkg file, 2 from its folder Kraken-Games */
  int     kraken_held;     /* Kraken Mount plays it from a folder or an image that ShadowMountPlus does not list */
  int     new_title;       /* registered in the last 5 minutes (installTime of the console): ShadowMountPlus may not list it yet */
} ps5tm_libdel_t;
/* What the pages say for a game Kraken Mount plays from a .pkg file, where a folder or an image would be needed (audit 30.11.2026, L7). */
#define PS5TM_KRAKEN_PKG_WHY "Kraken Mount spielt dieses Spiel aus einer .pkg-Datei: Darin lässt sich nichts ändern."
/* ... and for one it plays from a folder or an image in Kraken-Games (audit 30.11.2026 abends: those got ShadowMountPlus's "not known") */
#define PS5TM_KRAKEN_GAMES_WHY "Kraken Mount spielt dieses Spiel aus dem Ordner Kraken-Games. Das geht hier nur für Spiele von ShadowMountPlus; die Dateien selbst lassen sich im Dateimanager kopieren."
#define PS5TM_KRAKEN_WHY(k) ((k) == 2 ? PS5TM_KRAKEN_GAMES_WHY : PS5TM_KRAKEN_PKG_WHY)
/* 0 and *out filled for a title on the list. */
int           ps5tm_library_delete_info(const char *title_id, ps5tm_libdel_t *out);
/* What the title's own sce_sys/param.json says (library.c), read in an image or dump folder without unpacking: its real version
   and versionFileUri (Sony's update list; "" when absent or not an https .xml). 0 when param.json was read, -1 when not. */
int           ps5tm_library_param_info(const char *path, const char *format, char *ver, size_t ver_len, char *uri, size_t uri_len);
/* The backport folder of a title under <scan_root>/backports as ShadowMountPlus picks it (exact title id, else the first folder
   starting with it, e.g. "PPSA12345 Game Name"). 1 and the path in out, 0 when there is none (library.c). */
int           ps5tm_backport_dir(const char *scan_root, const char *title_id, char *out, size_t out_len);

/* Deleting a game or one of the app's backups (gamedelete.c). The plan names exactly what would go and hands out a
   token; only a start with that token (once, for ten minutes) deletes. Saved games are never touched. */
struct cJSON *ps5tm_gamedelete_plan(const char *kind, const char *id, int *http);
int           ps5tm_gamedelete_start(const char *kind, const char *id, const char *token, char *err, size_t err_len);
struct cJSON *ps5tm_gamedelete_status(void);
int           ps5tm_gamedelete_busy(void);
struct cJSON *ps5tm_gamedelete_backups_json(void);
/* The original of a game that was converted, copied or unpacked (origafter.c calls these; no token: the person's choice was made before the job
   started and the checks are made again here). _ok: 0 when the data at path (a folder or an image file) may go now, else -1 with the reason in
   why. The delete itself: exactly that path (ShadowMountPlus lets the title go first when it lists this very data); was (may be NULL) is what
   lay there when the choice was made. An HTTP status: 200 when it runs, else err says why. */
struct stat;
int           ps5tm_gamedelete_original_ok(const char *id, const char *path, char *why, size_t why_len);
int           ps5tm_gamedelete_original(const char *id, const char *name, const char *path, const struct stat *was, char *err, size_t err_len);
/* The same job, but the original is renamed into target (an absolute path on the same file system; its folder is made) instead of being deleted: a move that needs no
   copy. ShadowMountPlus lets the title go first. A rename the file system refuses (EXDEV) ends the job failed with "(EXDEV)" in its error and changes nothing. */
int           ps5tm_gamedelete_original_rename(const char *id, const char *name, const char *path, const struct stat *was, const char *target, char *err, size_t err_len);

/* "Original danach" (origafter.c, 18.11.2026): after a conversion, a copy or an unpack the person can have the original of the game deleted or
   moved to a folder ShadowMountPlus does not search, so that the title is not on the console twice. The choice is checked before the job starts
   (prepare), noted when it has started (arm, then commit) and carried out by a thread of its own once the job ended well (the job modules call
   ps5tm_orig_job_done at their end). kind: "convert", "copy" or "unpack". */
#define PS5TM_ORIG_KEEP   0
#define PS5TM_ORIG_DELETE 1
#define PS5TM_ORIG_MOVE   2
typedef struct {
  int      mode;              /* PS5TM_ORIG_* */
  char     title[12];
  char     name[128];
  char     path[320];         /* the original: the folder or the image file the title runs from, as the library lists it before the job */
  char     dest[300];         /* move: the folder the original goes into, normalised; it lands in <dest>/<its own name> */
  uint64_t dev, ino;          /* what lay at path when the choice was made */
} ps5tm_orig_req_t;
/* after: "keep" (or NULL/""), "delete" or "move"; dest for "move". 0 when the job may start (r then says what is to be done afterwards); else an
   HTTP status (400, 404 or 409) with the reason in err and nothing started. */
int           ps5tm_orig_prepare(const char *kind, const char *title_id, const char *after, const char *dest,
                                 ps5tm_orig_req_t *r, char *err, size_t err_len);
/* The same, with the path the person confirmed (the page's "orig_path": the original it showed): another original now (the library or ShadowMountPlus lists
   the title from another place) is refused with 409 and nothing is started. expect_path NULL or "": not compared. */
int           ps5tm_orig_prepare_for(const char *kind, const char *title_id, const char *after, const char *dest, const char *expect_path,
                                     ps5tm_orig_req_t *r, char *err, size_t err_len);
/* The same for a request body: "orig_after", "orig_dest", and the older "delete_source": true (= "delete"). */
int           ps5tm_orig_prepare_body(const char *kind, const char *title_id, const struct cJSON *body, ps5tm_orig_req_t *r, char *err, size_t err_len);
/* Before the job is started: the choice is noted as "pending". 0 when it is, -1 when the list of choices is full, -2 when the same kind of job
   of the same title has a choice open already (it is not replaced: the job it belongs to would lose it). After the start: commit with started 1
   (the job ran: its end carries the choice out) or 0 (it was refused: the note is dropped). No-ops for "keep". */
int           ps5tm_orig_arm(const ps5tm_orig_req_t *r, const char *kind);
void          ps5tm_orig_commit(const ps5tm_orig_req_t *r, const char *kind, int started);
/* A job ended (call it while the job still counts as busy, so that the next one of a queue cannot start in between). target: where its result
   lies (needed: without it nothing is deleted). ok: 0 the job did not end well, 1 it did, 2 it did but its result was only spot-checked ("Schnell"):
   enough for a move (the copy of the original is checked on its own), not for a delete; 3 it did, but the original stays on purpose (the result lacks links or
   DLC packages, or the cancel came too late): nothing is done, and the note does not call the job unsuccessful. started_ms: when the job began (ps5tm_mono_ms; 0 when not known):
   the end of a job that began before the choice was noted belongs to another job and is not taken for this one's. Records only: nothing slow happens in the
   caller's thread. */
void          ps5tm_orig_job_done(const char *kind, const char *title_id, int ok, const char *target, uint64_t started_ms);
/* A job ended before it did anything and its queue starts it again by itself (ps5tm_convqueue_again): the choice is taken back without a word, as if the
   start had been refused; the next start notes it afresh. started_ms as above. */
void          ps5tm_orig_job_again(const char *kind, const char *title_id, uint64_t started_ms);
/* 1 while a choice is being carried out (the original is copied or deleted): no other job of the app starts beside it (src/jobreg.c). Not for the thread that
   carries it out itself. */
int           ps5tm_orig_busy(void);
/* At the start of the app: what was open when it ended is reported (a choice that was waiting is gone, a delete that was under way left the rest of the original)
   and the note about it removed. */
void          ps5tm_orig_recover(void);
void          ps5tm_saves_recover(void);   /* at start: an exchange of save images that a run did not finish is finished or taken back; old copies of the save database and unused uploads go */
/* The convert queue waits here before it starts the next entry, as long as a choice of an earlier one is still to be carried out (at most max_s). */
void          ps5tm_orig_gate(int max_s);
struct cJSON *ps5tm_orig_plan_json(const char *title_id, int *http);
struct cJSON *ps5tm_orig_check_json(const char *title_id, const char *dest, int *http);
struct cJSON *ps5tm_orig_status_json(void);

/* The file manager (filemgr.c): 1 while it copies, moves or deletes. */
int           ps5tm_filemgr_busy(void);
/* A Kraken Mount sent by hand takes the NTFS drives over (kraken.c, ntfsvol.c ps5tm_ntfs_yield; 19.12.2026): a job that writes to one stops now,
   as with "Abbrechen", and its note says why; one that only reads from one goes on to its end (it keeps its drives: ps5tm_ntfs_pin). An upload
   onto one stops by itself (fm_ntfs.inc). 1 when a job was stopped. */
int           ps5tm_filemgr_ntfs_taken(void);
/* 1 while the file manager reads from a drive for a request (folder list, view, size, download): they run in the thread of the request and are no
   job, so ps5tm_filemgr_busy() does not see them. An eject of a drive waits for them (usbeject.c, jobreg.c) - 21.11.2026. */
int           ps5tm_filemgr_reading(void);
/* 1 while the drive that `path` lies on is being ejected (usbeject.c): the file manager reads nothing from it then. */
int           ps5tm_usbeject_covers(const char *path);
/* As ps5tm_usbeject_covers, and for 30 s more after an eject went through: the drive that was ejected and is still plugged in announces itself
   again within seconds (kernel log of the Pro, 21.11.2026), and a background walk down a drive that is just coming back is I/O on a bridge that
   is not settled. The scanners of the app (PS4Mount, the library) keep away while this is 1 (22.11.2026). */
int           ps5tm_usbeject_settling(const char *path);
/* A search of the file manager on the drive of `mount` (/mnt/usb0, /ntfs0 …; NULL: any) is stopped and waited for (up to 3 s): an eject, the end of the app. */
void          ps5tm_filemgr_search_stop(const char *mount);
void          ps5tm_filemgr_shutdown(void);                             /* the app ends: a running copy/move/delete is asked to stop */

/* The history of the app's jobs (jobhist.c): one line per finished job in /data/PS5-Cooling-Center/history.jsonl.
   result is "done", "failed" or "cancelled"; detail, error may be NULL. */
void          ps5tm_hist_add(const char *kind, const char *title, const char *detail, const char *result,
                             const char *error, uint64_t bytes, uint64_t dur_ms);
/* the same with fields of its own (an object, taken over and freed; NULL: none). A line too long with them is written without them. */
void          ps5tm_hist_add_more(const char *kind, const char *title, const char *detail, const char *result,
                                  const char *error, uint64_t bytes, uint64_t dur_ms, struct cJSON *more);
struct cJSON *ps5tm_hist_json(void);
int           ps5tm_hist_clear(void);

/* The AMPR index of a game, ampr_emu.index (amprindex.c, a port of drakmor's build_ampr_index.py). */
int           ps5tm_ampr_build_game(const char *root, const char *place, const char *id, unsigned *files, unsigned *collisions, const int *cancel,
                                    char *why, size_t why_len);              /* with the files of its backport folder */
int           ps5tm_ampr_upper(const char *path, const char *id, char *out, size_t n);   /* that folder: 1, or 0 when there is none */
struct cJSON *ps5tm_ampr_info(const char *title_id, int *http);
int           ps5tm_ampr_start(const char *title_id, char *err, size_t err_len);
struct cJSON *ps5tm_ampr_status(void);
int           ps5tm_ampr_busy(void);
/* The APR-EMU file of a game as a job of the AMPR job (amprindex.c): op "apply" (store = the version's file name),
   "restore" or "remove"; the HTTP status, 200 when started. */
int           ps5tm_ampr_emu_start(const char *lib, const char *op, const char *store, const char *title_id, const char *place, char *err, size_t err_len);

/* The APR-EMU versions built into the app (gen/ampr_emu_blob.c, tools/gen_emu_blob.py): zlib-packed, SHA-256 of the unpacked file. */
typedef struct {
  const char          *name;          /* libSceAmpr.sprx-<version>-<variant> */
  uint32_t             size;          /* unpacked */
  const char          *sha256;
  const unsigned char *z;
  uint32_t             z_size;
} ps5tm_emu_blob_t;
extern const ps5tm_emu_blob_t ps5tm_emu_blobs[];
extern const unsigned         ps5tm_emu_blob_count;

/* The PlayGo stubs built into the app (gen/playgo_blob.c, tools/gen_emu_blob.py playgo): the same table. */
extern const ps5tm_emu_blob_t ps5tm_playgo_blobs[];
extern const unsigned         ps5tm_playgo_blob_count;

/* The DLC modules built into the app (gen/dlc_blob.c, tools/gen_emu_blob.py dlc): the same table, three libraries. */
extern const ps5tm_emu_blob_t ps5tm_dlc_blobs[];
extern const unsigned         ps5tm_dlc_blob_count;

/* The tested LZ4 profiles built into the app (gen/lz4prof_blob.c, tools/gen_lz4_profiles.py, third_party/lz4_profiles,
   written and tested by danthespal, GPL-3.0): the TOML text of each and what picks it for a game (imgjob_lz4.inc). */
typedef struct {
  const char *id, *file, *label, *tested, *source;
  const char *title_ids;           /* comma separated */
  const char *names;               /* comma separated words of the name: lower-case letters and digits */
  const char *engine;              /* "insomniac", "unity" or "" */
  const char *text;
  unsigned    size;
  const char *sha256;
} ps5tm_lz4prof_t;
extern const ps5tm_lz4prof_t ps5tm_lz4profs[];
extern const unsigned        ps5tm_lz4prof_count;

/* A built-in file unpacked and checked against its SHA-256 (amprlib.c): *data is malloc'd. 0 or an errno. */
int ps5tm_blob_unpack(const ps5tm_emu_blob_t *b, unsigned char **data, size_t *len);
/* A file of a game's fakelib written whole (temporary name, fsync, rename), mode 0755 (amprlib.c). 0 or an errno. */
int ps5tm_put_lib_file(const char *path, const unsigned char *d, size_t n);

/* The APR-EMU file and the PlayGo file of a game (amprlib.c): the versions the person keeps, what a game has, and the
   changes. lib is "ampr" (NULL or "" too) or "playgo"; an unknown lib gives NULL / -1 / EINVAL. */
struct cJSON *ps5tm_amprlib_versions(const char *lib);
struct cJSON *ps5tm_amprlib_state(const char *lib, const char *title_id, const char *place, int *http);
/* Puts the versions built into the app that are not in the store folder (AMPR_EMU, PlayGo) there. The versions JSON afterwards, with "installed": how many were put. */
struct cJSON *ps5tm_amprlib_install_bundled(const char *lib, char *why, size_t why_len);
/* "game" (the game's own fakelib: a folder, or an image mounted read-write) or "backport" (a compressed .ffpfsc, or a
   backport folder that is already there); why is not empty when nothing can be changed. 0, or -1 when the title is not
   on the list. */
int           ps5tm_amprlib_place(const char *lib, const char *title_id, const char *prefer, char *place, size_t place_len, char *why, size_t why_len);
/* op "apply" (store_name), "restore" or "remove"; root is the game's root for the place "game", NULL for "backport".
   0 on success (note holds what else is worth knowing), else an errno with the reason in why. */
int           ps5tm_amprlib_run(const char *lib, const char *op, const char *title_id, const char *root, const char *store_name,
                                char *note, size_t note_len, char *why, size_t why_len);
/* The same straight into a .ffpkg or .ffpfs image (imgedit.c, 05.12.2026): nothing may have the image mounted. *untouched (may be NULL) is 1 when
   the image is as it was (every failure before the end, and a failed write that was put back from the journal). */
int           ps5tm_amprlib_run_image(const char *lib, const char *op, const char *title_id, const char *image, const char *store_name,
                                      char *note, size_t note_len, char *why, size_t why_len, int *untouched);
/* Right before a direct write into an image (amprindex.c): 0 it is free; EBUSY ShadowMountPlus or Kraken Mount has it mounted again (the way
   through ShadowMountPlus is right then); EPERM the game was started meanwhile. why says which. */
int           ps5tm_ampr_image_busy(const char *title_id, const char *image, char *why, size_t why_len);
/* imgundo.c (17.12.2026): a change inside a .ffpkg or .ffpfs that broke off leaves the image half written with <image>.undo beside it. settle: asked
   before the app copies, moves, converts, unpacks, renames or starts an image; takes such a change back. 0 the image is whole (also for a folder or
   any other file); -1 with the reason in why (mounted, being written, not readable): the caller does nothing then. undo_there: 1 while one lies beside
   it. undo_delete: after the app deleted the image. undo_follow: after it was renamed on its drive. write_begin/_end: around a change, so that the
   .undo of one that is under way is never taken back. */
int           ps5tm_image_settle(const char *path, char *why, size_t why_len);
/* The same for a caller that is no job yet: refused as well while a job other than self runs (it could be reading the image); self -1: any job. */
int           ps5tm_image_settle_idle(const char *path, int self, char *why, size_t why_len);
/* For the search after a start of the app (imgsearch.c): the same with no job running, and the answer says what there was. */
enum { PS5TM_IMG_WHOLE = 0, PS5TM_IMG_BACK, PS5TM_IMG_LATER, PS5TM_IMG_MOUNTED, PS5TM_IMG_DEFECT };
int           ps5tm_image_settle_search(const char *path, char *why, size_t why_len);
void          ps5tm_imgsearch_start(void);
void          ps5tm_imgsearch_again(const char *path);   /* look at this image once more (a change in it just failed) */
void          ps5tm_imgsearch_step(uint64_t now, unsigned drives);
int           ps5tm_image_undo_there(const char *path);
void          ps5tm_image_undo_delete(const char *path);
void          ps5tm_image_undo_follow(const char *from, const char *to);
/* Waits until ShadowMountPlus mounts an image that was changed just now (at most 11 s; none otherwise); the seconds waited. */
int           ps5tm_image_rest(const char *path);
void          ps5tm_image_write_begin(void);
void          ps5tm_image_write_end(void);
/* For the check of LZ4 packs: does the APR-EMU the game gets read packs? 0 yes; 1 no (with repair the app's AMPR EMU NG is
   in now); 2 a fakelib2 without the reader wins (left alone, why says so); -1 with why. warn: ShadowMountPlus would replace
   it at the start from its emulator folder by one that reads no packs. root: the game folder. */
int           ps5tm_amprlib_pack_check(const char *title_id, const char *root, int repair, int zstd, char *warn, size_t warn_len,
                                       char *why, size_t why_len);
/* zstd = 1: the check is for zstd packs (06.11.2026), which only ampr-emu-ng reads: the file must be an NG build. Repair puts the
   same file in for both kinds (ps5tm_amprng_name()). */
/* The name of the NG release the app carries, as it stands in the folder AMPR_EMU: "libSceAmpr.sprx-0.5.4-ng" (the newest of the two the app carries). */
const char   *ps5tm_amprng_name(void);
/* ampr-emu-ng builds in the folder AMPR_EMU (amprlib.c): only the two newest versions are offered; the newest plain build (name, version; 1, or 0 when there is none),
   what dropped out and that the app put there itself is deleted (the number), and a file the app fetched is written into the ledger. */
int           ps5tm_amprlib_ng_newest(char *name, size_t nn, char *ver, size_t vn);
int           ps5tm_amprlib_ng_data(uint8_t **data, size_t *dn, char *ver, size_t vn);   /* its bytes (kraken.c); the caller frees them */
/* The fakelib/libSceAmpr.sprx of an image (.exfat, .ffpkg): 1 when there (ver: an ampr-emu-ng build's version, else ""; sha may be NULL), 0 otherwise */
int           ps5tm_amprlib_image_ng(const char *image, char *ver, size_t vn, char sha[65]);
unsigned      ps5tm_amprlib_ng_prune(void);
int           ps5tm_amprlib_ng_note(const char *name);
/* A program the app carries as a zlib stream (tools/gen_blob.py): the bytes unpacked into a new buffer (free it), or NULL when the
   stream does not give exactly raw_len bytes (src/blobz.c). */
unsigned char *ps5tm_blob_inflate(const unsigned char *z, unsigned long z_len, unsigned long raw_len, size_t *out_len);
/* ampr-emu-ng (amprng.c): "ng_release" in the versions JSON names the newest version offered; the fetch (only on the person's request) asks
   GitHub for the newest stable release, and when it is newer than any offered, loads its two files (checked against the SHA256SUMS of the release and the
   mark), puts them into AMPR_EMU, lets the oldest version drop out, and gives the versions JSON with "installed" (files put), "pruned" and "message";
   or NULL with why and an HTTP status (409 already running, 502 check or download failed). */
void          ps5tm_amprng_json(struct cJSON *o);
/* After an ampr-emu-ng version went into a game: 2 and the warning to set update_emulators=0 in ShadowMountPlus (it is on),
   1 and a confirmation (it is off), 0 for any other version (amprlib.c). */
int           ps5tm_amprlib_ng_warning(const char *store_name, char *out, size_t n);
/* The person's "yes" to switching off the automatic fakelib update of ShadowMountPlus (update_emulators in its config.ini):
   0 or an errno with the reason in why; ..._on() tells whether it is on (the default). */
int           ps5tm_amprlib_smp_update(int enabled, char *why, size_t why_len);
int           ps5tm_amprlib_smp_update_on(void);
/* What the surfaces need to name the line of ShadowMountPlus's config.ini right: key (update_emulators or update_enabled),
   format ("none", "flat", "v2"), smp_version (the saved word), warning (when the named version and the file do not fit).
   Added to the object o. */
void          ps5tm_amprlib_smp_info(struct cJSON *o);
/* The name of that line alone, for texts made in C. Never NULL. */
const char   *ps5tm_amprlib_smp_key(void);
struct cJSON *ps5tm_amprng_fetch(char *why, size_t why_len, int *http);

/* KrakenMount (src/kraken.c): Kraken Mount (quer3q) started, asked and stopped by the app. The state is {embedded_version, start_version (always the
   embedded one since 27.12.2026), project, autostart, running, stopping, resting (its ports are closed for rest mode, 0.6.4 and later), starting? (only
   while it does not answer), kraken:{…Kraken Mount's own /api/state…}}. The action is a JSON object with "action": start, stop, rescan, rebuild (id),
   rebuild_all, playgo (id, off), delete (id, path); the result is an HTTP status (200 = done) with a sentence in msg. */
struct cJSON *ps5tm_kraken_state(void);
int           ps5tm_kraken_action(const struct cJSON *body, char *msg, size_t n);
/* Starts a thread that sends Kraken Mount ~5 s after the app's start when the person switched it on in the page (kraken/zustand.txt, krakenboot.h; off from the start since 21.11.2026);
   state adds {autostart, restart_needed, smp_port_taken}. */
void          ps5tm_kraken_boot(void);
/* icon0.png of one of its games (malloc'd); 0 = found. */
int           ps5tm_kraken_icon(const char *title_id, unsigned char **png, size_t *len);

/* The games Kraken Mount lists (for the check of titles two mounters want, src/mounters.c): a copy kept for 10 s, nothing while it does
   not run. kind is "pkg" (a .pkg file) or "folder" (a game folder: Kraken Mount takes those too). backport is the backport folder Kraken
   Mount applies to the game (<scan root>/backports/<TITLE_ID>...), empty when none (23.11.2026). image: since Kraken Mount 0.4.2 an image game
   (.exfat, .ffpkg, .ffpfs, .ffpfsc) is a folder source whose path is the game folder in Kraken Mount's own mount (/mnt/krakenmount/...); image
   is then the image file on the drive, else empty (27.11.2026). Returns how many were filled in. */
#define PS5TM_KRAKEN_MAX 256
/* The folder the app gives Kraken Mount on the internal storage (/data/<it>) and on each drive (<drive>/<it>): it takes .pkg files, game folders
   and images alike there, and ShadowMountPlus does not search it. Until 27.11.2026 it was called FPKG-Games, which made it look as if only FPKGs
   belonged there (user, 27.11.2026). */
#ifndef PS5TM_KRAKEN_GAMES                      /* krakenmig.h names them the same */
#define PS5TM_KRAKEN_GAMES     "Kraken-Games"
#define PS5TM_KRAKEN_GAMES_OLD "FPKG-Games"
#endif
typedef struct {
  char title_id[12];
  char name[96];
  char path[192];
  char kind[8];
  char backport[160];
  char image[192];
  int  duplicate;               /* its list marks it "duplicate": the copy it does not play (28.11.2026) */
} ps5tm_kraken_game_t;
int ps5tm_kraken_games(ps5tm_kraken_game_t *out, int max);
int ps5tm_kraken_merges_fakelib(void);   /* the running one puts the fakelib of a game and of its backport folder together (0.6.3 on); never asks */
int ps5tm_drive_label(const char *mount, char *out, size_t n);   /* "Interne SSD", "usb0", "M.2-Erweiterung" (kraken.c); 0: none */
/* The folder Kraken Mount keeps its game caches in (its /api/state names it; /data/krakenmount/caches until it has): <dir>/<TITLE_ID> holds
   what a .pkg game runs with - eboot.bin, sce_sys, the fakelib it put together. No question to Kraken Mount, never blocks. */
void ps5tm_kraken_cache_dir(char *out, size_t n);
/* Does Kraken Mount search this folder (its settings name it under scanpath)? 1 yes; 0 it runs and does not; -1 not running or not known. */
int ps5tm_kraken_searches(const char *folder);
/* 1 when Kraken Mount's config still names the app's own folders under the old name FPKG-Games (the app moves them to Kraken-Games the next
   time it starts Kraken Mount, kraken.c migrate_folders); 0 for every other list: toggling Kraken Mount changes nothing then. */
int ps5tm_kraken_config_old(void);
/* A game of Kraken Mount deleted from the page Spiele (gamedelete.c, 28.11.2026): its entry with full paths (1 found, 0 it answers and does not list
   it, -1 switched off, -2 busy; too_long: a path of 1000 bytes or more, not taken), whether a given file or folder is one of its sources (the original
   after a copy or a conversion; kpath = the path its delete takes), the delete by Kraken Mount itself (200 when done, msg otherwise; it may take
   minutes), the source its cache stamp names (1 when the title is its own and the source still there), and whether it has an image file mounted. */
typedef struct {
  char title_id[12];
  char name[96];
  char path[1024];
  char kind[8];
  char image[1024];
  int  too_long;
} ps5tm_kraken_entry_t;
int ps5tm_kraken_game_of(const char *title_id, ps5tm_kraken_entry_t *out);
int ps5tm_kraken_find_source(const char *title_id, const char *src, char *kpath, size_t n);
int ps5tm_kraken_delete_game(const char *title_id, const char *path, char *msg, size_t n);
int ps5tm_kraken_source_of(const char *title_id, char *out, size_t n);
/* After the app deleted the game at source: Kraken Mount's stamp for the title that names that source goes too (11.12.2026). */
void ps5tm_kraken_forget_source(const char *title_id, const char *source);
int ps5tm_kraken_image_held(const char *path);
int ps5tm_kraken_image_state(const char *path);   /* 1 held, 0 not, -1 not to be known now (for whoever is about to write into the image) */
/* 1 while ShadowMountPlus's folders go back from Kraken Mount to ShadowMountPlus (it runs and the list still has them, or they were taken out less
   than a minute ago): one and the same source at both is the hand-over then, not two mounters fighting (mounters.c). */
int ps5tm_kraken_smp_handover(void);
/* The eject of a USB drive (usbeject.c, 03.12.2026): Kraken Mount looks through the drives every 10 s on its own and knows nothing of an eject through
   ShadowMountPlus, which suspends only its own scanner. hold: from 0.4.4 its scanning is switched off (POST /api/scanning "off") and the app waits until no
   pass runs any more (/api/state "busy"); an older copy without the switch is only waited for. 0: nothing of Kraken Mount on the drives (or it does not run);
   -1: it was still busy after max_ms, or a copy at rest (0.6.4 and later, its ports closed for rest mode) did not answer in that time (scanning is
   switched on again, msg says why). release_after: switches its scanning on again after ms (0: now), only
   when the app switched it off; a later hold cancels a release that has not come yet. A marker file brings it back after a crash of the app. */
int  ps5tm_kraken_scan_hold(unsigned max_ms, char *msg, size_t n);
/* The same, and *off says whether Kraken Mount really does not look now (it does not run, or its scanning is switched off): 0 when the switch
   did not answer and only no pass happened to run. The eject keeps ps5tm_kraken_scan_hold as it is; the hand-over of old PS4Mount games
   needs the switch (review 14.12.2026). */
int  ps5tm_kraken_scan_hold_ex(unsigned max_ms, char *msg, size_t n, int *off);
void ps5tm_kraken_scan_release_after(unsigned ms);
void ps5tm_kraken_scan_release_now(void);
void ps5tm_kraken_scan_release_stale(void);              /* at the start of the app: a hold the last run did not give back */
/* The hand-over of old PS4Mount games (ps4old.c, 13.12.2026): alive 1 when Kraken Mount is there - it answers on its port, is busy, or has its ports
   closed for rest mode (0.6.4 and later; an ask right after may be refused for some seconds then); rescan asks it to look through its folders now (0 when
   it took the ask). */
int  ps5tm_kraken_alive(void);
#define KRAKEN_PS4  "0.5.0"                           /* the first Kraken Mount that plays PS4 packages */
int  ps5tm_kraken_running_version(char *out, size_t n);   /* 1 when it answers (its version in out), -2 there and not to be asked now (busy, or its ports closed for rest mode), 0 off */
int  ps5tm_kraken_rescan(void);

/* Titles two mounters want at once (src/mounters.c, 14.11.2026): a game Kraken Mount lists that ShadowMountPlus (a folder or an image) or
   PS4Mount manages too. Both write /user/app/<ID> and mount /system_ex/app/<ID>; ShadowMountPlus also rewrites the param.json. An array of
   {title_id, name, kraken:{path, kind}, other:{by:"smp"|"ps4mount", path}}; empty when Kraken Mount does not run. The caller frees it. */
struct cJSON *ps5tm_mounters_conflicts(void);
/* The watcher of fpkgdup.c (15.11.2026): when a title that lies at Kraken Mount and at ShadowMountPlus has ended, it is unmounted at ShadowMountPlus (its own
   /games/unmount) and the person is told; nothing else is touched. */
void ps5tm_fpkgdup_start(void);

/* The recording of the fan regulation (src/fantrace.c, 16.11.2026): one line a second for the last 30 minutes, in memory. */
void  ps5tm_fantrace_add(int cpu_c, int soc_c, int avg_c100, int wish, int fan_x10, int thr_c, int target_c, int profile, int game, int safety, int automatic);
char *ps5tm_fantrace_csv(size_t *len_out);                 /* the table, "zeit_utc;cpu_c;..." ; the caller frees it */
int   ps5tm_fantrace_save(char *name, size_t name_len);   /* into the data folder; 0 or an errno */

/* Dump Forge as the engine of the format "FPKG (Debug-.pkg)" (src/dumpforge.c): its PS5 program is built into the app (only that one is started since
   27.12.2026), started through the loader, asked on 127.0.0.1:8095. The state is {ok, installed (always), version, source ("built_in"), built_in_version,
   running, running_version?, silent, project}. */
typedef struct {
  int      state;             /* 0 running, 1 done, 2 failed; -1 not found */
  char     stage[24];         /* scan, preflight, check, plan, compress, write, verify, finalize */
  int      stage_index, stage_count;
  uint64_t done, total;       /* of the whole job, every pass included (fpkgprogress.h) */
  uint64_t stage_done, stage_total;   /* of this stage alone (Dump Forge 0.6.0 and newer; 0 when it does not say) */
  uint64_t bytes;             /* the package, when done */
  unsigned files;
  char     output[320];
  char     error[400];
  char     log[200];          /* its last line; while the job waits in a held queue, a sentence that says so */
  int      held;              /* Dump Forge 0.7.0: its queue is held (POST /api/queue_hold, set in its own page), new jobs wait */
  int      held_note;         /* log is the sentence about the held queue, not a line of Dump Forge */
  int      has_compress;      /* the job's stages name "compress" (Dump Forge 0.7.0 PS4 package: files, then digests in "write") */
} ps5tm_dumpforge_job_t;
struct cJSON *ps5tm_dumpforge_state(void);
int           ps5tm_dumpforge_job_version(char *version, size_t n);                       /* the version a job would go to: 1 one that runs, 0 the built-in one, -1 ("?") one that runs and does not answer now */
int           ps5tm_dumpforge_lacks_zstd_unpack(int probe_running, char *ver, size_t vn); /* 1: the Dump Forge a job would use is older than 0.5.0 (probe_running: asks the running one too); -1: one runs and does not answer */
int           ps5tm_dumpforge_lacks_image_pack(int probe_running, char *ver, size_t vn);  /* 1: older than 0.5.6, which writes an image with the game packed straight in (19.11.2026); -1 as above */
int           ps5tm_dumpforge_builds_ps4pkg(int probe_running, char *ver, size_t vn);     /* -1: one runs and does not answer; 1: it builds the PS4 package of a PS4 game (op "ps4pkg", 14.12.2026) */
int           ps5tm_dumpforge_older_than(const char *min, int probe_running, char *ver, size_t vn);   /* 1 older, 0 not (or no version known), -1 one runs and does not answer in time */
/* Keeps the home-screen tile /user/app/<tile_id> of a helper program (Kraken Mount, Dump Forge) away while the app starts it: an empty file
   takes the place of the folder, which the program leaves alone; an existing tile stays (tilekeep.c). The file is not for good: it is taken
   away again after delay_s seconds (_release_later) and at the start of the app (_release_stale), so that the program, started by the person
   on its own, makes its tile. */
void          ps5tm_tile_keep_away(const char *tile_id, const char *name);
void          ps5tm_tile_release(const char *tile_id);
void          ps5tm_tile_release_later(const char *tile_id, unsigned delay_s);
void          ps5tm_tile_release_stale(void);
int           ps5tm_dumpforge_running(void);
int           ps5tm_dumpforge_start(char *msg, size_t n);              /* 0 = running, -1 with a sentence */
int           ps5tm_dumpforge_start_c(char *msg, size_t n, int (*cancelled)(void)); /* as the start; the wait ends when cancelled() says 1 */
int           ps5tm_dumpforge_probe(void);                              /* 1 = runs, 0 = not there, -1 = listens but does not answer in time */
int           ps5tm_dumpforge_stop(int force);                          /* 0 = ended (or not running), 1 = left running: it is busy and force is 0 */
/* unpack: 0 = the game is written as it is, 1 = its LZ4 packs are decoded first, 2 = its zstd packs (Kraken Mount refuses a package that holds packs).
   format: "pkg" (NULL too) or the image to write ("exfat", "ffpkg") when pack asks for packing (pack may be NULL).
   whole_game: a PS4 source that says "update" is the whole game with its update installed (Dump Forge 0.7.3 and newer), else 0.
   0 = taken; -1 = refused (with the reason in err); -2 = no answer (the job may have been taken all the same). */
int           ps5tm_dumpforge_job_start(const char *source, const char *output, const char *format, const char *level, int full_verify, int unpack,
                                        int whole_game, const ps5tm_cvpack_t *pack, int *job, char *err, size_t n);
/* An edit of an image in place (Dump Forge 0.6.0 and newer): the file `from` (a path on the console) replaces `to` in the game (its folder must be
   there). format: "exfat" or "ffpkg". 0 and the job, -2 no answer, -1 refused (err). */
int  ps5tm_dumpforge_job_start_put(const char *image, const char *format, const char *from, const char *to, int *job, char *err, size_t errn);
/* The DLC packages of a game (Dump Forge 0.6.1): one <content id>.pkg for each of ids into outdir; 0 and the job, -2 no answer, -1 refused (err) */
int  ps5tm_dumpforge_job_start_dlc(const char *source, const char *outdir, const char *const *ids, int n, const char *level, int full_verify,
                                   int *job, char *err, size_t errn);
int           ps5tm_dumpforge_job_poll(int job, ps5tm_dumpforge_job_t *out);
struct ps5tm_dfhints;                                      /* dfhints.h: what the job's log says that the person should hear */
int           ps5tm_dumpforge_job_poll_hints(int job, ps5tm_dumpforge_job_t *out, struct ps5tm_dfhints *hints);
struct cJSON *ps5tm_dfhints_json(const struct ps5tm_dfhints *h);        /* gameconvert.c: the sentences as an array for the pages, NULL when none */
int           ps5tm_gameconvert_queue_hints(int qid, struct ps5tm_dfhints *out);   /* of the last job of that queue entry; how many */
int           ps5tm_dumpforge_job_cancel(int job);                     /* the HTTP status of the request, -1 when it did not arrive */

/* Checking, unpacking and repairing the image of a game (imgjob.c). */
struct cJSON *ps5tm_imgjob_info(const char *title_id, int *http);
struct cJSON *ps5tm_imgjob_plan(const char *title_id, char *err, size_t err_len);
/* kind "check", "unpack" (mount = the drive to unpack to) or "repair"; the HTTP status, 200 when started. */
int           ps5tm_imgjob_start(const char *kind, const char *title_id, const char *mount, char *err, size_t err_len);
/* The same for "unpack" into the folder `dest` itself (its parent must exist), not <drive>/homebrew/<name>: gamemove.c's way out when
   ShadowMountPlus's unpack ends with "Permission denied". */
int           ps5tm_imgjob_unpack_to(const char *title_id, const char *dest, uint64_t *token, char *err, size_t err_len);   /* token: the job's start time, to follow and cancel exactly it */
struct cJSON *ps5tm_imgjob_status(void);
int           ps5tm_imgjob_cancel(void);
int           ps5tm_imgjob_cancel_token(uint64_t token);   /* only the job that started at that time */
int           ps5tm_imgjob_busy(void);
/* LZ4 asset packs of a game (imgjob_lz4.inc, lz4pack.c): the state and the estimate for the window, and the jobs
   "pack" / "copy" (into <name>-lz4) / "verify" / "unpack" in the slot of the image jobs (ps5tm_imgjob_status follows them). */
/* Does the game load libSceAmpr itself (eboot.bin or a module of sce_module names it)? 1 yes, 0 no, -1 eboot.bin not readable. */
int           ps5tm_lz4_ampr_import(const char *game_dir);
/* Optimization by recording (trace.c): the state for the window, and the actions "start", "stop", "collect", "generate" (the last two
   in a thread; the state tells when it ends). The HTTP status; msg says what happened. The core is exposed for the host test. */
struct cJSON *ps5tm_trace_info(const char *title_id, int *http);
int           ps5tm_trace_action(const char *title_id, const char *action, char *msg, size_t msg_len);
int           ps5tm_trace_build_profile(const char *const *journals, const char *const *indexes, int pairs, const char *out_toml,
                                        const char *title_id, char *summary, size_t cap, int *out_files, int *out_traces);
/* The plugins of a game (plugins.c): pgo_stub and dlc_emu in fakelib, kept up to date. */
struct cJSON *ps5tm_plugins_info(const char *title_id, int *http);
int           ps5tm_plugins_apply(const char *title_id, char *msg, size_t msg_len, struct cJSON **detail);
struct cJSON *ps5tm_lz4_info(const char *title_id, int *http);
struct cJSON *ps5tm_lz4_plan(const char *title_id, int level, const char *profile, const char *format, int *http);
int           ps5tm_lz4_start(const char *kind, const char *title_id, int level, const char *profile, const char *format, int sign, char *err, size_t err_len);
/* Does the game folder hold a pack set? 1 LZ4 (ampr_assets.index), 2 zstd (AMPR EMU NG), 0 none. The texts name the kind: a zstd
 * game was told to "unpack LZ4" (23.11.2026). */
int           ps5tm_lz4_packed_dir(const char *dir);

/* The same game in several images on the drives, and setting one aside as <name>.off (dupimg.c). */
struct cJSON *ps5tm_dupimg_list(void);
int           ps5tm_dupimg_set_aside(const char *path, int undo, char *msg, size_t n);

/* Payload store (paystore.c): payloads to download from the list of itsPLK's Payload Manager. refresh: 0 the saved list,
   1 fetch it again when it is older than three hours (and was loaded once), 2 always. */
struct cJSON *ps5tm_paystore_json(int refresh);
int ps5tm_paystore_action(const struct cJSON *body, char *msg, size_t msg_len);
/* What ps5tm_paystore_action answers for a file of that name in the payload folder that the store did not put there: sent as
   409 "paystore_exists" (the other 409s are "paystore_conflict": a list or a download is busy). Replaced only with "force". */
#define PS5TM_PAYSTORE_EXISTS 1409
int ps5tm_paystore_busy(void);
/* The cached GitHub picture of a store payload's developer (paystore.c): 0 with the file and its type, -1 not (yet)
   cached, -2 not a valid owner name. */
int ps5tm_paystore_avatar(const char *owner, char *path, size_t path_len, const char **ctype);

/* The optical drive (disc.c, after ps-disc-detect): which disc is in it, its title ID, and an ISO of a PS2 DVD or PS3 disc with
   CRC-32/MD5/SHA-1 checked against an optional /data/redump.db. GET /api/v1/disc, POST {action: enable, disable, settings
   (auto_dump), dump, cancel, delete (name)}; ps5tm_disc_action returns an HTTP status with a sentence in msg. */
struct cJSON *ps5tm_disc_json(void);
int           ps5tm_disc_action(const struct cJSON *body, char *msg, size_t n);
int           ps5tm_disc_busy(void);
/* The eject of a USB drive is claimed: waits until no question to the optical drive (over /dev/xpt0 and its pass-through device) is under way, at most
   max_ms. 0 none; -1 one is still under way. New ones do not begin while ps5tm_usbeject_quiet() is 1 (disc.c, 04.12.2026). */
int           ps5tm_disc_cam_wait(unsigned max_ms);
void          ps5tm_disc_boot(void);

/* ShadowMountPlus's own interface on 127.0.0.1:10101 — see smp.c. */
#define PS5TM_SMP_MAX_GAMES 4096        /* the list is as long as the answer, up to this */
typedef struct {
  char title_id[12];
  char path[256];          /* the real image file or folder             */
  char runtime_path[256];  /* where an image is mounted, else the same  */
  char source_type[12];    /* "folder", "image" or "pkg" (since 1.7-beta4) */
  char image_type[12];     /* "exfatfs", "ufs", "pfs", "pfsc"           */
  int  mounted;
  int  available;          /* the source is reachable                   */
  char fakelib_mode[12];   /* since 1.7beta5: "full", "emulators", "disabled"; "" when not told */
  int  fakelib_effective;  /* 1/0 whether a fakelib is mounted at launch (the global switch counted), -1 not told */
} ps5tm_smp_game_t;

/* 0 and *out filled when ShadowMountPlus manages this title. */
int           ps5tm_smp_find(const char *title_id, ps5tm_smp_game_t *out);
int           ps5tm_smp_image_mounted(const char *path);   /* 1 when it has exactly this image file mounted, 0 not, -1 not to be known now; asked afresh (imgundo.c) */
/* The paths of the .ffpkg and .ffpfs it knows and can reach now (*out is the caller's to free); -1 no answer is known. ask 0: from what is known, without
   asking (imgsearch.c). */
int           ps5tm_smp_images(int ask, char (**out)[256]);
/* 1 when it answers; its version into version. */
int           ps5tm_smp_available(char *version, size_t version_len);
int           ps5tm_smp_last_known_up(void);   /* the last answer, no new ask (bgpause.c) */
int           ps5tm_smp_answered_recently(unsigned ms);   /* ShadowMountPlus answered at an ask at most ms old; no new ask (kraken.c) */
int           ps5tm_smp_port_kraken_after(uint64_t since_ms);   /* Kraken Mount answered on its port at an ask after since_ms (mono ms); no new ask (kraken.c) */
/* 1 when it answers and lists this capability ("move_game_source", ...). */
int           ps5tm_smp_can(const char *capability);
int           ps5tm_smp_merges_fakelib(void);                       /* it puts the fakelib of a game and of its backport folder together (1.7beta14 on); from what is known, never asks */
int           ps5tm_smp_can_cached(const char *capability);          /* the same from what is known, without asking (never refreshes); 0 when it was never asked */
/* Drops the cached list, after a job has moved something. */
void          ps5tm_smp_forget(void);
/* POSTs body to /api/v1<route>; the answer on "status": 0, else NULL with a
   reason in err. The caller frees the answer. */
struct cJSON *ps5tm_smp_call(const char *route, const struct cJSON *body,
                             int timeout_ms, char *err, size_t err_len);

/* Moving a game, or unpacking an image into a folder: done by ShadowMountPlus
   itself, planned and followed from here — see gamemove.c. op is "move" or
   "unpack". */
struct cJSON *ps5tm_gamemove_plan(const char *title_id, const char *op,
                                  char *err, size_t err_len);
int           ps5tm_gamemove_start(const char *title_id, const char *op,
                                   const char *dest_dir, int delete_source,
                                   char *err, size_t err_len);
struct cJSON *ps5tm_gamemove_status(char *err, size_t err_len);
int           ps5tm_gamemove_cancel(char *err, size_t err_len);

/* Converting a game on the console — see gameconvert.c: op "exfat" (folder
   to .exfat), "ffpkg" (folder to UFS2 .ffpkg) or "ffpfsc" (folder or image
   to .ffpfsc); mode "homebrew" or "backup" as for copying. start returns an
   HTTP status like copying. */
struct cJSON *ps5tm_gameconvert_plan(const char *title_id, char *err, size_t err_len);
/* What a game folder holds of unsigned PS5 executables (fsign.c), for the windows of converting and packing: { count, refused, capped,
   bytes, files: [first names] }. count 0 when there is none. Always an object (the caller owns it). */
struct cJSON *ps5tm_fsign_info(const char *folder);
/* quick: check the result the quick way (structure and a sample, no checksum file) instead of reading it all back (10.11.2026) */
/* name_tpl: the template of the result's name (cvname.h), NULL or "" for the name of the source; qid: the entry of the queue (convqueue.c) the
   job runs for, else 0 */
/* pack: pack the game into LZ4 or zstd packs while it is written (exfat and ffpkg only, through Dump Forge); NULL = not */
/* whole: the person says a PS4 source that is marked as an update is the whole game with its update installed (op "ps4pkg" only, the plan's
   "ps4_update"; 28.12.2026). Without that mark, or with another op, it changes nothing. */
int           ps5tm_gameconvert_start(const char *title_id, const char *op, int ampr_index,
                                      const char *mount, const char *mode, int quick, int whole,
                                      const char *name_tpl, const ps5tm_cvpack_t *pack, const ps5tm_cvdlc_t *dlc, int qid,
                                      char *err, size_t err_len);
/* Everything that speaks for or against the start with these choices, as a list (id, level ok/warn/error, text, hint) plus can_start and
   can_queue, the target and the name (13.11.2026); NULL with the reason in err. */
struct cJSON *ps5tm_gameconvert_check(const char *title_id, const char *op, const char *mount, const char *mode, const char *name_tpl, int whole,
                                      const ps5tm_cvpack_t *pack, const ps5tm_cvdlc_t *dlc, char *err, size_t err_len);
struct cJSON *ps5tm_gameconvert_status(void);
/* How the last job that ran for queue entry qid ended ('done', 'failed' or 'cancelled'): 1 when known, else 0 (convqueue.c) */
int ps5tm_gameconvert_queue_result(int qid, char *state, size_t state_len, char *error, size_t error_len, uint64_t *bytes);
/* 1 while that job still holds its place although its result is known: its end is being settled (convqueue.c waits for it before it goes on) */
int ps5tm_gameconvert_queue_ending(int qid);
/* expect_qid < 0: the job that runs; >= 0: only the job of that queue entry (0 = one that is not from the queue). 0 cancelled, -1 none runs,
   -2 another job than the expected one runs (the one the person saw has ended and the next has begun) */
int           ps5tm_gameconvert_cancel(int expect_qid);
/* The queue of conversions (convqueue.c, 13.11.2026): the list as JSON, and one action of it (add, remove, retry, start, stop, clear);
   the action returns an HTTP status with the reason in err when it is not 200. */
struct cJSON *ps5tm_convqueue_status(void);
int           ps5tm_convqueue_action(const struct cJSON *body, char *err, size_t err_len);
int           ps5tm_convqueue_pending(void);                            /* 1 while the queue runs and still has an entry to convert */
/* Asked by a job of the queue that failed, at its end (gameconvert.c): 1 when the queue starts this entry again by itself (Dump Forge did not answer
   before anything was sent to it). Then the try is no result: no line in the history, and "Original danach" forgets the choice without a word. The
   answer binds the queue: its runner follows it. */
int           ps5tm_convqueue_again(int qid, const char *error);

/* Copying a game folder or image file to another drive — see gamecopy.c. The
   plan measures the source (cached for a minute) and lists the drives it
   could go to; NULL with a reason in err when the title cannot be copied.
   start returns an HTTP status: 200 when the copy runs, else err says why. */
struct cJSON *ps5tm_gamecopy_plan(const char *title_id, char *err, size_t err_len);
int           ps5tm_gamecopy_start(const char *title_id, const char *mount,
                                   const char *mode, char *err, size_t err_len);
/* The same into a folder of the person's choosing (absolute, on the drive with this mount point; the copy lands in <dest_dir>/<the original's own
   name>): for moving an original out of ShadowMountPlus's reach (origafter.c, which has checked the folder). */
int           ps5tm_gamecopy_start_to(const char *title_id, const char *mount, const char *dest_dir, const char *source, char *err, size_t err_len);
/* How the copy into target ended, when it was the last one to end and began at or after since_ms (ps5tm_mono_ms): 1 whole, 0 not (err says why), -1 the last one
   was another. For "Original danach". */
int           ps5tm_gamecopy_last_result(const char *target, uint64_t since_ms, char *err, size_t err_len);
/* 1 when target is an unfinished leftover of an earlier copy of this app (a copy replaces it), 0 when there is nothing or it is somebody's. */
int           ps5tm_gamecopy_leftover(const char *target);
/* source: exactly the folder or image the copy is to take (refused with 409 when the library lists the title from another place by now). */
struct cJSON *ps5tm_gamecopy_status(void);
/* Size of a folder (walked) or file, and its largest file. 0 on success. */
int           ps5tm_gamecopy_measure(const char *path, uint64_t *bytes,
                                     uint64_t *largest);
/* Asks a running copy to stop; it removes what it wrote. -1 if none runs. */
int           ps5tm_gamecopy_cancel(void);

/* One file job at a time: a copy, a conversion and a ShadowMountPlus move or
   unpack share the drives' room, and a move deletes what the others read.
   Each of the three starts answers 409 while another of them runs. The _busy
   calls are for that check — 1 while the job is under way. ps5tm_gamemove_busy
   asks ShadowMountPlus (short timeout) and reads one that does not answer as
   idle. */
int           ps5tm_gamecopy_busy(void);
int           ps5tm_gameconvert_busy(void);
int           ps5tm_gamemove_busy(void);
/* Only what the app itself holds of a move (it is being started, or it waits for the tile to close): no call to ShadowMountPlus. */
int           ps5tm_gamemove_busy_local(void);

/* While at least one long job holds it, the console's timer for automatic
   rest mode is reset every ten seconds — see powerguard.c. Every hold needs
   its release. */
void          ps5tm_powerguard_hold(void);
void          ps5tm_powerguard_release(void);

/* Background thread only: may block inside the shell services. */
void ps5tm_gamestate_refresh(void);

/* Starts the one thread allowed to call blocking system services. */
void ps5tm_probe_start(void);


/* -------------------------------------------------------------- dualsense */

typedef struct {
  int connected;
  int battery_pct;      int battery_valid;
  int charging, full;   int charging_valid;

  /* Where the status byte was found and what it held. Once a full and an
     empty controller have been read once, this pins the offset for good and
     the search in dualsense.c can become a constant. */
  int           status_offset;
  unsigned char status_byte;
  int           candidates;    /* >1 means the offset is not yet unambiguous */

  unsigned char raw[96];
  int           raw_len;
  int           probe_rc;

  /* Filled from the console's own kernel log rather than from scePad, which
     refuses a payload. Measured 0..100 as a straight percentage. See
     dualsense.c — including why an age is published alongside it. */
  int      from_log;
  int      restored_from_disk; /* 1 until the log provides a fresh runtime value */
  uint64_t battery_seen_ms;   /* when this reading first appeared */
  unsigned device_id;         /* changes on every connection, not an identity */

  /* Whether a controller is actually being used, which scePad cannot tell us
     because it refuses this process. The console logs every press of the PS
     button, so a press appearing since the previous poll proves someone is
     holding a live controller right now. See dualsense.c. */
  int      press_seen;        /* the log contains at least one press          */
  unsigned press_device_id;   /* which controller pressed it, last one wins   */
  uint64_t last_press_ms;     /* when we first noticed a new press; 0 = never */
} ps5tm_pad_t;

/* Copies the last background reading. Never talks to the controller. */
void ps5tm_pad_get(ps5tm_pad_t *out);
void ps5tm_pad_refresh(void);
/* Restores the last battery reading from disk. Without it the card is empty
   after every restart until a controller happens to be switched on. */
void ps5tm_pad_load(void);
/* Lightbar updates are requested from the fan loop and executed by the probe
   thread, so blocking pad calls cannot stall temperature control. */
void ps5tm_pad_lightbar_request(int enabled, int state);
void ps5tm_pad_lightbar_service(void);
int  ps5tm_pad_lightbar_supported(void);

/* Passive backend availability snapshot.
   Reports only symbol/device-node visibility and cached refusal state.
   Does not open controllers, read reports or call undocumented battery APIs. */
typedef struct {
  int host_test;
  /* The three hid/bluetooth flags below are what the controller probe found
     when it looked; asking for them never loads a module. 0 here means it has
     not looked yet (the probe is off), and then they are 0 as well — "not
     checked", not "absent". */
  int hid_resolved;
  int scepad_init;
  int scepad_open;
  int scepad_read_state;
  int scepad_get_handle;
   int scepad_set_lightbar;
   int scepad_reset_lightbar;
  int scepad_set_process_privilege;
  int hidcontrol_get_battery_state;
  int hidcontrol_init;
  int bluetoothhid_init;
  int dev_hid_present;
  int dev_bluetooth_hid_present;
  int cached_pad_refused_rc;
} ps5tm_pad_diag_t;

void ps5tm_pad_diag_get(ps5tm_pad_diag_t *out);


/* ---------------------------------------------------------------- profile */

/* Sony's own limit on a console user's display name, in bytes. */
#define PS5TM_USERNAME_MAX 16

/* Named for the console user, not "profile" — ps5tm_profile_t is already the
   fan's comfort profile and the two have nothing to do with each other. */
typedef struct {
  uint32_t uid;                              /* 0 when no user was found    */
  char     username[PS5TM_USERNAME_MAX + 1];
  int      name_max;                         /* echoed so the UI can limit  */
  int      valid;                            /* a user was identified       */
  int      can_rename;                       /* the firmware offers the call*/
} ps5tm_user_t;

/* Reads the foreground user, falling back to the initial user. Cheap enough
   for a request: no module loading, no service that can block indefinitely. */
void ps5tm_user_get(ps5tm_user_t *out);

/* Renames a local console user. Returns 0 on success; on failure `why`
   receives a sentence fit to show someone. */
int  ps5tm_user_set_name(uint32_t uid, const char *name, const char **why);

int  ps5tm_user_read_name(uint32_t uid, char *out, size_t out_size);

/* sceUserService lives behind this file alone — see the note at the top of
   profile.c. Never look these names up with dlsym. */
void ps5tm_user_service_init(void);
/* Foreground user, falling back to the initial one. Returns 0 on success. */
int  ps5tm_user_service_active_user(int *out_uid);

/* Where the browser's generated avatar files are staged before they are
   applied. Writable; the live profile cache is not. */
const char *ps5tm_avatar_stage_dir(void);

/* Copies the staged files into the user's live profile cache, keeping a
   one-time backup of whatever was there first. 0 on success. */
int ps5tm_avatar_apply(uint32_t uid, int *out_copied, const char **why);

/* Puts that backup back. Only possible when the console had an avatar before
   the first apply. */
int ps5tm_avatar_restore(uint32_t uid, int *out_copied, const char **why);


/* ----------------------------------------------------------------- account */

/* Max length of an OffAct account-type string (including NUL). */
#define PS5TM_ACCOUNT_TYPE_MAX 17

/* One account of the console, as OffAct lists them: slots 1..16 whose name is set (OffAct main.c, v0.4.2). */
#define PS5TM_ACCOUNT_SLOTS   16
#define PS5TM_ACCOUNT_NAME_BUF 32            /* ACCOUNT_NAME_MAX of OffAct: the size the registry call wants */
typedef struct {
  int      slot;                              /* 1..16 */
  char     name[PS5TM_ACCOUNT_NAME_BUF];
  uint64_t id;                                /* account id; 0 = none */
  char     type[PS5TM_ACCOUNT_TYPE_MAX];      /* "np" once activated */
  int      flags;                             /* 4098 once activated */
  int      active;                            /* id set and type "np": OffAct has been through this account */
} ps5tm_account_entry_t;

typedef struct {
  uint32_t uid;
  int      valid;        /* user was found */
  int      activated;   /* at least one account is set up as an offline account (see ps5tm_account_entry_t.active) */
  int      fakesignin;  /* auth.dat/config.dat exist */
  uint64_t account_id;
  char     username[PS5TM_USERNAME_MAX + 1]; /* name of the offline account, empty when none */
} ps5tm_account_status_t;

/* Deterministic account-id from a name (OffAct FNV hash). */
uint64_t ps5tm_account_gen_id(const char *name);

/* Read the current state without changing anything. */
ps5tm_account_status_t ps5tm_account_status(void);

/* The accounts that exist (name set), at most `max`; returns how many. Reads the registry only. */
int ps5tm_account_list(ps5tm_account_entry_t *out, int max);

/* OffAct's activation of one existing account: account id (0: keep the one that is set, else made from the name), type
   "np", flags 4098. The name is never written. */
int ps5tm_account_activate_slot(int slot, uint64_t id, const char **why);

/* The same for the account that has this name (exactly). */
int ps5tm_account_activate(const char *username, const char **why);

/* Inject np-fake-signin v1.3 ELF to 127.0.0.1:9021; ELF is fully self-contained. */
int ps5tm_account_fakesignin(const char **why);

/* Delete the files and clear the registry keys. */
int ps5tm_account_restore(const char **why);


/* ------------------------------------------------------------------ power */

/* Ask the system to power off, restart or go to rest. Returns 0 when the
   request was accepted; the console then acts on its own schedule.
   ps5tm_power_standby() returns -2 when rest mode is switched off in the
   console's own energy settings, which is a different problem from "not
   supported" and deserves a different message. */
int ps5tm_power_off(void);
int ps5tm_power_reboot(void);
int ps5tm_power_standby(void);

/* Arms the safe-mode flag and restarts, so the console comes back up in the
   safe-mode menu. Not destructive — that menu can simply restart normally —
   but disruptive, so ask before calling. */
int ps5tm_power_safemode(void);

/* A real dialog on the television, not the small corner toast. Reserved for
   things the person genuinely must see, such as an overheating console. */
void ps5tm_show_dialog(const char *text);


/* --------------------------------------------------------- long-term log */

typedef struct {
  uint64_t t_ms;
  int      cpu_c, soc_c, fan_pct, target_c;   /* -1 where unavailable */
} ps5tm_history_entry_t;

typedef struct {
  int      cpu_c, soc_c, fan_pct;             /* all-time peaks, -1 if none */
  uint64_t cpu_at_ms;
} ps5tm_history_peaks_t;

void ps5tm_history_load(void);
void ps5tm_history_tick(int cpu_c, int cpu_valid, int soc_c, int soc_valid,
                        int fan_pct, int fan_valid, int target_c);
unsigned ps5tm_history_snapshot(ps5tm_history_entry_t *out, unsigned max,
                                ps5tm_history_peaks_t *peaks);
void ps5tm_history_reset(void);


/* --------------------------------------------------------------- play time */

/* What the fan thread last measured, for the session in progress; -1 where
   there is no reading. */
typedef struct {
  int cpu_c, soc_c, fan_pct;
  int safety, warning;       /* the emergency mode / the warning is active */
  /* Since 28.11.2026, for the profile suggestions: whether the automatic mode regulates, the temperature it regulates
     (the moving average of the hotter sensor, tenths of a degree, -1 none), the target and profile in force and
     whether a game's rule set them. */
  int automatic;
  int avg_c10;
  int target_c;
  int profile;
  int rule;
} ps5tm_playtime_sample_t;

/* Starts the recorder (playtime.c); once is enough. */
void ps5tm_playtime_start(void);
/* One pass of it, exposed so a test can supply the clock. `fresh` says the game
   reading is recent enough to act on. */
void ps5tm_playtime_step(int64_t wall_s, uint64_t mono_ms, int fresh,
                         const ps5tm_gamestate_t *gs,
                         const ps5tm_playtime_sample_t *smp);
/* The saved sessions (at most `max`, newest first), the one in progress and a
   name for every title — the caller frees it. */
struct cJSON *ps5tm_playtime_json(unsigned max);
/* Deletes the saved sessions; a running one is kept. 0 on success. */
int  ps5tm_playtime_reset(void);

/* A finished session as sessions.csv keeps it. The measured fields (auto_s .. profile) exist since 28.11.2026; older
   rows have measured = 0 and -1 in them. */
#define PS5TM_PT_F_SAFETY     0x01u   /* the emergency mode was active at some point               */
#define PS5TM_PT_F_WARNING    0x02u   /* the temperature warning was                               */
#define PS5TM_PT_F_ESTIMATED  0x04u   /* the end is the last note before the payload stopped        */
#define PS5TM_PT_F_RULE       0x08u   /* a game's own rule set target and profile                  */
#define PS5TM_PT_F_MIXED      0x10u   /* target, profile or rule changed during the session          */
#define PS5TM_PT_JUMP_PCT     10      /* a "jump": the fan moved this many points from where it was */

typedef struct {
  int64_t  start, end;
  unsigned play, flags;
  int      cpu_max, cpu_avg, soc_max, soc_avg, fan_avg, fan_max;
  int      measured;                  /* the row carries the fields below                          */
  int      auto_s, over_s, jumps;     /* s under the automatic mode, s of it 1 K or more above the
                                         target, fan jumps                                         */
  int      target_c, profile;         /* in force at the end of the session                         */
  char     title[16];
  char     name[96];
} ps5tm_pt_row_t;

/* The rows of sessions.csv that can be read, oldest first, at most the newest `max`. *out is malloc'd (the caller
   frees it, also when 0 rows); returns the count, -1 when out of memory. */
int  ps5tm_playtime_rows(ps5tm_pt_row_t **out, unsigned max);


/* --------------------------------------------------------- profile suggestions */

/* What a group of a game's measured sessions shows, per hour under the automatic mode. -1 where nothing. */
typedef struct {
  int n;
  int over_min_h, jumps_h, hot_c, fan_avg;
} ps5tm_cs_stats_t;

typedef enum {
  PS5TM_CS_COLLECTING = 0,   /* not enough sessions yet                         */
  PS5TM_CS_FINE,             /* enough, nothing to suggest                      */
  PS5TM_CS_SUGGEST,          /* a profile is suggested                          */
  PS5TM_CS_MEASURING,        /* a profile is kept, its effect not yet measured  */
  PS5TM_CS_EFFECT            /* ... and measured                                */
} ps5tm_cs_state_t;

typedef struct {
  char             title[16];
  char             name[96];
  ps5tm_cs_state_t state;
  int              n, over_n, warn_n;    /* sessions in the window; often above the target; with the warning */
  ps5tm_cs_stats_t now;                  /* the window without a rule                                         */
  int              kind;                 /* 1 peaks (suggest cool), 2 jumpy (suggest comfort), 0 none        */
  int              profile, target_c;    /* the suggestion                                                    */
  int              has_rule, rule_profile, rule_target_c;
  ps5tm_cs_stats_t before, after;        /* without the kept rule / with exactly it                          */
  int64_t          last;                 /* end of the newest session, for the order                         */
} ps5tm_cs_game_t;

/* The two thresholds (PS5TM_CS_OVER_PCT, PS5TM_CS_JUMPS_H) were tried on 05.12.2026. The sessions two consoles had measured
   said nothing: 34 of them, and in every one 0 s above the target and 0 jumps (the games stay 8 to 15 K under targets of
   85 and 91, the fan at its minimum speed). So on simulated ones: tools/cooling_thresholds_sim.py, 192 games in each
   profile. No value from 10 to 30 does clearly better there than 20: a lower one adds a few suggestions that help, a higher
   one drops some, and the suggestions of "cool" that do not help (a target the fan cannot reach) are the same at every
   threshold. Both stay. */
#define PS5TM_CS_MIN_SESSIONS  3
#define PS5TM_CS_MIN_AFTER     2
#define PS5TM_CS_MIN_PLAY_S    600
#define PS5TM_CS_WINDOW        10        /* the newest sessions per group that count */
#define PS5TM_CS_MAX_AGE_S     (120LL * 86400)
#define PS5TM_CS_OVER_PCT      20        /* share of the time above the target that suggests "cool" */
#define PS5TM_CS_JUMPS_H       20        /* jumps per hour that suggest "comfort"                    */
#define PS5TM_CS_MAX_GAMES     64

/* Pure: the games of `rows` (oldest first) with what they suggest, given the kept rules and the global setting. Fills
   at most `max` entries, newest game first; returns the count. */
unsigned ps5tm_cs_eval(const ps5tm_pt_row_t *rows, unsigned nrows,
                       const ps5tm_game_rule_t *rules, unsigned nrules,
                       unsigned global_target_c, int global_profile, int64_t now_s,
                       ps5tm_cs_game_t *out, unsigned max);
/* GET /api/v1/cooling/suggestions; the caller frees it. */
struct cJSON *ps5tm_cs_json(void);
/* POST: the game's current suggestion is not shown again (a different one later is). 0 on success. */
int  ps5tm_cs_hide(const char *title_id);


/* ------------------------------------------------------------ saved games */

/* Backing up the console's saved games and putting them back (savebackup.c). The
   JSON is the caller's to free. The starts answer 200 when the job is under way,
   else the HTTP status that refuses it (400, 404, 409, 503) with the reason in err. */
struct cJSON *ps5tm_saves_json(void);           /* users and titles, drives, backups, the job */
struct cJSON *ps5tm_saves_job_json(void);       /* the job alone, for polling */
int  ps5tm_saves_backup_start(const char *target_mount,
                              const char **users, unsigned nusers,
                              const char **titles, unsigned ntitles,
                              char *err, size_t err_len);
int  ps5tm_saves_verify_start(const char *path, char *err, size_t err_len);
int  ps5tm_saves_restore_start(const char *path, const char *uid, const char *title,
                               char *err, size_t err_len);
/* no_backup: delete even without a target for the backup made first (the page never sends it; without it a missing target is 409) */
int  ps5tm_saves_delete_start(const char *uid, const char *id, const char *target_mount, int no_backup, char *err, size_t err_len);
/* A PS5 save read out into a ZIP of plain files, to put in on another console (savexport.c): the job writes <data>/savexport/<PPSA>_<slot>_<stamp>.zip. */
int  ps5tm_saves_export_start(const char *uid, const char *title, const char *slot, const char *mount, char *err, size_t err_len);
/* Several titles ("uid/TITLEID" each) in one job, one after the other (22.12.2026): a restore from one backup, a read-out of every slot of each
   title to one place. The first that fails or is cancelled ends it; the ones before stay done. At most PS5TM_SAVES_SERIES_MAX: "Alle" of
   the backup of a whole console must fit (64 at first did not, review 22.12.2026). */
#define PS5TM_SAVES_SERIES_MAX 256
int  ps5tm_saves_restore_many_start(const char *path, const char *const *keys, unsigned n, char *err, size_t err_len);
int  ps5tm_saves_export_many_start(const char *const *keys, unsigned n, const char *mount, char *err, size_t err_len);
/* A save from a ZIP of plain files put in on this console (saveimport.c). The page uploads the ZIP into the inbox folder (ps5tm_saves_import_inbox gives its path,
   made if missing), asks for the plan (what the file is, where it could go), then starts the job. The starts answer 200 or the HTTP status that refuses. */
int  ps5tm_saves_import_inbox(char *path, size_t n);
struct cJSON *ps5tm_saves_import_plan_json(const char *name, const char *from, char *err, size_t err_len, int *status);
/* target_mount: the drive the copy of the present state goes to (needed when the user has saves of that title already, unless no_backup) */
int  ps5tm_saves_import_start(const char *name, const char *from, const char *uid, const char *target_mount, int no_backup, char *err, size_t err_len);
int  ps5tm_saves_import_discard(const char *name, char *err, size_t err_len);
/* The path of a finished ZIP of that name (a plain file name; nothing else is accepted): 0 when it is there. */
int  ps5tm_saves_export_path(const char *name, char *out, size_t out_len);
/* Deletes a finished ZIP of the export folder, or with mount one in the ZIP folder of that drive: 200, 404, 409 (a job with the saved
   games runs) or 503 with the reason in err. */
int  ps5tm_saves_export_delete(const char *name, const char *mount, char *err, size_t err_len);
void ps5tm_saves_cancel(void);
int  ps5tm_saves_busy(void);                    /* 1 while a job with the saved games is under way */
/* The file manager deleted path: when it lies in a title's save folder (/user/home/<user>/savedata[_prospero]/<title>[/...]), the rows of that
   title's saves whose image is gone leave the console's save database. The rows removed, 0 when the path is no such one, -1 with the reason in note. */
int  ps5tm_saves_rows_follow(const char *path, char *note, size_t note_len);
/* 1 when path lies in a title's save folder; key then names that title's saves ("<user>/<area>/<title>"), the same for every path of them. */
int  ps5tm_saves_title_of(const char *path, char *key, size_t key_len);
/* Automatic backup after a game ended (savebackup.c, 07.12.2026): the watcher thread, its setting and state. set: enabled/keep < 0 and
   target NULL leave a value as it is; 200, else 400/500 with the reason in err. */
void ps5tm_saves_auto_init(void);
void ps5tm_saves_auto_tick(uint64_t now_ms);
struct cJSON *ps5tm_saves_auto_json(void);
int  ps5tm_saves_auto_set(int enabled, const char *target, int keep, char *err, size_t err_len);

/* ------------------------------------------------------ running payloads */

typedef struct {
  int  pid;
  char name[64];
  int  memory_mb;
  int  is_self;      /* this very app — never offered for killing */
  long long start_s; /* when it started, seconds since 1970 (0 unknown) */
} ps5tm_process_t;

unsigned ps5tm_procmgr_list(ps5tm_process_t *out, unsigned max);
/* The name of a process as the payload list shows it (a payload's label, else the kernel's name); 0, or -1 when there is none. */
int      ps5tm_procmgr_name_of(int pid, char *out, size_t n);
/* Returns 0 on success; `why` receives a reason the caller can show. */
int      ps5tm_procmgr_kill(int pid, const char **why);
/* Logs this process's own name, thread name and application id, once. */
void     ps5tm_procmgr_log_identity(void);
/* Title id of a running game, read from the kernel via sceKernelGetAppInfo.
   `want_app_id` selects a specific application; 0 takes the first game found.
   Returns 0 on success. */
int      ps5tm_procmgr_game_title(uint32_t want_app_id, char *out, size_t out_len);
/* The same, and the application id the kernel names for that game's process in *app_id_out (the id the service calls use; 0 when none). */
int      ps5tm_procmgr_game_info(uint32_t want_app_id, char *out, size_t out_len, uint32_t *app_id_out);
/* SIGKILLs the eboot.bin of that game title until it is gone (procmgr.c).
   0 closed, 1 was not running, -1 still running after timeout_ms or unknown. */
int      ps5tm_procmgr_close_game(const char *title_id, unsigned timeout_ms);
int      ps5tm_procmgr_closing(void);   /* 1 while a close_game runs, whoever asked for it (dump_job.c) */
/* Whether that game title's eboot.bin is running: 1 yes, 0 no, -1 unknown. */
int      ps5tm_procmgr_title_running(const char *title_id);
/* Whether any process of that title is alive, whatever it is called and whatever kind of title id it is: 1 yes, 0 no, -1 unknown. */
int      ps5tm_procmgr_title_alive(const char *title_id);
/* The title ids of every game that runs now (the app's tiles left out), at most max: the count, -1 unknown. */
int      ps5tm_procmgr_games_running(char (*ids)[16], int max);
/* 1 and the id in out when one of the app's own tiles (titleid.h) is running now. */
int      ps5tm_procmgr_own_tile_running(char *out, size_t out_len);
/* 1 when the kernel route above is available at all, so that a failed lookup
   means "not a game" rather than "cannot ask". */
int      ps5tm_procmgr_appinfo_ready(void);
/* The pid of the first process with this kernel name (ki_comm); -1 when there
   is none, -2 when the process table could not be read at all. */
int      ps5tm_procmgr_pid_by_name(const char *name);
int      ps5tm_procmgr_pid_is_payload(int pid);   /* 1: a process whose name ends in ".elf"; 0: other or gone; -1: table unreadable */

/* ----------------------------------------------------------- payload files
   The folder /data/PS5-Cooling-Center/payloads and the ELF files in the root
   (and the "payloads" folder) of USB drives; starting one means sending it to
   the ELF loader on this console. See payloads.c. */

/* What an operation answers: on failure a machine-readable code and a German
   message for the page; on success how many bytes moved and, for a start, the
   first words the payload printed. */
typedef struct {
  char     code[40];
  char     msg[256];
  char     reply[600];
  uint64_t bytes;
  int      replaced;                             /* copy: a file of that name was there and has been replaced */
} ps5tm_payload_result_t;

/* Creates the payloads folder when it is missing; leaves an existing one
   alone. Called when the app starts. */
void  ps5tm_payloads_init(void);
/* The JSON answer for GET /api/v1/payload-files; caller frees. NULL when
   nothing can be said (out of memory, or a first scan is still stuck). */
char *ps5tm_payload_list(void);
/* Each returns an HTTP status (200 on success) and fills the result.
   source is "internal" or "usb"; mount and dir are only read for "usb". */
int   ps5tm_payload_start_step(const char *name, ps5tm_payload_result_t *r);   /* a profile step: waits, no repeat guard */
/* The file a running payload was started from, when this app started it (29.10.2026): the console names the process
   after the payload ("shadowmountplus.elf") without its version, so two versions of one payload in the folder could
   not be told apart. 1 with the file name, 0 when unknown. */
int   ps5tm_payload_file_of(const char *proc_name, long long proc_start_s, char *file, size_t n);
int   ps5tm_payload_start(const char *source, const char *mount, const char *dir,
                          const char *name, ps5tm_payload_result_t *r);
int   ps5tm_payload_copy(const char *mount, const char *dir, const char *name, int replace,   /* replace: over a file of that name */
                         ps5tm_payload_result_t *r);
/* the same for a file the file manager shows: dir is its folder (filemgr.c has checked the path) */
int   ps5tm_payload_start_file(const char *dir, const char *name, ps5tm_payload_result_t *r);
int   ps5tm_payload_copy_file(const char *dir, const char *name, int replace, ps5tm_payload_result_t *r);
int   ps5tm_payload_delete(const char *name, ps5tm_payload_result_t *r);
int   ps5tm_loader_inject_mem(const unsigned char *data, unsigned long len, const char **why);

/* Payload profiles (payprofiles.c): named sequences of payload files with pauses; one can run at app start. */
char *ps5tm_payprof_get_json(void);
int   ps5tm_payprof_save(const char *json, char **out, char *err, size_t en);
int   ps5tm_payprof_rename(const char *from, const char *to);          /* a payload file has another name now: the profiles follow */
int   ps5tm_payprof_run(const char *id, int from_startup, char *err, size_t en);
void  ps5tm_payprof_stop(void);
char *ps5tm_payprof_status_json(void);
void  ps5tm_payprof_start(void);

/* The two identities this payload needs. A process holds one at a time, but
   the authid field is ours to rewrite, so both jobs fit in one run as long as
   they happen in sequence: install the tile first, then take the fan identity
   and keep it for the rest of the process's life. */
#define PS5TM_AUTHID_FAN       0x4801000000000013ULL  /* opens /dev/icc_fan   */
#define PS5TM_AUTHID_SHELLCORE 0x3800000000000010ULL  /* installs a package   */

/* Escalate our own process so /dev/icc_fan and the sensor syscalls are
   reachable. Returns 0 on success. Safe to call when already root. */
int ps5tm_platform_escalate(void);

/* Same, but takes the identity explicitly. Callable repeatedly. */
int ps5tm_platform_escalate_as(unsigned long long authid);

/* Right before the process ends: gives a root folder back that the loader had set (platform.c, unjail). Nothing that needs the whole file system may follow. */
void ps5tm_platform_root_back(void);

/* Read from the system registry — see regstats.c. Read only.
   The drive-traffic counters this once also held are gone: the firmware does
   not maintain them, which regstats.c documents with the measurements. */
typedef struct {
  int  valid;
  /* 72 because regmgr.h declares SYSTEM_nickname as 65 bytes; the first
     attempt passed a 32-byte buffer and was refused. */
  char nickname[72];

   /* Expert-only locale and time fields, read from registry keys as raw
       values. The mapping to human labels is firmware-specific and therefore
       intentionally not guessed here. */
   int  language_valid;
   int  language_code;
   int  time_zone_valid;
   int  time_zone_code;
   int  timezone_offset_valid;
   int  timezone_offset_min;      /* raw DATE_timezone_offset: the Pro gave 3600 at UTC+1, i.e. seconds */
   int  utc_offset_valid;
   int  utc_offset_sec;           /* raw DATE_utc_offset */
   int  summer_time_valid;
   int  summer_time_now;          /* DATE_is_summer_time: daylight saving in force right now */
   int  local_offset_valid;
   int  local_offset_min;         /* the console's clock minus UTC, daylight saving included */
   int  region_valid;
   char region_code[8];
} ps5tm_regstats_t;

/* Background threads only (probe.c, the writer of app.log): this goes through sceRegMgr. */
void ps5tm_regstats_refresh(void);
void ps5tm_regstats_get(ps5tm_regstats_t *out);


/* Every SoC channel over time, to find out what the unlabelled ones measure.
   See chanlog.c — an experiment, in memory only, format subject to change. */
#define PS5TM_CHANLOG_CAPACITY 900

typedef struct {
  uint32_t t_s;                       /* seconds since the first sample */
  int16_t  ch[PS5TM_SOC_CHANNELS];    /* -1 where the channel stayed silent */
  int16_t  cpu_c;
  int16_t  load_x10;                  /* CPU load in tenths of a percent */
  int16_t  fan_pct;

  /* The fan controller's own 28-byte block, sampled alongside the sensors.
     Only byte 5 has an established meaning (the threshold). The rest are
     recorded precisely because nobody knows yet: a byte that tracks
     temperature or fan speed across a session is a reading, one that sits
     still is a setting. Same reasoning as the channels above — a recording
     answers this, an argument does not. */
  uint8_t  icc[PS5TM_ICC_FAN_CONFIG_SIZE];
  int8_t   icc_valid;

  /* Diagnostic bytes added alongside icc[]. Same motivation: record now,
     decode later once we see which bytes move with the fan.
     duty_scratch[8]: first 8 bytes of sceKernelGetCurrentFanDuty's scratch.
     icc_direct[6]:   raw 6-byte response of ICC ioctl 0xC0068F06. */
  uint8_t  duty_scratch[8];
  uint8_t  icc_direct[6];
  int8_t   diag_valid;          /* 1 when both arrays above were filled */

  /* Since 1.45.0: the power rails and the frame rate beside the channels. A
     channel that follows the GPU rail and not the CPU one sits at the GPU —
     the comparison a CPU-only load could not provide (see ERWEITERUNGEN.md,
     SoC-Kanaltest 26.09.2026). -1 where not measured. */
  int16_t  gpu_w10;                   /* rails 0+1, tenths of a watt */
  int16_t  cpu_w10;                   /* rails 2+3 */
  int16_t  mem_w10;                   /* rails 4..7 */
  int16_t  fps10;
  uint8_t  aux_c[4];
  int8_t   aux_valid;
} ps5tm_chan_sample_t;

/* The kernel message buffer, as one NUL-terminated block. Caller frees.
   Returns NULL when it cannot be read. Used by the game detection, by the
   controller battery and by the mic button, which all take their answer
   out of the console's own log rather than from a service that refuses to
   talk to a payload. */
char *ps5tm_msgbuf_read(size_t *len_out);

/* The kernel log as a live view for the page's "Klog" tab — see klog.c. A
   rolling copy of the message buffer: lines are numbered from 1 and never
   renumbered. A marker line stands where lines were lost between two reads. */
#define PS5TM_KLOG_LINE 400

typedef struct {
  uint64_t seq;                 /* 1, 2, 3 … */
  uint64_t t_ms;                /* wall clock, when this app first saw it */
  int      marker;              /* 1: not a kernel line, a note of ours */
  char     text[PS5TM_KLOG_LINE];
} ps5tm_klog_line_t;

/* Up to `max` lines newer than `after`, oldest first. `after` 0 means "show me
   the latest": the last `max` lines. *newest is the number of the newest line
   there is, *more says that lines beyond the ones returned are waiting, and
   *lost that lines between `after` and the first returned one are gone (the
   copy holds a few thousand). Reads the kernel buffer itself, at most twice a
   second however many ask. */
unsigned ps5tm_klog_fetch(uint64_t after, unsigned max, ps5tm_klog_line_t *out,
                          uint64_t *newest, int *more, int *lost);

/* Saved and recorded kernel logs in /data/PS5-Cooling-Center/klog-live-log — see
   klogfiles.c. Names are "klog-<stamp>.log" (what the page sent) and
   "aufnahme-<stamp>.log" (a recording this app writes itself). */
int  ps5tm_klogfiles_create(const char *kind, int tz_min, char *name, size_t name_n);
int  ps5tm_klogfiles_path(const char *name, char *out, size_t n);
struct cJSON *ps5tm_klogfiles_json(void);                 /* the folder and the recording */
int  ps5tm_klogfiles_clear(unsigned *deleted, uint64_t *bytes, unsigned *kept);
int  ps5tm_klogrec_start(int tz_min, char *err, size_t err_len);   /* 200, else an HTTP status */
int  ps5tm_klogrec_stop(void);
struct cJSON *ps5tm_klogrec_json(void);

/* The full-screen app's area pictures in /data/PS5-Cooling-Center/backdrops — see backdrops.c. Areas are the names
   "kuehlung" … "protokoll" (index 0..6), modes "standard", "custom", "off"; the ints are 0 or an errno. */
int  ps5tm_backdrops_area(const char *name);                       /* -1 when it is none of them */
int  ps5tm_backdrops_path(int area, char *out, size_t n);
struct cJSON *ps5tm_backdrops_json(void);
unsigned ps5tm_backdrops_gen(void);                              /* counts changes; in GET /api/v1/status */

/* usbeject.c (29.10.2026): a USB drive ejected through ShadowMountPlus (1.7beta10, storage_eject), only while none of
   this app's jobs runs and no folder of the drive is mounted elsewhere; without ShadowMountPlus the app asks the console
   itself, with ShadowMountPlus's checks (03.12.2026, usbipmi.c). start: 202 started, else the HTTP status of the
   refusal, msg says why. */
int           ps5tm_usbeject_path_ok(const char *mount);
int           ps5tm_usbeject_busy(void);
/* 1 while ANY drive is being ejected or was a moment ago (30 s after ShadowMountPlus took it): the PS4Mount worker puts off what it does on the drives (22.11.2026). */
int           ps5tm_usbeject_active(void);
/* As ps5tm_usbeject_active, and for PS5TM_USBEJECT_QUIET_MS more after the quiet time of the last eject ended: the commands of the drive temperature go to no
   USB drive then (a drive that was ejected and is still plugged in announces itself again in this time; 03.12.2026, the eject crash on firmware 4.03). */
#define PS5TM_USBEJECT_QUIET_MS 30000
int           ps5tm_usbeject_quiet(void);
/* usbipmi.c (03.12.2026): the console's own eject of a USB drive over IPMI (SceAutoMounterIpc), a port of ShadowMountPlus src/sm_usb.c (1.7beta12,
   GPL-3.0), for when ShadowMountPlus does not run. 0 the console took it; else an errno: ENOENT/ESTALE the drive is gone or another one. *asked is 1
   once the eject itself was sent (from then the drive may be cut off), *native the console's status. */
struct statfs;
int           ps5tm_usb_ipmi_eject(const char *path, const char *source, uint64_t mount_id, int32_t *native, int *asked);
uint64_t      ps5tm_usb_filesystem_id(const struct statfs *mount);
int           ps5tm_usb_check_mount(const char *path, const char *source, uint64_t mount_id);   /* ShadowMountPlus's sm_usb_check_mount: 0, ENOENT, ESTALE */
int           ps5tm_usb_console_leaving(void);                           /* rest mode or switching off: 1, 0, -1 not to be known */

/* The drive gate (drivegate.c, 21.11.2026). The console cuts a drive off with a forced unmount that asks nobody, so before an eject the app must be sure that
   none of its own readers is still on the drive: a reader brackets its access with enter .. leave, the eject claims the drive and waits until it is idle.
   enter: -1 not a removable drive (go ahead, leave(-1) does nothing), 0 the drive is being ejected or settles (do not touch it), >0 counted (leave with it).
   enter_any: for readers that walk every drive (library, duplicate images); 0 while any eject runs or settles. wait_idle: 0 idle, -1 still busy after ms. */
int           ps5tm_drive_slot(const char *path);                       /* usb0..usb7 -> 0..7, ext0 -> 8, else -1 */
int           ps5tm_drive_enter(const char *path);
int           ps5tm_drive_enter_any(void);
void          ps5tm_drive_leave(int token);
int           ps5tm_drive_wait_idle(const char *mount, int ms);
void          ps5tm_drive_counts(int *per_slot, int *any);              /* per_slot: 9 entries */

/* FAT32 or exFAT (fskind.c, 05.12.2026): the console mounts a FAT32 stick through its exFAT driver and calls it "exfatfs", so the name alone never told
   that a drive takes no file of 4 GiB or more. name: the kernel's name for a file system, with "msdosfs" for a USB drive whose first sector is a FAT one
   (read once per plugged-in drive, through the drive gate, never while a drive is being ejected or in the quiet time after it). Every check of the 4-GiB
   limit takes the name from here. resolve: the same from the single fields (the host test); boot: what a first sector says.
   PS5TM_FS_UNSURE is the name of a USB drive that may not be asked right now (a drive is being ejected, or the quiet time after an eject runs) and is
   not remembered: FAT32 or exFAT, known in a minute at most. A check of the limit refuses a file of 4 GiB or more for it with PS5TM_FS_UNSURE_WORDS
   (it let the job begin before, and a FAT32 stick put in right after an eject broke the file off at the limit; 05.12.2026). */
enum { PS5TM_FSKIND_OTHER = 0, PS5TM_FSKIND_EXFAT, PS5TM_FSKIND_FAT };
#define PS5TM_FS_UNSURE       "exfatfs?"
#define PS5TM_FS_UNSURE_WORDS "Ob dieses Laufwerk mit FAT32 formatiert ist (dann nimmt es keine Datei über 4 GB auf), lässt sich gerade nicht prüfen: "                               "Kurz nach dem Auswerfen eines Laufwerks liest die App kein Laufwerk. Bitte in einer Minute noch einmal versuchen."
static inline int
ps5tm_fs_unsure(const char *fstype) {
  return fstype && !__builtin_strcmp(fstype, PS5TM_FS_UNSURE);
}
const char   *ps5tm_fskind_name(const struct statfs *sf);
const char   *ps5tm_fskind_resolve(const char *name, const char *on, const char *from, uint64_t id, uint64_t blocks, uint64_t bsize);
int           ps5tm_fskind_boot(const uint8_t *b, size_t n);

/* The temperature of a USB drive through SCSI LOG SENSE page 0x0D (drivetemp.c, 02.12.2026), the method PS5Upload uses. On request only, through the drive gate,
   remembered for a while, one command at a time. `mount` is /mnt/usbN or /mnt/ext0, `da` the number of its /dev/daN, `size` the size of its file system (with
   the slot and `da` the key of what is remembered: another drive that gets the same mount and the same da gets no answer of the one before, audit 03.12.2026).
   _BLOCKED: the eject is blocked because the last one did not come back (no drive is asked meanwhile). */
enum { PS5TM_DT_OK = 0, PS5TM_DT_EJECT, PS5TM_DT_UNSUPPORTED, PS5TM_DT_FAILED, PS5TM_DT_PENDING, PS5TM_DT_BLOCKED };
int           ps5tm_drivetemp_read(const char *mount, int da, uint64_t size, int *temp_c, char *why, size_t why_n);
/* The parsers, for the host test: LOG SENSE page 0x0D and SMART READ DATA (the temperature, -1 not that page, -2 the drive has none, -3 not plausible) and the sense
   data (the key; (asc << 8) | ascq; -1 none). */
int           ps5tm_drivetemp_parse_page(const uint8_t *buf, size_t n);
int           ps5tm_drivetemp_parse_smart(const uint8_t *buf, size_t n);
int           ps5tm_drivetemp_sense_key(const uint8_t *sense, size_t n);
int           ps5tm_drivetemp_sense_asc(const uint8_t *sense, size_t n);
/* The M.2 expansion's own temperature, from the control node /dev/m2.ctl (drivetemp.c, 02.12.2026): _OK (*temp_c set), _UNSUPPORTED (no node / refused),
   _FAILED or _PENDING. The parser: the first 16-bit word of the 16 bytes is Kelvin (degrees Celsius; -1 short, -2 zero, -3 not plausible). */
int           ps5tm_drivetemp_read_m2(int *temp_c, char *why, size_t why_n);
/* How many reads sent commands to a USB drive since the app started, and how many seconds ago the last one ended (-1: none): for the eject's state line. */
void          ps5tm_drivetemp_stats(unsigned *reads, int *ago_s);
int           ps5tm_drivetemp_parse_m2(const uint8_t *buf, size_t n);
/* For the eject (usbeject.c, 03.12.2026): waits until no command of the drive temperature is under way and the last one ended at least gap_ms ago, at most
   max_ms. Returns the time waited (ms); *ago_s gets how long ago the last command ended when it was within the last minute, else -1. -1 when max_ms was not
   enough. Commands to a drive that does not know them leave the USB layer of the console busy for a while (sense data, retries, a reset of the bridge), and
   the eject is not to cut the drive off in that time. */
int           ps5tm_drivetemp_wait_quiet(unsigned gap_ms, unsigned max_ms, int *ago_s);

/* Who has a file, folder or working directory open on a drive (driveholders.c, 21.11.2026; sysctl kern.proc.filedesc, read-only). Returns how many processes,
   -1 when the process table cannot be read (not known). */
typedef struct {
  int  pid;
  char name[24];
  int  count;
  char sample[200];
} ps5tm_holder_t;
int           ps5tm_drive_holders(const char *mount, ps5tm_holder_t *out, int max);
void          ps5tm_drive_holders_diag(char *out, size_t n);           /* what the process table answers on this console (one line) */
/* 1 while an eject is blocked because the last one did not come back (the app or the console died inside it): usbeject.c; GET/POST /api/v1/storage/eject. */
int           ps5tm_usbeject_blocked(void);

/* The one list of jobs that do not run beside each other (src/jobreg.c). A job module asks with its own id (or -1) before it starts. */
typedef enum {
  PS5TM_JOB_SAVES, PS5TM_JOB_PKGSPLIT, PS5TM_JOB_PKGINST, PS5TM_JOB_PKGSCAN, PS5TM_JOB_GAMEDELETE, PS5TM_JOB_FILEMGR, PS5TM_JOB_AMPR,
  PS5TM_JOB_IMGJOB, PS5TM_JOB_DISC, PS5TM_JOB_USBEJECT, PS5TM_JOB_GAMECONVERT, PS5TM_JOB_GAMECOPY, PS5TM_JOB_ORIGAFTER, PS5TM_JOB_FILEREAD,
  PS5TM_JOB_DUMPLIB, PS5TM_JOB_DUPIMG,
  PS5TM_JOB_GAMEMOVE,
  PS5TM_JOB_EMU,
  PS5TM_JOB_PS4OLD,
  PS5TM_JOB_UPDATE,              /* the app is being replaced by its new version (selfupdate.c): holds back the start of a job, and nothing else */
  PS5TM_JOB_COUNT
} ps5tm_job_t;
#define PS5TM_JOBS_READERS 1     /* also count the jobs that only read a drive (the package search): for ejecting a drive */
#define PS5TM_JOBS_NO_SMP  2     /* do not ask ShadowMountPlus whether it moves a game (no HTTP call) */
/* 1 when a job other than `self` is under way; why names it. */
int           ps5tm_jobs_busy_except(int self, int flags, char *why, size_t n);                   /* 1 while a drive is being ejected: no job of the app starts beside it (audit F-06) */
/* 1 and what runs ("Es läuft eine Kopie oder ein Dump") while any of the app's own jobs runs. */
int           ps5tm_app_job_running(char *why, size_t n);
int           ps5tm_any_job_running(char *why, size_t n);                                         /* the same, an eject that runs included (jobs/active, smpremount, smphold) */
/* smpremount.c (30.10.2026): one game "mount", "unmount" or "remount" through ShadowMountPlus; the HTTP status and a
   message for the user. */
int           ps5tm_smpremount(const char *title_id, const char *action, char *msg, size_t n);
int           ps5tm_usbeject_start(const char *mount, char *msg, size_t n);
struct cJSON *ps5tm_usbeject_json(void);
/* ejectmark.c: the marker of an eject that did not come back (a crash). init at the start; blocked 1 until rearm; write just before ShadowMountPlus is asked;
   clear_now when nothing was cut off; clear_later after the re-announce window (30 s); shutdown at a planned end of the app. */
void          ps5tm_ejectmark_init(void);
int           ps5tm_ejectmark_blocked(void);
int           ps5tm_ejectmark_rearm(void);
void          ps5tm_ejectmark_write(const char *mount);
void          ps5tm_ejectmark_clear_now(void);
void          ps5tm_ejectmark_clear_later(void);
void          ps5tm_ejectmark_shutdown(void);
void          ps5tm_usbeject_init(void);                                /* at the start: was the last eject left unfinished? (usbeject.c) */
void          ps5tm_usbeject_shutdown(void);                            /* the app ends as planned: that is no crash of an eject */
int           ps5tm_usbeject_rearm(void);                               /* the person allows ejecting again after such a crash; 1 when it was blocked */
struct cJSON *ps5tm_usbeject_holders_json(const char *mount);            /* GET /api/v1/storage/holders?mount=... */
int  ps5tm_backdrops_set_mode(int area, const char *mode);
int  ps5tm_backdrops_take(int area, const char *part);             /* moves an uploaded JPEG into place */
int  ps5tm_backdrops_remove(int area);
void ps5tm_api_receive_backdrop(int fd, const char *query, const char *prefix, size_t prefix_len, size_t total);

/* The games list's memory between scans, on the drive: /data/PS5-Cooling-Center/covers_and_more
   (libcache.c). What a scan found about one title that is slow to find out again: how big
   its folder or image is, whether it is a backport, where it lies — kept in
   <title>/meta.json — and a copy of its cover, <title>/icon0.png. Used while
   config.library_cache is on; library.c does the filling and the using. */
typedef struct {
  char     title_id[12];
  char     content_id[40];
  char     name[128];
  char     version[16];
  int      platform;                  /* 0 PS5, 1 PS4, -1 unknown                   */
  char     source[128];               /* mount.lnk target                           */
  char     format[8];                 /* folder exfat ffpkg ffpfs ffpfsc image pkg  */
  char     real_path[256];
  /* what a look into the game folder found (the keys say when it must be redone) */
  int      mods_checked;              /* 1: the fields below were measured          */
  int      fakelib2;                  /* the libraries lie in fakelib2              */
  int      backport, ampr, playgo, extra_libs, nlibs, more_libs;
  int      lz4, zstd;                 /* AMPR packs in the game (ampr_assets.index / ampr_zstd.index), whatever its format */
  uint32_t eboot_sdk;
  char     libs[6][32];
  int64_t  eboot_mtime, eboot_size, fakelib_mtime;
  /* the size of the folder or image, and when it was measured (seconds since 1970) */
  char     size_path[256];
  int64_t  size, size_at;
  /* the cover copy, kept by libcache.c itself */
  char     cover_ts[16];
  int64_t  cover_bytes;
} ps5tm_libmeta_t;

int      ps5tm_libcache_enabled(void);
unsigned ps5tm_libcache_load(ps5tm_libmeta_t *out, unsigned max);
void     ps5tm_libcache_save(const ps5tm_libmeta_t *m, unsigned n);
int      ps5tm_libcache_cover_get(const char *title_id, const char *ts, char *path, size_t n);
int      ps5tm_libcache_cover_put(const char *title_id, const char *ts, const char *src);
struct cJSON *ps5tm_libcache_json(void);
int      ps5tm_libcache_clear(unsigned *titles, uint64_t *bytes);

/* ---------------------------------------------------------------- packages
 * PS4 and PS5 package files on sticks, discs and the console's storage: read (pkgparse.c), found and listed
 * (pkgscan.c), split into parts for FAT32 sticks and discs (pkgsplit.c). */
#define PS5TM_PKG_PATH 512

typedef struct {
  char     path[PS5TM_PKG_PATH];
  char     file[256];
  char     title_id[24];
  char     content_id[64];
  char     name[160];            /* the title to show: German first */
  char     version[24];          /* "v1.03" */
  char     category[8];          /* gd, gp, ac, ... */
  char     kind[8];              /* "base", "update" or "dlc" */
  int      plat;                 /* 5 PS5, 4 PS4, 0 unknown */
  int      valid;
  uint64_t size;                 /* this file */
  uint64_t total;                /* the whole package; for the parts of a split one, all of them together */
  int64_t  mtime;
  unsigned part, parts;          /* of a split package: this part (from 1) of that many; else 0 and 0 */
  uint8_t  uuid[16];             /* the parts of one package share it */
  char     orig_file[256];       /* parts: the file name before the split */
  int      raw;                  /* parts: the slice is stored as it is (the only form read here) */
  uint32_t data_off;             /* parts: where the slice begins in this file */
  uint64_t data_size, part_off;  /* parts: its size, and where it begins in the whole package */
  uint64_t icon_off;             /* where icon0.png lies in this file */
  uint64_t index_size;           /* what follows the container of a PS5 package: the console reads it whole before it accepts the package; 0: none */
  uint32_t icon_size;
  uint32_t sdk;                  /* PS5 packages: the SDK version the executable was built with (0x05000033 = 5.xx), else 0 */
  int      sfo_bad;              /* PS4 game or update: what is wrong with its param.sfo (sfosafe.h SFOSAFE_*), 0 nothing; installing one can power the console off */
  char     sfo_field[40];        /* the field it is about, "" when the file as a whole is damaged or missing */
  uint64_t image_end;            /* PS4 package: where its game image ends as its head states it; a file that ends before that is not complete. 0: not known */
} ps5tm_pkg_t;

int  ps5tm_pkg_parse(const char *path, ps5tm_pkg_t *out);
int  ps5tm_pkg_icon(const ps5tm_pkg_t *p, uint8_t **data, size_t *n);
int  ps5tm_pkg_parse_reader(int (*rd)(void *ctx, void *buf, size_t n, uint64_t off), void *ctx, uint64_t total,
                            const char *file, ps5tm_pkg_t *out);
int  ps5tm_pkg_icon_reader(const ps5tm_pkg_t *p, int (*rd)(void *ctx, void *buf, size_t n, uint64_t off), void *ctx,
                           uint8_t **data, size_t *n);
int  ps5tm_pkg_part_name(const char *file, unsigned *part);

/* The drives packages are looked for on, and written to (parts of a split package): the sticks, discs and
   M.2 drives under /mnt, and the console's own storage (base /data, only its folder "pkg"). */
typedef struct {
  char     mount[40];            /* what the page calls it: "/mnt/usb0", "/user" */
  char     base[40];             /* where its files are: the same, or "/data" for "/user" */
  char     label[40];
  uint64_t free_bytes;
  int      internal;
} ps5tm_pkgdrive_t;
unsigned ps5tm_pkg_drives(ps5tm_pkgdrive_t *out, unsigned max);

/* Marks on a game of the games list and the search for existing dumps — see dump_lib.c. Read only. */
#define PS5TM_MARK_DLC 8
typedef struct {
  int      disc;                      /* 0 package, 1 disc game (disc out or unknown), 2 disc game with its disc in the drive */
  int      install_pct;               /* -1 not told, else 0..100 of the package's blocks that are here */
  int      install_pending;           /* 1 while blocks are still arriving */
  int      pg_chunks, pg_wanted, pg_here;   /* the shell's PlayGo status; zero when it has none */
  unsigned dlc_count;
  char     dlc[PS5TM_MARK_DLC][20];
  uint64_t dlc_bytes[PS5TM_MARK_DLC];
  int      dump;                      /* 0 nothing known, 1 a finished dump, 2 only dumps cut short */
} ps5tm_title_marks_t;
void ps5tm_title_marks(const char *title_id, ps5tm_title_marks_t *m);
int  ps5tm_dumplib_start(int measure);          /* 1 started, 0 one is under way, -1 failed, -2 a drive is being ejected */
int  ps5tm_dumplib_busy(void);                  /* 1 while the search runs (a reader in jobreg.c) */
int  ps5tm_dupimg_busy(void);                   /* 1 while a search for images of the same game runs (a reader in jobreg.c) */
struct cJSON *ps5tm_dumplib_json(void);
/* Dumping a running PS5 game and its DLC (dump_job.c): GET the settings, the drives, the title and the job; POST {action: start |
   dlc_only | cancel | settings, ...}, which answers an HTTP status with a sentence in msg. */
struct cJSON *ps5tm_dump_json(const char *title_id);
int  ps5tm_dump_action(const struct cJSON *body, char *msg, size_t msg_len);
/* The folder that holds a dump of the list in the Disc tab (dest) and its state, named by the list entry's three fields. 200, else an HTTP status. */
int  ps5tm_dumplib_locate(const char *mount, const char *dir, const char *folder, char *dest, size_t dest_len, char *state,
                          size_t state_len, char *err, size_t err_len);
int  ps5tm_dumplib_is_ours(const char *dest, const char *folder);   /* 1: its info file says Disc tab, a real folder (or none) */

/* "12,3": a number with the decimal comma of the app's German texts, for sizes in messages the
   person reads (audit 08.12.2026: "48.8 GB" stood next to the app's "596,0 GB"). The English
   dictionaries put a point back (web/i18n.js, tvapp i18n.cpp). */
static inline const char *
ps5tm_decimal(char *buf, size_t n, double v, int decimals) {
  snprintf(buf, n, "%.*f", decimals, v);
  for(char *p = buf; *p; p++)
    if(*p == '.') *p = ',';
  return buf;
}
int  ps5tm_dump_delete(const char *mount, const char *dir, const char *folder, char *msg, size_t msg_len);   /* HTTP status */
int  ps5tm_dump_source_busy(void);             /* 1 while a dump reads the running game (not while one is deleted): no game is closed then */
int  ps5tm_game_switching(void);               /* 1 while the app closes a game and perhaps starts another (api.c) */
int  ps5tm_dump_busy(void);                      /* 1 while a dump runs; ps5tm_gamecopy_busy() includes it */
int  ps5tm_dump_mounted(const char *title_id);   /* the running title's folder under /mnt/sandbox/pfsmnt is there */
int  ps5tm_filejobs_busy_for_dump(char *err, size_t err_len);   /* gamecopy.c: a copy or another file job runs, with the reason */
/* What the dump queue (dump_queue.c) asks of the dump: settings of a queued title of its own (set = 0: the global ones), the start
   of one dump with them (an HTTP status; 200 started), the stop, how the last dump ended, whether the title has a dump at the chosen
   drive (0 none, 1 finished, 2 cut short) and the global settings with the chosen target. */
typedef struct { int set, decrypt, fself, backport, bp_ps4, bp_ps5, ps4_split; } ps5tm_dumpopt_t;
int  ps5tm_dump_start_item(const char *tid, int overwrite, const ps5tm_dumpopt_t *opt, char *msg, size_t msg_len);
void ps5tm_dump_abort(void);
void ps5tm_dumpq_shutdown(void);                                  /* the app ends: stops the dump queue without its usual end, cancels a running dump */
int  ps5tm_dump_last(char *state, size_t state_len, char *msg, size_t msg_len);
int  ps5tm_dump_present(const char *tid, const ps5tm_dumpopt_t *opt);
void ps5tm_dump_subdir(char *out, size_t len);                    /* the folder of the settings below a drive, "" when it is no safe name */
void ps5tm_dump_settings(ps5tm_dumpopt_t *o, char *target, size_t target_len);
/* The queue of the Disc tab (dump_queue.c): its state as JSON for GET /api/v1/dump, the POST actions queue_add | queue_remove |
   queue_clear | queue_set | queue_start | queue_stop | queue_skip | queue_settings (an HTTP status, a sentence in msg), and 1 while it runs. */
struct cJSON *ps5tm_dumpq_json(void);
int  ps5tm_dumpq_action(const struct cJSON *body, char *msg, size_t msg_len);
int  ps5tm_dumpq_active(void);
/* Disc games seen so far (dump_lib.c, the file disc_titles.txt): a disc in the drive for the title, and what is remembered. */
int  ps5tm_title_on_disc(const char *title_id);
void ps5tm_title_remember_disc(const char *title_id);
/* Starts a game from the dump queue's worker: another running game is closed first (api.c). 0 started or already up, else -1 with err. */
int  ps5tm_library_switch(const char *title_id, char *err, size_t err_len);

int  ps5tm_pkgscan_start(void);                 /* 1 started, 0 one is under way, -1 failed */
int  ps5tm_pkgscan_busy(void);
struct cJSON *ps5tm_pkgscan_json(void);
int  ps5tm_pkgscan_find(const char *id, ps5tm_pkg_t *out);
/* A package the file manager shows, wherever it lies (21.12.2026): into the list under an id, where it stays through later searches while the
   file is unchanged. A part of a split package brings the other parts of its folder. 0, or an HTTP status with the reason in err. */
int  ps5tm_pkgscan_add(const char *path, char id[17], char *err, size_t err_len);

int  ps5tm_pkgsplit_start(const char *id, const char *target_mount, uint64_t part_bytes, char *err, size_t err_len);
void ps5tm_pkgsplit_cancel(void);
int  ps5tm_pkgsplit_busy(void);
struct cJSON *ps5tm_pkgsplit_job_json(void);

/* Installing a package the last search found (pkginstall.c, pkgstream.c, helper/pkginst_helper.c): the console's own
   installation, one package at a time, and never without a click. */
struct cJSON *ps5tm_pkginst_plan_json(const char *id, int *http);   /* what installing would do, and whether it can */
/* A package that is not on the console: the browser on a PC uploads it, piece by piece, while the console installs it
   (pkglive.c). One at a time; the pieces go into a ring in memory (64 MB), the console reads them back through the same
   server as any package. The id it answers with ("live-N") is used like the id of a package a search found. */
struct cJSON *ps5tm_pkglive_init(const char *name, uint64_t size, int *http, char *err, size_t err_len);
struct cJSON *ps5tm_pkglive_state(const char *id, long since, unsigned wait_ms, int *http);   /* since < 0: answer at once */
void ps5tm_pkglive_receive(int fd, const char *query, const char *prefix, size_t prefix_len, size_t total);   /* http.c */
int  ps5tm_pkglive_cancel(const char *id);
void ps5tm_pkglive_kick(void);   /* waiting readers give up (before the installer stops its stream server) */

int  ps5tm_pkginst_start(const char *id, char *err, size_t err_len);   /* HTTP status: 200 started, 404 no such package, 409 cannot be done */
/* The same for the queue: *transient says a refusal is only "not now" (a game runs, another job is under way), *seq is the
   number of the job that has started. ps5tm_pkginst_result tells how the last job ended: state 0 going/none, 1 done,
   2 failed, 3 stopped. */
typedef struct {
  unsigned seq;
  int      state, verified, blind, started, error_code;
  char     error[512], note[400];
} ps5tm_pkginst_result_t;
int  ps5tm_pkginst_start_q(const char *id, char *err, size_t err_len, int *transient, unsigned *seq);
void ps5tm_pkginst_result(ps5tm_pkginst_result_t *r);
/* The result of job seq: 1 it has ended (r filled), 0 it is still going, -1 unknown (too old). */
int  ps5tm_pkginst_result_of(unsigned seq, ps5tm_pkginst_result_t *r);
void ps5tm_pkginst_cancel(void);
int  ps5tm_pkginst_busy(void);
struct cJSON *ps5tm_pkginst_job_json(void);

/* Several packages one after the other (pkgqueue.c): a list the person fills from the packages the search found, started
   with a click. Each package is asked the same questions as an installation of its own when its turn comes (installed
   already? the game before it there? a game running?), so a refused one is skipped with its reason, and a failed one
   halts the queue. In memory only: an app that restarts starts with an empty queue. */
struct cJSON *ps5tm_pkgqueue_json(void);
int  ps5tm_pkgqueue_add(const char *const *ids, unsigned n, unsigned *added, unsigned *ignored, char *err, size_t err_len);   /* HTTP status */
int  ps5tm_pkgqueue_start(char *err, size_t err_len);              /* HTTP status: 200 running, 409 not now */
int  ps5tm_pkgqueue_pending(void);                                 /* 1 while it runs and still has a package to install */
void ps5tm_pkgqueue_pause(void);                                   /* after the package that runs */
int  ps5tm_pkgqueue_cancel(void);                                  /* stops the package that runs and halts the queue; 1 when one ran */
int  ps5tm_pkgqueue_remove(const char *id);                        /* HTTP status: 200, 404 no such entry, 409 it is running */
int  ps5tm_pkgqueue_retry(const char *id);                         /* NULL: every failed, stopped or skipped one; returns how many */
void ps5tm_pkgqueue_clear(int all);                                /* the finished ones, or all but the running one */

/* The system's uninstall of a title (the game, its updates and add-ons; saved games stay), through a helper of its
   own. Synchronous. 0, or the system's code / a PKGI_E_ code with the reason in why. */
int  ps5tm_pkginst_uninstall(const char *title_id, int *res_pat, int *res_addcont, char *why, size_t why_len);

/* Probe thread, once a second: on a double press of the controller's
   microphone button, processor temperature and fan speed as a system
   notification. See micbutton.c. */
void ps5tm_micbutton_poll(void);

/* ----------------------------------------------------- pausing a background game */

/* 1 when a game is resident and the setting is on: the probe thread then looks at the game twice a second instead of every four. */
int  ps5tm_bgpause_wants_fast(void);
/* One look (the probe thread, after a fresh reading of the game state): when the game waits in the background and the home screen
   is in front, the console's service is asked - in a helper process of its own - to pause it. See bgpause.c. */
void ps5tm_bgpause_tick(void);

/* Clock rates from SceSystemStateMgr's power-state table — see clocks.c.
   Includes the per-core CPU clocks and the graphics clock, neither of which
   the ordinary syscalls give up. Event-driven, so an age travels with it. */
typedef struct {
  int      valid;
  int      core_mhz[PS5TM_MAX_CORES];
  int      core_count;
  int      gfx_mhz;          /* GFX  — the graphics clock */
  int      mem_mhz;          /* U — UCLK, memory controller */
  int      fabric_mhz;       /* F — FCLK, Infinity Fabric */
  int      fan_raw;          /* FAN, meaning not established */
  int      bapm_on;          /* AMD power/thermal budget */
  char     pcie_gen[8];
  uint64_t seen_ms;
} ps5tm_clocks_t;

/* Memory and power state, from the same log pass — see clocks.c. */
/* One round of FMEM output listed 34 processes on this console; the cap is
   set above that so a full round always fits. */
#define PS5TM_FMEM_MAX 48

typedef struct {
  char   name[48];
  double used_mb, total_mb;
} ps5tm_fmem_t;

typedef struct {
  int      valid;
  double   rss_mb, kernel_mb, wire_mb, swap_mb;
  int      pt_cpu_used, pt_cpu_total;    /* page tables, CPU side */
  int      pt_gpu_used, pt_gpu_total;    /* page tables, GPU side */
  ps5tm_fmem_t procs[PS5TM_FMEM_MAX];
  int      proc_count;

  char     power_mode[40];               /* e.g. NAVIGATION_ACTIVE_1 */
  int      idle_sec;                     /* -1 when not reported */
  uint64_t idle_seen_ms;                 /* monotonic clock when that figure last changed (the log keeps an old line long after input came back) */
  uint64_t seen_ms;
} ps5tm_sysstate_t;

void ps5tm_clocks_refresh(void);         /* fills both of the above */
void ps5tm_clocks_get(ps5tm_clocks_t *out);
void ps5tm_sysstate_get(ps5tm_sysstate_t *out);

void     ps5tm_chanlog_sample(const ps5tm_sensors_t *s);
unsigned ps5tm_chanlog_snapshot(ps5tm_chan_sample_t *out, unsigned max);


/* Long-term cooling performance — see thermalog.c. One entry per week, only
   samples taken inside a fixed load/fan window, so that a rise really means
   the cooling has degraded rather than that the games got heavier. */
#define PS5TM_THERMAL_WEEKS 52

typedef struct {
  uint32_t week;        /* whole weeks since the epoch */
  uint32_t samples;
  int      temp_c10;    /* mean chip temperature, tenths of a degree */
  int      fan_pct10;   /* mean fan speed, tenths of a percent */
  int      load_pct;    /* mean load */
   int      activity_pct;/* foreground activity share (0..100) */
  int      usable;      /* enough samples to be worth comparing */
  int      same_settings; /* recorded under the settings in force now */
} ps5tm_thermal_week_t;

void     ps5tm_thermal_load(void);
void     ps5tm_thermal_sample(int temp_c, int temp_valid,
                              double load_pct, int load_valid,
                                             int fan_pct, int fan_valid,
                                             int activity_fg);
unsigned ps5tm_thermal_snapshot(ps5tm_thermal_week_t *out, unsigned max);
/* 0 when a comparison is possible, -1 while there is still too little. Only
   weeks recorded under the settings in force now count (settings stamp). */
int      ps5tm_thermal_verdict(int *delta_c10, unsigned *weeks_usable,
                               int *baseline_c10, int *current_c10,
                               uint64_t *since_ms, unsigned *older_weeks);
void     ps5tm_thermal_restart(void);


/* Fills `out`. Returns 0 if at least one temperature sensor responded. */
int ps5tm_platform_read_sensors(ps5tm_sensors_t *out);
/* Temperatures and fan duty only, no lock and no telemetry: for the fan guard's own look (fanguard.c). */
int ps5tm_platform_read_temps(ps5tm_sensors_t *out);

/* Explicit one-shot read of optional risky telemetry (load/clocks/power). */
int ps5tm_platform_probe_risky_once(ps5tm_sensors_t *out);

/* The busiest threads system-wide, refreshed every 10 s from the same
   per-thread times as the load (risky telemetry must be on). */
#define PS5TM_TOP_THREADS 6
typedef struct {
  uint32_t tid;
  uint32_t pid;          /* the process it belongs to */
  char     name[32];
  double   pct;          /* of one CPU over the last interval */
} ps5tm_thread_load_t;
unsigned ps5tm_platform_top_threads(ps5tm_thread_load_t *out, unsigned max);

/* Power rails and live clocks (with_power_clocks) and the frame rate
   (with_fps, honoured only while PS5TM_PROBE_FPS is set), into `out`. See
   telemetry.c. Power and clocks are read at most every 2 s and cached in
   between. The frame counter advances on every call with `with_fps`, so only
   the fan worker's once-a-second pass sets it — which also makes `with_fps`
   the marker for "must not wait": that caller only try-locks the Sony lock
   and, when it is busy, gets the previous readings instead of waiting. */
void ps5tm_telemetry_update(ps5tm_sensors_t *out, int with_power_clocks,
                            int with_fps);

/* Short name of a power rail, e.g. "GPU Core". */
const char *ps5tm_power_rail_name(int rail);

/* Watts summed over rails [first, last]; -1 when there is no reading. */
double ps5tm_power_sum_w(const ps5tm_power_t *p, int first, int last);

/* Logs once which of the seven weakly linked sensor calls this firmware
   provides. Without it a missing symbol looks exactly like a sensor that
   reads nothing. */
void ps5tm_platform_log_sensor_symbols(void);

/* CPU and GPU page-table occupancy in megabytes, straight from the kernel.
   Returns 0 on success, -1 if the call is missing or answers with nothing.
   ⚠ Mapped address space, not physical memory in use — see platform.c. */
int ps5tm_platform_page_stats(int *cpu_used, int *cpu_total,
                              int *gpu_used, int *gpu_total);

/* Writes the ICC fan ramp-up threshold. `errno_out` may be NULL.
   Returns 0 on success, -1 on failure. */
int ps5tm_platform_set_fan_threshold(int temp_c, int *errno_out);
/* The same write with nothing but open/ioctl/close, for a signal handler. */
int ps5tm_platform_set_fan_threshold_signal_safe(int temp_c);

/* Reads that block back out of the controller — the counterpart to the write
   above, and the only way to learn what the controller really holds rather
   than what was last sent to it. `out` must have room for
   PS5TM_ICC_FAN_CONFIG_SIZE bytes; `errno_out` may be NULL.
   Returns 0 on success, -1 on failure. */
int ps5tm_platform_read_fan_config(unsigned char *out, int *errno_out);

/* True once /dev/icc_fan has been opened successfully at least once. */
int ps5tm_platform_fan_available(void);
const char *ps5tm_platform_fan_message(void);

uint32_t ps5tm_platform_firmware(void);
int      ps5tm_platform_firmware_recognized(uint32_t fw);
/* The console's own version number, e.g. "12.00". */
void     ps5tm_platform_firmware_text(uint32_t fw, char *out, size_t out_len);
/* The kernel-offset range this firmware belongs to — a jailbreak-compatibility
   detail, not the version the user sees in the system settings. */
const char *ps5tm_platform_firmware_group(uint32_t fw);


/* ------------------------------------------------------------------- fan */

typedef struct {
  ps5tm_sensors_t sensors;
  uint64_t        sampled_at_ms;
  int             applied_threshold_c;  /* 0 = nothing applied yet */
  int             target_duty_pct;      /* what the controller wants     */
  int             automatic;
  int             fan_available;
  int             warning_cpu;
  int             warning_soc;

  int             avg_temp_c10;   /* moving average, tenths of a degree  */
  int             trend_c100;     /* rise across the window, x100        */
  int             safety_active;  /* comfort rules suspended             */
  int             samples;        /* readings in the average so far      */
  int             effective_target_c; /* after any per-game override     */

   int             warning_active;      /* hottest sensor >= warning limit */
   uint64_t        warning_since_ms;    /* first seen above warning limit  */
   int             warning_countdown_s; /* remaining time, -1 if inactive  */

   int             lightbar_enabled;
   int             lightbar_supported;
   int             lightbar_state;      /* 0=ok,1=warn,2=hot */

   /* What the fan controller actually holds, read back rather than assumed.
      -1 when this firmware does not answer command 0x8F08; the controller
      then falls back to rewriting the threshold periodically. */
   int             observed_threshold_c;
   int             readback_available;
   /* How often the console has overwritten our setting since start, and what
      it last set. Measured on FW 12.00: 91 °C at game launch. */
   unsigned        override_count;
   int             last_override_c;

   /* Night mode is in force (effective_target_c is then the night target). */
   int             night_active;
   /* The lowest fan speed the console showed while the threshold rested at the top, i.e. while there was nothing for
      the fan to do: what the console does by itself. Learned while running (the model's 13 % is not what it does:
      20 % idle, 34 % in a game, measured 17.10.2026). -1 = not learned yet. */
   int             floor_idle_pct;
   int             floor_game_pct;
   int             model_gain_x10;     /* what the console gave per kelvin of gap, in 0.1 % (fan.c feed-forward; learned, kept per firmware) */
   int             model_floor_pct;    /* the speed it holds with the threshold above the temperature, -1 until learned */
   int             floor_pct;           /* the one that fits the situation now */
   /* The lead on a steep rise (fan.c): what the last control pass added to the temperature it read, in hundredths of a
      degree, and the highest value since the start. 0 = none (flat or falling temperature, target below 85 °C). */
   int             lead_c100;
   int             lead_max_c100;
   /* The profile in force (ps5tm_profile_t, after a game's own rule) and whether such a rule is in force: the play-time
      recorder keeps them per session, so the effect of a kept profile can be told apart (coolsuggest.c). */
   int             effective_profile;
   int             rule_active;
} ps5tm_snapshot_t;

/* 0 when the controller thread runs (or already did), -1 when it could not be
   started. A failed start leaves nothing marked as started, so a later call
   tries again. */
int  ps5tm_fan_init(void);
/* Title id of the per-game rule currently in force, empty when none. */
void ps5tm_fan_active_rule(char *out, size_t n);
void ps5tm_fan_snapshot(ps5tm_snapshot_t *out);
/* Applies `temp_c` immediately and pins it. Returns 0 on success. */
int  ps5tm_fan_apply_manual(int temp_c, int *errno_out);
void ps5tm_fan_pin_from_config(void);
void ps5tm_fan_pin_lock(void);             /* around setting a fixed threshold by hand and storing it (api.c) */
void ps5tm_fan_pin_unlock(void);   /* after the settings were written as a whole: the fixed threshold of observe mode follows them */
/* Maps a curve duty (0..100) onto an ICC threshold and back. */
int  ps5tm_fan_duty_to_threshold(int duty_pct);
int  ps5tm_fan_threshold_to_duty(int threshold_c);
int  ps5tm_fan_curve_eval(const ps5tm_config_t *cfg, int temp_c);
int  ps5tm_fan_curve_wish(const ps5tm_config_t *cfg, int temp_c100);   /* the soft curve of the automatic mode, percent (0 = not asked) */

/* The fan self-test: the threshold is put well below the temperature for a short while and the fan speed is watched.
   That proves the whole chain (write, firmware, fan) independently of the temperature, which the regulation itself
   can only show when the console gets hot. Runs in the fan thread; everything else about the fan waits meanwhile. */
#define PS5TM_SELFTEST_SAMPLES 40
typedef struct {
  int      state;                    /* 0 never run, 1 requested, 2 running, 3 finished */
  int      verdict;                  /* 0 none, 1 the fan reacts, 2 the fan does not react, 3 aborted, 4 not possible */
  char     why[112];                 /* the reason for 3 and 4, and a sentence for the others */
  int      baseline_pct, peak_pct, rise_pct;
  int      threshold_c;              /* what was written for the test */
  int      hottest_c;                /* temperature at the start */
  int      elapsed_s, limit_s;
  int      nsamples;
  int      samples[PS5TM_SELFTEST_SAMPLES];   /* measured fan speed, one per second from the start */
  uint64_t finished_ms;              /* wall clock, 0 while not finished */
} ps5tm_fan_selftest_t;
/* 0: the test is requested (it starts within a second). -1: one is running already. -2: not possible now (why says why). */
int  ps5tm_fan_selftest_start(char *why, size_t why_len);
void ps5tm_fan_selftest_abort(void);
void ps5tm_fan_selftest_get(ps5tm_fan_selftest_t *out);

/* A request to end the app (SIGTERM/SIGINT, see main.c): the fan thread hands the fan back to the console and exits. */
void ps5tm_fan_request_stop(void);

/* The independent fan guard (fanguard.c): its own thread, its own sensor reads. */
#define PS5TM_GUARD_IDLE    0
#define PS5TM_GUARD_HOT     1   /* over-temperature the regulation did not catch: full cooling */
#define PS5TM_GUARD_DEADMAN 2   /* the regulation stopped beating: fan back to the console (or full cooling when hot) */
int  ps5tm_fanguard_start(void);
void ps5tm_fanguard_beat(void);              /* once per fan-loop pass */
void ps5tm_fanguard_publish(int safety_c);   /* the safety limit the loop has in force */
int  ps5tm_fanguard_state(void);
int  ps5tm_fanguard_holding(void);           /* 1: the guard owns the fan, the loop writes nothing */
int  ps5tm_fanguard_held_c(void);            /* the threshold the guard holds (45: full cooling, 91: the console's own), 0 when it holds nothing */
void ps5tm_fanguard_quiet(void);             /* the app ends: the guard writes nothing any more */

/* The over-temperature shutdown (fanguard.c): the guard's own judgement, independent of the fan loop. The loop and the settings page only hand over the
   settings (the guard never takes the config lock); `shutdown` 0 resets everything. */
void ps5tm_fanguard_overheat_from_config(void);   /* takes the config lock: not while holding it */
void ps5tm_fanguard_publish_overheat(unsigned shutdown, unsigned fast_c, unsigned fast_s, unsigned slow_c, unsigned slow_min);
#define PS5TM_OVERHEAT_IDLE      0   /* nothing counts */
#define PS5TM_OVERHEAT_COUNTING  1   /* a rule's condition holds, the time is running */
#define PS5TM_OVERHEAT_WARNING   2   /* the last PS5TM_OVERHEAT_WARN_S seconds: the person has been told */
#define PS5TM_OVERHEAT_OFF       3   /* the console is being shut down */
#define PS5TM_OVERHEAT_RULE_NONE 0
#define PS5TM_OVERHEAT_RULE_FAST 1
#define PS5TM_OVERHEAT_RULE_SLOW 2
typedef struct {
  int      enabled;       /* the setting as the guard has it */
  int      state;         /* PS5TM_OVERHEAT_* */
  int      rule;          /* PS5TM_OVERHEAT_RULE_* of the running count, else _NONE */
  int      left_s;        /* seconds until the shutdown at the current count, -1 when nothing counts */
  int      hot_c;         /* the hottest sensor at the last look, -1 unknown */
  int      last_valid;    /* a shutdown by this protection happened before this start (overheat_last.json) */
  int      last_rule;
  int      last_hot_c;
  int      last_fan_pct;
  uint64_t last_at_ms;    /* wall clock of that shutdown, 0 when unknown */
} ps5tm_overheat_t;
void ps5tm_fanguard_overheat_get(ps5tm_overheat_t *out);

/* The shutdown for an emergency (power.c): tries the shell lock for a short while and goes on without it, then asks for the power-off,
   the other power-off call and, if neither is there, rest mode. Called from the guard's own thread only. Returns 0 on success;
   *rest (may be NULL) is then 1 when the accepted call was the rest mode (the process lives on). */
int  ps5tm_power_off_emergency(int *rest);
void ps5tm_power_prepare(void);              /* resolves the power calls now, so that the emergency path does not have to */


/* ------------------------------------------------------------------ tile */

typedef enum {
  PS5TM_TILE_UNKNOWN = 0,
  PS5TM_TILE_NOT_INSTALLED,
  PS5TM_TILE_INSTALLING,
  PS5TM_TILE_INSTALLED,
  PS5TM_TILE_ADAPTER_UNAVAILABLE,
  PS5TM_TILE_ERROR
} ps5tm_tile_state_t;

const char *ps5tm_tile_state_name(ps5tm_tile_state_t state);
ps5tm_tile_state_t ps5tm_tile_query(char *msg, size_t msg_len);
ps5tm_tile_state_t ps5tm_tile_ensure(char *msg, size_t msg_len);

/* Start-up hook: installs the built-in tile package if — and only if — no
   tile is present yet. Returns with the fan identity restored. */
/* sceAppInstUtilInitialize on a thread of its own, waited for at most 10 s (it can block for good while the installer service
   is not up): 0 or a Sony code, -0xDEAD when it timed out, -0xBADD when the firmware lacks the calls (tile.c). */
int  ps5tm_appinst_init(void);
/* Queued by a web request, performed by the background thread. */
void ps5tm_tile_request_install(void);
void ps5tm_tile_service(void);

/* Streams an uploaded package straight to disk. Called from the HTTP layer
   because it must not buffer ten megabytes in memory. */
void ps5tm_api_receive_upload(int fd, const char *prefix, size_t prefix_len,
                              size_t total);

/* Same, for one generated avatar file. `query` carries name=<file>; only the
   names the browser's pipeline produces are accepted. */
void ps5tm_api_receive_avatar_file(int fd, const char *query,
                                   const char *prefix, size_t prefix_len,
                                   size_t total);

/* Same, for the text of a saved kernel log (the page's "Speichern"): a few
   megabytes, too many for a JSON body. `query` may carry tz=<minutes east of UTC>. */
void ps5tm_api_receive_klog_save(int fd, const char *query,
                                 const char *prefix, size_t prefix_len,
                                 size_t total);

/* The file manager (filemgr.c): a file from the page, streamed to disk; `query` carries path=<folder>&name=<name>,
   percent-encoded. */
void ps5tm_filemgr_receive_upload(int fd, const char *query,
                                  const char *prefix, size_t prefix_len,
                                  size_t total);


/* ------------------------------------------------------------------ http */

typedef struct {
  char   method[8];
  char   path[512];
  /* 3 KiB: the file manager (06.10.2026) puts a whole path into the query, percent-encoded (a name in UTF-8
     triples there) */
  char   query[3072];
  char  *body;
  size_t body_len;
  /* Who asked, as dotted IPv4. "127.0.0.1" is the console's own browser,
     opened from the tile (1.46.0: the start button needs to know). */
  char   peer[16];
  /* The browser's Accept-Encoding names gzip: stored pages go out as they are, else they are unpacked first. */
  int    gzip_ok;
  /* If-None-Match: the ETag of the copy the browser has (the pages answer 304 when it is still the one) */
  char   if_none_match[48];
  /* Origin and User-Agent, cut short and reduced to plain characters (letters, digits, space and . , - _ / :) so that they can go into the
     log: only for the trace of power commands (audit 11.11.2026: an unexplained safe-mode request could not be attributed). */
  char   origin[64];
  char   agent[64];
} ps5tm_request_t;

/* The file manager's requests (/api/v1/files/...): 1 when it answered, 0 when the path is not its own. */
int  ps5tm_filemgr_api(int fd, const ps5tm_request_t *req);

void ps5tm_http_send(int fd, int status, const char *status_text,
                     const char *ctype, const void *body, size_t len,
                     const char *extra_headers);
void ps5tm_http_send_json(int fd, int status, const char *json);
/* Streams a file in chunks and lets the browser keep it for max_age_s.
   -1 when the file cannot be sent at all, so the caller can answer 404. */
int  ps5tm_http_send_file(int fd, const char *path, const char *ctype,
                          size_t max_bytes, unsigned max_age_s);
/* Sends bytes that are in memory, which the browser may keep for max_age_s. */
void ps5tm_http_send_cached(int fd, const char *ctype, const void *body, size_t len,
                            unsigned max_age_s);
/* Streams a file as a download (the browser saves it under `filename`).
   -1 when it cannot be sent at all. */
int  ps5tm_http_send_download(int fd, const char *path, const char *ctype,
                              const char *filename, uint64_t max_bytes);
void ps5tm_http_send_error(int fd, int status, const char *code,
                           const char *message);
/* Reads off (and drops) the rest of a refused body, `already` of `total` bytes taken: at most 64 MiB and 15 s. Called before an early
   refusal of a raw upload, else the answer is lost in a connection reset. */
void ps5tm_http_drain(int fd, size_t already, size_t total);
/* Writes len bytes to a client as every answer does: at least 64 KiB in every 30 s, or -1 (a client that only trickles
   would hold its connection thread, and on an NTFS drive its reference, for ever; review 24.11.2026). 0 when all went out. */
int  ps5tm_http_write_all(int fd, const void *buf, size_t len);

/* Returns a listening socket, -1 on error, or -2 when the port is taken. */
int  ps5tm_http_bind(unsigned port);
/* 1 when a listening socket could be opened on this port right now. Asked
   before a settings change moves the page there: a port that is taken would
   close the page's own listener and leave it with nowhere to go. */
int  ps5tm_http_port_free(unsigned port);
/* Waits up to timeout_ms until the accept loop listens on the bind address `addr` (a change of the setting is taken over there):
   1 it does, 0 it could not and keeps the old one, -1 no answer in time. */
int  ps5tm_http_wait_bind(const char *addr, unsigned timeout_ms);
/* Serves on `srv` until the configured port changes; then returns 0 and
   closes the socket. */
int  ps5tm_http_run(int srv, unsigned port);

void ps5tm_api_handle(int fd, ps5tm_request_t *req);
/* Re-probes the tile installer and refreshes the cached state /status reports. */
void ps5tm_api_tile_refresh(void);


/* ---------------------------------------------------------------- assets */

typedef struct {
  const char          *path;
  const char          *ctype;
  const unsigned char *data;
  unsigned             len;       /* the bytes stored: gzip when gz is 1 */
  unsigned             raw_len;   /* the file's own length */
  unsigned             gz;        /* 1: stored as gzip (tools/gen_assets.py) */
} ps5tm_asset_t;

/* Serves one of the embedded pages for a GET (assets.c): 1 when the path is one of them. */
int ps5tm_asset_serve(int fd, const ps5tm_request_t *req);
void ps5tm_http_send_cc(int fd, int status, const char *status_text, const char *ctype, const void *body, size_t len,
                        const char *extra_headers, const char *cache_control);

extern const ps5tm_asset_t ps5tm_assets[];
extern const unsigned      ps5tm_assets_count;
extern const char          ps5tm_assets_build[];   /* build mark of the page files (tools/gen_assets.py) */

#endif /* PS5TM_H */
