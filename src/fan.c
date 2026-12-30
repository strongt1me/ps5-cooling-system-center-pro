/* Comfort-oriented fan regulation.
 *
 * The goal is a console that stays quiet and *sounds* steady, not one that
 * runs as cold as possible. Two layers do the work:
 *
 *   1. The comfort controller decides how fast the fan should turn. It works
 *      from a moving average rather than the live reading, ignores anything
 *      inside a deadband around the target temperature, weighs the trend more
 *      heavily than any single sample, and moves in 1-2 % steps. Speeding up
 *      is slow; slowing down is slower still. Above the safety limit all of
 *      that is dropped and the fan ramps hard.
 *
 *   2. The duty servo turns that wish into the only knob the hardware offers:
 *      an integer threshold temperature. One degree is worth roughly 5 % of
 *      fan speed, so the servo only moves when the measured duty has drifted
 *      outside a tolerance band. In practice the threshold changes by a
 *      single degree every few cycles, which is what makes the result
 *      inaudible.
 */

#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "ps5tm.h"
#include "webfull.h"

/* ------------------------------------------------------------- servo tuning */

#define SERVO_TOLERANCE_PCT 7   /* accept this much duty error (more than one kelvin of threshold is worth, 5.6 %), then act */
#define SERVO_INTERVAL_SEC  3   /* the fan and its reading follow a threshold change over a few seconds: correct no faster */
#define SERVO_STEP_MAX_C    3   /* threshold movement per servo correction  */
#define SERVO_URGENT_TOLERANCE_PCT 4   /* the tolerance and the interval of the safety ramp and the blind sensor: as before 16.11.2026 */
#define SERVO_URGENT_INTERVAL_SEC  2
#define FF_JUMP_DAMP_PCT    3   /* the first jump out of rest aims this far under the wish */
#define SERVO_IDLE_DUTY_PCT 5   /* below this the fan is left entirely alone*/

#define DUTY_EMA_NUM 1          /* light smoothing on the duty readback     */
#define DUTY_EMA_DEN 3

/* A trend must exceed this (hundredths of a degree across the window) before
   it counts as rising or falling rather than noise. */
#define TREND_SIGNIFICANT_C100 15

/* Event log thinning — the controller makes many small corrections. */
#define LOG_MIN_DELTA_C 2
#define LOG_MIN_GAP_SEC 30
#define RESUME_GAP_MS   20000ull

/* How often the controller is asked what it is actually holding.
 *
 * Measured on FW 12.00 on 07.09.2026, and this is why the watchdog exists at
 * all: when a game launched, the console reset the threshold to 91 °C — a
 * value this app never writes, its own ceiling being 80. Until then the
 * firmware reset was an assumption in a comment; now it has a number.
 *
 * The old answer was to blindly rewrite the threshold every 15 s, which left
 * the console up to 15 seconds on the firmware's setting — right at a game
 * launch, exactly when the load arrives. Two seconds is what fan_target 0.1
 * polls at in shipped form, so the cost is known to be bearable. */
#define WATCHDOG_INTERVAL_SEC 2
#define OVERRIDE_LOG_GAP_SEC 60

/* One failed read of the controller proves nothing: it is busy at exactly the
 * moments the firmware rewrites it, and the process can briefly lack the
 * identity it needs. The watchdog is therefore only given up after this many
 * failures in a row — and a given-up one is tried again now and then, because
 * "cannot be read right now" and "cannot be read on this firmware" look the
 * same from here and only one of them is permanent. */
#define READBACK_FAIL_LATCH 5
#define READBACK_RETRY_SEC  30

/* A moving average of temperatures that stopped arriving is a memory, not a
 * measurement. After this many passes in a row (one a second) without a single
 * valid reading the controller stops trusting it: the fan is held at no less
 * than BLIND_MIN_DUTY_PCT until readings come back. */
#define BLIND_AFTER_PASSES 10
#define BLIND_MIN_DUTY_PCT 70

/* One of the two sensors (processor, main chip) answers nothing while the other does: the regulation must not quietly
   continue on the cooler one alone (in a game the processor runs about 10 K above the chip's channels, so the average
   would fall by that much for every dropout and the fan with it). For this many passes the last valid value of the
   missing sensor stands in for it; if it stays away longer, the regulation goes on with the other one and says so once. */
#define SENSOR_HOLD_PASSES 10

/* The same for the fan-speed register: after this many passes without a valid
 * read the smoothed value is dropped, because a stale one makes the servo steer
 * by a speed the fan no longer has. */
#define DUTY_STALE_PASSES  10

#define SAMPLE_MAX 60           /* moving-average ring capacity, seconds    */


static ps5tm_snapshot_t g_snapshot;
static pthread_mutex_t  g_snapshot_lock = PTHREAD_MUTEX_INITIALIZER;
static atomic_int       g_started = 0;

/* Threshold the user pinned by hand; 0 = never pinned, so observe mode
   leaves the fan alone. */
static atomic_int g_manual_threshold_c = 0;
static atomic_int g_release_req = 0;      /* the settings took the fixed threshold away: the loop gives the fan back to the console */

/* Called right after a write of the loop or of a fixed threshold. The guard sets its state before it writes, but it can still step in between
   the question "is it holding?" and that write; then its threshold (full cooling) is written again at once instead of after its next round of
   a few seconds (second review 26.11.2026). 1 when it did so. */
static int
guard_rewrite(void) {
  if(!ps5tm_fanguard_holding()) return 0;
  const int g = ps5tm_fanguard_held_c();
  int eno = 0;
  if(g > 0) (void)ps5tm_platform_set_fan_threshold(g, &eno);
  return 1;
}
/* 1 once this run has written the threshold at all (the seed of ps5tm_fan_init() included). At SIGTERM the loop's own bookkeeping
   (last_applied) is not enough: it is 0 while the guard holds, before the first pass and while no temperature was ever valid, and
   the fan was then left at whatever was written last (audit 24.11.2026, test/sim A_stop_guard_hot, A_stop_nowrite). */
static atomic_int g_wrote_any = 0;

static int g_cpu_warning_logged = 0;
static int g_soc_warning_logged = 0;
static uint64_t g_warning_since_ms = 0;     /* monotonic: the countdown is a difference */
static uint64_t g_warning_since_wall = 0;   /* the same moment as wall-clock time, for the snapshot and the API */

/* Which per-title rule is currently overriding the global settings, so the
   dashboard can say so and the log only reports the transitions. */
static int  g_rule_active = 0;
static char g_active_rule_id[16] = {0};
static pthread_mutex_t g_rule_lock = PTHREAD_MUTEX_INITIALIZER;   /* written by the fan thread, read by HTTP threads */

void
ps5tm_fan_active_rule(char *out, size_t n) {
  pthread_mutex_lock(&g_rule_lock);
  snprintf(out, n, "%s", g_active_rule_id);
  pthread_mutex_unlock(&g_rule_lock);
}


/* ------------------------------------------------ threshold <-> duty helpers
 *
 * Only used to seed the servo and to describe a manual pin; the closed loop
 * corrects whatever these get wrong. Anchored at PS5TM_THRESHOLD_BASE_C (80),
 * not at the top of the range (91): a threshold above 80 simply means "no
 * extra speed", which is what 0 % stands for here.
 */

int
ps5tm_fan_duty_to_threshold(int duty_pct) {
  if(duty_pct < 0)   duty_pct = 0;
  if(duty_pct > 100) duty_pct = 100;

  const int span = PS5TM_THRESHOLD_BASE_C - PS5TM_THRESHOLD_MIN_C;
  return PS5TM_THRESHOLD_BASE_C - ((duty_pct * span) + 50) / 100;
}

int
ps5tm_fan_threshold_to_duty(int threshold_c) {
  const int span = PS5TM_THRESHOLD_BASE_C - PS5TM_THRESHOLD_MIN_C;
  if(threshold_c <= PS5TM_THRESHOLD_MIN_C) return 100;
  if(threshold_c >= PS5TM_THRESHOLD_BASE_C) return 0;
  return ((PS5TM_THRESHOLD_BASE_C - threshold_c) * 100 + span / 2) / span;
}

int
ps5tm_fan_curve_eval(const ps5tm_config_t *cfg, int temp_c) {
  if(cfg->curve_len == 0) return 0;

  unsigned last = cfg->curve_len - 1;
  if(temp_c <= (int)cfg->curve[0].temperature_c)
    return (int)cfg->curve[0].duty_pct;
  if(temp_c >= (int)cfg->curve[last].temperature_c)
    return (int)cfg->curve[last].duty_pct;

  for(unsigned i = 0; i + 1 < cfg->curve_len; i++) {
    int t0 = (int)cfg->curve[i].temperature_c;
    int t1 = (int)cfg->curve[i + 1].temperature_c;
    if(temp_c < t0 || temp_c > t1) continue;

    int d0 = (int)cfg->curve[i].duty_pct;
    int d1 = (int)cfg->curve[i + 1].duty_pct;
    if(t1 == t0) return d1;
    return d0 + ((d1 - d0) * (temp_c - t0)) / (t1 - t0);
  }
  return (int)cfg->curve[last].duty_pct;
}


/* -------------------------------------------------------- moving average */

typedef struct {
  int      v[SAMPLE_MAX];
  unsigned cap;
  unsigned count;
  unsigned head;
} temp_ring_t;

static void
ring_reset(temp_ring_t *r, unsigned cap) {
  if(cap < 4)          cap = 4;
  if(cap > SAMPLE_MAX) cap = SAMPLE_MAX;
  r->cap   = cap;
  r->count = 0;
  r->head  = 0;
}

static void
ring_push(temp_ring_t *r, int value) {
  r->v[r->head] = value;
  r->head = (r->head + 1) % r->cap;
  if(r->count < r->cap) r->count++;
}

/* Oldest-first index helper. */
static int
ring_at(const temp_ring_t *r, unsigned i) {
  unsigned start = (r->head + r->cap - r->count) % r->cap;
  return r->v[(start + i) % r->cap];
}

/* Change the window length and keep the samples.
 *
 * The call site did this with ring_reset(), whose comment promised a resize
 * "without losing the ring" while the function set count and head to zero and
 * threw every sample away. The window length changes when the profile does, so
 * every profile switch emptied the average.
 *
 * That costs more than it sounds. An empty ring makes the average undefined,
 * and the control block is guarded on `avg_c100 >= 0`, so the controller skips
 * its turn outright. For the seconds after that it works from a one- then
 * two-sample "average" — precisely the raw, ±2 K noisy reading the window
 * exists to suppress.
 *
 * Keeping the newest samples that still fit costs one copy and makes the
 * promise true. */
static void
ring_resize(temp_ring_t *r, unsigned cap) {
  if(cap < 4)          cap = 4;
  if(cap > SAMPLE_MAX) cap = SAMPLE_MAX;
  if(cap == r->cap) return;

  /* Read out before anything is changed — ring_at() depends on the old
     geometry. Oldest-first, dropping the eldest if the window shrank. */
  int      keep[SAMPLE_MAX];
  unsigned n = r->count < cap ? r->count : cap;
  for(unsigned i = 0; i < n; i++)
    keep[i] = ring_at(r, r->count - n + i);

  for(unsigned i = 0; i < n; i++) r->v[i] = keep[i];
  r->cap   = cap;
  r->count = n;
  r->head  = n % cap;   /* leaves ring_at()'s start at 0, matching the copy */
}

/* A single reading far from the one before it is a glitch, not heat: platform.c accepts anything from 1 to 130 °C ("sensors
   briefly report nonsense"), and one +40 K sample moved the 3-4 s average by 10 K, which made the fan swell and ease off for
   minutes (audit 24.11.2026, test/sim A_spike). The die cannot move 12 K in a second. Such a reading is held back once, the
   previous one stands in for it; if the next reading agrees with it, it was real and is taken. Normal readings are untouched
   (no delay, unlike a median), so the tuned behaviour of the controller stays what it was. */
#define GLITCH_STEP_C 12

static int
ring_avg_c100(const temp_ring_t *r) {
  if(!r->count) return -1;
  int sum = 0;
  for(unsigned i = 0; i < r->count; i++) sum += ring_at(r, i);
  return (sum * 100) / (int)r->count;
}

/* Rise across the window: mean of the newer half minus mean of the older
   half, in hundredths of a degree. Positive means warming up. */
static int
ring_trend_c100(const temp_ring_t *r) {
  if(r->count < 4) return 0;

  unsigned half = r->count / 2;
  int old_sum = 0, new_sum = 0;
  for(unsigned i = 0; i < half; i++)            old_sum += ring_at(r, i);
  for(unsigned i = r->count - half; i < r->count; i++) new_sum += ring_at(r, i);

  return ((new_sum - old_sum) * 100) / (int)half;
}


/* ---------------------------------------------------- comfort controller */

/* How long the temperature must stay low before the fan is allowed to ease
   off by one percent. Slower than speeding up, on purpose.
 *
 * The wait is shortened when the console is a long way under the target.
 * Leaving a game drops the die temperature by fifteen degrees within a few
 * seconds — that is not sensor noise the deadband should absorb, it is a
 * confirmed change, and holding the fan at load speed for the several
 * minutes the base rate would need is exactly the noise this design is
 * meant to remove. */
static unsigned
cooldown_hold_sec(const ps5tm_config_t *cfg, int below_c100) {
  unsigned base;
  switch(cfg->profile) {
    case PS5TM_PROFILE_COOL:     base = 10; break;
    case PS5TM_PROFILE_BALANCED: base = 15; break;
    default:                     base = 20; break;
  }

  if(below_c100 >= 800)      base /= 4;   /* 8 K under target */
  else if(below_c100 >= 300) base /= 2;   /* 3 K under target */

  return base < 3 ? 3 : base;
}

static int
clamp_duty(int v) {
  if(v < 0)   return 0;
  if(v > 100) return 100;
  return v;
}

/* Upper limit for normal operation.
 *
 * Without one the controller behaves like a thermostat that can never reach
 * its setpoint: a console that settles above the target under load keeps
 * getting a little more fan every cycle until it is at full speed. That is
 * technically correct and exactly the noise this design exists to avoid, so
 * comfort mode accepts running a few degrees warmer instead. The safety path
 * ignores this ceiling entirely. */
static int
comfort_ceiling(const ps5tm_config_t *cfg) {
  int ceiling;
  switch(cfg->profile) {
    case PS5TM_PROFILE_COOL:     ceiling = 100; break;
    case PS5TM_PROFILE_BALANCED: ceiling = 85;  break;
    default:                     ceiling = 65;  break;
  }
  /* The person's own ceiling (fan_cap_pct, 100 = none; 0 only in a config nobody initialised) can only lower it. */
  int cap = (int)cfg->fan_cap_pct;
  if(cap > 0 && cap < ceiling) {
    if(cap < PS5TM_FAN_CAP_MIN_PCT) cap = PS5TM_FAN_CAP_MIN_PCT;
    ceiling = cap < ceiling ? cap : ceiling;
  }
  return ceiling;
}

/* The target as the controller may use it, whatever the settings say.
 *
 * ps5tm_config_clamp() keeps the global target in its range, but a per-title rule
 * reaches the controller by another road — the settings file and an imported
 * configuration carry it unchecked — and the figure is multiplied by 100 on
 * its way into the band. A rule of 500 °C switched the comfort fan off for
 * that title until the safety limit, one of -5 (read as an unsigned number)
 * ran it at the ceiling for good, and 100000000 overflowed the multiplication
 * outright. The controller therefore never takes the target from the settings
 * unchecked, however well they were checked before. */
static unsigned
clamp_target_c(unsigned t) {
  if(t < PS5TM_TARGET_MIN_C) return PS5TM_TARGET_MIN_C;
  if(t > PS5TM_TARGET_MAX_C) return PS5TM_TARGET_MAX_C;
  return t;
}

static int
target_c100(const ps5tm_config_t *cfg) {
  return (int)clamp_target_c(cfg->target_temp_c) * 100;
}

/* Where the threshold rests while the fan has nothing to do: PS5TM_REST_ABOVE_TARGET_C
 * above the target, but never below PS5TM_THRESHOLD_BASE_C (80, where it always rested) and
 * never above PS5TM_THRESHOLD_MAX_C (91, the firmware's own value).
 *
 * For targets up to 70 °C this is 80 exactly as before. Above, the resting place rises
 * with the target: with the threshold stuck at 80 a console held at 85 °C would sit 5 °C
 * above it, which the firmware answers with extra fan speed — the quiet state that a
 * high target is for would not exist. At a target of 91 the resting threshold is the
 * firmware's own 91, which is "as quiet as without this app". */
static int
rest_threshold_c(const ps5tm_config_t *cfg) {
  int t = (int)clamp_target_c(cfg->target_temp_c) + PS5TM_REST_ABOVE_TARGET_C;
  if(t < PS5TM_THRESHOLD_BASE_C) t = PS5TM_THRESHOLD_BASE_C;
  if(t > PS5TM_THRESHOLD_MAX_C)  t = PS5TM_THRESHOLD_MAX_C;
  return t;
}

/* A profile out of range behaves like the default, as it does everywhere else
   in this file's switch statements — stated here once so that it is also what
   gets reported. */
static ps5tm_profile_t
valid_profile(ps5tm_profile_t p) {
  return (p == PS5TM_PROFILE_BALANCED || p == PS5TM_PROFILE_COOL)
           ? p : PS5TM_PROFILE_COMFORT;
}

/* The speed this temperature calls for. A plain function of the reading, with
 * no memory of what came before — and that is the whole point.
 *
 * At the target the fan sits at its floor; `control_band_c` degrees above it,
 * flat out; linear in between. The same temperature therefore always produces
 * the same speed, whether the console arrived there from above or below and
 * regardless of how long it has been there.
 *
 * What this replaces mattered. The controller used to add a percent or two
 * every cycle for as long as the console was warmer than the target, which is
 * an integrator with nothing to stop it. Against a target the hardware can
 * actually hold, that settles. Against one it cannot — 60 °C while a game
 * keeps the die at 72 °C — the error never goes away, so the speed climbs
 * every five seconds until it hits the ceiling and stays there. The console
 * ended up at full speed within a couple of minutes and never came back down.
 * That is textbook integral wind-up, and no amount of damping fixes it; only
 * removing the integrator does.
 *
 * The band also makes an impossible target harmless instead of ruinous. Ask
 * for 60 °C with a 20 K band and a console at 72 °C runs the fan at 60 % —
 * audible, deliberate, and steady — rather than at 100 % forever. */
/* The soft curve (16.11.2026, wish of the user: "when the temperature rises the fan should rise too, but not at once").
 *
 * A straight band that begins at the target leaves the fan on the console's own minimum right up to the target and then climbs steeply: on
 * the console of 16.11.2026 the CPU went from 70 to 80 degrees with the fan standing at 23 %, and a rise of three kelvin over the target
 * meant 40 % more fan at once. The curve now has two parts:
 *   - from CURVE_LEAD_C100 below the target up to the target the speed rises gently from the console's usual minimum (CURVE_FLOOR_PCT) to
 *     the profile's figure at the target (about 1.7 % per kelvin): the fan follows the temperature long before it matters, and no step is
 *     big enough to be noticed;
 *   - from the target up it rises on to full speed over 1.75 times the profile's band (4-5 % per kelvin in the profile Cool), not over the band
 *     itself.
 * The figure at the target is higher the cooler the profile: Cool 40 %, Balanced 33 %, Comfort 28 %. A speed below the console's minimum
 * changes nothing, so a quiet console stays quiet far below the target. */
#define CURVE_LEAD_C100  1000     /* 10 K under the target the gentle part begins */
#define CURVE_FLOOR_PCT    23     /* what the console runs at in a game when nothing asks for more (Slim measured 16.11.2026) */

static int
curve_at_target_pct(const ps5tm_config_t *cfg) {
  switch(cfg->profile) {
    case PS5TM_PROFILE_COOL:     return 40;
    case PS5TM_PROFILE_BALANCED: return 33;
    default:                     return 28;
  }
}

static int
band_duty(int avg_c100, const ps5tm_config_t *cfg) {
  int start = target_c100(cfg);
  int span  = (int)cfg->control_band_c * 100;
  if(span < 100) span = 100;                 /* never divide by nothing */
  int top   = span * 7 / 4;
  int k0    = curve_at_target_pct(cfg);

  if(avg_c100 <= start - CURVE_LEAD_C100) return 0;
  if(avg_c100 < start)
    return CURVE_FLOOR_PCT + (k0 - CURVE_FLOOR_PCT) * (avg_c100 - (start - CURVE_LEAD_C100)) / CURVE_LEAD_C100;
  if(avg_c100 >= start + top) return 100;
  return k0 + (100 - k0) * (avg_c100 - start) / top;
}

/* The curve for the picture of the app (GET /api/v1/fan/curve, 16.11.2026): what the controller wishes at a temperature, in percent. */
int
ps5tm_fan_curve_wish(const ps5tm_config_t *cfg, int temp_c100) {
  int w = band_duty(temp_c100, cfg);
  if(w <= 0) return 0;
  if(w < CURVE_FLOOR_PCT) w = CURVE_FLOOR_PCT;                       /* the console does not run slower than this in a game */
  int ceiling = comfort_ceiling(cfg);
  if(w > ceiling && temp_c100 < (int)cfg->safety_temp_c * 100) w = ceiling;   /* the ceiling holds until the safety ramp takes over, as in comfort_step (audit 03.12.2026: was 3 K earlier here) */
  return w;
}

#define LIMIT_ROOM_MIN_C100 1000   /* less room than this between target and safety limit: no slow catch-up */

/* How close to the safety limit the fan may no longer take its time (16.11.2026): half the distance between the target and the limit, at least
   3 and at most 10 K. With the limit 27 K over the target (68 and 95) a 10 K band leaves a wide stretch in which the speed may swell instead of
   jump. With the limit only a few kelvin over the target there is no room to be slow at all - the console would run into the limit and the
   safety ramp would throw the fan to full speed, louder than a quick catch-up - so then it is "always close" (simulation: target 70, limit 74). */
static int
limit_band_c100(const ps5tm_config_t *cfg) {
  int margin = (int)cfg->safety_temp_c * 100 - target_c100(cfg);
  if(margin < LIMIT_ROOM_MIN_C100) return 100000;
  int d = margin / 2;
  if(d < 300) d = 300;
  if(d > 1000) d = 1000;
  return d;
}

#ifdef PS5TM_HOST_TEST
static int g_sim_wish;
#endif

/* Returns the fan speed the controller wants next: the band says where to end
   up, the rate limit decides how quickly it gets there. */
/* The speed the safety ramp found, kept after it lets go (27.10.2026).
 *
 * With targets of about 72-82 °C the safety limit sits only 4 K above the target, while the band
 * asks for the speed a 100 W game needs only several kelvin further up. So the console climbed
 * into the limit, the ramp pushed the fan to near full speed, the console cooled, the ramp let go
 * and the band dropped the fan straight back to its low figure — and round again every 6-10
 * minutes, 36 <-> 100 % at a target of 75 (closed-loop simulation, test/sim). Now the speed the
 * ramp ended on stays as a lower bound. It is worn down by one point per SAFETY_HOLD_DECAY_S only
 * while the console is clearly (SAFETY_HOLD_BAND_C100) under the limit, so it settles on the speed
 * that keeps the console just below it, and it is dropped as soon as the console is back under the
 * target — when the game ends, say. Only the fan thread uses it. */
#define SAFETY_HOLD_DECAY_S    15   /* the heat sink takes minutes: wear it down slowly */
#define SAFETY_HOLD_RISE_S      3
#define SAFETY_HOLD_BAND_C100  200  /* this close to the limit and still rising: add a point */
#define SAFETY_HOLD_DECAY_C100 400  /* worn down only this far under the limit ... */
#define SAFETY_HOLD_UNDER_C100 100  /* ... and this far under the target */
#define SAFETY_HOLD_FAST_C100  300  /* this far under the target it is worn down at SAFETY_HOLD_FAST_S */
#define SAFETY_HOLD_FAST_S       6
#define SAFETY_HOLD_CLEAR_C100 1000 /* this far under the target ... (a ramp at full speed cools the die by 8-9 K, a game ending by 15+) */
#define SAFETY_HOLD_CLEAR_S      45 /* ... for this long: the load is gone */
static int      g_safety_hold        = 0;
static uint64_t g_safety_hold_ms     = 0;
static uint64_t g_safety_hold_far_ms = 0;

/* Below this the held speed is more than the console needs. Between it and the limit minus
   SAFETY_HOLD_BAND_C100 the held speed stays as it is: that window is where it settles. */
static int
hold_decay_below(const ps5tm_config_t *cfg, int safety_c100) {
  int a = safety_c100 - SAFETY_HOLD_DECAY_C100;
  int b = target_c100(cfg) - SAFETY_HOLD_UNDER_C100;
  return a < b ? a : b;
}

static int
comfort_step(int duty, int avg_c100, int trend_c100,
             const ps5tm_config_t *cfg, uint64_t now,
             uint64_t *last_down_ms, int *safety_out,
             int at_min_cooling, int measured_duty, int lead_c100) {
  int safety = (int)cfg->safety_temp_c * 100;

  /* Hardware first: above the safety limit the band, the trend and the
     comfort ceiling are all ignored and the fan is pushed up hard. */
  if(avg_c100 >= safety) {
    *safety_out = 1;
    g_safety_hold    = clamp_duty(duty + 10);
    g_safety_hold_ms = now;
    return g_safety_hold;
  }
  *safety_out = 0;

  if(g_safety_hold > 0) {
    int gone = avg_c100 < target_c100(cfg) - SAFETY_HOLD_CLEAR_C100;
    if(!gone)                       g_safety_hold_far_ms = 0;
    else if(!g_safety_hold_far_ms)  g_safety_hold_far_ms = now;

    if(gone && now - g_safety_hold_far_ms >= (uint64_t)SAFETY_HOLD_CLEAR_S * 1000) {
      g_safety_hold = 0;                     /* far under the target for a while: the load is gone */
      g_safety_hold_far_ms = 0;
    } else if(avg_c100 < hold_decay_below(cfg, safety)) {
      /* The ramp overshoots and the die cools within seconds while the heat sink does not: well under
         the target that is no reason to drop everything, only to wear the speed down faster. */
      int every = avg_c100 < target_c100(cfg) - SAFETY_HOLD_FAST_C100 ? SAFETY_HOLD_FAST_S : SAFETY_HOLD_DECAY_S;
      if(now - g_safety_hold_ms >= (uint64_t)every * 1000) {
        g_safety_hold--;
        g_safety_hold_ms = now;
      }
    } else if(avg_c100 >= safety - SAFETY_HOLD_BAND_C100) {
      /* Close to the limit: still climbing means this speed is not enough — add a point now
         rather than let the console run into the hard ramp again. */
      if(trend_c100 < TREND_SIGNIFICANT_C100) {
        g_safety_hold_ms = now;
      } else if(now - g_safety_hold_ms >= (uint64_t)SAFETY_HOLD_RISE_S * 1000) {
        g_safety_hold = clamp_duty(g_safety_hold + 1);
        g_safety_hold_ms = now;
      }
    } else {
      g_safety_hold_ms = now;                /* between the two: this speed is what holds it */
    }
  }

  int want    = band_duty(avg_c100, cfg);
  if(lead_c100 > 0) {                        /* a steep rise at a high target: read the band a few seconds ahead */
    int ahead = band_duty(avg_c100 + lead_c100, cfg);
    if(ahead > want) want = ahead;
  }
  int ceiling = comfort_ceiling(cfg);
  if(want > ceiling) want = ceiling;
  if(want < g_safety_hold) want = g_safety_hold;

  /* Without a rate limit a load step would move the fan to its new speed in a
     single cycle — exactly the jump this design exists to prevent. One
     percent per five seconds means a change of forty percent takes three
     minutes, which is slow enough not to be noticed as an event. */
  int step = (int)cfg->max_step_pct;
  if(step < 1) step = 1;
  if(avg_c100 >= safety - 300) step *= 2;    /* near the limit, hurry */

  if(want > duty) {
    /* Start from what the fan really does. On a game's floor of 33 % a wish that begins at
       0 % spends five seconds climbing through speeds the console is already above (measured
       26.10.2026), and nothing happens until it passes the floor. */
    if(measured_duty > duty && want > measured_duty) duty = measured_duty;

    /* Already falling on its own? Then the current speed is doing its job. */
    if(trend_c100 <= -TREND_SIGNIFICANT_C100 && avg_c100 < safety - 300)
      return duty;

    /* How far behind the fan is decides how fast it may catch up.
     *
     * ── Why, measured 02.08.2026 ─────────────────────────────────────────
     * A game was started with the console idle and the fan on its 13 % floor.
     * The band asked for 44 % immediately, but the comfort profile allows one
     * percent per five seconds, so closing that gap needed over two and a half
     * minutes. The die reached 78.1 °C first, the safety path fired, threw the
     * fan to 100 %, and the walk back down took a further quarter of an hour:
     *
     *   [WARN] safety_mode: Sicherheitsgrenze erreicht (78.1 °C >= 78 °C)
     *   [INFO] ... gewünschte Drehzahl 64%, tatsächliche 100%
     *
     * Silence, then a roar, then a long decay — precisely the audible event
     * the rate limit exists to prevent, arriving late and louder.
     *
     * The fix is not to raise the limit. Small corrections must stay at one
     * percent, because those are the ones a listener would notice as hunting.
     * What has to scale is catching up from a long way behind: a 30-point gap
     * is a load step, not noise, and treating it with the same caution as a
     * one-point drift is what let the temperature run away.
     *
     * A quarter of the gap keeps it smooth — each cycle covers less than the
     * one before, so the approach eases off rather than slamming into place,
     * and the sound is a swell rather than a jump. The floor stays at the
     * configured step, so nothing gets slower than it was. */
    /* ... but only when the console is within limit_band_c100() of the safety limit (16.11.2026). Further away there is time, and a
       jump of half the gap per second is what made the fan "go up at once" at a rise of the temperature: from 23 to 60 % in
       seconds. Away from the limit the speed rises by the profile's step, 1-2 % per second, which is heard as a swell. */
    if(avg_c100 >= safety - limit_band_c100(cfg)) {
      int gap = want - duty;
      int fast = gap / 2;
      if(fast > step) step = fast;
    }

    int next = duty + step;
    return clamp_duty(next > want ? want : next);
  }

  if(want < duty) {
    int below = target_c100(cfg) - avg_c100;
    if(below < 0) below = 0;

    /* 8 K and more under the target the speed is not something to ease off from: it goes
       to what the band asks for at once, within the same second the temperature says so
       (user, 26.10.2026: a minute was too long, five seconds is the bar). Ahead of the trend
       test on purpose: with a four-sample window one degree of sensor noise reads as a
       rising trend and held the fan up for several seconds (simulated, 1 K noise: up to 6 s).
       Not at the console's own floor, where the figure below follows the real speed. */
    if(below >= 800 && !(at_min_cooling && measured_duty > 0 && measured_duty > want)) {
      *last_down_ms = now;
      return clamp_duty(want);
    }

    if(trend_c100 >= TREND_SIGNIFICANT_C100) return duty;

    /* Asymmetric hysteresis, expressed in the degrees the user set: the
       temperature has to have fallen a real deadband below what the current
       speed corresponds to, not a hair. Otherwise the fan hunts around every
       small fluctuation, which is more noticeable than a slightly high but
       steady speed. */
    int band = (int)cfg->control_band_c;                 /* ps5tm_config_clamp always sets it; this line must not depend on that */
    int hyst = (int)cfg->deadband_c * 100 / (band < 1 ? 1 : band);
    if(hyst < 1) hyst = 1;
    if(want > duty - hyst) return duty;

    /* The fan has a floor. Once the threshold sits at its maximum the
       firmware is already running the console's own idle speed and nothing
       slower exists, so counting the figure down further is meaningless —
       and worse, the controller would then have to climb back through those
       phantom percentages the moment the console warms up. Track the real
       floor instead. */
    if(at_min_cooling && measured_duty > 0 && measured_duty > want)
      return measured_duty;

    if(now - *last_down_ms <
       (uint64_t)cooldown_hold_sec(cfg, below) * 1000)
      return duty;

    /* Far under the target the speed is a leftover, not a setting worth easing off from one
       percent at a time: from 63 % down to rest that took five minutes at 91 °C target and
       53 °C (measured 26.10.2026). Proportional to the gap there, one percent near the target
       where small steps are what keeps the fan from hunting. */
    int drop = 1;
    if(below >= 300) drop = (duty - want) / 4;
    if(drop < 1) drop = 1;

    *last_down_ms = now;
    int next = duty - drop;
    return clamp_duty(next < want ? want : next);
  }

  return duty;
}


/* --------------------------------------------------------- duty servo */

/* `allow_more_cooling` is false once the console is already cooler than
   asked for. Without that guard the servo keeps chasing a stale duty target
   while the temperature collapses — leaving a game drops the die by fifteen
   degrees in seconds — and winds the threshold down towards its minimum. The
   next time a game starts, that wound-up threshold meets a hot console and
   the fan slams to full. */
static int
servo_step(int current, int target_duty, int measured_duty,
           int allow_more_cooling, int urgent) {
  int err = target_duty - measured_duty;
  int mag = err < 0 ? -err : err;

  /* urgent = the safety ramp or a blind sensor: the console is hot and must be cooled, so the quick servo of before 16.11.2026 applies (error of
     4 %, steps up to 6 K, every two seconds); the calm one (7 %, 3 K, every three seconds) is for the normal range only (audit 16.11.2026). */
  if(mag <= (urgent ? SERVO_URGENT_TOLERANCE_PCT : SERVO_TOLERANCE_PCT)) return current;
  if(err > 0 && !allow_more_cooling) return current;

  int step = mag / 6;
  if(step < 1) step = 1;

  /* (Until 16.11.2026 adding cooling could move further per step than taking it away; the steps are the same now, see below.)
     A big miss is a load step, not noise: one degree per six seconds walked the threshold
     back from 58 to 91 °C in over three minutes while the fan stayed loud. Small misses keep
     the small steps. */
  /* One kelvin of threshold is about 5.6 % of fan speed, so a step of three is a jump of 17 %: audible as the fan "swaying" when it came
     in the middle of an adjustment (console of 16.11.2026: 23 -> 38 -> 29 -> 32 % within a minute). The steps are smaller now: 1 for a
     small miss, 2 for a larger one, 3 only for a big miss. */
  int cap = (mag >= 20) ? SERVO_STEP_MAX_C : (mag >= 10) ? 2 : 1;      /* the same up and down */
  if(urgent) cap = (err > 0) ? ((mag >= 20) ? 2 * SERVO_STEP_MAX_C : SERVO_STEP_MAX_C) : ((mag >= 20) ? 4 : (mag >= 10) ? 2 : 1);
  if(step > cap) step = cap;

  /* A lower threshold widens the gap to the temperature, which is what makes
     the firmware spin the fan faster. */
  int next = (err > 0) ? current - step : current + step;

  if(next < PS5TM_THRESHOLD_MIN_C) next = PS5TM_THRESHOLD_MIN_C;
  if(next > PS5TM_THRESHOLD_MAX_C) next = PS5TM_THRESHOLD_MAX_C;
  return next;
}


/* ------------------------------------------------------------- public API */

void
ps5tm_fan_snapshot(ps5tm_snapshot_t *out) {
  pthread_mutex_lock(&g_snapshot_lock);
  *out = g_snapshot;
  pthread_mutex_unlock(&g_snapshot_lock);
}

/* The settings were written as a whole (PUT, import): the fixed threshold of observe mode follows them. Until 26.11.2026 a threshold once set by hand
   stayed in force until the app was started again, also when an import had taken it away or changed it (audit). The loop writes a changed value itself
   on its next pass; a pin that is gone is given back to the console there. */
static pthread_mutex_t g_pin_mu = PTHREAD_MUTEX_INITIALIZER;   /* the fixed threshold: set by hand (api.c) or taken from the settings, one at a time */
void ps5tm_fan_pin_lock(void)   { pthread_mutex_lock(&g_pin_mu); }
void ps5tm_fan_pin_unlock(void) { pthread_mutex_unlock(&g_pin_mu); }

void
ps5tm_fan_pin_from_config(void) {
  pthread_mutex_lock(&g_pin_mu);
  ps5tm_config_lock();
  const int pinned = g_config.fan_threshold_pinned != 0;
  int c = (int)g_config.fan_threshold_c;
  ps5tm_config_unlock();
  if(c < PS5TM_THRESHOLD_MIN_C) c = PS5TM_THRESHOLD_MIN_C;
  if(c > PS5TM_THRESHOLD_MAX_C) c = PS5TM_THRESHOLD_MAX_C;
  const int want = pinned ? c : 0;
  const int was = atomic_exchange(&g_manual_threshold_c, want);
  if(was > 0 && want == 0) atomic_store(&g_release_req, 1);
  pthread_mutex_unlock(&g_pin_mu);
}

int
ps5tm_fan_apply_manual(int temp_c, int *errno_out) {
  if(temp_c < PS5TM_THRESHOLD_MIN_C) temp_c = PS5TM_THRESHOLD_MIN_C;
  if(temp_c > PS5TM_THRESHOLD_MAX_C) temp_c = PS5TM_THRESHOLD_MAX_C;
  /* The guard (fanguard.c) holds the fan: a pin by hand would undo its full cooling. Refused, never queued. */
  if(ps5tm_fanguard_holding()) {
    if(errno_out) *errno_out = EBUSY;
    return -1;
  }

  int rc = ps5tm_platform_set_fan_threshold(temp_c, errno_out);
  if(rc == 0) guard_rewrite();
  if(rc == 0) {
    atomic_store(&g_wrote_any, 1);
    atomic_store(&g_manual_threshold_c, temp_c);
    pthread_mutex_lock(&g_snapshot_lock);
    g_snapshot.applied_threshold_c = temp_c;
    g_snapshot.target_duty_pct     = ps5tm_fan_threshold_to_duty(temp_c);
    pthread_mutex_unlock(&g_snapshot_lock);
  }
  return rc;
}


/* ------------------------------------------------- warnings on the screen
 *
 * The fan thread decides WHEN a warning is due (check_warnings, below) and
 * never shows it. ps5tm_notify() is a call into the notification service, and
 * ps5tm_show_dialog() takes the Sony lock and calls into the shell; either can
 * wait for as long as the shell likes. This thread has to go on regulating
 * while the console is at its hottest, which is exactly when a warning is due,
 * so the text is left in a slot and a helper thread does the showing.
 *
 * One slot per source (CPU, SoC), the newest text wins. If the helper is stuck
 * inside the shell nothing queues up behind it and the fan thread never waits:
 * it overwrites a slot and carries on. The log line is written by the caller
 * either way, so a warning that could not be shown is still on record. */
enum { WARN_CPU = 0, WARN_SOC = 1, WARN_SLOTS = 2 };

typedef struct {
  int  pending;
  int  dialog;                 /* 1: ps5tm_show_dialog(), 0: ps5tm_notify() */
  char text[192];
} warn_slot_t;

static warn_slot_t     g_warn_slot[WARN_SLOTS];
static pthread_mutex_t g_warn_lock = PTHREAD_MUTEX_INITIALIZER;
static atomic_int      g_warn_helper = 0;      /* 1 once the helper runs */

static void
warn_post(int slot, int dialog, const char *text) {
  if(!atomic_load(&g_warn_helper)) return;     /* no helper: the log stands */
  pthread_mutex_lock(&g_warn_lock);
  g_warn_slot[slot].dialog  = dialog;
  g_warn_slot[slot].pending = 1;
  snprintf(g_warn_slot[slot].text, sizeof(g_warn_slot[slot].text), "%s", text);
  pthread_mutex_unlock(&g_warn_lock);
}

static void *
warn_worker(void *arg) {
  (void)arg;
  for(;;) {
    for(int i = 0; i < WARN_SLOTS; i++) {
      warn_slot_t take;
      pthread_mutex_lock(&g_warn_lock);
      take = g_warn_slot[i];
      g_warn_slot[i].pending = 0;
      pthread_mutex_unlock(&g_warn_lock);

      if(!take.pending) continue;
      if(take.dialog) ps5tm_show_dialog(take.text);
      else            ps5tm_notify("%s", take.text);
    }
    usleep(250 * 1000);
  }
  return NULL;
}


static void
check_warnings(const ps5tm_sensors_t *s, int *warn_cpu, int *warn_soc) {
  /* The limit in force: with "Warnschwelle folgt dem Ziel" (warning_follows_target) never lower than the target in
     force + 2, see ps5tm_config_warning_cpu_c(). The target in force is the one of the previous cycle's snapshot (the
     running game's own rule and the night mode included); read before the config lock, never nested with it. The
     main chip's limit keeps its 5 °C above the processor's. */
  pthread_mutex_lock(&g_snapshot_lock);
  int target = g_snapshot.effective_target_c;
  pthread_mutex_unlock(&g_snapshot_lock);

  ps5tm_config_lock();
  int cpu_limit    = ps5tm_config_warning_cpu_c(&g_config, target);
  int soc_limit    = (int)g_config.warning_soc_c;
  int safety_limit = (int)g_config.safety_temp_c;
  ps5tm_config_unlock();
  if(soc_limit < cpu_limit + 5) soc_limit = cpu_limit + 5;
  if(target > 0 && safety_limit < target + 4) safety_limit = target + 4;      /* the limit in force, not the stored one (see the loop) */

  *warn_cpu = (s->cpu_valid && s->cpu_c >= cpu_limit);
  *warn_soc = (s->soc_valid && s->soc_c >= soc_limit);

  if(*warn_cpu && !g_cpu_warning_logged) {
    g_cpu_warning_logged = 1;
    PS5TM_WARN("cpu_temperature_warning",
               "Die CPU-Temperatur hat die konfigurierte Warnschwelle "
               "erreicht (%d °C >= %d °C).", s->cpu_c, cpu_limit);
    /* A log line nobody is looking at is no warning at all — put it on the
       screen, where it also reaches someone in the middle of a game. Past the
       safety limit it becomes a dialog: a corner toast is easy to miss, and
       by then the console genuinely needs attention. Handed to the helper
       thread, see warn_post(): this thread does not call into the shell. */
    char text[192];
    snprintf(text, sizeof(text),
             "Temperaturwarnung\nCPU %d °C (Grenze %d °C). "
             "Sorge für freie Belüftung.", s->cpu_c, cpu_limit);
    warn_post(WARN_CPU, s->cpu_c >= safety_limit, text);
  } else if(s->cpu_valid && s->cpu_c < cpu_limit - 3) {
    g_cpu_warning_logged = 0;   /* 3 °C hysteresis before re-arming */
  }

  if(*warn_soc && !g_soc_warning_logged) {
    g_soc_warning_logged = 1;
    PS5TM_WARN("soc_temperature_warning",
               "Die SoC-Temperatur hat die konfigurierte Warnschwelle "
               "erreicht (%d °C >= %d °C).", s->soc_c, soc_limit);
    char text[192];
    snprintf(text, sizeof(text),
             "Temperaturwarnung\nSoC %d °C (Grenze %d °C). "
             "Sorge für freie Belüftung.", s->soc_c, soc_limit);
    warn_post(WARN_SOC, s->soc_c >= safety_limit, text);
  } else if(s->soc_valid && s->soc_c < soc_limit - 3) {
    g_soc_warning_logged = 0;
  }
}


/* ===================================================================== 17.10.2026
 * Lead on a steep rise, fan self-test, learned fan floor, night mode, graceful stop. */

/* Lead (only for high targets). With a target of 85 °C and more there are few degrees between the target and the safety
 * limit, and the band cannot develop before the safety path takes over: in the closed-loop simulation a target of 91 let
 * the die reach 98 °C. For a rise that is clearly steeper than noise the band is read at the temperature expected a few
 * seconds from now. The slope is taken from the averaged value across LEAD_SPAN_S passes (the raw trend of the ring is
 * noise at 1 Hz) and counts only above a dead zone. Falling or flat temperatures are not touched, and neither are the
 * lower targets: for them the behaviour stays exactly as it was tested. */
#ifdef PS5TM_LEAD_MIN_TARGET_C           /* test builds only: lowers the gate so the lead can be watched at temperatures a console really reaches */
#define LEAD_MIN_TARGET_C        PS5TM_LEAD_MIN_TARGET_C
#else
#define LEAD_MIN_TARGET_C        85
#endif
#define LEAD_SPAN_S              15
#define LEAD_HORIZON_S           20
#define LEAD_DEADZONE_C100_PER_S 10      /* 0.10 K/s = 6 K per minute */
#define LEAD_MAX_C100            600     /* at most 6 K ahead */

/* Self-test. The threshold is put SELFTEST_GAP_C below the temperature (down to the hardware minimum) and the speed of
 * the fan is watched: it has to gain SELFTEST_RISE_PCT percentage points within SELFTEST_LIMIT_S seconds. */
#define SELFTEST_LIMIT_S         30
#define SELFTEST_MIN_S           6
#define SELFTEST_RISE_PCT        8
#define SELFTEST_MAX_START_C     72
#define SELFTEST_GAP_C           8
#define SELFTEST_HW_MIN_C        30      /* the ICC hardware minimum (platform.c) */

/* Learned floor: the lowest speed the console shows while the threshold rests at the top and the temperature is well below
 * it. The minimum of the last FLOOR_BUCKETS buckets of FLOOR_BUCKET_PASSES passes. Idle and game apart: the console holds
 * a different minimum in a game (34 % against 20 %, measured 17.10.2026). */
#define FLOOR_BUCKETS            10
#define FLOOR_BUCKET_PASSES      60
#define FLOOR_MIN_GAP_C          20      /* the firmware keeps a little extra speed within about 20 K below the threshold */

typedef struct { int b[FLOOR_BUCKETS]; int idx, n; } floor_track_t;

static void
floor_reset(floor_track_t *t) {
  for(int i = 0; i < FLOOR_BUCKETS; i++) t->b[i] = -1;
  t->idx = 0;
  t->n = 0;
}

static void
floor_feed(floor_track_t *t, int v) {
  if(v < 0) return;
  if(t->b[t->idx] < 0 || v < t->b[t->idx]) t->b[t->idx] = v;
  if(++t->n >= FLOOR_BUCKET_PASSES) {
    t->n = 0;
    t->idx = (t->idx + 1) % FLOOR_BUCKETS;
    t->b[t->idx] = -1;
  }
}

static int
floor_value(const floor_track_t *t) {
  int m = -1;
  for(int i = 0; i < FLOOR_BUCKETS; i++)
    if(t->b[i] >= 0 && (m < 0 || t->b[i] < m)) m = t->b[i];
  return m;
}

/* Is the wall clock inside the night window? The window may cross midnight; equal start and end mean never. The local time is the console's own (its zone
   and daylight saving, regstats.c); only when it does not name one, the offset a page left with the schedule counts: that one stayed as it was when the
   clocks changed, until somebody opened the page, and a page in a browser of another zone set it wrong (review 30.12.2026). */
static int
night_window_active(const ps5tm_config_t *cfg, uint64_t wall_ms) {
  if(!cfg->night_enabled || cfg->night_start_min == cfg->night_end_min) return 0;
  if(wall_ms < 86400000ull) return 0;                          /* the clock is not set yet */
  ps5tm_regstats_t rs;
  ps5tm_regstats_get(&rs);
  int64_t m = (int64_t)(wall_ms / 60000ull) + (int64_t)(rs.local_offset_valid ? rs.local_offset_min : cfg->night_tz_offset_min);
  int local = (int)(((m % 1440) + 1440) % 1440);
  int s = (int)cfg->night_start_min, e = (int)cfg->night_end_min;
  return s < e ? (local >= s && local < e) : (local >= s || local < e);
}

static pthread_mutex_t     g_st_lock = PTHREAD_MUTEX_INITIALIZER;   /* the test's progress and result */
static ps5tm_fan_selftest_t g_st;
static int                 g_st_abort = 0;
static atomic_int          g_stop_req = 0;

void
ps5tm_fan_request_stop(void) {
  atomic_store(&g_stop_req, 1);
}

void
ps5tm_fan_selftest_get(ps5tm_fan_selftest_t *out) {
  pthread_mutex_lock(&g_st_lock);
  *out = g_st;
  pthread_mutex_unlock(&g_st_lock);
}

/* Caller holds g_st_lock. The text says WHY for aborted and impossible tests; for the other two it is a plain sentence. */
static void
selftest_end_locked(int verdict, const char *why) {
  g_st.state       = 3;
  g_st.verdict     = verdict;
  g_st.finished_ms = ps5tm_now_ms();
  g_st_abort       = 0;
  const char *w = why;
  if(!w) w = verdict == 1 ? "Der Lüfter reagiert." : verdict == 2 ? "Der Lüfter reagiert nicht." : "";
  snprintf(g_st.why, sizeof(g_st.why), "%s", w);
}

/* Why the test cannot run now, or NULL. hottest < 0: no valid temperature. */
static const char *
selftest_refusal(int hottest, int fan_available, int duty_valid, int safety, int automatic, int target_c) {
  if(!fan_available)  return "Die Lüftersteuerung ist nicht verfügbar.";
  if(hottest < 0)     return "Es gibt keinen gültigen Temperaturwert.";
  if(safety)          return "Die Sicherheitsregelung ist gerade aktiv.";
  if(hottest > SELFTEST_MAX_START_C)
    return "Die Konsole ist zu warm für den Test. Bitte erst abkühlen lassen.";
  if(automatic && hottest >= target_c)
    return "Die Konsole liegt auf oder über dem Ziel; der Test würde die Regelung stören.";
  if(!duty_valid)     return "Die Drehzahl lässt sich nicht lesen, der Test könnte nichts messen.";
  return NULL;
}

int
ps5tm_fan_selftest_start(char *why, size_t why_len) {
  ps5tm_snapshot_t sn;
  ps5tm_fan_snapshot(&sn);
  int hot = -1;
  if(sn.sensors.cpu_valid && sn.sensors.cpu_c > hot) hot = sn.sensors.cpu_c;
  if(sn.sensors.soc_valid && sn.sensors.soc_c > hot) hot = sn.sensors.soc_c;
  const char *r = selftest_refusal(hot, sn.fan_available, sn.sensors.fan_duty_valid, sn.safety_active, sn.automatic,
                                   sn.effective_target_c);
  if(r) {
    if(why && why_len) snprintf(why, why_len, "%s", r);
    return -2;
  }
  pthread_mutex_lock(&g_st_lock);
  if(g_st.state == 1 || g_st.state == 2) {
    pthread_mutex_unlock(&g_st_lock);
    return -1;
  }
  memset(&g_st, 0, sizeof(g_st));
  g_st.state   = 1;
  g_st.limit_s = SELFTEST_LIMIT_S;
  g_st_abort   = 0;
  pthread_mutex_unlock(&g_st_lock);
  return 0;
}

void
ps5tm_fan_selftest_abort(void) {
  pthread_mutex_lock(&g_st_lock);
  if(g_st.state == 1)      selftest_end_locked(3, "Abgebrochen.");
  else if(g_st.state == 2) g_st_abort = 1;                     /* the fan thread ends it at its next pass */
  pthread_mutex_unlock(&g_st_lock);
}


/* What the fan thread may wait for.
 *
 * It is the only thing that regulates the fan and nothing watches it: when it
 * stops, the fan stays wherever it was. So the list of things it waits for is
 * short, and each of them is brief by construction —
 *
 *   - Never the Sony lock. The optional telemetry in platform.c and
 *     telemetry.c (CPU load, power rails, clocks, frame rate) only try-locks
 *     it and, when it is busy, hands out the previous reading. Whoever holds
 *     that lock is inside a Sony service, which can take as long as it likes.
 *   - Never a Sony service itself. Warnings go to a helper thread (warn_post),
 *     the lightbar to the probe thread.
 *   - Temperature sensors, the fan-speed register and /dev/icc_fan are plain
 *     syscalls; none of them needs a lock.
 *   - Mutexes that are only ever held for a copy: the settings, this file's
 *     snapshot, the ring of log entries, the history and recording buffers.
 *   - The occasional small file write in history.c and thermalog.c, and the
 *     log's mirror to the sender's socket, which has a timeout and switches
 *     itself off when it is not met (log.c).
 */
/* The feed-forward's gain is the console's own answer, so it is kept: a restart starts from what this console gave, not
   from the Pro's figure. It is kept per firmware — another firmware may answer differently (which sensor leads, how
   steep) — and a file from another firmware, another format or with an absurd value is ignored. The first jump after a
   fresh install or a firmware change therefore starts from the default and corrects itself within one load change. */
#define FANMODEL_FILE    PS5TM_DATA_DIR "/fan_model.txt"
#define FANMODEL_DEFAULT 56

static int
fanmodel_load(void) {
  FILE *f = fopen(FANMODEL_FILE, "r");
  if(!f) return FANMODEL_DEFAULT;
  unsigned fw = 0;
  int gain = 0;
  int n = fscanf(f, "fw=%x gain=%d", &fw, &gain);
  fclose(f);
  if(n != 2 || fw != (unsigned)ps5tm_platform_firmware() || gain < 30 || gain > 100) return FANMODEL_DEFAULT;
  return gain;
}

static void
fanmodel_save(int gain) {
  char tmp[sizeof(FANMODEL_FILE) + 8];
  snprintf(tmp, sizeof(tmp), "%s.tmp", FANMODEL_FILE);
  FILE *f = fopen(tmp, "w");
  if(!f) return;
  int ok = fprintf(f, "fw=%08x gain=%d\n", (unsigned)ps5tm_platform_firmware(), gain) > 0;
  ok = fclose(f) == 0 && ok;
  if(ok) rename(tmp, FANMODEL_FILE);
  else unlink(tmp);
}

static void *
fan_worker(void *arg) {
  (void)arg;
  /* This thread deliberately does NOT name itself.
   *
   * On the PS5, SYS_thr_set_name does not do what its name suggests: it sets
   * the *process* name (ki_comm), not the thread's. Measured on 01.08.2026 —
   * with "ps5tm" set in main(), the kernel reported ki_comm "ps5tm" while
   * ki_tdname stayed "SceSpZeroConfMai", a Sony name from the process the
   * loader borrowed.
   *
   * So a rename here renamed the whole app. It showed: every klog line after
   * this point carried the prefix "[ps5tm-fan]", including "ready" and
   * "http_started", which the main thread writes. The prefix was never a
   * per-thread marker — it was the process name, and the last writer won. */

  temp_ring_t ring;
  ps5tm_config_lock();
  ring_reset(&ring, g_config.average_window_s);
  unsigned window_now = g_config.average_window_s;
  ps5tm_config_unlock();

  int      desired_duty      = -1;  /* what the comfort controller asks for */
  int      last_applied      = 0;
  uint64_t last_apply_ms     = 0;   /* any write, including refreshes       */
  uint64_t last_servo_ms     = 0;
  int      ff_floor          = -1;      /* the fan's speed with the threshold above the temperature (learned at rest, -1 = not yet) */
  int      ff_gain           = fanmodel_load(); /* speed per kelvin between temperature and threshold, in 0.1 %: the Pro's 5.6 until measured, then this console's own, kept per firmware */
  int      ff_rest_n         = 0;       /* passes in a row the fan has held still at rest */
  int      ff_prev           = -1;      /* the speed of the previous pass */
  uint64_t ff_jump_ms        = 0;       /* when the last jump out of rest was made (0 = none waiting to be measured) */
  int      ff_jump_th        = 0;       /* the threshold that jump wrote */
  uint64_t last_control_ms   = 0;
  uint64_t last_down_ms      = 0;
  int      duty_ema_x10      = -1;
  int      logged_threshold  = 0;
  uint64_t last_log_ms       = 0;
  int      safety_active     = 0;
  int      safety_logged     = 0;
  int      warning_active    = 0;
  int      warning_left_s    = -1;
  int      lightbar_state    = 0;
  int      sensors_logged_ok = 0;
  int      fan_error_logged  = 0;
  int      was_automatic     = -1;  /* -1 = first pass, mode not seen yet */
  uint64_t last_loop_ms      = 0;
  int      reescalate_pending = 0;

  /* Sensor loss and a dead fan-speed register, counted in passes — one a
     second while this thread runs. Passes rather than clock time on purpose:
     a console that slept for a minute must not wake up "blind" because the
     clock moved on while this thread did not. */
  int      blind             = 0;   /* no valid temperature for a while       */
  int      ring_stale        = 0;   /* the ring holds samples from before a hold of the guard: emptied at the next reading */
  int      blind_passes      = 0;
  int      last_cpu_c        = -1, last_soc_c = -1;     /* last valid reading of each sensor */
  int      cpu_miss          = 0,  soc_miss   = 0;      /* passes in a row without one       */
  int      single_logged     = 0;
  int      last_good_c       = -1;  /* the last hottest reading taken (-1 = none: after a gap the first one is always taken) */
  int      glitch_held       = 0;   /* the previous pass held a far-off reading back */
  int      release_owed      = 0;   /* the console is owed its own threshold back: after the guard held the fan, or after a hand-back that failed */
  int      duty_dead_passes  = 0;   /* passes in a row without a duty reading */
  int      duty_lost_logged  = 0;

  /* Lead on a steep rise: the averaged temperature of the last passes. */
  int      avg_hist[LEAD_SPAN_S + 1];
  unsigned avg_hist_n        = 0;
  int      lead_last_c100    = 0, lead_peak_c100 = 0;   /* the last one worked out, and the highest since the start (status) */
  /* The self-test, while it runs in this thread. */
  int      st_running        = 0, st_auto = 0, st_threshold = 0, st_blind = 0;
  uint64_t st_t0             = 0;
  /* Learned fan floor: [0] idle, [1] in a game. */
  floor_track_t floor_t[2];
  floor_reset(&floor_t[0]);
  floor_reset(&floor_t[1]);
  int      night_logged      = 0;

  /* Watchdog state — see the block inside the loop. `readback_ok` starts
     hopeful. It is cleared when the controller could not be read
     READBACK_FAIL_LATCH times in a row, which is what a firmware without
     command 0x8F08 looks like, and a cleared one is retried every
     READBACK_RETRY_SEC seconds: until then the setting is simply re-sent
     periodically, as it was before the readback existed. */
  int      readback_ok       = 1;
  int      readback_fails    = 0;
  uint64_t last_readback_ms  = 0;
  int      observed_c        = -1;
  unsigned override_count    = 0;
  int      last_override_c   = 0;
  uint64_t last_override_log = 0;

  for(;;) {
    /* Zwei Uhren mit Bedacht:
       - Die monotone Uhr (now) treibt alle Regel-Intervalle und Fristen. Differenzen
         auf ihr überstehen einen NTP-Zeitsprung (typisch kurz nach dem Boot), der sonst
         jedes Intervall-Gatter auf einmal auslösen und den Warn-Countdown springen ließe.
       - Die Resume-Erkennung braucht dagegen die Wanduhr (wall): nur sie zählt im
         Ruhemodus weiter, wenn der Faden steht, und verrät so die lange Pause nach dem
         Aufwachen. Ein seltener NTP-Vorsprung löst hier höchstens eine harmlose
         Neu-Absicherung aus. */
    uint64_t now  = ps5tm_mono_ms();
    uint64_t wall = ps5tm_now_ms();

    if(atomic_load(&g_stop_req)) {
      /* SIGTERM/SIGINT (main.c): hand the fan back to the console the way switching the automatic off does, then end. */
      int eno = 0;
      /* The guard is silenced first: while it holds the fan it writes its threshold again every few seconds, and such a write after the hand-back
         would stay when the process is gone. A write of the guard that was already on its way is covered by the second hand-back just before the end
         (the log lines in between take up to half a second; audit 26.11.2026). */
      const int guard_held = ps5tm_fanguard_holding();
      ps5tm_fanguard_quiet();
      const int hand_back = last_applied > 0 || atomic_load(&g_manual_threshold_c) > 0 || atomic_load(&g_wrote_any) || guard_held || release_owed;
      if(hand_back) ps5tm_platform_set_fan_threshold(PS5TM_NEUTRAL_THRESHOLD_C, &eno);
      PS5TM_INFO("fan_stop", "Beenden angefordert – die Lüftereinstellung geht an die Konsole zurück.");
      ps5tm_log_file_end("vom System beendet (SIGTERM/SIGINT)");
      if(hand_back) ps5tm_platform_set_fan_threshold(PS5TM_NEUTRAL_THRESHOLD_C, &eno);
      /* The console's menu ends with a program that ends while it holds it (webfull.c). stopper_thread has seen to that; this is for the ways
         past it (it never started, or it is stuck and SIGALRM asked for the end). A held menu is let go within 62 s at the very most. */
      ps5tm_webfull_forbid();
      for(int t = 0; ps5tm_webfull_held() && t < 70 * 1000; t += 10) usleep(10 * 1000);
      ps5tm_platform_root_back();
      _exit(0);
    }

    if(last_loop_ms && wall > last_loop_ms && wall - last_loop_ms >= RESUME_GAP_MS) {
      PS5TM_WARN("resume_detected",
                 "Lange Schleifenpause (%llus) erkannt – Rechte und "
                 "Lüftervorgabe werden erneut abgesichert.",
                 (unsigned long long)((wall - last_loop_ms) / 1000ull));

      reescalate_pending = 1;
      last_apply_ms = 0;
      last_servo_ms = 0;
      duty_ema_x10  = -1;
      fan_error_logged = 0;
      avg_hist_n    = 0;                         /* the slope across a pause means nothing */
      last_good_c   = -1;                        /* nor the reading from before it: the first one after the pause is taken as it is */
      glitch_held   = 0;
    }
    /* The identity is set again only under the Sony lock, and never waited for: a tile install holds the lock and
       ShellCore's identity for up to ~40 s, and switching back in the middle of it made the install fail (19.10.2026).
       Until it is done the next loops try again. */
    if(reescalate_pending && ps5tm_sony_api_trylock()) {
      reescalate_pending = 0;
      if(ps5tm_platform_escalate() != 0)
        PS5TM_WARN("resume_escalation_failed",
                   "Rechteausweitung nach Pause fehlgeschlagen."
                   " Lüftersteuerung kann ausfallen.");
      else
        PS5TM_INFO("resume_escalation_ok",
                   "Rechteausweitung nach Pause bestätigt.");
      ps5tm_sony_api_unlock();
      last_apply_ms = 0;
    }
    last_loop_ms = wall;

    ps5tm_fanguard_beat();
    if(ps5tm_fanguard_holding()) {
      /* The guard (fanguard.c) has the fan. Nothing is written until it lets go; then the threshold is applied afresh. */
      last_applied  = 0;
      observed_c    = -1;
      last_apply_ms = 0;
      last_servo_ms = 0;
      last_good_c   = -1;                        /* the glitch gate starts afresh once the loop has the fan again */
      glitch_held   = 0;
      release_owed  = 1;                         /* what the guard wrote stays in the register when it lets go (see below) */
      /* the average and the slope start afresh after the hold, as after a pause or a gap in the readings (audit 30.11.2026). The ring is
         only marked here and emptied when the first reading comes: emptied now, a sensor loss that outlasts the hold would never turn
         "blind" (that needs samples to distrust), and the floor of the blind state would not hold (review 30.11.2026) */
      ring_stale    = 1;
      avg_hist_n    = 0;
      /* The status must not freeze while the guard holds: the readings go on, the threshold shown is the guard's
         (full cooling, or the console's own after a dead-man release, both report what the sensors say). */
      ps5tm_sensors_t hs;
      const int hs_ok = ps5tm_platform_read_sensors(&hs) == 0;
      const int guard_c = ps5tm_fanguard_held_c();
      pthread_mutex_lock(&g_snapshot_lock);
      if(hs_ok) {
        g_snapshot.sensors       = hs;
        g_snapshot.sampled_at_ms = wall;
      }
      if(guard_c > 0) {                          /* what is in force now, not the loop's value from before the guard stepped in (audit 26.11.2026) */
        g_snapshot.applied_threshold_c  = guard_c;
        g_snapshot.observed_threshold_c = -1;
        g_snapshot.target_duty_pct      = ps5tm_fan_threshold_to_duty(guard_c);
      }
      const int shown_target_c = g_snapshot.effective_target_c;
      pthread_mutex_unlock(&g_snapshot_lock);
      /* The long-term record goes on as well: the hottest minutes were the gap in the chart, and the peaks stayed too low (review 16.12.2026). */
      if(hs_ok)
        ps5tm_history_tick(hs.cpu_c, hs.cpu_valid, hs.soc_c, hs.soc_valid, hs.fan_duty_pct, hs.fan_duty_valid, shown_target_c);
      /* And the guard gets the settings of the over-temperature shutdown: handed over only at the end of a normal pass, "aus" chosen during the countdown had no
         effect and the console went off all the same (review 16.12.2026). */
      ps5tm_fanguard_overheat_from_config();
      sleep(1);
      continue;
    }

    ps5tm_sensors_t s;
    int sensors_ok = (ps5tm_platform_read_sensors(&s) == 0);

    ps5tm_gamestate_t gs;
    ps5tm_gamestate_get(&gs);
    int in_game   = (gs.foreground && gs.title_id[0] && ps5tm_gamestate_age_ms() <= 60000);
    int night_now = 0;
    int activity_fg = (gs.foreground && gs.title_id[0]) ? 1 : 0;

    /* The worker already holds a full sensor sweep once a second, so the
       channel recording costs nothing here. It decimates itself. */
    if(sensors_ok) ps5tm_chanlog_sample(&s);

    /* Same free ride for the long-term record. It keeps only samples inside
       its operating window and one in five seconds, so most calls return
       immediately. */
    if(sensors_ok)
      /* The legacy load figure on purpose: the record's operating window
         (load 25-75 %) is defined in it, and the weeks already on disk were
         counted with it. The sixteen-CPU mean of 1.45.0 would move samples
         in and out of the window and break the comparison it exists for. */
      ps5tm_thermal_sample(s.soc_c, s.soc_valid,
                           s.cpu_load_legacy_pct, s.cpu_load_legacy_valid,
                           s.fan_duty_pct, s.fan_duty_valid,
                           activity_fg);

    if(sensors_ok && !sensors_logged_ok) {
      sensors_logged_ok = 1;
      PS5TM_INFO("sensor_adapter_ready",
                 "Sensoren bereit (Prozessor %s, Hauptchip %s).",
                 s.cpu_valid ? "wird gelesen" : "nicht lesbar",
                 s.soc_valid ? "wird gelesen" : "nicht lesbar");
    }

    int warn_cpu = 0, warn_soc = 0;
    check_warnings(&s, &warn_cpu, &warn_soc);

    ps5tm_config_lock();
    ps5tm_config_t cfg = g_config;
    ps5tm_config_unlock();

    /* A saved per-title setting overrides the global one for as long as that
       game is in the foreground. Nothing is written to the configuration —
       the override lives only in this loop's copy, so switching games never
       silently rewrites the user's own defaults. */
    {
      const char *active_rule = NULL;
      /* Only a fresh game reading counts: the probe thread that renews it can be held up (a tile install, the
         controller), and a game that ended long ago must not keep its own target. */
      if(gs.foreground && gs.title_id[0] && ps5tm_gamestate_age_ms() <= 60000) {
        for(unsigned i = 0; i < cfg.game_rule_count; i++) {
          if(strcmp(cfg.game_rules[i].title_id, gs.title_id) != 0) continue;
          /* Checked here, at the point of use, however well the settings
             were checked before: see clamp_target_c(). */
          cfg.target_temp_c = clamp_target_c(cfg.game_rules[i].target_temp_c);
          cfg.profile       = valid_profile(cfg.game_rules[i].profile);
          ps5tm_config_apply_profile(&cfg);   /* the rule's whole profile, not only its name (band, step, window) */
          /* The safety limit has to stay clear of the target in force, or the
             controller flips into emergency mode while doing its job. The
             settings enforce that for the global target; a title's own
             target gets the same here. */
          if(cfg.safety_temp_c < cfg.target_temp_c + 4)
            cfg.safety_temp_c = cfg.target_temp_c + 4;
          active_rule       = cfg.game_rules[i].title_id;
          break;
        }
      }

      /* Night mode: inside the window the quieter night target stands in for the global one. A title's own rule is more
         specific and wins. Nothing is written to the configuration, as with the rules. */
      if(!active_rule && night_window_active(&cfg, wall)) {
        night_now = 1;
        cfg.target_temp_c = clamp_target_c(cfg.night_target_c);
        if(cfg.safety_temp_c < cfg.target_temp_c + 4)
          cfg.safety_temp_c = cfg.target_temp_c + 4;
      }
      /* The limit in force is never less than 4 K above the target in force, whatever the stored limit says (the settings no
         longer raise the stored value for good, see ps5tm_config_clamp). */
      if(cfg.safety_temp_c < cfg.target_temp_c + 4)
        cfg.safety_temp_c = cfg.target_temp_c + 4;
      if(night_now != night_logged) {
        night_logged = night_now;
        if(night_now) {
          PS5TM_INFO("night_mode_on", "Nachtmodus beginnt – Ziel %u °C.", cfg.target_temp_c);
        } else {
          PS5TM_INFO("night_mode_off", "Nachtmodus endet – zurück auf das normale Ziel.");
        }
      }

      if(active_rule && !g_rule_active) {
        g_rule_active = 1;
        PS5TM_INFO("game_rule_applied",
                   "Spielprofil für %s aktiv: Ziel %u °C.",
                   gs.title_name[0] ? gs.title_name : active_rule,
                   cfg.target_temp_c);
      } else if(!active_rule && g_rule_active) {
        g_rule_active = 0;
        PS5TM_INFO("game_rule_cleared",
                   "Spielprofil beendet – zurück auf Ziel %u °C.",
                   cfg.target_temp_c);
      }
      pthread_mutex_lock(&g_rule_lock);
      snprintf(g_active_rule_id, sizeof(g_active_rule_id), "%s",
               active_rule ? active_rule : "");
      pthread_mutex_unlock(&g_rule_lock);
    }

    /* The window length follows the profile, so this fires on every profile
       change. ring_resize() keeps the samples — see there for what using
       ring_reset() here used to cost. */
    if(cfg.average_window_s != window_now) {
      window_now = cfg.average_window_s;
      ring_resize(&ring, window_now);
    }

    /* Sampling stays at 1 Hz — only the regulation is slowed down. */
    int hottest = -1;
    if(s.cpu_valid && s.cpu_c > hottest) hottest = s.cpu_c;
    if(s.soc_valid && s.soc_c > hottest) hottest = s.soc_c;
    /* a single missing sensor (see SENSOR_HOLD_PASSES); both missing stays what it was: the blind logic below */
    if(s.cpu_valid) { last_cpu_c = s.cpu_c; cpu_miss = 0; } else if(cpu_miss < 1000) cpu_miss++;
    if(s.soc_valid) { last_soc_c = s.soc_c; soc_miss = 0; } else if(soc_miss < 1000) soc_miss++;
    if(s.cpu_valid != s.soc_valid) {
      int miss = s.cpu_valid ? soc_miss : cpu_miss;
      int last = s.cpu_valid ? last_soc_c : last_cpu_c;
      if(miss <= SENSOR_HOLD_PASSES && last > hottest) hottest = last;
      if(miss > SENSOR_HOLD_PASSES && !s.cpu_valid && !single_logged && cfg.mode == PS5TM_MODE_AUTOMATIC) {
        /* only this way round matters: without the processor the cooler chip alone steers; without the chip the hotter
           processor still does */
        single_logged = 1;
        PS5TM_WARN("sensor_single",
                   "Der Prozessor-Sensor liefert seit mehr als %d s keinen Wert. Geregelt wird nach dem Hauptchip allein; "
                   "der liegt im Spiel meist etwa 10 °C tiefer als der Prozessor.", SENSOR_HOLD_PASSES);
      }
    } else if(s.cpu_valid) {
      single_logged = 0;                                     /* both answer again */
    }
    if(hottest >= 0) {
      int jump = hottest > last_good_c ? hottest - last_good_c : last_good_c - hottest;
      if(last_good_c >= 0 && jump > GLITCH_STEP_C && !glitch_held) {
        glitch_held = 1;
        hottest = last_good_c;
      } else {
        glitch_held = 0;
        last_good_c = hottest;
      }
    } else {
      last_good_c = -1;                                      /* a gap: whatever comes back first is taken */
      glitch_held = 0;
    }
    if(hottest >= 0 && ring_stale) {
      ring_stale = 0;
      ring_reset(&ring, window_now);
    }
    if(hottest >= 0) {
      if(blind) {
        /* Readings are back. What is still in the ring was taken before the
           gap: a console that heated up or cooled down in the meantime would
           be averaged against a temperature it no longer has, and the
           controller would step back to it. The average starts over from the
           fresh reading instead. The fan, held at BLIND_MIN_DUTY_PCT until
           now, eases off from there at the normal rate. */
        blind = 0;
        ring_reset(&ring, window_now);
        PS5TM_INFO("sensors_back",
                   "Temperaturwerte sind wieder da – der Durchschnitt beginnt "
                   "neu, die Drehzahl sinkt nur schrittweise.");
      }
      blind_passes = 0;
      ring_push(&ring, hottest);
    } else if(ring.count > 0 && !blind && ++blind_passes >= BLIND_AFTER_PASSES) {
      /* Nothing valid for a while, and there is an average that would
         otherwise go on being acted upon, unchanged, for as long as this
         lasts. Only with something to protect: a console whose sensors never
         answered has no average to distrust. */
      blind = 1;
      if(cfg.mode == PS5TM_MODE_AUTOMATIC)
        PS5TM_WARN("sensors_lost",
                   "Seit %d s kein gültiger Temperaturwert – der Lüfter wird "
                   "auf mindestens %d %% gehalten, bis wieder Messwerte "
                   "kommen.", BLIND_AFTER_PASSES, BLIND_MIN_DUTY_PCT);
      else
        PS5TM_WARN("sensors_lost",
                   "Seit %d s kein gültiger Temperaturwert.",
                   BLIND_AFTER_PASSES);
    }

    int avg_c100   = ring_avg_c100(&ring);
    int trend_c100 = ring_trend_c100(&ring);
    if(avg_c100 >= 0) avg_hist[avg_hist_n++ % (LEAD_SPAN_S + 1)] = avg_c100;
    else              avg_hist_n = 0;

    if(s.fan_duty_valid) {
      int m10 = s.fan_duty_pct * 10;
      duty_ema_x10 = (duty_ema_x10 < 0)
        ? m10
        : duty_ema_x10 + ((m10 - duty_ema_x10) * DUTY_EMA_NUM) / DUTY_EMA_DEN;
      duty_dead_passes = 0;
      duty_lost_logged = 0;
    } else if(duty_ema_x10 >= 0 && ++duty_dead_passes >= DUTY_STALE_PASSES) {
      /* The register stopped answering. The smoothed value would stay where it
         was for good, and the servo would steer by a speed the fan no longer
         has — in the worst case by a high one that no wish can exceed, so that
         it can never ask for more cooling again. Dropping it makes the servo
         branch below fall back to the open-loop mapping. */
      duty_ema_x10 = -1;
      if(!duty_lost_logged) {
        duty_lost_logged = 1;
        PS5TM_INFO("fan_duty_lost",
                   "Die Lüfterdrehzahl lässt sich seit %d s nicht mehr lesen – "
                   "die Schwelle folgt dem Wunsch ohne Rückmeldung, bis sie "
                   "wieder da ist.", DUTY_STALE_PASSES);
      }
    }
    int measured = (duty_ema_x10 < 0) ? -1 : (duty_ema_x10 + 5) / 10;

    int      automatic = (cfg.mode == PS5TM_MODE_AUTOMATIC);

    {
      int hottest = -1;
      if(s.cpu_valid && s.cpu_c > hottest) hottest = s.cpu_c;
      if(s.soc_valid && s.soc_c > hottest) hottest = s.soc_c;

      lightbar_state = 0;
      if(hottest >= (int)cfg.lightbar_hot_c) lightbar_state = 2;
      else if(hottest >= (int)cfg.lightbar_warn_c) lightbar_state = 1;

      /* The countdown follows the very same limits as the warning itself (check_warnings: raised with the target in
         force, +5 for the main chip). The raw configured values would start a countdown the warning never gives, and at
         a target of 91 show "Warn-Countdown aktiv: noch 0s" for a whole game. */
      if(warn_cpu || warn_soc) {
        warning_active = 1;
        if(g_warning_since_ms == 0) { g_warning_since_ms = now; g_warning_since_wall = wall; }

        uint64_t elapsed_ms = now - g_warning_since_ms;
        uint64_t total_ms = (uint64_t)cfg.warning_countdown_s * 1000ull;
        warning_left_s = elapsed_ms >= total_ms
          ? 0
          : (int)((total_ms - elapsed_ms + 999ull) / 1000ull);
      } else {
        warning_active = 0;
        warning_left_s = -1;
        g_warning_since_ms = 0;
        g_warning_since_wall = 0;
      }

      {
        int effective = safety_active ? 2 : lightbar_state;
        int allow_pad = (cfg.probe_mask & PS5TM_PROBE_PAD) != 0;
        ps5tm_pad_lightbar_request((cfg.lightbar_enabled && allow_pad) ? 1 : 0,
                                   effective);
      }
    }

    /* Handing control back has to be an action, not just an omission: the
       last threshold we wrote stays in the register until something
       overwrites it. */
    /* The settings decide, not what a fixed threshold of an earlier stretch in observe mode left in g_manual_threshold_c (audit 26.11.2026: with such a
       leftover the whole block was passed over, the clean-up below with it, and an import that had taken the pin away kept the old value in force). */
    if(was_automatic == 1 && !automatic) {
      int eno = 0;
      if(!cfg.fan_threshold_pinned) atomic_store(&g_manual_threshold_c, 0);
      if(cfg.fan_threshold_pinned) {
        /* The person's own fixed threshold (set in observe mode, kept in the settings) holds again, as at a start in observe
           mode: the observe branch below writes it and keeps it there. */
        int pin = (int)cfg.fan_threshold_c;
        if(pin < PS5TM_THRESHOLD_MIN_C) pin = PS5TM_THRESHOLD_MIN_C;
        if(pin > PS5TM_THRESHOLD_MAX_C) pin = PS5TM_THRESHOLD_MAX_C;
        atomic_store(&g_manual_threshold_c, pin);
        PS5TM_INFO("fan_pinned_again", "Automatik aus – die feste Schwelle von %d °C gilt wieder.", pin);
      } else if(ps5tm_platform_set_fan_threshold(PS5TM_NEUTRAL_THRESHOLD_C,
                                          &eno) == 0) {
        PS5TM_INFO("fan_released",
                   "Automatik aus – die Konsole hat ihre eigene "
                   "Lüftereinstellung (%d °C) zurück und regelt den Lüfter "
                   "wieder selbst.",
                   PS5TM_NEUTRAL_THRESHOLD_C);
      } else {
        PS5TM_WARN("fan_release_failed",
                   "Automatik aus, die eigene Lüftereinstellung der Konsole "
                   "konnte aber nicht zurückgegeben werden: %s",
                   ps5tm_platform_fan_message());
        release_owed = 1;                        /* tried again every pass (below) */
      }
      /* Forget our own setting so nothing is refreshed from here on. */
      last_applied = 0;
      desired_duty = -1;
      duty_ema_x10 = -1;
      logged_threshold = 0;
      /* The safety ramp belongs to Automatic. These are only written inside its control block, so without this a user who
         switched to Observe during a safety phase kept "safety" in the snapshot, a red lightbar and the playtime flag
         until Automatic was selected again. */
      safety_active = 0;
      g_safety_hold = 0;
      safety_logged = 0;
    }
    was_automatic = automatic;

    /* The console is still owed its own threshold (audit 26.11.2026). Either the guard held the fan and has let go: what it wrote (full cooling) stays in
       the register, and in observe mode without a fixed threshold nothing wrote over it, so the fan stayed loud until the console next changed its state.
       Or a hand-back failed: the fan device refuses while a tile install or a save mount has the process under another identity, and the single try was
       all there was. It is tried again on every pass until it goes through. With Automatic or a fixed threshold the loop writes its own value below, and
       nothing is owed; a running fan test holds its own threshold and gives the fan back itself when it ends. */
    if(atomic_exchange(&g_release_req, 0)) release_owed = 1;      /* the settings took the fixed threshold away (ps5tm_fan_pin_from_config) */
    if(release_owed) {
      if(automatic || atomic_load(&g_manual_threshold_c) > 0) release_owed = 0;
      else if(!st_running && !ps5tm_fanguard_holding()) {
        int eno = 0;
        if(ps5tm_platform_set_fan_threshold(PS5TM_NEUTRAL_THRESHOLD_C, &eno) == 0) {
          release_owed = guard_rewrite();      /* the guard stepped in meanwhile: its value is back, and the console is still owed its own */
          last_applied = 0;
          PS5TM_INFO("fan_released_late", "Die Konsole hat ihre eigene Lüftereinstellung (%d °C) zurück und regelt den Lüfter wieder selbst.",
                     PS5TM_NEUTRAL_THRESHOLD_C);
        }
      }
    }

    /* ---- fan self-test (ps5tm_fan_selftest_start) ----
       While it runs the threshold below is forced; the regulation itself goes on unchanged behind it and takes over
       again at the end, from a clean start. */
    {
      pthread_mutex_lock(&g_st_lock);
      int st_state = g_st.state;
      pthread_mutex_unlock(&g_st_lock);

      if(st_state == 1 && !st_running) {
        const char *refuse = selftest_refusal(hottest, ps5tm_platform_fan_available(), s.fan_duty_valid, safety_active,
                                              automatic, (int)cfg.target_temp_c);
        pthread_mutex_lock(&g_st_lock);
        if(g_st_abort) {
          selftest_end_locked(3, "Abgebrochen.");
        } else if(refuse) {
          selftest_end_locked(4, refuse);
        } else {
          st_running   = 1;
          st_auto      = automatic;
          st_t0        = now;
          st_blind     = 0;
          st_threshold = hottest - SELFTEST_GAP_C;
          if(st_threshold < SELFTEST_HW_MIN_C) st_threshold = SELFTEST_HW_MIN_C;
          g_st.state        = 2;
          g_st.verdict      = 0;
          g_st.why[0]       = 0;
          g_st.baseline_pct = s.fan_duty_pct;
          g_st.peak_pct     = s.fan_duty_pct;
          g_st.rise_pct     = 0;
          g_st.threshold_c  = st_threshold;
          g_st.hottest_c    = hottest;
          g_st.elapsed_s    = 0;
          g_st.nsamples     = 0;
        }
        int ended = (g_st.state == 3), vd = g_st.verdict;
        pthread_mutex_unlock(&g_st_lock);
        if(st_running)
          PS5TM_INFO("fan_selftest_start", "Lüftertest: Schwelle %d °C bei %d °C, Ausgangsdrehzahl %d %%.",
                     st_threshold, hottest, s.fan_duty_pct);
        else if(ended)
          PS5TM_INFO("fan_selftest_done", "Lüftertest nicht gestartet (Ergebnis %d).", vd);
      }

      if(st_running) {
        int verdict = 0, el = 0, base = 0, peak = 0;
        const char *why = NULL;
        pthread_mutex_lock(&g_st_lock);
        el = (int)((now - st_t0) / 1000ull);
        g_st.elapsed_s = el;
        if(s.fan_duty_valid) {
          st_blind = 0;
          if(g_st.nsamples < PS5TM_SELFTEST_SAMPLES) g_st.samples[g_st.nsamples++] = s.fan_duty_pct;
          if(s.fan_duty_pct > g_st.peak_pct) g_st.peak_pct = s.fan_duty_pct;
        } else {
          st_blind++;
        }
        g_st.rise_pct = g_st.peak_pct - g_st.baseline_pct;
        if(g_st_abort)                                          { verdict = 3; why = "Abgebrochen."; }
        else if(automatic != st_auto)                           { verdict = 3; why = "Die Betriebsart wurde gewechselt."; }
        else if(safety_active || hottest > SELFTEST_MAX_START_C + 8) { verdict = 3; why = "Die Konsole ist zu warm geworden."; }
        else if(st_blind >= 5)                                  { verdict = 3; why = "Die Drehzahl ließ sich nicht mehr lesen."; }
        else if(g_st.rise_pct >= SELFTEST_RISE_PCT && el >= SELFTEST_MIN_S) verdict = 1;
        else if(el >= SELFTEST_LIMIT_S)                         verdict = 2;
        base = g_st.baseline_pct;
        peak = g_st.peak_pct;
        if(verdict) selftest_end_locked(verdict, why);
        pthread_mutex_unlock(&g_st_lock);

        if(verdict) {
          st_running = 0;
          PS5TM_INFO("fan_selftest_done", "Lüftertest beendet (Ergebnis %d): Drehzahl %d %% → höchstens %d %% in %d s.",
                     verdict, base, peak, el);
          /* Back to normal from a clean start: the regulation would otherwise find the test threshold as its last
             value and walk away from it in small steps, with the fan loud meanwhile. */
          if(automatic) {
            desired_duty = 0;
            duty_ema_x10 = -1;
            last_servo_ms = 0;
          } else if(atomic_load(&g_manual_threshold_c) <= 0) {
            int eno = 0;
            if(ps5tm_platform_set_fan_threshold(PS5TM_NEUTRAL_THRESHOLD_C, &eno) != 0) release_owed = 1;   /* tried again on the next passes */
          }
          last_applied = 0;
        }
      }
    }

    /* ---- comfort controller: only every control_interval_s ---- */
    if(automatic && avg_c100 >= 0) {
      if(desired_duty < 0) {
        /* Start from whatever the fan is already doing so the first cycle
           cannot produce an audible jump. */
        desired_duty = (measured >= 0) ? measured : 20;
      }
      if(blind) {
        /* No temperature to steer by, so the controller does not steer: its
           average is a memory and its step logic would act on it. The fan is
           held at no less than BLIND_MIN_DUTY_PCT instead — clearly audible,
           but well short of the full speed of the safety ramp — and the servo
           below is allowed to add cooling to get there. When readings return
           the controller continues from this value at its normal pace. */
        if(desired_duty < BLIND_MIN_DUTY_PCT) desired_duty = BLIND_MIN_DUTY_PCT;
      } else if(now - last_control_ms >=
                (uint64_t)cfg.control_interval_s * 1000) {
        int was_safety = safety_active;
        /* "Nothing more to give": the threshold is already parked at its
           maximum and the fan is turning faster than we are asking for. */
        int at_min = (last_applied >= rest_threshold_c(&cfg)) &&
                     (measured >= 0) && (measured >= desired_duty);
        int lead_c100 = 0;
        if((int)cfg.target_temp_c >= LEAD_MIN_TARGET_C && avg_hist_n > LEAD_SPAN_S) {
          int old    = avg_hist[(avg_hist_n - 1 - LEAD_SPAN_S) % (LEAD_SPAN_S + 1)];
          int per_s  = (avg_c100 - old) / LEAD_SPAN_S;                 /* hundredths of a degree per second */
          if(per_s > LEAD_DEADZONE_C100_PER_S) {
            lead_c100 = (per_s - LEAD_DEADZONE_C100_PER_S) * LEAD_HORIZON_S;
            if(lead_c100 > LEAD_MAX_C100) lead_c100 = LEAD_MAX_C100;
          }
        }
        lead_last_c100 = lead_c100;
        if(lead_c100 > lead_peak_c100) lead_peak_c100 = lead_c100;
        desired_duty = comfort_step(desired_duty, avg_c100, trend_c100,
                                    &cfg, now, &last_down_ms, &safety_active,
                                    at_min, measured, lead_c100);
        last_control_ms = now;
#ifdef PS5TM_HOST_TEST
        g_sim_wish = desired_duty;               /* the simulation's trace shows what the controller asks for */
#endif

        if(safety_active && !safety_logged) {
          safety_logged = 1;
          PS5TM_WARN("safety_mode",
                     "Sicherheitsgrenze erreicht (%d.%d °C >= %u °C) – "
                     "Komfortregeln ausgesetzt, Lüfter wird hochgefahren.",
                     avg_c100 / 100, (avg_c100 % 100) / 10, cfg.safety_temp_c);
        } else if(was_safety && !safety_active) {
          safety_logged = 0;
          PS5TM_INFO("safety_mode_left",
                     "Temperatur wieder im Normalbereich – sanfte Regelung "
                     "aktiv.");
        }
      }
    }

    /* ---- duty servo: translate the wish into a threshold ---- */
    int desired_threshold = 0;   /* 0 = leave the fan alone */

    if(automatic && avg_c100 >= 0) {
      if(desired_duty <= SERVO_IDLE_DUTY_PCT) {
        desired_threshold = rest_threshold_c(&cfg);
      } else if(last_applied <= 0) {
        /* The first threshold of a run (start, the guard letting go, back from observing). The duty mapping alone is anchored at 80 °C
           and does not look at the chip: a hot one got a threshold far below its temperature, and the fan ran at full speed for some
           20 s although the wish was what it already did (audit 30.11.2026). So the feed-forward model, relative to the hottest
           sensor, where it asks for less cooling; never above the rest threshold. */
        int th = ps5tm_fan_duty_to_threshold(desired_duty);
        /* not when cooling is what is wanted (safety, held safety speed, blind, at or over the limit): there the duty mapping's low
           threshold gives full cooling at once, the model a few kelvin under the die and the servo's walk down (review 30.11.2026) */
        if(hottest >= 0 && !safety_active && !blind && g_safety_hold == 0 && avg_c100 < (int)cfg.safety_temp_c * 100) {
          int above = desired_duty - (ff_floor >= 0 ? ff_floor : CURVE_FLOOR_PCT);
          if(above < 0) above = 0;
          const int ffth = hottest - (above * 10 + ff_gain / 2) / ff_gain;
          if(ffth > th) th = ffth;
        }
        if(th > rest_threshold_c(&cfg)) th = rest_threshold_c(&cfg);
        desired_threshold = th;
      } else if(measured < 0) {
        /* Nothing to correct against: the fan-speed register does not answer
           (a firmware without the call, or one that stopped). Holding the last
           threshold would freeze the loop for good — the safety path included,
           which could then never lower it. The wish is mapped straight onto a
           threshold instead, which the servo normally only uses to seed. It
           is a rougher figure than the servo's, and a working loop would
           correct it; here it is the best there is. */
        desired_threshold = ps5tm_fan_duty_to_threshold(desired_duty);
      } else if(blind && desired_duty < measured) {
        /* Blind, and the fan already runs faster than the floor asks for —
           the firmware is reacting to a heat the sensors no longer report.
           Leave it: while the temperature is unknown, cooling may only grow. */
        desired_threshold = last_applied;
      } else if(now - last_servo_ms >= (uint64_t)((safety_active || blind) ? SERVO_URGENT_INTERVAL_SEC : SERVO_INTERVAL_SEC) * 1000) {
        int allow_more = avg_c100 >
                         target_c100(&cfg) -
                         CURVE_LEAD_C100;     /* the gentle part of the curve begins under the target */
        desired_threshold = servo_step(last_applied, desired_duty, measured,
                                       allow_more || safety_active || blind, safety_active || blind);
      } else {
        desired_threshold = last_applied;
      }
    } else if(!automatic) {
      int pinned = atomic_load(&g_manual_threshold_c);
      desired_threshold = pinned > 0 ? pinned : 0;
    }

    /* Feed-forward: the threshold follows the wish at once instead of being walked there by
       the servo, which then only trims. Measured 26.10.2026 on the Pro: the firmware gives
       about 5.6 % of speed per degree between temperature and threshold above its floor
       (1.5 K -> 43 %, 5 K -> 61 %, 7 K -> 72 % from 33 %), and answers within a second. The
       floor is what the fan does while the threshold sits above the temperature. The model
       is for that first jump out of rest only: applied again while the fan was drifting a few
       percent under the wish it threw the speed from 65 % to 83 % (measured, same day) —
       from there the servo trims. It only ever adds cooling; taking it away stays with the servo and the rest value. */
    if(automatic && avg_c100 >= 0 && !blind && measured >= 0 && hottest > 0) {
      int still = ff_prev >= 0 && measured - ff_prev <= 1 && ff_prev - measured <= 1;
      ff_prev = measured;

      /* The floor is learned only from a fan that has held still for four passes with the threshold above the
         temperature. A fan still spinning down from a load, or one the firmware is lifting for another reason, is
         not at its floor, and taking it for one would make every later jump too small. */
      if(last_applied > hottest) {
        ff_rest_n = still ? ff_rest_n + 1 : 0;
        if(ff_rest_n >= 4) ff_floor = measured;
      } else {
        ff_rest_n = 0;
      }

      /* What the last jump actually gave: once the fan has settled on it (threshold untouched by the servo, speed
         still), the speed above the floor per kelvin of gap is this console's own figure. The Pro's 5.6 % per kelvin
         is where it starts; the firmware's answer depends on which of its sensors leads, so it is measured, not
         assumed, and moved only half-way each time. */
      if(ff_jump_ms) {
        if(last_applied != ff_jump_th || now - ff_jump_ms > 12000ull) {
          ff_jump_ms = 0;
        } else if(now - ff_jump_ms >= 4000ull && still && ff_floor >= 0) {
          int gap = hottest - last_applied;
          if(gap >= 2 && measured > ff_floor) {
            int g = ((measured - ff_floor) * 10 + gap / 2) / gap;
            if(g < 30) g = 30;
            if(g > 100) g = 100;
            int ng = (ff_gain + g + 1) / 2;
            if(ng != ff_gain) { ff_gain = ng; fanmodel_save(ff_gain); }
          }
          ff_jump_ms = 0;
        }
      }

      if(ff_floor >= 0 && last_applied >= hottest && desired_duty > SERVO_IDLE_DUTY_PCT && desired_duty > ff_floor &&
         desired_duty > measured + SERVO_TOLERANCE_PCT) {
        /* The first jump aims a little under the wish (FF_JUMP_DAMP_PCT): the console's answer overshoots (16.11.2026: wish 31 %, fan 37 % after the
           jump), and the servo, which no longer corrects an error under 7 %, would leave that surplus standing. */
        int above = desired_duty - ff_floor - FF_JUMP_DAMP_PCT;
        if(above < 1) above = 1;
        int th = hottest - (above * 10 + ff_gain / 2) / ff_gain;
        if(th < PS5TM_THRESHOLD_MIN_C) th = PS5TM_THRESHOLD_MIN_C;
        if(desired_threshold <= 0 || th < desired_threshold) {
          desired_threshold = th;
          ff_jump_ms = now;
          ff_jump_th = th;
        }
      }
    } else {
      ff_prev = -1;
      ff_rest_n = 0;
      ff_jump_ms = 0;
    }

    if(st_running) desired_threshold = st_threshold;      /* the self-test owns the threshold for now */

    /* Ask the controller what it is really holding.
     *
     * This is the difference between knowing and assuming. The firmware drops
     * our setting at every change of state — not only when a game launches
     * but when it ends and on the way into and out of rest mode; measured on
     * 24.09.2026, eleven times in 74 minutes, always to 91 °C. The old answer
     * was to rewrite it every 15 s whether or not anything had changed —
     * which meant up to 15 seconds on the console's own value, and no way to
     * tell that it had ever happened. Now the override is seen, corrected
     * within two seconds and said out loud.
     *
     * Reading before deciding also removes the pointless writes: when nothing
     * has touched the register, nothing is sent. */
    if(now - last_readback_ms >= (uint64_t)(readback_ok ? WATCHDOG_INTERVAL_SEC
                                                         : READBACK_RETRY_SEC)
                                 * 1000) {
      unsigned char blk[PS5TM_ICC_FAN_CONFIG_SIZE];
      int rb_eno = 0;
      int rb_ok = ps5tm_platform_read_fan_config(blk, &rb_eno) == 0;
      /* a value no threshold can have (a firmware that answers the call but leaves the buffer as it was) is a failed read, not an
         override every 2 s (audit 30.11.2026) */
      if(rb_ok && (blk[PS5TM_ICC_FAN_TARGET_OFFSET] < 30 || blk[PS5TM_ICC_FAN_TARGET_OFFSET] > PS5TM_NEUTRAL_THRESHOLD_C)) {
        rb_ok  = 0;
        rb_eno = EINVAL;
      }
      if(rb_ok) {
        observed_c     = blk[PS5TM_ICC_FAN_TARGET_OFFSET];
        readback_fails = 0;
        if(!readback_ok) {
          readback_ok = 1;
          PS5TM_INFO("fan_readback_restored",
                     "Die Lüftersteuerung lässt sich wieder auslesen – der "
                     "Wächter ist wieder aktiv.");
        }
      } else if(readback_ok && ++readback_fails >= READBACK_FAIL_LATCH) {
        /* Not once but several times in a row. That is what a firmware
           without the command looks like — and also a controller that is
           unreachable for a while, which is why this is retried below rather
           than given up for the rest of the run. Until it answers again the
           setting is simply re-sent periodically. A single failed read keeps
           the last value seen: it says nothing about what the controller
           holds now, and the dashboard should not flicker for it. */
        readback_ok = 0;
        observed_c  = -1;
        PS5TM_INFO("fan_readback_unavailable",
                   "Lüftersteuerung %d-mal hintereinander nicht lesbar (Fehler "
                   "%d: %s) – bis es wieder klappt, wird die Schwelle alle %u s "
                   "neu gesendet; neuer Leseversuch alle %d s.",
                   READBACK_FAIL_LATCH, rb_eno, strerror(rb_eno),
                   cfg.fan_reapply_sec, READBACK_RETRY_SEC);
      }
      last_readback_ms = now;
    }

    if(desired_threshold > 0) {
      int changed = (desired_threshold != last_applied);

      /* Somebody else moved it. `last_applied` is what we last wrote
         successfully, so a difference can only have come from outside. */
      int overridden = (readback_ok && observed_c >= 0 && last_applied > 0 &&
                        observed_c != last_applied && observed_c != desired_threshold &&
                        !ps5tm_fanguard_holding());   /* the guard's write, or a pin set over HTTP just now (audit 30.11.2026) */

      if(overridden) {
        override_count++;
        last_override_c = observed_c;
        if(now - last_override_log >= (uint64_t)OVERRIDE_LOG_GAP_SEC * 1000) {
          last_override_log = now;
          PS5TM_INFO("fan_threshold_overridden",
                     "Die Konsole hat die Lüftereinstellung auf %d °C "
                     "gesetzt — das tut sie bei jedem Wechsel, etwa beim "
                     "Starten oder Beenden eines Spiels und beim Ruhemodus. "
                     "Zurückgestellt auf %d °C. Bisher %u mal.",
                     observed_c, desired_threshold, override_count);
        }
      }

      /* Without the readback there is nothing to compare against, so the old
         periodic rewrite stands in for it. */
      int refresh = readback_ok
                      ? overridden
                      : (now - last_apply_ms) >=
                        (uint64_t)cfg.fan_reapply_sec * 1000;

      /* A pass that hung while the guard took over must not write its stale value once it wakes up. */
      if((changed || last_applied == 0 || refresh) && !ps5tm_fanguard_holding()) {
        int eno = 0;
        if(ps5tm_platform_set_fan_threshold(desired_threshold, &eno) == 0) {
          guard_rewrite();                     /* the guard may have stepped in between the question above and this write */
          if(changed) last_servo_ms = now;

          int spread = desired_threshold > logged_threshold
                         ? desired_threshold - logged_threshold
                         : logged_threshold - desired_threshold;
          if(changed &&
             (logged_threshold == 0 ||
              (spread >= LOG_MIN_DELTA_C &&
               now - last_log_ms >= (uint64_t)LOG_MIN_GAP_SEC * 1000))) {
            PS5TM_INFO("fan_threshold_applied",
                       "An die Konsole übergeben: %d °C – Durchschnitt "
                       "%d.%d °C, Tendenz %+d, gewünschte Drehzahl %d%%, "
                       "tatsächliche %d%%.",
                       desired_threshold, avg_c100 / 100,
                       (avg_c100 % 100) / 10, trend_c100,
                       desired_duty < 0 ? 0 : desired_duty,
                       measured < 0 ? 0 : measured);
            logged_threshold = desired_threshold;
            last_log_ms      = now;
          }

          last_applied     = desired_threshold;
          atomic_store(&g_wrote_any, 1);
          last_apply_ms    = now;
          fan_error_logged = 0;

          /* The reading is now stale by definition — we just wrote over it.
             Without this the next pass, a second later, would compare the
             fresh `last_applied` against the value we have already corrected
             and count the same override again, once per second, until the
             next readback caught up. */
          observed_c = desired_threshold;
        } else if(!fan_error_logged) {
          fan_error_logged = 1;
          PS5TM_ERROR("icc_fan_ioctl_failed", "%s",
                      ps5tm_platform_fan_message());
        }
      }
    }

    /* What the console does by itself: only while there is nothing for the fan to do — the temperature is clearly under the
       target and far enough below the threshold that the firmware adds no speed of its own — and the speed is read. Whether
       the threshold sits at its rest position does not matter (on the console it ends up at 91 because the floor is above
       the wish, in the host model it stays near 75), and neither does the wish of the regulation: at rest it follows the
       measured floor (see comfort_step), it is not 0. */
    if(automatic && !st_running && !safety_active && s.fan_duty_valid && hottest >= 0 && avg_c100 >= 0 &&
       avg_c100 + 300 <= target_c100(&cfg) && last_applied > 0 && last_applied - hottest >= FLOOR_MIN_GAP_C)
      floor_feed(&floor_t[in_game ? 1 : 0], s.fan_duty_pct);

    ps5tm_history_tick(s.cpu_c, s.cpu_valid, s.soc_c, s.soc_valid,
                       s.fan_duty_pct, s.fan_duty_valid,
                       (int)cfg.target_temp_c);
    ps5tm_fantrace_add(s.cpu_valid ? s.cpu_c : -1, s.soc_valid ? s.soc_c : -1, avg_c100, automatic ? desired_duty : -1,
                       s.fan_duty_valid ? s.fan_duty_pct * 10 : -1, last_applied, (int)cfg.target_temp_c, (int)cfg.profile, in_game,
                       safety_active, automatic);

    pthread_mutex_lock(&g_snapshot_lock);
    g_snapshot.sensors             = s;
    g_snapshot.sampled_at_ms       = wall;     /* a wall-clock time: the status JSON (chart, "Zeitpunkt") and playtime.c compare it with the wall clock */
    g_snapshot.applied_threshold_c = last_applied;
    g_snapshot.observed_threshold_c = readback_ok ? observed_c : -1;
    g_snapshot.readback_available   = readback_ok;
    g_snapshot.override_count       = override_count;
    g_snapshot.last_override_c      = last_override_c;
    g_snapshot.target_duty_pct     = automatic
                                       ? (desired_duty < 0 ? 0 : desired_duty)
                                       : (last_applied > 0
                                            ? ps5tm_fan_threshold_to_duty(last_applied)
                                            : 0);
    g_snapshot.automatic           = automatic;
    g_snapshot.fan_available       = ps5tm_platform_fan_available();
    g_snapshot.warning_cpu         = warn_cpu;
    g_snapshot.warning_soc         = warn_soc;
    g_snapshot.avg_temp_c10        = (avg_c100 < 0) ? -1 : (avg_c100 + 5) / 10;
    g_snapshot.trend_c100          = trend_c100;
    g_snapshot.safety_active       = safety_active;
    g_snapshot.samples             = (int)ring.count;
    g_snapshot.effective_target_c  = (int)cfg.target_temp_c;
    g_snapshot.warning_active      = warning_active;
    g_snapshot.warning_since_ms    = g_warning_since_wall;   /* exported as wall-clock time, like sampled_at_ms */
    g_snapshot.warning_countdown_s = warning_left_s;
    g_snapshot.lightbar_enabled    = cfg.lightbar_enabled ? 1 : 0;
    g_snapshot.lightbar_supported  = ps5tm_pad_lightbar_supported();
    g_snapshot.lightbar_state      = safety_active ? 2 : lightbar_state;
    g_snapshot.night_active        = night_now;
    g_snapshot.effective_profile   = (int)cfg.profile;
    g_snapshot.rule_active         = g_rule_active;
    g_snapshot.floor_idle_pct      = floor_value(&floor_t[0]);
    g_snapshot.floor_game_pct      = floor_value(&floor_t[1]);
    g_snapshot.model_gain_x10      = ff_gain;
    g_snapshot.model_floor_pct     = ff_floor;
    g_snapshot.floor_pct           = in_game ? g_snapshot.floor_game_pct : g_snapshot.floor_idle_pct;
    g_snapshot.lead_c100           = automatic ? lead_last_c100 : 0;
    g_snapshot.lead_max_c100       = lead_peak_c100;
    pthread_mutex_unlock(&g_snapshot_lock);
    ps5tm_fanguard_publish((int)cfg.safety_temp_c);
    ps5tm_fanguard_overheat_from_config();

    sleep(1);
  }
  return NULL;
}


int
ps5tm_fan_init(void) {
  if(atomic_exchange(&g_started, 1)) return 0;

  ps5tm_config_lock();
  int seed      = (int)g_config.fan_threshold_c;
  int automatic = (g_config.mode == PS5TM_MODE_AUTOMATIC);
  int pin_own   = g_config.fan_threshold_pinned != 0;
  unsigned target   = g_config.target_temp_c;
  unsigned dead     = g_config.deadband_c;
  unsigned interval = g_config.control_interval_s;
  unsigned window   = g_config.average_window_s;
  ps5tm_config_unlock();

  /* Read the controller before this run writes a single byte to it.
   *
   * ⚠ That is NOT the same as reading the factory value, and the first console
   * run proved it. Measured on FW 12.00, 07.09.2026: the block came back with
   * byte 5 = 0x50 = 80 °C, while this app's stored manual threshold is 65 —
   * so 80 was not ours to seed. It is what the *previous* instance left
   * behind, the top of the range our own controller drives to. The firmware
   * keeps whatever was last written until its next change of state resets it
   * — a game starting or ending, rest mode in either direction — so "before
   * we write" only means "before *this* process writes".
   *
   * The console's own untouched value is therefore only readable here after a
   * reboot, before the app has ever run in that session. Worth doing once.
   * 24.09.2026: the first read said 91 °C — the firmware's own value, but
   * left by a game played earlier that evening, not by the boot, so the
   * reboot test is still outstanding.
   *
   * The same measurement is what makes the call trustworthy: a constant or a
   * stale buffer would not have happened to contain exactly the value the
   * previous run had been applying, and 80 differs from the 65 this process
   * was about to write. The block reflects the live register.
   *
   * Diagnosis only: the reading is logged in full and nothing is decided from
   * it. Acting on it — confirming writes, restoring the original on shutdown —
   * comes once the byte layout beyond offset 5 is understood. As far as that
   * goes, 24.09.2026 settled it: 881 samples across a 37–48 °C swing and fan
   * speeds from 20 to 34 %, and only byte 5 ever moved. The rest are
   * settings, not readings. */
  {
    unsigned char cfg[PS5TM_ICC_FAN_CONFIG_SIZE];
    int cfg_eno = 0;
    if(ps5tm_platform_read_fan_config(cfg, &cfg_eno) == 0) {
      char hex[PS5TM_ICC_FAN_CONFIG_SIZE * 3 + 1];
      size_t o = 0;
      for(unsigned i = 0; i < PS5TM_ICC_FAN_CONFIG_SIZE; i++)
        o += (size_t)snprintf(hex + o, sizeof(hex) - o, "%s%02X",
                              i ? " " : "", cfg[i]);
      PS5TM_INFO("icc_fan_config_read",
                 "Lüftersteuerung ausgelesen: sie hält gerade %u °C als "
                 "Schwelle. Nach einem Neustart der Konsole ist das der Wert "
                 "der Konsole selbst, sonst der, den die letzte Ausführung "
                 "dieser App hinterlassen hat. Vollständige Antwort: %s",
                 (unsigned)cfg[PS5TM_ICC_FAN_TARGET_OFFSET], hex);
    } else {
      /* Not an error: the command may simply not exist on this firmware, and
         that is a useful answer too. Everything below carries on unchanged. */
      PS5TM_INFO("icc_fan_config_unavailable",
                 "Die Lüftersteuerung gibt ihre eigene Einstellung nicht "
                 "heraus (Fehler %d: %s). Die Regelung arbeitet wie bisher "
                 "ohne Rückmeldung des Sollwerts.",
                 cfg_eno, strerror(cfg_eno));
    }
  }

  /* Probe the controller once so the UI can report the adapter state before
     the first regulation cycle is due. */
  int eno = 0;
  /* Observe mode without a threshold of the person's own: the console keeps its own setting, as when the automatic is switched off
     at run time. Before 24.11.2026 the start pinned the stored value (65 from the factory) even so: one setting, two fan states. */
  if(!automatic && !pin_own) seed = PS5TM_NEUTRAL_THRESHOLD_C;
  /* Automatic: the console's own value until the first pass sets one from the temperature. The stored pin of the observe mode (65 from
     the factory, 45 at the least) made the fan race on a cool console for the first seconds (audit 30.11.2026). */
  if(automatic) seed = PS5TM_NEUTRAL_THRESHOLD_C;
  if(ps5tm_platform_set_fan_threshold(seed, &eno) == 0) {
    atomic_store(&g_wrote_any, 1);
    if(!automatic && pin_own) atomic_store(&g_manual_threshold_c, seed);
    PS5TM_INFO("fan_adapter_ready", "Lüftersteuerung bereit.");
  } else {
    PS5TM_ERROR("icc_fan_ioctl_failed", "%s", ps5tm_platform_fan_message());
  }

  /* The helper that puts warnings on the screen (see warn_post). Started first,
     and only once however often this function is tried. If it cannot be
     started the warnings stay in the log: the fan thread must not call into
     the shell itself, so there is no other way to show them. */
  if(!atomic_load(&g_warn_helper)) {
    pthread_t wt;
    pthread_attr_t wattr;
    pthread_attr_init(&wattr);
    pthread_attr_setdetachstate(&wattr, PTHREAD_CREATE_DETACHED);
    int wrc = pthread_create(&wt, &wattr, warn_worker, NULL);
    pthread_attr_destroy(&wattr);
    if(wrc == 0)
      atomic_store(&g_warn_helper, 1);
    else
      PS5TM_WARN("warn_thread_failed",
                 "Der Hilfsthread für Temperaturwarnungen ließ sich nicht "
                 "starten (Fehler %d: %s) – Warnungen erscheinen nur im "
                 "Protokoll.", wrc, strerror(wrc));
  }

  pthread_t t;
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  int rc = pthread_create(&t, &attr, fan_worker, NULL);
  pthread_attr_destroy(&attr);

  if(rc != 0) {
    /* Without this check the log below announced a controller that did not
       exist, and g_started kept any later call from making one. Nothing is
       left marked as started, so the caller may simply try again. */
    atomic_store(&g_started, 0);
    PS5TM_ERROR("fan_worker_failed",
                "Der Regelthread ließ sich nicht starten (Fehler %d: %s) – "
                "die Lüftersteuerung läuft NICHT, der Lüfter bleibt bei der "
                "zuletzt gesetzten Schwelle.", rc, strerror(rc));
    return -1;
  }

  PS5TM_INFO("fan_worker_started",
             "Automatik läuft – Zieltemperatur %u °C ±%u, Messung jede "
             "Sekunde, Nachregeln alle %u s, geglättet über %u s.",
             target, dead, interval, window);
#ifdef PS5TM_LEAD_MIN_TARGET_C
  PS5TM_WARN("lead_test_build", "TESTBAU: Der Vorhalt gilt schon ab Ziel %d °C (Auslieferung: 85 °C).", LEAD_MIN_TARGET_C);
#endif
  return 0;
}
