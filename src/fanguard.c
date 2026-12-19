/* Independent protection layer for the fan (27.10.2026).
 *
 * The regulation in fan.c already has a safety limit, but it lives in the same
 * thread as the comfort controller: if that thread hangs, or decides wrongly,
 * nothing else looks. This file is the second, separate look. Its own thread
 * reads the sensors itself once a second and only ever does two things:
 *
 *   1. Dead man: the fan loop beats once per pass (ps5tm_fanguard_beat). When
 *      it has not beaten for DEADMAN_S seconds the fan goes back to the console
 *      (neutral threshold) — or to full cooling when it is hot — and stays
 *      there until the loop beats again.
 *
 *   2. Over-temperature: hotter than the loop's own safety limit plus a margin
 *      for HOT_SUSTAIN_S seconds while the fan is not near full speed means the
 *      regulation is not getting it done. The guard then sets full cooling and
 *      holds it; the loop writes nothing meanwhile (ps5tm_fanguard_holding).
 *
 * A crash (SIGSEGV and friends) hands the fan back to the console on the way
 * out, with nothing but open/ioctl/close. SIGKILL cannot be caught.
 *
 *   3. Over-temperature shutdown (02.12.2026, off until the person switches it on): when the console stays too hot although the guard
 *      holds full cooling, it is switched off. Two rules, see PS5TM_OVERHEAT_* in ps5tm.h. The last PS5TM_OVERHEAT_WARN_S seconds
 *      are announced on the screen; the count restarts if the console cools down. Only the guard's own thread decides and acts, so
 *      a fan loop that hangs cannot keep a hot console on.
 *
 * This thread never takes the Sony lock (the shutdown call at the very end asks for it for three seconds and goes on without it, see
 * ps5tm_power_off_emergency), never shows anything on screen itself (a helper thread does, see note_worker) and never waits for the fan
 * loop: it only logs. */

#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "ps5tm.h"
#include "third_party/cJSON.h"
#undef pthread_create   /* this file defines the wrapper and calls the real one (also when the simulation includes it after fan.c) */

/* An alternate signal stack per thread (sigaltstack is per thread on FreeBSD), so that on_crash below also runs after a
 * stack overflow. It needs very little: open, ioctl, close, write, fsync, sigaction, raise. */
#define ALT_STACK_BYTES (32 * 1024)

typedef struct {
  void *(*start)(void *);
  void *arg;
} thread_start_t;

static void *
install_alt_stack(void) {
  void *mem = malloc(ALT_STACK_BYTES);
  if(!mem) return NULL;
  stack_t ss;
  memset(&ss, 0, sizeof(ss));
  ss.ss_sp = mem;
  ss.ss_size = ALT_STACK_BYTES;
  if(sigaltstack(&ss, NULL) != 0) {
    free(mem);
    return NULL;
  }
  return mem;
}

static void
drop_alt_stack(void *mem) {
  if(!mem) return;
  stack_t ss;
  memset(&ss, 0, sizeof(ss));
  ss.ss_flags = SS_DISABLE;
  sigaltstack(&ss, NULL);
  free(mem);
}

static void *
thread_trampoline(void *p) {
  thread_start_t ts = *(thread_start_t *)p;
  free(p);
  void *mem = install_alt_stack();
  void *ret;
  pthread_cleanup_push(drop_alt_stack, mem);   /* also when the thread ends with pthread_exit */
  ret = ts.start(ts.arg);
  pthread_cleanup_pop(1);
  return ret;
}

int
ps5tm_thread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start)(void *), void *arg) {
  thread_start_t *ts = malloc(sizeof(*ts));
  if(!ts) return pthread_create(thread, attr, start, arg);   /* without the extra stack rather than not at all */
  ts->start = start;
  ts->arg = arg;
  int rc = pthread_create(thread, attr, thread_trampoline, ts);
  if(rc != 0) free(ts);
  return rc;
}

#define DEADMAN_S          20      /* a pass normally takes about a second */
#define RESUME_BEATS_S      3      /* the loop beats again for this long before the guard lets go */
#define PAUSE_GAP_MS     5000ull   /* the guard itself stood still: rest mode, nothing to judge */
#define WALL_GAP_MS      20000ull  /* the same, seen on the wall clock: the only one that goes on in rest mode (fan.c, RESUME_GAP_MS) */
#define HOT_MARGIN_C        6      /* above the loop's safety limit */
#define HOT_MIN_LIMIT_C    84      /* never fires below this, whatever the safety limit is */
#define HOT_DEFAULT_LIMIT_C 90     /* before the loop has published its limit */
#define HOT_SUSTAIN_S      10
#define HOT_FAN_FULL_PCT   90      /* above this there is nothing left to add */
#define HOT_FULL_FAN_S     60      /* ... but only for this long: a console that stays over the limit for a minute with the fan "at full speed"
                                      is not cooled by it, and the single register that says so can be wrong (audit 24.11.2026, test/sim A_duty_stuck_hi) */
#define HOT_RELEASE_C       8      /* this far below the limit ... */
#define HOT_HOLD_MIN_S     30      /* ... and held at least this long */
#define REWRITE_S           5      /* the firmware resets the threshold at game start */

static atomic_uint g_beat      = 0;
static atomic_int  g_safety_c  = 0;   /* the loop's safety limit in force, 0 = not yet known */
static atomic_int  g_state     = PS5TM_GUARD_IDLE;
static atomic_int  g_started   = 0;
static atomic_int  g_held_c    = 0;   /* the threshold the guard holds (for the status), 0 = none */
static atomic_int  g_quiet     = 0;   /* the app ends: the guard writes nothing any more */

void ps5tm_fanguard_beat(void)              { atomic_fetch_add(&g_beat, 1); }
void ps5tm_fanguard_publish(int safety_c)   { atomic_store(&g_safety_c, safety_c); }
int  ps5tm_fanguard_state(void)             { return atomic_load(&g_state); }
int  ps5tm_fanguard_holding(void)           { return atomic_load(&g_state) != PS5TM_GUARD_IDLE; }
int  ps5tm_fanguard_held_c(void)            { return atomic_load(&g_held_c); }
/* The app ends and the fan loop gives the fan back to the console: from here on the guard writes nothing, or its rewrite every REWRITE_S seconds could
   land after the hand-back and leave full cooling behind when the process is gone (audit 26.11.2026). */
void ps5tm_fanguard_quiet(void)             { atomic_store(&g_quiet, 1); }

static int
hot_limit(void) {
  int s = atomic_load(&g_safety_c);
  int lim = s > 0 ? s + HOT_MARGIN_C : HOT_DEFAULT_LIMIT_C;
  return lim < HOT_MIN_LIMIT_C ? HOT_MIN_LIMIT_C : lim;
}

static void
write_threshold(int c) {
  static int failing;                              /* only the guard's thread writes: the first failure is said, then the way back (audit 30.11.2026) */
  int eno = 0;
  atomic_store(&g_held_c, c);
  if(atomic_load(&g_quiet)) return;
  if(ps5tm_platform_set_fan_threshold(c, &eno) != 0) {
    if(!failing)
      PS5TM_ERROR("fanguard_write_failed", "Wächter: Lüftereinstellung %d °C ließ sich nicht schreiben (Fehler %d). Er versucht es alle %d s weiter.", c, eno,
                  REWRITE_S);
    failing = 1;
  } else if(failing) {
    failing = 0;
    PS5TM_INFO("fanguard_write_ok", "Wächter: Die Lüftereinstellung (%d °C) ließ sich wieder schreiben.", c);
  }
}

/* ------------------------------------------------------------ over-temperature shutdown
 *
 * Counted once a second from the guard's own look at the sensors:
 *   fast: seconds with the hottest sensor at or above the fast limit;
 *   slow: seconds with the hottest sensor at or above the slow limit AND the fan at full speed (the fan reading is the duty the console
 *         reports; a dead fan still reads high, which is exactly the case this is for).
 * A sensor's noise must not restart a count that is nearly through: a count holds while the reading is within OH_BAND_C below its
 * limit and restarts only below that. The slow count also restarts when the fan has been below full for OH_FAN_LOW_S seconds (the
 * cooling is coping, then). A pass without a valid reading changes nothing. */
#define OH_BAND_C       2      /* a count holds this far below its limit and restarts below it */
#define OH_FAN_LOW_S   20      /* the slow count restarts after the fan has been below full for this long */
#define OH_BAD_C      130      /* above this a reading is not a temperature */
#define OH_SHOW_S       3      /* a count is announced once it has run this long: a single hot second is no news */
#define OH_RETRY_S      5      /* a refused shutdown is asked again after this long */
#define OH_AGAIN_S     30      /* an accepted one is not asked again before this (rest mode keeps the app alive) */
#define OH_FILE        PS5TM_DATA_DIR "/overheat_last.json"

static atomic_int g_oh_on;                              /* the settings, handed over by the fan loop */
static atomic_int g_oh_fast_c = PS5TM_OVERHEAT_FAST_DEF_C;
static atomic_int g_oh_fast_s = PS5TM_OVERHEAT_FAST_DEF_S;
static atomic_int g_oh_slow_c = PS5TM_OVERHEAT_SLOW_DEF_C;
static atomic_int g_oh_slow_s = PS5TM_OVERHEAT_SLOW_DEF_MIN * 60;
static atomic_int g_oh_state  = PS5TM_OVERHEAT_IDLE;    /* what the status shows */
static atomic_int g_oh_rule   = PS5TM_OVERHEAT_RULE_NONE;
static atomic_int g_oh_left   = -1;
static atomic_int g_oh_hot    = -1;
static ps5tm_overheat_t g_oh_last;                      /* the shutdown before this start: set once, before the guard thread runs */

static int
clampi(int v, int lo, int hi) {
  return v < lo ? lo : v > hi ? hi : v;
}

void
ps5tm_fanguard_publish_overheat(unsigned on, unsigned fast_c, unsigned fast_s, unsigned slow_c, unsigned slow_min) {
  /* The same ranges as the config's: a value that got here some other way must not turn a one-second count into a shutdown. */
  atomic_store(&g_oh_fast_c, clampi(fast_c > 1000u ? 1000 : (int)fast_c, PS5TM_OVERHEAT_FAST_MIN_C, PS5TM_OVERHEAT_FAST_MAX_C));
  atomic_store(&g_oh_fast_s, clampi(fast_s > 100000u ? 100000 : (int)fast_s, PS5TM_OVERHEAT_FAST_MIN_S, PS5TM_OVERHEAT_FAST_MAX_S));
  atomic_store(&g_oh_slow_c, clampi(slow_c > 1000u ? 1000 : (int)slow_c, PS5TM_OVERHEAT_SLOW_MIN_C, PS5TM_OVERHEAT_SLOW_MAX_C));
  atomic_store(&g_oh_slow_s, 60 * clampi(slow_min > 100000u ? 100000 : (int)slow_min, PS5TM_OVERHEAT_SLOW_MIN_MIN, PS5TM_OVERHEAT_SLOW_MAX_MIN));
  atomic_store(&g_oh_on, on ? 1 : 0);                   /* last: the limits are in place when it takes effect */
}

/* The settings as they are now. Called by the fan loop in every pass (also while the guard holds the fan) and by the settings themselves when they are saved:
   a loop that hangs must not keep "aus" from the guard. Never by the guard's own thread, which takes no config lock. */
void
ps5tm_fanguard_overheat_from_config(void) {
  ps5tm_config_lock();
  const unsigned on = g_config.overheat_shutdown, fc = g_config.overheat_fast_c, fs = g_config.overheat_fast_s,
                 sc = g_config.overheat_slow_c, sm = g_config.overheat_slow_min;
  /* handed over under the lock: of two callers the one with the newer settings is the last */
  ps5tm_fanguard_publish_overheat(on, fc, fs, sc, sm);
  ps5tm_config_unlock();
}

void
ps5tm_fanguard_overheat_get(ps5tm_overheat_t *out) {
  memset(out, 0, sizeof(*out));
  out->enabled = atomic_load(&g_oh_on);
  out->state   = atomic_load(&g_oh_state);
  out->rule    = atomic_load(&g_oh_rule);
  out->left_s  = atomic_load(&g_oh_left);
  out->hot_c   = atomic_load(&g_oh_hot);
  out->last_valid   = g_oh_last.last_valid;
  out->last_rule    = g_oh_last.last_rule;
  out->last_hot_c   = g_oh_last.last_hot_c;
  out->last_fan_pct = g_oh_last.last_fan_pct;
  out->last_at_ms   = g_oh_last.last_at_ms;
}

/* The words for the person reach the screen through a helper thread of their own: ps5tm_notify() is a call into the notification
   service, and this thread has a console to cool. One slot, the newest text wins. */
static pthread_mutex_t g_note_lock = PTHREAD_MUTEX_INITIALIZER;
static char            g_note_text[256];
static int             g_note_pending;
static uint64_t        g_note_due_ms;     /* not before: the service needs a while after the start */

static void
note_post(uint64_t due_ms, const char *text) {
  pthread_mutex_lock(&g_note_lock);
  snprintf(g_note_text, sizeof(g_note_text), "%s", text);
  g_note_due_ms  = due_ms;
  g_note_pending = 1;
  pthread_mutex_unlock(&g_note_lock);
}

static void *
note_worker(void *arg) {
  (void)arg;
  for(;;) {
    char text[sizeof(g_note_text)];
    int take = 0;
    pthread_mutex_lock(&g_note_lock);
    if(g_note_pending && ps5tm_mono_ms() >= g_note_due_ms) {
      memcpy(text, g_note_text, sizeof(text));
      g_note_pending = 0;
      take = 1;
    }
    pthread_mutex_unlock(&g_note_lock);
    if(take) ps5tm_notify("%s", text);
    usleep(250 * 1000);
  }
  return NULL;
}

/* The record of the last shutdown, written before the power call (fsync'ed: the console is gone a moment later). The next start tells
   the person once why the console went off, and the status keeps showing it. */
static void
marker_write(uint64_t at_ms, int rule, int hot_c, int fan_pct, int seen) {
  char buf[200];
  int n = snprintf(buf, sizeof(buf), "{\"at_ms\":%llu,\"rule\":%d,\"hot_c\":%d,\"fan_pct\":%d,\"seen\":%d}\n",
                   (unsigned long long)at_ms, rule, hot_c, fan_pct, seen);
  if(n <= 0 || n >= (int)sizeof(buf)) return;
  const char *tmp = OH_FILE ".tmp";
  int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if(fd < 0) return;
  ssize_t w = write(fd, buf, (size_t)n);
  if(w == n) fsync(fd);
  close(fd);
  if(w == n) rename(tmp, OH_FILE);
  else unlink(tmp);
}

static const char *
rule_word(int rule) {
  return rule == PS5TM_OVERHEAT_RULE_SLOW ? "langsame Regel" : "schnelle Regel";
}

static void
marker_load(void) {
  FILE *f = fopen(OH_FILE, "rb");
  if(!f) return;
  char buf[512];
  size_t n = fread(buf, 1, sizeof(buf) - 1, f);
  fclose(f);
  buf[n] = '\0';
  cJSON *r = cJSON_Parse(buf);
  if(!r) return;
  const cJSON *it;
  uint64_t at = 0;
  int rule = PS5TM_OVERHEAT_RULE_FAST, hot = -1, fan = -1, seen = 1;
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(r, "at_ms")) && it->valuedouble > 0) at = (uint64_t)it->valuedouble;
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(r, "rule")))    rule = it->valueint == PS5TM_OVERHEAT_RULE_SLOW ? PS5TM_OVERHEAT_RULE_SLOW : PS5TM_OVERHEAT_RULE_FAST;
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(r, "hot_c")))   hot = clampi(it->valueint, -1, OH_BAD_C);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(r, "fan_pct"))) fan = clampi(it->valueint, -1, 100);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(r, "seen")))    seen = it->valueint != 0;
  cJSON_Delete(r);
  if(hot < 0) return;                       /* without a reading ("-1 °C", only ever written by 2.3.x on a pass without one): not shown */

  g_oh_last.last_valid   = 1;
  g_oh_last.last_rule    = rule;
  g_oh_last.last_hot_c   = hot;
  g_oh_last.last_fan_pct = fan;
  g_oh_last.last_at_ms   = at;
  if(seen) return;

  PS5TM_WARN("overheat_last", "Übertemperaturschutz: Die Konsole wurde zuletzt von ihm ausgeschaltet (%d °C, %s, Lüfter %d %%).", hot, rule_word(rule), fan);
  char text[256];
  snprintf(text, sizeof(text),
           "Übertemperatur-Schutz\nDie Konsole wurde zuletzt vom Schutz ausgeschaltet (%d °C, %s). Lüfter und Belüftung prüfen.", hot, rule_word(rule));
  note_post(ps5tm_mono_ms() + 20000, text);
  marker_write(at, rule, hot, fan, 1);
}

/* The shutdown that the record written before the power call announces did not happen (refused, rest mode, or the app still runs after
   it): the record goes back to the last real one, so that the next start does not report one that never was (audit 03.12.2026). */
static void
marker_restore(void) {
  if(g_oh_last.last_valid)
    marker_write(g_oh_last.last_at_ms, g_oh_last.last_rule, g_oh_last.last_hot_c, g_oh_last.last_fan_pct, 1);
  else
    unlink(OH_FILE);
}

typedef struct {
  int      fast_n, slow_n;   /* seconds counted */
  int      fan_lo_s;         /* seconds in a row the fan was below full */
  int      warned;           /* the person was told for the running count */
  int      off;              /* the shutdown was asked for */
  int      warn_s;           /* passes since the warning went out */
  int      last_hot;         /* the last valid reading, -1 = none yet: a pass without one shows and records no "-1 °C" (audit 03.12.2026) */
  uint64_t retry_at;
  uint64_t sent_at;          /* an accepted shutdown that was not rest mode, 0 = none: the app still running OH_AGAIN_S later means it did not happen */
} oh_t;

static void
oh_reset(oh_t *o) {
  o->fast_n = o->slow_n = o->fan_lo_s = 0;
}

/* After a pause of the console (rest mode) or of the guard itself: the counts AND what was announced for them start empty, so that a
   console that wakes up cooled gets no all-clear for a warning from before the sleep, and one that is still hot gets its warning again
   (audit round 2, 03.12.2026). The last real reading stays: it is only for the words. */
static void
oh_reset_all(oh_t *o) {
  oh_reset(o);
  o->warned = o->off = 0;
  o->warn_s = 0;
  atomic_store(&g_oh_state, PS5TM_OVERHEAT_IDLE);
  atomic_store(&g_oh_rule, PS5TM_OVERHEAT_RULE_NONE);
  atomic_store(&g_oh_left, -1);
}

static void
oh_publish(int state, int rule, int left) {
  atomic_store(&g_oh_rule, rule);
  atomic_store(&g_oh_left, left);
  atomic_store(&g_oh_state, state);
}

static void
oh_step(oh_t *o, uint64_t now, int hottest, int fan_valid, int fan_pct) {
  if(atomic_load(&g_quiet)) return;
  const int on     = atomic_load(&g_oh_on);
  const int fast_c = atomic_load(&g_oh_fast_c), fast_s = atomic_load(&g_oh_fast_s);
  const int slow_c = atomic_load(&g_oh_slow_c), slow_s = atomic_load(&g_oh_slow_s);
  if(hottest > OH_BAD_C) hottest = -1;
  if(hottest >= 0) o->last_hot = hottest;
  atomic_store(&g_oh_hot, o->last_hot);
  const int hot = o->last_hot;                          /* for the words: the last valid reading */

  if(o->sent_at && now - o->sent_at >= (uint64_t)OH_AGAIN_S * 1000) {
    /* An accepted shutdown, and the app still runs: the console stayed on or went to rest mode (the power-button flow follows the
       rest-mode setting). The log file takes lines again and the record goes back to the last real shutdown (audit 03.12.2026). */
    o->sent_at = 0;
    ps5tm_log_file_resume();
    marker_restore();
    PS5TM_WARN("overheat_still_on", "Übertemperaturschutz: Die App läuft %d s nach dem Ausschalten noch, die Konsole ist an oder war im Ruhemodus.",
               OH_AGAIN_S);
  }

  if(!on) {
    if(o->warned || o->off)
      PS5TM_INFO("overheat_disabled", "Übertemperaturschutz: Ausgeschaltet, die Konsole bleibt an.");
    oh_reset(o);
    o->warned = o->off = 0;
    o->warn_s = 0;
    oh_publish(PS5TM_OVERHEAT_IDLE, PS5TM_OVERHEAT_RULE_NONE, -1);
    return;
  }

  if(hottest >= 0) {
    const int full = fan_valid && fan_pct >= HOT_FAN_FULL_PCT;
    o->fan_lo_s = full ? 0 : o->fan_lo_s + 1;
    if(hottest >= fast_c)                    o->fast_n++;
    else if(hottest < fast_c - OH_BAND_C)    o->fast_n = 0;
    if(hottest >= slow_c) {
      if(full)                               o->slow_n++;
      else if(o->fan_lo_s >= OH_FAN_LOW_S)   o->slow_n = 0;
    } else if(hottest < slow_c - OH_BAND_C || o->fan_lo_s >= OH_FAN_LOW_S) {
      o->slow_n = 0;
    }
  }

  int left = 1 << 30, rule = PS5TM_OVERHEAT_RULE_NONE, count = 0;
  if(o->fast_n > 0 && fast_s - o->fast_n < left) { left = fast_s - o->fast_n; rule = PS5TM_OVERHEAT_RULE_FAST; count = o->fast_n; }
  if(o->slow_n > 0 && slow_s - o->slow_n < left) { left = slow_s - o->slow_n; rule = PS5TM_OVERHEAT_RULE_SLOW; count = o->slow_n; }

  if(rule == PS5TM_OVERHEAT_RULE_NONE) {                /* nothing counts: cooled down, or never was hot */
    if((o->warned || o->off) && hottest < 0) {          /* the all-clear only with a reading to show (after rest mode the counts start empty) */
      oh_publish(PS5TM_OVERHEAT_IDLE, PS5TM_OVERHEAT_RULE_NONE, -1);
      return;
    }
    if(o->warned || o->off) {
      PS5TM_INFO("overheat_cleared", "Übertemperaturschutz: Die Konsole hat sich auf %d °C abgekühlt, sie bleibt an.", hottest);
      char text[160];
      snprintf(text, sizeof(text), "Übertemperatur-Schutz\nEntwarnung: Die Konsole ist auf %d °C abgekühlt und bleibt an.", hottest);
      note_post(0, text);
    }
    o->warned = o->off = 0;
    o->warn_s = 0;
    oh_publish(PS5TM_OVERHEAT_IDLE, PS5TM_OVERHEAT_RULE_NONE, -1);
    return;
  }
  if(left < 0) left = 0;

  if(count < OH_SHOW_S && !o->warned && !o->off) {      /* a single hot second: counted, not shown */
    oh_publish(PS5TM_OVERHEAT_IDLE, PS5TM_OVERHEAT_RULE_NONE, -1);
    return;
  }

  if(left <= PS5TM_OVERHEAT_WARN_S) {
    if(!o->warned) {
      o->warned = 1;
      o->warn_s = 0;
      PS5TM_WARN("overheat_warning", "Übertemperaturschutz: %d °C seit %d s (%s, Lüfter %d %%). Die Konsole wird in %d s ausgeschaltet, wenn sie nicht abkühlt.",
                 hot, count, rule_word(rule), fan_valid ? fan_pct : -1, PS5TM_OVERHEAT_WARN_S > left ? PS5TM_OVERHEAT_WARN_S : left);
      char text[256];
      snprintf(text, sizeof(text), "Übertemperatur-Schutz\nDie Konsole wird in %d s ausgeschaltet (heißester Sensor %d °C). Lüfter und Belüftung prüfen.",
               PS5TM_OVERHEAT_WARN_S > left ? PS5TM_OVERHEAT_WARN_S : left, hot);
      note_post(0, text);
    } else if(o->warn_s < PS5TM_OVERHEAT_WARN_S) {
      o->warn_s++;
    }
    /* The warning stands its full PS5TM_OVERHEAT_WARN_S seconds before the shutdown, also when the time set is so short that it could
       only come later (overheat_fast_s 10-12 with the first OH_SHOW_S seconds not shown): the shutdown then waits those seconds longer
       (audit 03.12.2026). */
    if(left < PS5TM_OVERHEAT_WARN_S - o->warn_s) left = PS5TM_OVERHEAT_WARN_S - o->warn_s;
    oh_publish(left <= 0 || o->off ? PS5TM_OVERHEAT_OFF : PS5TM_OVERHEAT_WARNING, rule, left);
  } else {
    oh_publish(PS5TM_OVERHEAT_COUNTING, rule, left);
  }

  if(left <= 0 && now >= o->retry_at) {
    o->off = 1;
    oh_publish(PS5TM_OVERHEAT_OFF, rule, 0);
    PS5TM_WARN("overheat_shutdown", "Übertemperaturschutz: %d °C seit %d s (%s, Lüfter %d %%). Die Konsole wird ausgeschaltet.",
               hot, count, rule_word(rule), fan_valid ? fan_pct : -1);
    marker_write(ps5tm_now_ms(), rule, hot, fan_valid ? fan_pct : -1, 0);
    int rest = 0;
    int rc = ps5tm_power_off_emergency(&rest);
    if(rc != 0 || rest) marker_restore();              /* refused, or rest mode: no shutdown to report at the next start */
    o->sent_at = rc == 0 && !rest ? now : 0;
    o->retry_at = now + (uint64_t)(rc == 0 ? OH_AGAIN_S : OH_RETRY_S) * 1000;
  }
}

static void *
guard_worker(void *arg) {
  (void)arg;
  oh_t     oh;
  memset(&oh, 0, sizeof(oh));
  oh.last_hot = -1;
  uint64_t prev        = ps5tm_mono_ms();
  uint64_t prev_wall   = ps5tm_now_ms();
  uint64_t last_change = prev;     /* when the beat last moved */
  uint64_t beat_since  = 0;        /* first beat after a dead spell */
  uint64_t hold_since  = 0;
  uint64_t last_write  = 0;
  unsigned last_beat   = atomic_load(&g_beat);
  int      armed       = 0;        /* the loop has beaten at least once */
  int      hot_s       = 0;
  int      held_c      = 0;        /* threshold the guard holds, 0 = none */

  for(;;) {
    sleep(1);
    uint64_t now = ps5tm_mono_ms();
    uint64_t wall = ps5tm_now_ms();
    /* The monotonic clock stands still in rest mode, as the threads do: a pause seen on it alone was never seen after a rest, and the counters of the
       overheat protection went on from where they stood before it. The wall clock goes on, so it is asked too (review 19.12.2026). A jump of the
       wall clock forward (network time, soon after a start) resets them once, which costs a few seconds of counting anew. */
    const int slept = wall > prev_wall && wall - prev_wall >= WALL_GAP_MS;
    prev_wall = wall;
    if(now - prev > PAUSE_GAP_MS || slept) {
      /* Woken from rest mode: every thread stood still, the fan loop's silence says nothing. */
      last_change = now;
      hot_s = 0;
      last_write = 0;
      oh_reset_all(&oh);               /* the readings from before the sleep, and what was announced for them, say nothing about now */
    }
    prev = now;

    unsigned b = atomic_load(&g_beat);
    int beating = (b != last_beat);
    if(beating) {
      last_beat = b;
      last_change = now;
      armed = 1;
      if(!beat_since) beat_since = now;
    }
    int silent_s = (int)((now - last_change) / 1000);
    if(silent_s >= 3) beat_since = 0;   /* a pass a little over a second long skips a tick now and then */

    ps5tm_sensors_t s;
    ps5tm_platform_read_temps(&s);
    int hottest = -1;
    if(s.cpu_valid && s.cpu_c > hottest) hottest = s.cpu_c;
    if(s.soc_valid && s.soc_c > hottest) hottest = s.soc_c;
    int lim = hot_limit();
    int fan_full = s.fan_duty_valid && s.fan_duty_pct >= HOT_FAN_FULL_PCT;

    if(hottest >= lim)     hot_s++;
    else if(hottest >= 0)  hot_s = 0;       /* a pass without a valid reading says nothing: a sensor that answers every other second must not re-arm the 10 s */

    oh_step(&oh, now, hottest, s.fan_duty_valid, s.fan_duty_pct);   /* 3. over-temperature shutdown (off unless the person switched it on) */

    int state = atomic_load(&g_state);

    /* 1. Dead man. */
    if(armed && silent_s >= DEADMAN_S && state != PS5TM_GUARD_DEADMAN) {
      int hot = (hottest >= 0 && hottest >= lim - HOT_RELEASE_C);
      held_c = hot ? PS5TM_THRESHOLD_MIN_C : PS5TM_NEUTRAL_THRESHOLD_C;
      /* The state first, then the write: the loop and a threshold set from the page ask "is the guard holding?" before they write. With the write first,
         one of them could still see "no" and put its own value over the guard's, which the guard only repeats REWRITE_S seconds later (audit 26.11.2026). */
      atomic_store(&g_held_c, held_c);             /* before the state: whoever sees "holding" also sees what is held */
      atomic_store(&g_state, PS5TM_GUARD_DEADMAN);
      write_threshold(held_c);
      last_write = now;
      hold_since = now;
      PS5TM_WARN("fanguard_deadman",
                 "Wächter: Die Lüfterregelung meldet sich seit %d s nicht mehr. %s (%d °C, heißester Sensor %d °C).",
                 silent_s, hot ? "Lüfter auf volle Kühlung" : "Lüfter zurück an die Konsole", held_c, hottest);
      continue;
    }
    if(state == PS5TM_GUARD_DEADMAN) {
      if(beat_since && now - beat_since >= (uint64_t)RESUME_BEATS_S * 1000) {
        atomic_store(&g_state, PS5TM_GUARD_IDLE);
        held_c = 0;
        atomic_store(&g_held_c, 0);
        PS5TM_INFO("fanguard_deadman_left", "Wächter: Die Lüfterregelung läuft wieder und übernimmt.");
        continue;
      }
      /* Still dead: follow the temperature between the two safe settings. */
      int want = (hottest >= 0 && hottest >= lim - HOT_RELEASE_C) ? PS5TM_THRESHOLD_MIN_C
               : (hottest >= 0 && hottest < lim - 2 * HOT_RELEASE_C) ? PS5TM_NEUTRAL_THRESHOLD_C : held_c;
      if(want != held_c || now - last_write >= (uint64_t)REWRITE_S * 1000) {
        held_c = want;
        write_threshold(held_c);
        last_write = now;
      }
      continue;
    }

    /* 2. Over-temperature while the loop runs. */
    if(state == PS5TM_GUARD_IDLE && hot_s >= HOT_SUSTAIN_S && (!fan_full || hot_s >= HOT_FULL_FAN_S)) {
      held_c = PS5TM_THRESHOLD_MIN_C;
      atomic_store(&g_held_c, held_c);
      atomic_store(&g_state, PS5TM_GUARD_HOT);     /* the state first, as above */
      write_threshold(held_c);
      last_write = now;
      hold_since = now;
      PS5TM_WARN("fanguard_hot",
                 "Wächter: %d °C seit %d s über der Grenze von %d °C, der Lüfter läuft nur mit %d %%. "
                 "Volle Kühlung, bis die Konsole unter %d °C ist.",
                 hottest, hot_s, lim, s.fan_duty_valid ? s.fan_duty_pct : -1, lim - HOT_RELEASE_C);
      continue;
    }
    if(state == PS5TM_GUARD_HOT) {
      if(hottest >= 0 && hottest < lim - HOT_RELEASE_C && now - hold_since >= (uint64_t)HOT_HOLD_MIN_S * 1000) {
        atomic_store(&g_state, PS5TM_GUARD_IDLE);
        held_c = 0;
        atomic_store(&g_held_c, 0);
        PS5TM_INFO("fanguard_hot_left", "Wächter: Wieder %d °C, die Regelung übernimmt.", hottest);
        continue;
      }
      if(now - last_write >= (uint64_t)REWRITE_S * 1000) {
        write_threshold(held_c);
        last_write = now;
      }
    }
  }
  return NULL;
}

/* Crash: hand the fan back to the console, then die the way the signal meant. */
static void
on_crash(int sig) {
  ps5tm_platform_set_fan_threshold_signal_safe(PS5TM_NEUTRAL_THRESHOLD_C);
  ps5tm_log_file_crash_signal_safe(sig);
  struct sigaction d;
  memset(&d, 0, sizeof(d));
  d.sa_handler = SIG_DFL;
  sigaction(sig, &d, NULL);
  raise(sig);
}

int
ps5tm_fanguard_start(void) {
  if(atomic_exchange(&g_started, 1)) return 0;

  static const int sigs[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT };
  struct sigaction sa;
  memset(&sa, 0, sizeof(sa));
  sa.sa_handler = on_crash;
  sa.sa_flags = SA_ONSTACK;                /* on the thread's own signal stack where it has one */
  sigemptyset(&sa.sa_mask);
  for(unsigned i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++) sigaction(sigs[i], &sa, NULL);
  (void)install_alt_stack();               /* the thread that starts the guard (main) never ends: kept */

  /* The over-temperature shutdown: the settings as they are now (the fan loop keeps them current from its first pass on, but it may not
     start at all), the power calls resolved ahead, and what happened last time. All of it before the thread, which then only reads. */
  ps5tm_fanguard_overheat_from_config();
  ps5tm_power_prepare();
  marker_load();

  pthread_t t;
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  int rc = ps5tm_thread_create(&t, &attr, guard_worker, NULL);
  if(rc == 0) {
    pthread_t tn;                          /* the helper that puts the over-temperature words on the screen */
    if(ps5tm_thread_create(&tn, &attr, note_worker, NULL) != 0)
      PS5TM_WARN("overheat_notes_failed", "Der Übertemperaturschutz kann seine Meldungen nicht anzeigen (kein Faden); er schaltet trotzdem ab.");
  }
  pthread_attr_destroy(&attr);
  if(rc != 0) {
    atomic_store(&g_started, 0);
    PS5TM_ERROR("fanguard_failed", "Der Lüfterwächter ließ sich nicht starten (Fehler %d).", rc);
    return -1;
  }
  PS5TM_INFO("fanguard_started", "Lüfterwächter läuft (Regelung stumm ab %d s, Übertemperatur ab Sicherheitsgrenze + %d °C).",
             DEADMAN_S, HOT_MARGIN_C);
  return 0;
}
