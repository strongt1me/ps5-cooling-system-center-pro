/* REST surface consumed by the bundled web UI, under /api/v1. */

#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "third_party/libdeflate/libdeflate.h"
#include "ps4m.h"
#include "ioerr.h"
#include "ps5tm.h"
#include "emustore.h"
#include "selfupdate.h"
#include "titleid.h"
#include "webfull.h"
#include "third_party/cJSON.h"

#define JB(v) ((v) ? "true" : "false")

/* Tile state is cached: the dashboard polls once per second and probing the
   installer on every tick would be wasteful. */
static ps5tm_tile_state_t g_tile_state = PS5TM_TILE_UNKNOWN;
static char               g_tile_message[256] = "Kachelstatus wird geprüft.";
static pthread_mutex_t    g_tile_lock = PTHREAD_MUTEX_INITIALIZER;


void
ps5tm_api_tile_refresh(void) {
  char msg[256];
  ps5tm_tile_state_t st = ps5tm_tile_query(msg, sizeof(msg));
  pthread_mutex_lock(&g_tile_lock);
  g_tile_state = st;
  snprintf(g_tile_message, sizeof(g_tile_message), "%s", msg);
  pthread_mutex_unlock(&g_tile_lock);
}


/* The address of this web interface, as the QR codes carry it (/api/v1/qr, the file manager's /api/v1/files/handoff). */
int
ps5tm_web_url(char *out, size_t n) {
  char ip[32];
  if(ps5tm_local_ip(ip, sizeof(ip)) != 0) return -1;
  ps5tm_config_lock();
  unsigned port = g_config.http_port;
  ps5tm_config_unlock();
  int k = snprintf(out, n, "http://%s:%u/", ip, port);
  return k > 0 && (size_t)k < n ? 0 : -1;
}


/* ------------------------------------------------------------------ helpers */

static void
json_escape(const char *in, char *out, size_t out_len) {
  size_t o = 0;
  for(size_t i = 0; in && in[i] && o + 7 < out_len; i++) {
    unsigned char c = (unsigned char)in[i];
    if(c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = (char)c; }
    else if(c == '\n')        { out[o++] = '\\'; out[o++] = 'n';     }
    else if(c == '\r')        { out[o++] = '\\'; out[o++] = 'r';     }
    else if(c == '\t')        { out[o++] = '\\'; out[o++] = 't';     }
    else if(c < 0x20)         { o += (size_t)snprintf(out + o, out_len - o,
                                                      "\\u%04x", c); }
    else                      { out[o++] = (char)c; }
  }
  out[o] = 0;
}

/* The id a game rule is stored under. Real title ids are four capitals and
   five digits, but homebrew and old dumps stray from that, so this only asks
   for what the rest of the code relies on: it fits the field and stays out of
   the way of the settings file and the JSON answers. */
static int
rule_id_ok(const char *s) {
  size_t n = s ? strlen(s) : 0;
  if(n == 0 || n >= sizeof(((ps5tm_game_rule_t *)0)->title_id)) return 0;
  for(size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)s[i];
    if(!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
         (c >= 'a' && c <= 'z') || c == '_' || c == '-')) return 0;
  }
  return 1;
}

/* ------------------------------------------------------------------- status */

/* ---------------------------------------------- telemetry (1.45.0) */

/* Logical CPUs and the game/system split, under an existing load object. */
static void
add_cpu_detail(cJSON *l, const ps5tm_sensors_t *s) {
  cJSON *cpus = cJSON_AddArrayToObject(l, "cpus");
  for(int i = 0; i < s->cpu_count && i < PS5TM_MAX_CPUS; i++)
    cJSON_AddItemToArray(cpus, cJSON_CreateNumber(s->cpu_pct[i]));
  cJSON_AddNumberToObject(l, "system_cpu_mask", s->system_cpu_mask);
  if(s->game_load_valid)
    cJSON_AddNumberToObject(l, "game_pct", s->game_load_pct);
  if(s->system_load_valid)
    cJSON_AddNumberToObject(l, "system_pct", s->system_load_pct);
}

/* Live clocks, as opposed to the power-mode table under "clocks". */
static void
add_live_clocks(cJSON *l, const ps5tm_sensors_t *s) {
  const ps5tm_live_clocks_t *c = &s->live_clocks;
  if(!c->valid && !c->cores_valid) return;
  cJSON *k = cJSON_AddObjectToObject(l, "live_clocks");
  if(c->valid) {
    cJSON_AddNumberToObject(k, "gfx_mhz", c->gfx_mhz);
    if(c->gfx_limit_mhz) cJSON_AddNumberToObject(k, "gfx_limit_mhz", c->gfx_limit_mhz);
    if(c->uclk_mhz)      cJSON_AddNumberToObject(k, "mem_mhz",       c->uclk_mhz);
    if(c->fclk_mhz)      cJSON_AddNumberToObject(k, "fabric_mhz",    c->fclk_mhz);
    cJSON *d = cJSON_AddArrayToObject(k, "domains");
    for(int i = 0; i < PS5TM_SOC_CLOCK_DOMAINS; i++)
      cJSON_AddItemToArray(d, cJSON_CreateNumber(c->domain[i]));
  }
  if(c->cores_valid) {
    cJSON *cores = cJSON_AddArrayToObject(k, "core_mhz");
    for(int i = 0; i < PS5TM_MAX_CORES; i++)
      cJSON_AddItemToArray(cores, cJSON_CreateNumber(c->core_mhz[i]));
  }
  cJSON_AddNumberToObject(k, "age_s",
    c->sampled_ms ? (double)((ps5tm_mono_ms() - c->sampled_ms) / 1000) : -1);
}

/* The power rails. Power, not utilisation: nothing on the PS5 counts GPU
   busy time, and a watt figure is what there honestly is. */
static void
add_power(cJSON *root, const ps5tm_sensors_t *s) {
  const ps5tm_power_t *p = &s->power;
  cJSON *o = cJSON_AddObjectToObject(root, "power");
  cJSON_AddBoolToObject(o, "valid", p->valid);
  if(!p->valid) return;
  /* a group whose rails report nothing at all (0 V, 0 A) is left out: not measured, not 0 W (the memory of the Slim, 30.11.2026) */
  const double tw = ps5tm_power_sum_w(p, 0, PS5TM_POWER_RAILS - 1), gw = ps5tm_power_sum_w(p, 0, 1), cw = ps5tm_power_sum_w(p, 2, 3),
               mw = ps5tm_power_sum_w(p, 4, 7);
  if(tw >= 0) cJSON_AddNumberToObject(o, "total_w", tw);
  if(gw >= 0) cJSON_AddNumberToObject(o, "gpu_w",   gw);
  if(cw >= 0) cJSON_AddNumberToObject(o, "cpu_w",   cw);
  if(mw >= 0) cJSON_AddNumberToObject(o, "mem_w",   mw);
  /* The CPU rails stood still for an hour on the PS5 Pro — see telemetry.c.
     live_w is what demonstrably moves: GPU and memory, plus the CPU rails
     only once they have proved to be a reading. total_w stays the plain sum
     of all eight, for anyone who wants it, but it is not a measurement. */
  cJSON_AddBoolToObject  (o, "cpu_live", p->cpu_live);
  cJSON_AddNumberToObject(o, "live_w",
    (gw > 0 ? gw : 0.0) + (mw > 0 ? mw : 0.0) + (p->cpu_live && cw > 0 ? cw : 0.0));
  cJSON *rails = cJSON_AddArrayToObject(o, "rails");
  for(int r = 0; r < PS5TM_POWER_RAILS; r++) {
    cJSON *e = cJSON_CreateObject();
    cJSON_AddStringToObject(e, "name", ps5tm_power_rail_name(r));
    cJSON_AddNumberToObject(e, "w", p->mw[r] / 1000.0);
    cJSON_AddNumberToObject(e, "v", p->mv[r] / 1000.0);
    cJSON_AddNumberToObject(e, "a", p->ma[r] / 1000.0);
    cJSON_AddItemToArray(rails, e);
  }
  /* Uninterpreted, see telemetry.c. */
  cJSON *aux = cJSON_AddObjectToObject(o, "aux");
  cJSON *b = cJSON_AddArrayToObject(aux, "bytes");
  for(int i = 0; i < 4; i++) cJSON_AddItemToArray(b, cJSON_CreateNumber(p->aux_c[i]));
  cJSON *w = cJSON_AddArrayToObject(aux, "words");
  for(int i = 0; i < 3; i++) cJSON_AddItemToArray(w, cJSON_CreateNumber(p->aux_word[i]));
  cJSON_AddNumberToObject(o, "age_s",
    p->sampled_ms ? (double)((ps5tm_mono_ms() - p->sampled_ms) / 1000) : -1);
}

static void
add_fps(cJSON *root, const ps5tm_sensors_t *s) {
  static const char *names[] = { "aus", "ok", "verweigert", "fehler", "kein Spiel" };
  const ps5tm_fps_t *f = &s->fps;
  ps5tm_config_lock();
  int enabled = (g_config.probe_mask & PS5TM_PROBE_FPS) != 0;
  ps5tm_config_unlock();

  cJSON *o = cJSON_AddObjectToObject(root, "fps");
  cJSON_AddBoolToObject(o, "enabled", enabled);
  cJSON_AddStringToObject(o, "state",
    (f->state >= 0 && f->state <= 4) ? names[f->state] : "aus");
  cJSON_AddBoolToObject(o, "valid", f->valid);
  if(f->valid) cJSON_AddNumberToObject(o, "fps", f->fps);
  cJSON_AddNumberToObject(o, "flips", (double)f->flips);
  if(f->last_errno) cJSON_AddNumberToObject(o, "errno", f->last_errno);
}


static void
handle_status(int fd) {
  ps5tm_snapshot_t snap;
  ps5tm_fan_snapshot(&snap);

  uint32_t fw = ps5tm_platform_firmware();
  int fw_ok   = ps5tm_platform_firmware_recognized(fw);

  pthread_mutex_lock(&g_tile_lock);
  ps5tm_tile_state_t tile_state = g_tile_state;
  char tile_msg[256];
  snprintf(tile_msg, sizeof(tile_msg), "%s", g_tile_message);
  pthread_mutex_unlock(&g_tile_lock);

  const char *sensors_adapter =
      (snap.sensors.cpu_valid || snap.sensors.soc_valid)
        ? PS5TM_ADAPTER_READY : PS5TM_ADAPTER_UNAVAILABLE;
  const char *fan_adapter =
      snap.fan_available ? PS5TM_ADAPTER_READY : PS5TM_ADAPTER_UNAVAILABLE;

  char sensors_msg[192];
  if(snap.sensors.cpu_valid || snap.sensors.soc_valid) {
    snprintf(sensors_msg, sizeof(sensors_msg), "Sensoren werden gelesen.");
  } else {
    snprintf(sensors_msg, sizeof(sensors_msg),
             "CPU-Temperatur konnte nicht sicher gelesen werden.");
  }

  const ps5tm_sensors_t *s = &snap.sensors;

  /* Channel 7 is called the graphics side only on the model it was measured
     on; elsewhere it stays one of the raw channels. */
  ps5tm_sysinfo_t sysinfo;
  ps5tm_sysinfo_get(&sysinfo);
  int gpu_known = ps5tm_sysinfo_gpu_channel_known(&sysinfo) && s->gpu_valid;

  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "ok", 1);
  cJSON_AddNumberToObject(root, "timestamp_ms",
      (double)(snap.sampled_at_ms ? snap.sampled_at_ms : ps5tm_now_ms()));

  /* ---- temperatures ---- */
  {
    cJSON *t = cJSON_AddObjectToObject(root, "temperatures");
    cJSON_AddNumberToObject(t, "cpu_c", s->cpu_c);
    cJSON_AddBoolToObject  (t, "cpu_valid", s->cpu_valid);
    cJSON_AddNumberToObject(t, "soc_c", s->soc_c);
    cJSON_AddBoolToObject  (t, "soc_valid", s->soc_valid);
    /* Since 1.45.1, in place of vrm_c and m2_c: channels 1 and 2 are
       neither a regulator nor the M.2 drive, see platform.c. */
    cJSON_AddNumberToObject(t, "gpu_c", gpu_known ? s->gpu_c : -1);
    cJSON_AddBoolToObject  (t, "gpu_valid", gpu_known);

    int hottest = -1;
    if(s->cpu_valid && s->cpu_c > hottest) hottest = s->cpu_c;
    if(s->soc_valid && s->soc_c > hottest) hottest = s->soc_c;
    cJSON_AddNumberToObject(t, "hottest_c", hottest);

    /* Only the channels that mean something to a reader are published. Since
     * 1.45.1 that is channel 7, and only on the model it was measured on.
     *
     * Channels 0-2 were published under names until then: "Hauptchip,
     * gedämpft", "Stromversorgung", "Zusatz-SSD". The measurement of 26 and
     * 27.09.2026 refuted all three (platform.c). They are raw channels again,
     * shown by /api/v1/channels and the diagnostics view.
     *
     * ⚠ An older comment here claimed channels 3-7 "track the named ones
     * closely". Measured on 01.08.2026, that holds at idle only; under load
     * the eight spread by 10.5 °C and no pair keeps a constant difference.
     * They are eight separate sensors. */
    cJSON *ch = cJSON_AddArrayToObject(t, "channels");
    if(gpu_known) {
      cJSON *e = cJSON_CreateObject();
      cJSON_AddNumberToObject(e, "channel", 7);
      cJSON_AddStringToObject(e, "label", "Grafikeinheit");
      cJSON_AddNumberToObject(e, "temp_c", s->gpu_c);
      cJSON_AddItemToArray(ch, e);
    }
  }

  /* ---- load ---- */
  {
    cJSON *l = cJSON_AddObjectToObject(root, "load");
    cJSON_AddNumberToObject(l, "cpu_pct", s->cpu_load_pct);
    cJSON_AddBoolToObject  (l, "cpu_valid", s->cpu_load_valid);
    cJSON_AddBoolToObject  (l, "gpu_valid", s->gpu_load_valid);

    /* Physical cores since 1.45.0 (the mean of each core's two logical
       CPUs); before, these were logical CPUs 0..7 under the wrong name. */
    cJSON *cores = cJSON_AddArrayToObject(l, "cores");
    for(int i = 0; i < s->core_count && i < PS5TM_MAX_CORES; i++)
      cJSON_AddItemToArray(cores, cJSON_CreateNumber(s->core_pct[i]));
    add_cpu_detail(l, s);
    add_live_clocks(l, s);

    if(s->cpu_mhz_valid) cJSON_AddNumberToObject(l, "cpu_mhz", (double)s->cpu_mhz);
    if(s->soc_power_valid)
      cJSON_AddNumberToObject(l, "soc_power_w", s->soc_power_w);
    /* Clock rates from the console's own power-state table: the per-core
       figures and the graphics clock, neither of which the syscalls provide.
       Event-driven, so the age goes with them. */
    {
      ps5tm_clocks_t ck;
      ps5tm_clocks_get(&ck);
      if(ck.valid) {
        cJSON *k = cJSON_AddObjectToObject(l, "clocks");
        cJSON *cores = cJSON_AddArrayToObject(k, "core_mhz");
        for(int i = 0; i < ck.core_count; i++)
          cJSON_AddItemToArray(cores, cJSON_CreateNumber(ck.core_mhz[i]));
        cJSON_AddNumberToObject(k, "gfx_mhz",    ck.gfx_mhz);
        cJSON_AddNumberToObject(k, "mem_mhz",    ck.mem_mhz);
        cJSON_AddNumberToObject(k, "fabric_mhz", ck.fabric_mhz);
        cJSON_AddBoolToObject  (k, "bapm",       ck.bapm_on);
        if(ck.pcie_gen[0]) cJSON_AddStringToObject(k, "pcie", ck.pcie_gen);
        /* the wall clock may have been set back since (network time): no age of 584 million years then */
        const uint64_t wall_now = ps5tm_now_ms();
        cJSON_AddNumberToObject(k, "age_s",
          ck.seen_ms ? (double)((wall_now > ck.seen_ms ? wall_now - ck.seen_ms : 0) / 1000) : -1);
      }
    }

    /* The raw value only. There used to be a label here — 0 "Normal",
     * 1 "Boost", 2 "Spiel" — taken from other payloads and never verified.
     * The console showed "Boost" at 800 MHz, which cannot both be true, and a
     * value of 4 has been seen as well, so the mapping covers less than it
     * claims. A wrong word is worse than no word: it invites decisions.
     *
     * The number stays, so the meaning can still be worked out later by
     * watching it under known conditions. It is deliberately not shown in the
     * UI — see app.js. */
    if(s->cpu_mode_valid)
      cJSON_AddNumberToObject(l, "cpu_mode", s->cpu_mode);
  }

  /* ---- power rails and frame rate (1.45.0) ---- */
  add_power(root, s);
  add_fps(root, s);

  /* ---- fan ---- */
  {
    cJSON *f = cJSON_AddObjectToObject(root, "fan");
    cJSON_AddNumberToObject(f, "threshold_c",       snap.applied_threshold_c);
    cJSON_AddNumberToObject(f, "target_duty_pct",   snap.target_duty_pct);
    cJSON_AddNumberToObject(f, "measured_duty_pct",   s->fan_duty_pct);
    /* Tenths of a percent with 0-1024 scaling (ShellCore convention):
       195 = 19.5 %, 1000 = 100.0 %.  Gives one decimal place of resolution
       so small PWM steps are visible without rounding to the same integer. */
    cJSON_AddNumberToObject(f, "measured_duty_pct10", s->fan_duty_pct10);
    cJSON_AddBoolToObject  (f, "measured_valid",      s->fan_duty_valid);
    cJSON_AddNumberToObject(f, "measured_duty_raw",   s->fan_duty_raw);

    /* Diagnostic bytes — content undocumented, captured to discover
       whether scratch or the direct ICC ioctl encode RPM or finer duty. */
    if(s->fan_duty_scratch_valid) {
      cJSON *sc = cJSON_AddArrayToObject(f, "duty_scratch_8");
      for(int i = 0; i < 8; i++)
        cJSON_AddItemToArray(sc, cJSON_CreateNumber(s->fan_duty_scratch[i]));
    }
    if(s->fan_icc_raw_valid == 1) {
      cJSON *ir = cJSON_AddArrayToObject(f, "icc_raw_6");
      for(int i = 0; i < 6; i++)
        cJSON_AddItemToArray(ir, cJSON_CreateNumber(s->fan_icc_raw[i]));
      /* Bytes 0-1 as uint16_le for easy comparison with measured_duty_raw */
      int icc_duty = (int)s->fan_icc_raw[0] | ((int)s->fan_icc_raw[1] << 8);
      cJSON_AddNumberToObject(f, "icc_raw_duty16", icc_duty);
    }

    cJSON_AddBoolToObject  (f, "automatic",         snap.automatic);
    cJSON_AddBoolToObject  (f, "available",         snap.fan_available);

    /* Read back from the controller rather than remembered from our own last
       write — the two differ exactly when the console has overruled us. */
    cJSON_AddBoolToObject  (f, "readback_available", snap.readback_available);
    if(snap.readback_available)
      cJSON_AddNumberToObject(f, "observed_threshold_c",
                              snap.observed_threshold_c);
    cJSON_AddNumberToObject(f, "override_count",   (double)snap.override_count);
    if(snap.override_count)
      cJSON_AddNumberToObject(f, "last_override_c", snap.last_override_c);

    /* The lowest speed the console holds by itself (learned while resting at the top): -1 while unknown. */
    cJSON_AddNumberToObject(f, "floor_pct",      snap.floor_pct);
    cJSON_AddNumberToObject(f, "floor_idle_pct", snap.floor_idle_pct);
    cJSON_AddNumberToObject(f, "floor_game_pct", snap.floor_game_pct);
    cJSON_AddNumberToObject(f, "model_gain_x10", snap.model_gain_x10);
    cJSON_AddNumberToObject(f, "model_floor_pct", snap.model_floor_pct);
  }

  /* ---- what the controller is thinking ---- */
  {
    ps5tm_config_lock();
    unsigned target  = g_config.target_temp_c;
    unsigned dead    = g_config.deadband_c;
    unsigned safety  = g_config.safety_temp_c;
    if(safety < target + 4) safety = target + 4;         /* the limit in force (fan.c): the stored one is the person's own */
    const char *prof = g_config.profile == PS5TM_PROFILE_COOL     ? "cool"
                     : g_config.profile == PS5TM_PROFILE_BALANCED ? "balanced"
                                                                  : "comfort";
    ps5tm_config_unlock();

    cJSON *c = cJSON_AddObjectToObject(root, "control");
    cJSON_AddNumberToObject(c, "target_temp_c", target);
    cJSON_AddNumberToObject(c, "deadband_c",    dead);
    cJSON_AddNumberToObject(c, "safety_temp_c", safety);
    cJSON_AddStringToObject(c, "profile",       prof);
    cJSON_AddNumberToObject(c, "avg_temp_c10",  snap.avg_temp_c10);
    cJSON_AddNumberToObject(c, "trend_c100",    snap.trend_c100);
    cJSON_AddBoolToObject  (c, "safety_active", snap.safety_active);
    cJSON_AddNumberToObject(c, "guard_state",   ps5tm_fanguard_state());   /* 0 idle, 1 over-temperature, 2 regulation silent */
    {
      /* The over-temperature shutdown (fanguard.c): its state for the banner, and the last shutdown it made. */
      ps5tm_overheat_t oh;
      ps5tm_fanguard_overheat_get(&oh);
      cJSON *o = cJSON_AddObjectToObject(c, "overheat");
      cJSON_AddBoolToObject  (o, "enabled",  oh.enabled != 0);
      cJSON_AddNumberToObject(o, "state",    oh.state);     /* 0 idle, 1 counting, 2 warning (last seconds), 3 shutting down */
      cJSON_AddNumberToObject(o, "rule",     oh.rule);      /* 0 none, 1 fast, 2 slow */
      cJSON_AddNumberToObject(o, "left_s",   oh.left_s);    /* seconds until the shutdown, -1 when nothing counts */
      cJSON_AddNumberToObject(o, "hot_c",    oh.hot_c);
      if(oh.last_valid) {
        cJSON *l = cJSON_AddObjectToObject(o, "last");
        cJSON_AddNumberToObject(l, "rule",    oh.last_rule);
        cJSON_AddNumberToObject(l, "hot_c",   oh.last_hot_c);
        cJSON_AddNumberToObject(l, "fan_pct", oh.last_fan_pct);
        cJSON_AddNumberToObject(l, "at_ms",   (double)oh.last_at_ms);
      }
    }
    cJSON_AddNumberToObject(c, "samples",       snap.samples);
    /* What the controller is really aiming at — a per-game rule may have
       replaced the configured target. */
    cJSON_AddNumberToObject(c, "effective_target_c", snap.effective_target_c);
    cJSON_AddBoolToObject  (c, "night_active",       snap.night_active);
    cJSON_AddNumberToObject(c, "lead_c10",           snap.lead_c100 / 10);       /* tenths of a degree read ahead */
    cJSON_AddNumberToObject(c, "lead_max_c10",       snap.lead_max_c100 / 10);
    char active_rule[16];
    ps5tm_fan_active_rule(active_rule, sizeof(active_rule));
    cJSON_AddStringToObject(c, "active_game_rule",   active_rule);
    cJSON_AddBoolToObject  (c, "warning_active", snap.warning_active != 0);
    cJSON_AddNumberToObject(c, "warning_since_ms",
                            (double)snap.warning_since_ms);
    cJSON_AddNumberToObject(c, "warning_countdown_s",
                            (double)snap.warning_countdown_s);

    cJSON *lb = cJSON_AddObjectToObject(c, "lightbar");
    cJSON_AddBoolToObject  (lb, "enabled",   snap.lightbar_enabled != 0);
    cJSON_AddBoolToObject  (lb, "supported", snap.lightbar_supported != 0);
    cJSON_AddNumberToObject(lb, "state",     snap.lightbar_state);
    cJSON_AddStringToObject(lb, "state_label",
      snap.lightbar_state >= 2 ? "hot"
      : snap.lightbar_state == 1 ? "warn" : "ok");
  }

  /* ---- what is running ---- */
  {
    ps5tm_gamestate_t gs;
    ps5tm_gamestate_get(&gs);

    cJSON *g = cJSON_AddObjectToObject(root, "game");
    cJSON_AddStringToObject(g, "state", gs.state);
    cJSON_AddBoolToObject  (g, "foreground", gs.foreground);
    cJSON_AddBoolToObject  (g, "suspended",  gs.suspended);
    /* Which route answered, so a wrong name can be traced to its source. */
    cJSON_AddStringToObject(g, "source", gs.source ? gs.source : "none");
    /* True once the focus line has scrolled out of the kernel buffer and the
       last one seen stands in for it — normal after half an hour of play,
       and said rather than hidden. */
    cJSON_AddBoolToObject  (g, "focus_remembered", gs.focus_remembered);
    /* The name is emitted whenever there is one, the id only when it is real.
       This firmware never writes the title path into the kernel buffer, so a
       running game has a name ("Unbekannter Titel (0x2018)") but no id — and
       the old condition dropped both, leaving the UI with a game it knew was
       running and nothing to call it. */
    if(gs.title_name[0])
      cJSON_AddStringToObject(g, "title_name", gs.title_name);
    if(gs.title_id[0]) {
      cJSON_AddStringToObject(g, "title_id",   gs.title_id);
      if(gs.title_version[0])
        cJSON_AddStringToObject(g, "title_version", gs.title_version);
    }
  }

  /* ---- warnings, adapters, messages ---- */
  {
    cJSON *w = cJSON_AddObjectToObject(root, "warnings");
    cJSON_AddBoolToObject(w, "cpu", snap.warning_cpu);
    cJSON_AddBoolToObject(w, "soc", snap.warning_soc);

    /* Our own process id. A newly sent payload asks the instance already
       holding the port for this, so it can stop exactly that process instead
       of guessing at process names — see takeover_port() in main.c. */
    cJSON_AddNumberToObject(root, "pid", (double)getpid());
    /* changes of the full-screen app's pictures (backdrops.c): the tile reads the list when this moves */
    cJSON_AddNumberToObject(root, "backdrops_gen", (double)ps5tm_backdrops_gen());

    cJSON *a = cJSON_AddObjectToObject(root, "adapters");
    cJSON_AddStringToObject(a, "sensors", sensors_adapter);
    cJSON_AddStringToObject(a, "fan",     fan_adapter);
    cJSON_AddStringToObject(a, "tile",    ps5tm_tile_state_name(tile_state));

    cJSON *m = cJSON_AddObjectToObject(root, "messages");
    cJSON_AddStringToObject(m, "sensors", sensors_msg);
    cJSON_AddStringToObject(m, "fan",     ps5tm_platform_fan_message());
    cJSON_AddStringToObject(m, "tile",    tile_msg);

    cJSON *fwo = cJSON_AddObjectToObject(root, "firmware");
    cJSON_AddNumberToObject(fwo, "raw_version", (double)fw);
    cJSON_AddBoolToObject  (fwo, "recognized",  fw_ok);
    cJSON_AddStringToObject(fwo, "group",       ps5tm_platform_firmware_group(fw));
  }

  char *txt = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if(!txt) {
    ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher.");
    return;
  }
  ps5tm_http_send(fd, 200, "OK", "application/json", txt, strlen(txt), NULL);
  free(txt);
}


/* ----------------------------------------------------------------- history */

static void
handle_history(int fd) {
  enum { MAX_POINTS = 1440 };
  ps5tm_history_entry_t *rows = malloc(sizeof(*rows) * MAX_POINTS);
  if(!rows) {
    ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher.");
    return;
  }

  ps5tm_history_peaks_t peaks;
  unsigned n = ps5tm_history_snapshot(rows, MAX_POINTS, &peaks);

  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "ok", 1);

  cJSON *pk = cJSON_AddObjectToObject(root, "peaks");
  cJSON_AddNumberToObject(pk, "cpu_c",   peaks.cpu_c);
  cJSON_AddNumberToObject(pk, "soc_c",   peaks.soc_c);
  cJSON_AddNumberToObject(pk, "fan_pct", peaks.fan_pct);
  if(peaks.cpu_at_ms)
    cJSON_AddNumberToObject(pk, "cpu_at_ms", (double)peaks.cpu_at_ms);

  /* Flat parallel arrays rather than an array of objects: a day of samples
     is 1440 points and the object form roughly triples the payload. */
  cJSON *t   = cJSON_AddArrayToObject(root, "t_ms");
  cJSON *cpu = cJSON_AddArrayToObject(root, "cpu_c");
  cJSON *soc = cJSON_AddArrayToObject(root, "soc_c");
  cJSON *fan = cJSON_AddArrayToObject(root, "fan_pct");
  for(unsigned i = 0; i < n; i++) {
    cJSON_AddItemToArray(t,   cJSON_CreateNumber((double)rows[i].t_ms));
    cJSON_AddItemToArray(cpu, cJSON_CreateNumber(rows[i].cpu_c));
    cJSON_AddItemToArray(soc, cJSON_CreateNumber(rows[i].soc_c));
    cJSON_AddItemToArray(fan, cJSON_CreateNumber(rows[i].fan_pct));
  }
  cJSON_AddNumberToObject(root, "count", n);
  free(rows);

  char *txt = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if(!txt) {
    ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher.");
    return;
  }
  ps5tm_http_send(fd, 200, "OK", "application/json", txt, strlen(txt), NULL);
  free(txt);
}


/* ------------------------------------------------------------- game rules */

static const char *
profile_name(ps5tm_profile_t p) {
  return p == PS5TM_PROFILE_COOL     ? "cool"
       : p == PS5TM_PROFILE_BALANCED ? "balanced" : "comfort";
}

static ps5tm_profile_t
profile_from(const char *s) {
  if(s && !strcmp(s, "cool"))     return PS5TM_PROFILE_COOL;
  if(s && !strcmp(s, "balanced")) return PS5TM_PROFILE_BALANCED;
  return PS5TM_PROFILE_COMFORT;
}

static void
handle_game_rules_get(int fd) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "ok", 1);
  char active_rule[16];
  ps5tm_fan_active_rule(active_rule, sizeof(active_rule));
  cJSON_AddStringToObject(root, "active", active_rule);

  cJSON *arr = cJSON_AddArrayToObject(root, "rules");
  ps5tm_config_lock();
  for(unsigned i = 0; i < g_config.game_rule_count; i++) {
    const ps5tm_game_rule_t *g = &g_config.game_rules[i];
    cJSON *e = cJSON_CreateObject();
    cJSON_AddStringToObject(e, "title_id",      g->title_id);
    cJSON_AddStringToObject(e, "title_name",    g->title_name);
    cJSON_AddNumberToObject(e, "target_temp_c", g->target_temp_c);
    cJSON_AddStringToObject(e, "profile",       profile_name(g->profile));
    cJSON_AddItemToArray(arr, e);
  }
  ps5tm_config_unlock();

  char *txt = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if(!txt) { ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
  ps5tm_http_send(fd, 200, "OK", "application/json", txt, strlen(txt), NULL);
  free(txt);
}

static void
handle_game_rules_export(int fd) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "ok", 1);
  cJSON_AddStringToObject(root, "format", "ps5tm-game-rules-v1");
  cJSON_AddNumberToObject(root, "exported_at_ms", (double)ps5tm_now_ms());

  cJSON *arr = cJSON_AddArrayToObject(root, "rules");
  ps5tm_config_lock();
  for(unsigned i = 0; i < g_config.game_rule_count; i++) {
    const ps5tm_game_rule_t *g = &g_config.game_rules[i];
    cJSON *e = cJSON_CreateObject();
    cJSON_AddStringToObject(e, "title_id",      g->title_id);
    cJSON_AddStringToObject(e, "title_name",    g->title_name);
    cJSON_AddNumberToObject(e, "target_temp_c", g->target_temp_c);
    cJSON_AddStringToObject(e, "profile",       profile_name(g->profile));
    cJSON_AddItemToArray(arr, e);
  }
  ps5tm_config_unlock();

  char *txt = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if(!txt) {
    ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher.");
    return;
  }
  ps5tm_http_send(fd, 200, "OK", "application/json", txt, strlen(txt),
                  "Content-Disposition: attachment; "
                  "filename=ps5tm-game-rules.json\r\n");
  free(txt);
}

static void
handle_game_rules_import(int fd, const ps5tm_request_t *req) {
  cJSON *root = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *arr = root ? cJSON_GetObjectItem(root, "rules") : NULL;
  if(!cJSON_IsArray(arr)) {
    cJSON_Delete(root);
    ps5tm_http_send_error(fd, 400, "invalid_rules", "rules-Array fehlt.");
    return;
  }

  ps5tm_config_lock();                                  /* g_config is written by other requests: read it under the lock */
  unsigned def_target = g_config.target_temp_c;
  ps5tm_config_unlock();

  ps5tm_game_rule_t tmp[PS5TM_MAX_GAME_RULES];
  unsigned n = 0;
  const cJSON *e;
  cJSON_ArrayForEach(e, arr) {
    if(n >= PS5TM_MAX_GAME_RULES) break;
    const cJSON *tid = cJSON_GetObjectItem(e, "title_id");
    if(!cJSON_IsString(tid) || !rule_id_ok(tid->valuestring)) continue;
    int twice = 0;
    for(unsigned i = 0; i < n && !twice; i++) twice = !strcmp(tmp[i].title_id, tid->valuestring);
    if(twice) continue;                                 /* one profile per game, as the page keeps them: the first one counts */

    memset(&tmp[n], 0, sizeof(tmp[n]));
    snprintf(tmp[n].title_id, sizeof(tmp[n].title_id), "%s", tid->valuestring);

    const cJSON *nm = cJSON_GetObjectItem(e, "title_name");
    if(cJSON_IsString(nm))
      ps5tm_copy_utf8(tmp[n].title_name, sizeof(tmp[n].title_name), nm->valuestring);

    const cJSON *tt = cJSON_GetObjectItem(e, "target_temp_c");
    unsigned v = cJSON_IsNumber(tt) ? ps5tm_num_u32(tt->valuedouble) : def_target;
    if(v < PS5TM_TARGET_MIN_C) v = PS5TM_TARGET_MIN_C;
    if(v > PS5TM_TARGET_MAX_C) v = PS5TM_TARGET_MAX_C;
    tmp[n].target_temp_c = v;

    const cJSON *pf = cJSON_GetObjectItem(e, "profile");
    tmp[n].profile = profile_from(cJSON_IsString(pf) ? pf->valuestring : NULL);
    n++;
  }
  cJSON_Delete(root);
  if(n == 0) {                                          /* an empty or foreign list used to delete every profile and say it had worked (review 16.12.2026) */
    ps5tm_http_send_error(fd, 400, "no_rules", "In der Datei steht kein gültiges Profil. Deine Profile bleiben, wie sie sind.");
    return;
  }

  ps5tm_config_lock();
  memset(g_config.game_rules, 0, sizeof(g_config.game_rules));
  for(unsigned i = 0; i < n; i++) g_config.game_rules[i] = tmp[i];
  g_config.game_rule_count = n;
  ps5tm_config_unlock();
  int saved = (ps5tm_config_save() == 0);

  if(!saved) {
    ps5tm_http_send_error(fd, 500, "config_save_failed",
                          "Import konnte nicht gespeichert werden.");
    return;
  }

  char body[96];
  snprintf(body, sizeof(body), "{\"ok\":true,\"imported\":%u}", n);
  ps5tm_http_send_json(fd, 200, body);
}

/* Adds or replaces the rule for one title; an empty body removes it. */
static void
handle_game_rules_put(int fd, const ps5tm_request_t *req) {
  cJSON *root = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *tid = root ? cJSON_GetObjectItem(root, "title_id") : NULL;
  if(!cJSON_IsString(tid) || !rule_id_ok(tid->valuestring)) {
    cJSON_Delete(root);
    ps5tm_http_send_error(fd, 400, "missing_title",
                          "title_id fehlt oder ist ungültig.");
    return;
  }

  int remove = cJSON_IsTrue(cJSON_GetObjectItem(root, "remove"));

  ps5tm_config_lock();
  unsigned idx = g_config.game_rule_count;
  for(unsigned i = 0; i < g_config.game_rule_count; i++) {
    if(!strcmp(g_config.game_rules[i].title_id, tid->valuestring)) { idx = i; break; }
  }

  int ok = 1;
  if(remove) {
    if(idx < g_config.game_rule_count) {
      for(unsigned i = idx; i + 1 < g_config.game_rule_count; i++)
        g_config.game_rules[i] = g_config.game_rules[i + 1];
      g_config.game_rule_count--;
    }
  } else if(idx == g_config.game_rule_count &&
            g_config.game_rule_count >= PS5TM_MAX_GAME_RULES) {
    ok = 0;                                  /* table full */
  } else {
    ps5tm_game_rule_t *g = &g_config.game_rules[idx];
    if(idx == g_config.game_rule_count) {
      memset(g, 0, sizeof(*g));
      g_config.game_rule_count++;
    }
    snprintf(g->title_id, sizeof(g->title_id), "%s", tid->valuestring);

    const cJSON *nm = cJSON_GetObjectItem(root, "title_name");
    if(cJSON_IsString(nm))
      ps5tm_copy_utf8(g->title_name, sizeof(g->title_name), nm->valuestring);

    const cJSON *tt = cJSON_GetObjectItem(root, "target_temp_c");
    unsigned v = cJSON_IsNumber(tt) ? ps5tm_num_u32(tt->valuedouble)
                                    : g_config.target_temp_c;
    if(v < PS5TM_TARGET_MIN_C) v = PS5TM_TARGET_MIN_C;
    if(v > PS5TM_TARGET_MAX_C) v = PS5TM_TARGET_MAX_C;
    g->target_temp_c = v;

    const cJSON *pf = cJSON_GetObjectItem(root, "profile");
    g->profile = profile_from(cJSON_IsString(pf) ? pf->valuestring : NULL);
  }

  ps5tm_config_unlock();
  cJSON_Delete(root);
  int saved = ok ? (ps5tm_config_save() == 0) : 0;

  if(!ok) {
    ps5tm_http_send_error(fd, 400, "rules_full",
                          "Es sind bereits 16 Spielprofile gespeichert.");
    return;
  }
  if(!saved) {
    ps5tm_http_send_error(fd, 500, "config_save_failed",
                          "Das Spielprofil konnte nicht gespeichert werden.");
    return;
  }
  ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
}


/* ------------------------------------------------------ sensor channel log
 *
 * Raw and unlabelled on purpose: the point of the recording is to find out
 * what the channels are, so putting names on them here would be assuming the
 * answer. Parallel arrays, one entry per sample, same order throughout.
 */
static void
handle_channels(int fd) {
  /* One buffer per request: a static one was shared by all connection threads, and two requests at once mixed. */
  ps5tm_chan_sample_t *buf = malloc(sizeof(ps5tm_chan_sample_t) * PS5TM_CHANLOG_CAPACITY);
  if(!buf) { ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
  unsigned n = ps5tm_chanlog_snapshot(buf, PS5TM_CHANLOG_CAPACITY);

  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject  (root, "ok", 1);
  cJSON_AddNumberToObject(root, "count", n);
  cJSON_AddNumberToObject(root, "channel_count", PS5TM_SOC_CHANNELS);
  cJSON_AddNumberToObject(root, "interval_s", 5);

  cJSON *t = cJSON_AddArrayToObject(root, "t_s");
  for(unsigned i = 0; i < n; i++)
    cJSON_AddItemToArray(t, cJSON_CreateNumber(buf[i].t_s));

  cJSON *chans = cJSON_AddArrayToObject(root, "channels");
  for(int c = 0; c < PS5TM_SOC_CHANNELS; c++) {
    cJSON *series = cJSON_CreateArray();
    for(unsigned i = 0; i < n; i++)
      cJSON_AddItemToArray(series, cJSON_CreateNumber(buf[i].ch[c]));
    cJSON_AddItemToArray(chans, series);
  }

  cJSON *cpu = cJSON_AddArrayToObject(root, "cpu_c");
  cJSON *ld  = cJSON_AddArrayToObject(root, "load_pct");
  cJSON *fan = cJSON_AddArrayToObject(root, "fan_pct");
  for(unsigned i = 0; i < n; i++) {
    cJSON_AddItemToArray(cpu, cJSON_CreateNumber(buf[i].cpu_c));
    cJSON_AddItemToArray(ld,  cJSON_CreateNumber(buf[i].load_x10 / 10.0));
    cJSON_AddItemToArray(fan, cJSON_CreateNumber(buf[i].fan_pct));
  }

  /* Since 1.45.0: the power rails, the frame rate and the four unnamed bytes
     after the rails, on the same timestamps. -1 / null where not measured. */
  {
    cJSON *gw = cJSON_AddArrayToObject(root, "gpu_w");
    cJSON *cw = cJSON_AddArrayToObject(root, "cpu_w");
    cJSON *mw = cJSON_AddArrayToObject(root, "mem_w");
    cJSON *fp = cJSON_AddArrayToObject(root, "fps");
    for(unsigned i = 0; i < n; i++) {
      cJSON_AddItemToArray(gw, cJSON_CreateNumber(buf[i].gpu_w10 < 0 ? -1 : buf[i].gpu_w10 / 10.0));
      cJSON_AddItemToArray(cw, cJSON_CreateNumber(buf[i].cpu_w10 < 0 ? -1 : buf[i].cpu_w10 / 10.0));
      cJSON_AddItemToArray(mw, cJSON_CreateNumber(buf[i].mem_w10 < 0 ? -1 : buf[i].mem_w10 / 10.0));
      cJSON_AddItemToArray(fp, cJSON_CreateNumber(buf[i].fps10   < 0 ? -1 : buf[i].fps10   / 10.0));
    }
    cJSON *aux = cJSON_AddArrayToObject(root, "power_aux");
    for(int b = 0; b < 4; b++) {
      cJSON *series = cJSON_CreateArray();
      for(unsigned i = 0; i < n; i++)
        cJSON_AddItemToArray(series, buf[i].aux_valid
                                       ? cJSON_CreateNumber(buf[i].aux_c[b])
                                       : cJSON_CreateNull());
      cJSON_AddItemToArray(aux, series);
    }
  }

  /* The fan controller's own block, one series per byte, in the same order and
     over the same timestamps as everything above — so a byte can be laid
     against temperature, load and fan speed directly.
     `icc_moved` answers the actual question without anyone having to scan
     28 columns: which bytes changed at all over the recorded window. A byte
     that never moves is a setting; one that moves with the temperature is a
     reading, and this project has no other source for those. */
  {
    cJSON *icc = cJSON_AddObjectToObject(root, "icc_fan");
    cJSON_AddNumberToObject(icc, "size", PS5TM_ICC_FAN_CONFIG_SIZE);
    cJSON_AddNumberToObject(icc, "target_offset", PS5TM_ICC_FAN_TARGET_OFFSET);

    cJSON *valid = cJSON_AddArrayToObject(icc, "valid");
    for(unsigned i = 0; i < n; i++)
      cJSON_AddItemToArray(valid, cJSON_CreateBool(buf[i].icc_valid ? 1 : 0));

    cJSON *bytes = cJSON_AddArrayToObject(icc, "bytes");
    cJSON *moved = cJSON_AddArrayToObject(icc, "moved");
    cJSON *lo    = cJSON_AddArrayToObject(icc, "min");
    cJSON *hi    = cJSON_AddArrayToObject(icc, "max");

    for(unsigned b = 0; b < PS5TM_ICC_FAN_CONFIG_SIZE; b++) {
      cJSON *series = cJSON_CreateArray();
      int seen = 0, bmin = 0, bmax = 0;
      for(unsigned i = 0; i < n; i++) {
        if(!buf[i].icc_valid) { cJSON_AddItemToArray(series, cJSON_CreateNull()); continue; }
        int v = buf[i].icc[b];
        cJSON_AddItemToArray(series, cJSON_CreateNumber(v));
        if(!seen) { bmin = bmax = v; seen = 1; }
        else { if(v < bmin) bmin = v; if(v > bmax) bmax = v; }
      }
      cJSON_AddItemToArray(bytes, series);
      cJSON_AddItemToArray(moved, cJSON_CreateBool(seen && bmax != bmin));
      cJSON_AddItemToArray(lo, seen ? cJSON_CreateNumber(bmin) : cJSON_CreateNull());
      cJSON_AddItemToArray(hi, seen ? cJSON_CreateNumber(bmax) : cJSON_CreateNull());
    }
  }

  /* Diagnostic extension: duty_scratch and icc_direct series, one per byte.
     Same "moved/min/max" summary per byte so the analysis page can highlight
     which bytes changed without scanning all columns. */
  {
    cJSON *diag = cJSON_AddObjectToObject(root, "fan_diag");

    cJSON *sc_bytes = cJSON_AddArrayToObject(diag, "scratch_bytes");
    cJSON *sc_moved = cJSON_AddArrayToObject(diag, "scratch_moved");
    cJSON *sc_lo    = cJSON_AddArrayToObject(diag, "scratch_min");
    cJSON *sc_hi    = cJSON_AddArrayToObject(diag, "scratch_max");
    for(unsigned b = 0; b < 8; b++) {
      cJSON *series = cJSON_CreateArray();
      int seen = 0, bmin = 0, bmax = 0;
      for(unsigned i = 0; i < n; i++) {
        if(!buf[i].diag_valid) { cJSON_AddItemToArray(series, cJSON_CreateNull()); continue; }
        int v = buf[i].duty_scratch[b];
        cJSON_AddItemToArray(series, cJSON_CreateNumber(v));
        if(!seen) { bmin = bmax = v; seen = 1; }
        else { if(v < bmin) bmin = v; if(v > bmax) bmax = v; }
      }
      cJSON_AddItemToArray(sc_bytes, series);
      cJSON_AddItemToArray(sc_moved, cJSON_CreateBool(seen && bmax != bmin));
      cJSON_AddItemToArray(sc_lo,    seen ? cJSON_CreateNumber(bmin) : cJSON_CreateNull());
      cJSON_AddItemToArray(sc_hi,    seen ? cJSON_CreateNumber(bmax) : cJSON_CreateNull());
    }

    cJSON *ir_bytes = cJSON_AddArrayToObject(diag, "icc_direct_bytes");
    cJSON *ir_moved = cJSON_AddArrayToObject(diag, "icc_direct_moved");
    cJSON *ir_lo    = cJSON_AddArrayToObject(diag, "icc_direct_min");
    cJSON *ir_hi    = cJSON_AddArrayToObject(diag, "icc_direct_max");
    for(unsigned b = 0; b < 6; b++) {
      cJSON *series = cJSON_CreateArray();
      int seen = 0, bmin = 0, bmax = 0;
      for(unsigned i = 0; i < n; i++) {
        if(!buf[i].diag_valid) { cJSON_AddItemToArray(series, cJSON_CreateNull()); continue; }
        int v = buf[i].icc_direct[b];
        cJSON_AddItemToArray(series, cJSON_CreateNumber(v));
        if(!seen) { bmin = bmax = v; seen = 1; }
        else { if(v < bmin) bmin = v; if(v > bmax) bmax = v; }
      }
      cJSON_AddItemToArray(ir_bytes, series);
      cJSON_AddItemToArray(ir_moved, cJSON_CreateBool(seen && bmax != bmin));
      cJSON_AddItemToArray(ir_lo,    seen ? cJSON_CreateNumber(bmin) : cJSON_CreateNull());
      cJSON_AddItemToArray(ir_hi,    seen ? cJSON_CreateNumber(bmax) : cJSON_CreateNull());
    }
  }

  free(buf);
  char *txt = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if(!txt) { ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
  ps5tm_http_send(fd, 200, "OK", "application/json", txt, strlen(txt), NULL);
  free(txt);
}


/* ------------------------------------------------------ cooling over time */
static void
handle_thermal(int fd) {
  ps5tm_thermal_week_t w[PS5TM_THERMAL_WEEKS];
  unsigned n = ps5tm_thermal_snapshot(w, PS5TM_THERMAL_WEEKS);

  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject  (root, "ok", 1);
  cJSON_AddNumberToObject(root, "weeks", n);

  cJSON *arr = cJSON_AddArrayToObject(root, "history");
  for(unsigned i = 0; i < n; i++) {
    cJSON *e = cJSON_CreateObject();
    cJSON_AddNumberToObject(e, "week",     w[i].week);
    cJSON_AddNumberToObject(e, "samples",  w[i].samples);
    cJSON_AddNumberToObject(e, "temp_c",   w[i].temp_c10  / 10.0);
    cJSON_AddNumberToObject(e, "fan_pct",  w[i].fan_pct10 / 10.0);
    cJSON_AddNumberToObject(e, "load_pct", w[i].load_pct);
    cJSON_AddNumberToObject(e, "activity_pct", w[i].activity_pct);
    cJSON_AddBoolToObject  (e, "usable",   w[i].usable);
    cJSON_AddItemToArray(arr, e);
  }

  int delta = 0, base = 0, cur = 0;
  unsigned usable = 0, older = 0;
  uint64_t since = 0;
  if(ps5tm_thermal_verdict(&delta, &usable, &base, &cur, &since, &older) == 0) {
    cJSON_AddBoolToObject  (root, "verdict_ready", 1);
    cJSON_AddNumberToObject(root, "baseline_c", base  / 10.0);
    cJSON_AddNumberToObject(root, "current_c",  cur   / 10.0);
    cJSON_AddNumberToObject(root, "delta_c",    delta / 10.0);
  } else {
    cJSON_AddBoolToObject  (root, "verdict_ready", 0);
  }
  cJSON_AddNumberToObject(root, "weeks_usable", usable);
  cJSON_AddNumberToObject(root, "weeks_needed", 4);
  cJSON_AddNumberToObject(root, "since_ms", (double)since);
  cJSON_AddNumberToObject(root, "older_weeks", older);
  /* The record counts only times of comparable load, and the load comes only with the risk telemetry: without it nothing is counted, ever. Said,
     so that the page does not wait for weeks that never come (audit 30.11.2026, L3). */
  ps5tm_config_lock();
  const int risky_on = (g_config.probe_mask & PS5TM_PROBE_RISKY) != 0;
  ps5tm_config_unlock();
  cJSON_AddBoolToObject(root, "needs_risky", !risky_on);

  char *txt = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if(!txt) { ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
  ps5tm_http_send(fd, 200, "OK", "application/json", txt, strlen(txt), NULL);
  free(txt);
}


/* ---------------------------------------------------------- payload list */

static void
handle_payloads_get(int fd) {
  ps5tm_process_t list[64];
  unsigned n = ps5tm_procmgr_list(list, 64);

  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "ok", 1);
  cJSON *arr = cJSON_AddArrayToObject(root, "payloads");

  for(unsigned i = 0; i < n; i++) {
    cJSON *e = cJSON_CreateObject();
    cJSON_AddNumberToObject(e, "pid",       list[i].pid);
    cJSON_AddStringToObject(e, "name",      list[i].name);
    cJSON_AddNumberToObject(e, "memory_mb", list[i].memory_mb);
    cJSON_AddBoolToObject  (e, "is_self",   list[i].is_self);
    /* the file it came from, when this app started it: tells two versions of one payload apart (29.10.2026) */
    char file[128];
    if(!list[i].is_self && ps5tm_payload_file_of(list[i].name, list[i].start_s, file, sizeof(file)))
      cJSON_AddStringToObject(e, "file", file);
    cJSON_AddItemToArray(arr, e);
  }
  cJSON_AddNumberToObject(root, "count", n);

  char *txt = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if(!txt) { ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
  ps5tm_http_send(fd, 200, "OK", "application/json", txt, strlen(txt), NULL);
  free(txt);
}

static void
handle_payload_kill(int fd, const ps5tm_request_t *req) {
  cJSON *root = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *p = root ? cJSON_GetObjectItem(root, "pid") : NULL;
  if(!cJSON_IsNumber(p)) {
    cJSON_Delete(root);
    ps5tm_http_send_error(fd, 400, "missing_pid",
                          "pid fehlt oder ist keine Zahl.");
    return;
  }
  int pid = ps5tm_num_i32(p->valuedouble);
  cJSON_Delete(root);

  const char *why = NULL;
  if(ps5tm_procmgr_kill(pid, &why) != 0) {
    ps5tm_http_send_error(fd, 400, "kill_refused",
                          why ? why : "Beenden nicht möglich.");
    return;
  }
  ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
}

/* ---------------------------------------------------------- payload files */

static void
handle_payload_files_get(int fd) {
  char *txt = ps5tm_payload_list();
  if(!txt) {
    ps5tm_http_send_error(fd, 503, "busy",
      "Die Liste ist gerade nicht lesbar — antwortet ein USB-Speicher nicht? "
      "Gleich noch einmal versuchen.");
    return;
  }
  ps5tm_http_send(fd, 200, "OK", "application/json", txt, strlen(txt), NULL);
  free(txt);
}

static const char *
json_text(const cJSON *root, const char *key) {
  const cJSON *it = root ? cJSON_GetObjectItem(root, key) : NULL;
  return cJSON_IsString(it) && it->valuestring ? it->valuestring : NULL;
}

/* One handler for the three operations on payload files. The page names a
   place and a file name, never a path: payloads.c checks every part again. */
enum { PLOP_START, PLOP_COPY, PLOP_DELETE };

static void
handle_payload_files_op(int fd, const ps5tm_request_t *req, int op) {
  cJSON *root = req->body ? cJSON_Parse(req->body) : NULL;
  if(!cJSON_IsObject(root)) {
    cJSON_Delete(root);
    ps5tm_http_send_error(fd, 400, "invalid_json",
                          "Die Anfrage ist kein gültiges JSON.");
    return;
  }
  const char *source = json_text(root, "source");
  const char *mount  = json_text(root, "mount");
  const char *dir    = json_text(root, "dir");
  const char *name   = json_text(root, "name");
  int replace = cJSON_IsTrue(cJSON_GetObjectItem(root, "replace"));   /* copy: take the place of a file of that name (05.12.2026) */

  ps5tm_payload_result_t res;
  int st;
  if(op == PLOP_START)
    st = ps5tm_payload_start(source, mount, dir ? dir : "", name ? name : "", &res);
  else if(op == PLOP_COPY)
    st = ps5tm_payload_copy(mount, dir ? dir : "", name ? name : "", replace, &res);
  else
    st = ps5tm_payload_delete(name ? name : "", &res);
  cJSON_Delete(root);                           /* the strings above lived in it */

  if(st != 200) {
    ps5tm_http_send_error(fd, st, res.code, res.msg);
    return;
  }

  cJSON *out = cJSON_CreateObject();
  cJSON_AddBoolToObject(out, "ok", 1);
  cJSON_AddNumberToObject(out, "bytes", (double)res.bytes);
  if(op == PLOP_COPY) cJSON_AddBoolToObject(out, "replaced", res.replaced != 0);
  if(res.reply[0]) cJSON_AddStringToObject(out, "output", res.reply);
  char *txt = cJSON_PrintUnformatted(out);
  cJSON_Delete(out);
  if(!txt) { ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
  ps5tm_http_send(fd, 200, "OK", "application/json", txt, strlen(txt), NULL);
  free(txt);
}

static void
handle_controller_diag(int fd) {
  ps5tm_pad_diag_t d;
  ps5tm_pad_diag_get(&d);

  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "ok", 1);
  cJSON_AddStringToObject(root, "kind", "passive_controller_backend_probe");
  cJSON_AddBoolToObject(root, "host_test", d.host_test != 0);

  cJSON *pad = cJSON_AddObjectToObject(root, "scepad");
  cJSON_AddBoolToObject(pad, "init", d.scepad_init != 0);
  cJSON_AddBoolToObject(pad, "open", d.scepad_open != 0);
  cJSON_AddBoolToObject(pad, "read_state", d.scepad_read_state != 0);
  cJSON_AddBoolToObject(pad, "get_handle", d.scepad_get_handle != 0);
  cJSON_AddBoolToObject(pad, "set_lightbar", d.scepad_set_lightbar != 0);
  cJSON_AddBoolToObject(pad, "reset_lightbar", d.scepad_reset_lightbar != 0);
  cJSON_AddBoolToObject(pad, "set_process_privilege",
                        d.scepad_set_process_privilege != 0);
  cJSON_AddNumberToObject(pad, "cached_refused_rc", d.cached_pad_refused_rc);

  cJSON *hid = cJSON_AddObjectToObject(root, "hid");
  /* False until the controller probe has looked (it is off by default): the
     three flags below then mean "not checked", not "absent". */
  cJSON_AddBoolToObject(hid, "resolved", d.hid_resolved != 0);
  cJSON_AddBoolToObject(hid, "dev_hid_present", d.dev_hid_present != 0);
  cJSON_AddBoolToObject(hid, "dev_bluetooth_hid_present",
                        d.dev_bluetooth_hid_present != 0);
  cJSON_AddBoolToObject(hid, "hidcontrol_get_battery_state",
                        d.hidcontrol_get_battery_state != 0);
  cJSON_AddBoolToObject(hid, "hidcontrol_init", d.hidcontrol_init != 0);
  cJSON_AddBoolToObject(hid, "bluetoothhid_init", d.bluetoothhid_init != 0);

    cJSON_AddStringToObject(root, "note",
      "Nur Verfügbarkeit. Keine Controller-Open-, Report- oder Akkuaufrufe.");

  char *txt = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if(!txt) {
    ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher.");
    return;
  }
  ps5tm_http_send(fd, 200, "OK", "application/json", txt, strlen(txt), NULL);
  free(txt);
}

static void
handle_risky_sensors(int fd) {
  ps5tm_sensors_t s;
  if(ps5tm_platform_probe_risky_once(&s) != 0) {
    ps5tm_http_send_error(fd, 503, "risky_probe_unavailable",
                          "Risikotelemetrie aktuell nicht verfügbar.");
    return;
  }

  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "ok", 1);
  cJSON_AddNumberToObject(root, "timestamp_ms", (double)ps5tm_now_ms());

  cJSON *load = cJSON_AddObjectToObject(root, "load");
  cJSON_AddNumberToObject(load, "cpu_pct", s.cpu_load_pct);
  cJSON_AddBoolToObject  (load, "cpu_valid", s.cpu_load_valid);
  cJSON_AddBoolToObject  (load, "gpu_valid", s.gpu_load_valid);
  cJSON_AddNumberToObject(load, "cpu_mhz", (double)s.cpu_mhz);
  cJSON_AddBoolToObject  (load, "cpu_mhz_valid", s.cpu_mhz_valid);
  cJSON_AddNumberToObject(load, "cpu_mode", s.cpu_mode);
  cJSON_AddBoolToObject  (load, "cpu_mode_valid", s.cpu_mode_valid);
  cJSON_AddNumberToObject(load, "soc_power_w", s.soc_power_w);
  cJSON_AddBoolToObject  (load, "soc_power_valid", s.soc_power_valid);

  cJSON *cores = cJSON_AddArrayToObject(load, "cores");
  for(int i = 0; i < s.core_count && i < PS5TM_MAX_CORES; i++)
    cJSON_AddItemToArray(cores, cJSON_CreateNumber(s.core_pct[i]));
  add_cpu_detail(load, &s);
  add_live_clocks(load, &s);
  add_power(root, &s);

  /* Who keeps the CPUs busy — see platform.c, update_top_threads(). */
  {
    ps5tm_thread_load_t top[PS5TM_TOP_THREADS];
    unsigned n = ps5tm_platform_top_threads(top, PS5TM_TOP_THREADS);
    cJSON *arr = cJSON_AddArrayToObject(root, "top_threads");
    for(unsigned i = 0; i < n; i++) {
      cJSON *e = cJSON_CreateObject();
      cJSON_AddNumberToObject(e, "tid", top[i].tid);
      cJSON_AddNumberToObject(e, "pid", top[i].pid);
      cJSON_AddBoolToObject  (e, "own", top[i].pid == (uint32_t)getpid());
      cJSON_AddStringToObject(e, "name", top[i].name);
      cJSON_AddNumberToObject(e, "pct", top[i].pct);
      cJSON_AddItemToArray(arr, e);
    }
  }

  char *txt = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if(!txt) {
    ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher.");
    return;
  }
  ps5tm_http_send(fd, 200, "OK", "application/json", txt, strlen(txt), NULL);
  free(txt);
}

static void
handle_drives(int fd) {
  ps5tm_config_lock();
  int enabled = (g_config.probe_mask & PS5TM_PROBE_DRIVE) != 0;
  /* Commands to a USB drive go out only with the switch of their own (04.12.2026). Without it this handler sends nothing to any /dev/daN, as before v2.4.0. */
  int usb_temp = (g_config.probe_mask & PS5TM_PROBE_USBTEMP) != 0;
  ps5tm_config_unlock();

  /* Switched off is a state, not a failure: answered with 200 (until 1.75.3 a 409, which every browser printed as
     a red error in its console whenever the page asked before it knew the setting). */
  if(!enabled) {
    static const char off[] =
      "{\"ok\":true,\"enabled\":false,\"code\":\"drive_probe_disabled\","
      "\"message\":\"Laufwerks-Telemetrie ist deaktiviert (Zusatzabfragen).\"}";
    ps5tm_http_send_json(fd, 200, off);
    return;
  }

  ps5tm_sysinfo_t info;
  ps5tm_sysinfo_get(&info);

  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "ok", 1);
  cJSON_AddBoolToObject(root, "enabled", 1);
  cJSON_AddStringToObject(root, "kind", "drive_telemetry");
  cJSON_AddBoolToObject(root, "m2_present", info.m2_present ? 1 : 0);
  cJSON_AddBoolToObject(root, "usb_temp", usb_temp);

  unsigned raw_da = 0;
  unsigned with_temp = 0;

  cJSON *arr = cJSON_AddArrayToObject(root, "drives");
  for(unsigned i = 0; i < info.volume_count; i++) {
    const char *dev = info.volumes[i].device;
    const char *mnt = info.volumes[i].path;
    const char *kind = "unknown";
    const char *sensor = "none";
    const char *note = "Für dieses Volume liegt keine direkte Laufwerkstemperatur vor.";
    int da = -1;
    int temp_ok = 0, temp_c = 0;
    char temp_why[112] = "";
    if(dev[0] && sscanf(dev, "/dev/da%d", &da) == 1) {
      raw_da++;
      kind = "block_da";
      if(!usb_temp) {
        sensor = "usb_temp_off";
        note = "Die App fragt USB-Laufwerke nur mit der Zusatzabfrage „USB-Laufwerkstemperatur“ nach ihrer Temperatur (ab Werk aus).";
      } else
      /* The drive's own reading through SCSI LOG SENSE (drivetemp.c): on request, through the drive gate, remembered for a while. */
      switch(ps5tm_drivetemp_read(mnt, da, info.volumes[i].total_bytes, &temp_c, temp_why, sizeof(temp_why))) {
        case PS5TM_DT_OK:
          temp_ok = 1;
          sensor = !strcmp(temp_why, "ata_smart") ? "ata_smart" : "scsi_log_sense";      /* the method that gave it (drivetemp.c) */
          note = "Vom Laufwerk selbst gemeldet.";
          with_temp++;
          break;
        case PS5TM_DT_EJECT:
          sensor = "eject";
          /* this drive or another one: while a USB drive is being ejected, and a minute after it, no drive gets a command (drivetemp.c, 03.12.2026) */
          note = "Während ein USB-Laufwerk ausgeworfen wird und eine Minute danach, fragt die App kein Laufwerk ab.";
          break;
        case PS5TM_DT_BLOCKED:                           /* the last eject did not come back: no drive is asked until it is allowed again (audit 03.12.2026) */
          sensor = "eject_blocked";
          note = "Auswerfen gesperrt, weil das letzte Auswerfen nicht zurückkam. Bis es wieder erlaubt ist, wird das Laufwerk nicht abgefragt.";
          break;
        case PS5TM_DT_UNSUPPORTED:
          sensor = "not_reported";
          note = "Dieses Laufwerk meldet keine Temperatur (viele USB-Gehäuse tun das nicht).";
          break;
        case PS5TM_DT_PENDING:
          sensor = "pending";
          note = "Die Temperatur wird gerade abgefragt.";
          break;
        default:
          sensor = "failed";
          note = "Die Abfrage der Temperatur ist fehlgeschlagen. Die App versucht es später noch einmal.";
          break;
      }
    } else if(!strcmp(mnt, "/user")) {
      kind = "internal_ssd";
      sensor = "not_exposed";
      note = "Interne SSD: kein direkter Temperatursensor in diesem Kontext exponiert.";
    } else if(!strcmp(mnt, "/mnt/ext1")) {
      kind = "m2_expansion";
      /* Until 1.45.1 SoC channel 2 stood in for this drive's temperature; it sits on the chip (platform.c), so the drive has none. The drive's own reading comes
         from the control node of the console's storage driver (drivetemp.c). */
      if(info.m2_present) {
        switch(ps5tm_drivetemp_read_m2(&temp_c, temp_why, sizeof(temp_why))) {
          case PS5TM_DT_OK:
            temp_ok = 1;
            sensor = "m2_ctl";
            note = "Vom M.2-Laufwerk selbst gemeldet (über den Systemtreiber).";
            with_temp++;
            break;
          case PS5TM_DT_PENDING:
            sensor = "pending";
            note = "Die Temperatur wird gerade abgefragt.";
            break;
          case PS5TM_DT_UNSUPPORTED:
            sensor = "not_readable";
            note = "M.2-Erweiterung: Die Temperatur der SSD ist auf dieser Firmware nicht lesbar. SoC-Kanal 2, "
                   "früher dafür angezeigt, misst den Hauptchip.";
            break;
          default:
            sensor = "failed";
            note = "Die Abfrage der Temperatur ist fehlgeschlagen. Die App versucht es später noch einmal.";
            break;
        }
      } else {
        sensor = "not_present";
        note = "Kein M.2-Laufwerk erkannt.";
      }
    } else if(!strncmp(mnt, "/mnt/usb", 8)) {
      kind = "usb_storage";
      sensor = "fw_unavailable";
      note = "USB-Laufwerke: Temperatur wird hier nicht bereitgestellt.";
    }

    cJSON *d = cJSON_CreateObject();
    if(dev[0]) cJSON_AddStringToObject(d, "device", dev);
    cJSON_AddNumberToObject(d, "da_index", da);
    cJSON_AddStringToObject(d, "kind", kind);
    cJSON_AddStringToObject(d, "label", info.volumes[i].label);
    cJSON_AddStringToObject(d, "mount", mnt);
    cJSON_AddNumberToObject(d, "total_bytes", (double)info.volumes[i].total_bytes);
    cJSON_AddNumberToObject(d, "used_bytes",  (double)info.volumes[i].used_bytes);
    cJSON_AddNumberToObject(d, "free_bytes",  (double)info.volumes[i].free_bytes);
    cJSON_AddBoolToObject  (d, "temp_valid", temp_ok);
    if(temp_ok) cJSON_AddNumberToObject(d, "temp_c", temp_c);
    cJSON_AddStringToObject(d, "temp_sensor", sensor);
    if(temp_why[0] && !temp_ok) cJSON_AddStringToObject(d, "temp_detail", temp_why);   /* the step and the codes where a reading stopped: for a report */
    cJSON_AddStringToObject(d, "temp_note", note);
    cJSON_AddItemToArray(arr, d);
  }

  cJSON_AddNumberToObject(root, "count", (double)info.volume_count);
  cJSON_AddNumberToObject(root, "raw_da_count", (double)raw_da);
  cJSON_AddNumberToObject(root, "temp_capable_count", (double)with_temp);

  char *txt = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if(!txt) {
    ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher.");
    return;
  }
  ps5tm_http_send(fd, 200, "OK", "application/json", txt, strlen(txt), NULL);
  free(txt);
}


/* ----------------------------------------------------------------- library */

/* The games on the home screen (library.c). /api/v1/games was taken — it
   holds the per-game cooling rules — hence "library". */
static void
handle_library(int fd) {
  cJSON *root = ps5tm_library_json();
  int    ok   = cJSON_IsTrue(cJSON_GetObjectItem(root, "ok"));
  /* Titles Kraken Mount lists that ShadowMountPlus or PS4Mount manages too (mounters.c); added here, outside the library's lock. */
  if(ok) cJSON_AddItemToObject(root, "conflicts", ps5tm_mounters_conflicts());
  char  *txt  = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if(!txt) {
    ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher.");
    return;
  }
  ps5tm_http_send_json(fd, ok ? 200 : 503, txt);
  free(txt);
}

/* key=value among the query parameters, or empty. Values here are title
   ids and fixed words; nothing is URL-decoded. */
static void
query_param(const char *query, const char *key, char *out, size_t out_len) {
  size_t kl = strlen(key);
  out[0] = 0;
  for(const char *p = query; p && *p; ) {
    if(!strncmp(p, key, kl) && p[kl] == '=') {
      size_t n = strcspn(p + kl + 1, "&");
      if(n < out_len) { memcpy(out, p + kl + 1, n); out[n] = 0; }
      return;
    }
    p = strchr(p, '&');
    if(p) p++;
  }
}

static void
query_title_id(const char *query, char *id, size_t id_len) {
  query_param(query, "id", id, id_len);
}

static void
handle_library_cover(int fd, const ps5tm_request_t *req) {
  /* ts= is only for the browser cache. */
  char id[16];
  query_title_id(req->query, id, sizeof(id));

  char path[160];
  if(ps5tm_library_cover(id, path, sizeof(path)) != 0 ||
     ps5tm_http_send_file(fd, path, "image/png", 8u * 1024 * 1024, 86400) != 0)
    ps5tm_http_send_error(fd, 404, "no_cover",
                          "Für diesen Titel liegt kein Cover vor.");
}

/* The start button.
 *
 * A game starts directly, in front, the way the Homebrew Launcher starts one
 * (ps5tm_library_start; measured 29.09.2026). The same title already running
 * is brought forward through its tile link, which the shell handles itself
 * (ps5tm_library_hand_over). Pressed in the console's own browser, both also
 * close the browser, which would otherwise stay in front of the game.
 *
 * A different game running, or a tile that only opens a web page: the console
 * gets a toast with a "Starten" button instead, which opens the tile's own
 * link and leaves the decision to the shell and the person at the console.
 * Nothing here ever closes a game. */

/* The title started or offered last, and when.
 *
 * A start must never be asked for twice. Elf Arsenal's notes say it plainly
 * (src/websrv.c): re-launching the title that is already running
 * kernel-panics the PS5. On 03.10.2026 the console went down a minute after
 * this app had offered the same game twice in six seconds through the
 * notification — each offer carries a "Starten" button, and both can be
 * pressed. So a direct start and an offer both count, for half a minute. The
 * game-state reading can also be four seconds behind, so "no game running"
 * right after a start does not mean the start failed. */
#define START_GUARD_MS 30000
static pthread_mutex_t g_started_lock = PTHREAD_MUTEX_INITIALIZER;
/* One mark per title (review of 23.11.2026: with a single one, the start of another title took the mark of one still under way). busy: the start
   has not come back yet, held however long that takes (freeing ShadowMountPlus's hold or waiting for the fullscreen app can take longer than the
   half minute), at most START_BUSY_MAX_MS so that a start that never came back does not lock its title for the rest of the session. */
#define START_BUSY_MAX_MS 300000
#define START_MARKS 4
typedef struct { char id[16]; uint64_t ms; int busy; } start_mark_t;
static start_mark_t    g_started[START_MARKS];

static start_mark_t *
start_mark_locked(const char *id, int take) {
  for(int i = 0; i < START_MARKS; i++)
    if(g_started[i].id[0] && !strcmp(g_started[i].id, id)) return &g_started[i];
  if(!take) return NULL;
  start_mark_t *m = NULL;                   /* a free one, else the oldest that is not under way, else the oldest */
  for(int i = 0; i < START_MARKS && !m; i++)
    if(!g_started[i].id[0]) m = &g_started[i];
  for(int pass = 0; pass < 2 && !m; pass++)
    for(int i = 0; i < START_MARKS; i++)
      if((pass || !g_started[i].busy) && (!m || g_started[i].ms < m->ms)) m = &g_started[i];
  memset(m, 0, sizeof(*m));
  snprintf(m->id, sizeof(m->id), "%s", id);
  return m;
}

/* The check and the mark in one step: two requests for the same title in the same moment (a double tap, two
   tabs) cannot both pass and both start it. The mark holds while the start is under way; a request that ends
   without starting anything takes it back (release_start). */
static int
claim_start(const char *id) {
  pthread_mutex_lock(&g_started_lock);
  const uint64_t now = ps5tm_mono_ms();
  start_mark_t *m = start_mark_locked(id, 0);
  int free_ = !(m && (now - m->ms < START_GUARD_MS || (m->busy && now - m->ms < START_BUSY_MAX_MS)));
  if(free_) {
    m = start_mark_locked(id, 1);
    m->ms = now;
    m->busy = 1;
  }
  pthread_mutex_unlock(&g_started_lock);
  return free_;
}

static void
release_start(const char *id) {
  pthread_mutex_lock(&g_started_lock);
  start_mark_t *m = start_mark_locked(id, 0);
  if(m) memset(m, 0, sizeof(*m));
  pthread_mutex_unlock(&g_started_lock);
}

/* A launch that ShadowMountPlus has to mount first (an image on a drive: Crash Bandicoot 4 took 11 s, 13.10.2026) leaves the screen
   empty after the browser went: the home screen and nothing else. If the launch call has not come back after SLOW_START_MS, a
   notification of the console says what is going on. One counter: the thread notifies only while its launch is still the last one
   and has not finished. */
#define SLOW_START_MS 1500
static unsigned g_slow_gen;                       /* the launch that is going on */
static unsigned g_slow_done;                      /* the last launch whose call came back */
typedef struct { unsigned gen; char name[96]; } slow_start_t;

static void *
slow_start_thread(void *arg) {
  slow_start_t *s = arg;
  /* Once only (13.10.2026: repeating it left gaps and went on after the game was up — the launch call comes back later than the
     game shows). Two short lines: the toast cuts a long one. */
  for(int waited = 0; waited < SLOW_START_MS; waited += 100) {
    if(__atomic_load_n(&g_slow_done, __ATOMIC_ACQUIRE) == s->gen) { free(s); return NULL; }
    usleep(100 * 1000);
  }
  ps5tm_notify_plain("Bitte warten. Spiel wird geladen...");
  free(s);
  return NULL;
}

static unsigned
slow_start_begin(const char *name) {
  unsigned gen = __atomic_add_fetch(&g_slow_gen, 1, __ATOMIC_ACQ_REL);
  slow_start_t *s = calloc(1, sizeof(*s));
  if(!s) return gen;
  s->gen = gen;
  snprintf(s->name, sizeof(s->name), "%s", name ? name : "");
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_attr_setstacksize(&attr, 128 * 1024);
  pthread_t th;
  if(pthread_create(&th, &attr, slow_start_thread, s) != 0) free(s);
  pthread_attr_destroy(&attr);
  return gen;
}

static void
slow_start_end(unsigned gen) {
  __atomic_store_n(&g_slow_done, gen, __ATOMIC_RELEASE);
}

static void
remember_started(const char *id) {
  pthread_mutex_lock(&g_started_lock);
  start_mark_t *m = start_mark_locked(id, 1);
  m->ms = ps5tm_mono_ms();                        /* the half minute counts from the start itself */
  m->busy = 0;
  pthread_mutex_unlock(&g_started_lock);
}

/* 0x8094000C from the launcher: this very title is running already
 * (lnc_manager.cpp:190, checkExistingApp; another game is 0x80940010 from
 * line 208 of the same function). Seen twice on 03.10.2026 with a game paused
 * in the background: the shell closed it for this start itself, started the
 * title, and only then answered the call — with 0x8094000C. The start has
 * happened then. Confirmed by the kernel, it counts as one, and the title is
 * not offered a second time through the notification. The game's process
 * may trail the answer by a moment, so the kernel is asked for two seconds. */
static int
launched_anyway(const char *id, int rc) {
  if((unsigned)rc != 0x8094000Cu) return 0;
  for(int i = 0; i < 8; i++) {
    if(ps5tm_procmgr_title_running(id) == 1) return 1;
    usleep(250 * 1000);
  }
  return 0;
}

/* The image of a title, before it is started: 0 whole (or no image), -1 with the reason (imgundo.c). Only with a .undo beside the image anything is
   asked or refused; a damaged one refuses once, says so, and is set aside as .undo.defekt. */
static int
start_image_settle(const char *id, char *err, size_t n) {
  ps5tm_libdel_t li;
  if(ps5tm_library_delete_info(id, &li) != 0 || li.path[0] != '/' || ps5tm_usbeject_settling(li.path)) return 0;   /* right after an eject the app looks at no drive */
  return ps5tm_image_settle_idle(li.path, -1, err, n);
}

/* ShadowMountPlus sometimes refuses a start with "Device busy" (its log: "launch mount unavailable: <id> status=16"), and the
 * launcher answers 0x80940033; a later call goes through (23.11.2026 at the Slim: the zstd test copy PPSA99998 was refused at
 * 10:06 and started at 10:11; the dump queue met the same on 16.11.2026). In its source (1.7beta12, sm_shellcore_service.c) that
 * EBUSY comes from states of seconds: a start still being prepared, an image being mounted, a title being released. So a start
 * refused with this code is asked again twice, 3 s apart, before the shell's own way (the notification) is offered. The refusal
 * comes before any launch, and a title that runs meanwhile is never launched again. *anyway is set when the title runs although
 * the answer was an error (launched_anyway); *calls counts the launcher calls.
 *
 * 0x80020010 is the same thing said by the kernel (EBUSY): the answer to a start within about six seconds after a game ended, while the shell and
 * ShadowMountPlus still let go of it (17.12.2026 at the Slim). Someone who ends a game in the menu of the PS button and taps "Starten" at once met
 * it; sw_thread waits for the sandbox instead. */
#define START_BUSY_CODE    0x80940033u
#define START_EBUSY_CODE   0x80020010u
#define START_BUSY_RETRIES 2
#define START_BUSY_GAP_MS  3000

static int
start_retrying_busy(const char *id, int *anyway, int *calls) {
  int rc = ps5tm_library_start(id);
  int n = 1;
  *anyway = 0;
  while(((unsigned)rc == START_BUSY_CODE || (unsigned)rc == START_EBUSY_CODE) && n <= START_BUSY_RETRIES) {
    for(int ms = START_BUSY_GAP_MS; ms > 0; ms -= 250) usleep(250 * 1000);   /* in slices: a second or more is not portable */
    if(ps5tm_procmgr_title_running(id) == 1) { *anyway = 1; break; }
    rc = ps5tm_library_start(id);
    n++;
  }
  if(!*anyway) *anyway = rc < 0 && launched_anyway(id, rc);
  if(calls) *calls = n;
  return rc;
}

static void send_cjson(int fd, int status, cJSON *root);

/* The cover and metadata folder (libcache.c): how much is in it, and emptying it. */
static void
handle_library_cache_clear(int fd) {
  unsigned titles = 0;
  uint64_t bytes = 0;
  int rc = ps5tm_libcache_clear(&titles, &bytes);
  if(rc) {
    char msg[160];
    snprintf(msg, sizeof(msg), "Der Ordner ließ sich nicht lesen: %s", ps5tm_io_strerror(rc));
    ps5tm_http_send_error(fd, 500, "clear_failed", msg);
    return;
  }
  ps5tm_library_forget();                 /* the next list is read afresh: with the switch on, it fills the folder again */
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddNumberToObject(o, "titles", titles);
  cJSON_AddNumberToObject(o, "bytes", (double)bytes);
  send_cjson(fd, 200, o);
}


/* Closing the running game, and starting another one after it.
 *
 * Only ever asked for by the person tapping "Spiel beenden" (no question since
 * 03.10.2026, at the user's wish; the page warns beforehand, in the notice that
 * another game is running and on the button) — until then this app never
 * closes a game. The page starts nothing after it: the next game is the next
 * tap. (The launch route's `close` still starts one after the other.) It runs
 * on its own thread and the request is answered first: the game going down
 * takes the console browser's connection with it (Elf Arsenal saw
 * ERR_CONNECTION_RESET when it closed synchronously). The page asks
 * GET /api/v1/library/close how it went. */
enum { SW_IDLE, SW_CLOSING, SW_STARTING, SW_DONE, SW_FAILED };
static const char *const k_sw_state[] = { "idle", "closing", "starting",
                                          "done", "failed" };

typedef struct {
  int  state;
  char close_id[16], close_name[128];
  char then_id[16], then_name[128], then_link[96];
  int  on_console;
  char message[320];
} sw_job_t;

/* After the kill: how long the closed game's sandbox may take to go, the time
   left for ShadowMountPlus after that, and the fixed wait when the sandbox
   folder cannot be looked at. Then the number of launcher calls, the pause
   between them, and how many answers that are neither "busy" nor "another
   game is running" are tried before the shell's own way is offered. */
#define SW_SANDBOX_MAX_MS  6000
#define SW_AFTER_SANDBOX_MS 1000
#define SW_GRACE_MS        3000
#define SW_RETRY_MS        1500
#define SW_TRIES           8
#define SW_OTHER_TRIES     3

static pthread_mutex_t g_sw_lock = PTHREAD_MUTEX_INITIALIZER;
static sw_job_t        g_sw;

/* usleep() in slices: a value of a second or more is not portable. */
static void
sw_pause(int ms) {
  for(; ms > 0; ms -= 250) usleep((unsigned)(ms < 250 ? ms : 250) * 1000);
}

/* Whether the shell still keeps a sandbox for the title, /mnt/sandbox/<ID>_000
   (or _001 ...): 1 yes, 0 no, -1 when the folder cannot be read. */
static int
sandbox_exists(const char *title_id) {
  DIR *d = opendir("/mnt/sandbox");
  if(!d) return errno == ENOENT ? 0 : -1;
  size_t n = strlen(title_id);
  int found = 0;
  struct dirent *e;
  while(!found && (e = readdir(d)) != NULL)
    found = !strncmp(e->d_name, title_id, n) && e->d_name[n] == '_' &&
            e->d_name[n + 1] != '\0';
  closedir(d);
  return found;
}

/* Waiting for the shell to let go of a closed game, the way ShadowMountPlus
 * does before it releases the game's mounts (sm_game_lifecycle.c,
 * maybe_finalize_pending_game_exit): until the shell has removed the title's
 * sandbox. That is the end of the shell's own cleanup; the launcher takes a
 * new game from then on. On 03.10.2026 the sandbox went 0.5–0.6 s after each
 * kill, and ShadowMountPlus had released and unmounted everything within the
 * next half second — so one more second is left for it. The launcher is not
 * asked earlier: every refused call makes ShadowMountPlus mount the title and
 * release it again. Without a way to look, the fixed wait of before.
 *
 * Writes what happened into `how`, for the log line of the start. */
static void
sw_wait_for_shell(const char *closed_id, char *how, size_t how_len) {
  uint64_t start = ps5tm_mono_ms();
  for(;;) {
    int s = sandbox_exists(closed_id);
    if(s < 0) {
      snprintf(how, how_len, "Sandbox nicht lesbar, %d s gewartet",
               SW_GRACE_MS / 1000);
      sw_pause(SW_GRACE_MS);
      return;
    }
    uint64_t waited = ps5tm_mono_ms() - start;
    if(s == 0) {
      snprintf(how, how_len, "Sandbox nach %u ms weg", (unsigned)waited);
      break;
    }
    if(waited >= SW_SANDBOX_MAX_MS) {
      snprintf(how, how_len, "Sandbox nach %u ms noch da", (unsigned)waited);
      break;
    }
    sw_pause(100);
  }
  sw_pause(SW_AFTER_SANDBOX_MS);
}

static void sw_set(int state, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

static void
sw_set(int state, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  pthread_mutex_lock(&g_sw_lock);
  g_sw.state = state;
  vsnprintf(g_sw.message, sizeof(g_sw.message), fmt, ap);
  pthread_mutex_unlock(&g_sw_lock);
  va_end(ap);
}

static void *
sw_thread(void *arg) {
  (void)arg;
  sw_job_t job;
  pthread_mutex_lock(&g_sw_lock);
  job = g_sw;
  pthread_mutex_unlock(&g_sw_lock);

  usleep(400 * 1000);                     /* let the answer leave first */

  /* From the console's browser the page is closed at once: closing the old game and launching the new one take seconds, and the
     browser stood in front of all of it (13.10.2026). What the page would have shown goes out as a notification of the console. */
  int early = job.on_console && job.then_id[0] && ps5tm_library_close_browser() == 0;

  int rc = ps5tm_procmgr_close_game(job.close_id, 6000);          /* refused (-1) while a dump reads the game, see procmgr.c */
  if(rc < 0) {
    release_start(job.then_id);
    sw_set(SW_FAILED, ps5tm_dump_source_busy() ? "„%s“ lässt sich nicht beenden: Ein Dump liest das Spiel." : "„%s“ ließ sich nicht beenden.", job.close_name);
    PS5TM_WARN("game_close_failed", "%s (%s) ließ sich nicht beenden.",
               job.close_name, job.close_id);
    ps5tm_notify("„%s“ ließ sich nicht beenden.", job.close_name);
    return NULL;
  }
  if(rc == 0)
    PS5TM_INFO("game_closed", "Beendet: %s (%s).", job.close_name, job.close_id);

  /* rc 1: the game had already gone — the game-state reading runs a few
     seconds behind, so the button can outlive the game.

     "Beendet" is said once the console is ready for the next game: since
     03.10.2026 the page starts nothing itself after closing — the person taps
     "Starten" next, and that should not meet a shell still letting go. */
  if(!job.then_id[0]) {
    if(rc == 0) {
      char waited[64] = "";
      sw_wait_for_shell(job.close_id, waited, sizeof(waited));
      PS5TM_INFO("game_released", "Freigegeben: %s (%s), %s.", job.close_name,
                 job.close_id, waited);
      sw_set(SW_DONE, "„%s“ wurde beendet.", job.close_name);
    } else {
      sw_set(SW_DONE, "„%s“ lief schon nicht mehr.", job.close_name);
    }
    return NULL;
  }

  sw_set(SW_STARTING, "„%s“ wurde beendet, „%s“ wird gestartet …",
         job.close_name, job.then_name);

  /* Asked too early, the launcher refuses — 0x80020010 to a call right after
     the kill, then 0x80940010 (03.10.2026). So it is asked once the shell has
     let go, and a few times after that, a while apart — not in a quick
     series. */
  char waited[64] = "";
  sw_wait_for_shell(job.close_id, waited, sizeof(waited));
  int lrc = -1, other = 0, anyway = 0, tries = 0, busy = 0;
  while(tries < SW_TRIES) {
    lrc = ps5tm_library_start(job.then_id);
    tries++;
    if(lrc >= 0) break;
    if((anyway = launched_anyway(job.then_id, lrc)) != 0) break;
    unsigned c = (unsigned)lrc;
    if(c == 0xFFFFFFFFu) break;                       /* not asked */
    if(c == START_BUSY_CODE) {                        /* ShadowMountPlus busy for a moment (start_retrying_busy) */
      if(++busy > START_BUSY_RETRIES) break;
      sw_pause(START_BUSY_GAP_MS);
      if(ps5tm_procmgr_title_running(job.then_id) == 1) { anyway = 1; break; }
      continue;
    }
    if(c != 0x80940010u && c != START_EBUSY_CODE && ++other >= SW_OTHER_TRIES) break;
    sw_pause(SW_RETRY_MS);
  }
  if(lrc >= 0 || anyway) {
    remember_started(job.then_id);
    int closing;
    if(early) { ps5tm_library_hand_over(job.then_id, 0); closing = 1; }          /* the browser went before: only the front is left */
    else closing = job.on_console && ps5tm_library_hand_over(job.then_id, 1) == 0;
    char how[48];
    if(anyway) snprintf(how, sizeof(how), "läuft (Antwort 0x%08X)", (unsigned)lrc);
    else       snprintf(how, sizeof(how), "App-ID 0x%X", (unsigned)lrc);
    PS5TM_INFO("library_started",
               "Gestartet nach dem Beenden von %s: %s (%s), %s; %s, %d. Startaufruf%s.",
               job.close_name, job.then_name, job.then_id, how, waited, tries,
               closing ? " (Browser der Konsole wird geschlossen)" : "");
    sw_set(SW_DONE, "„%s“ wurde beendet, „%s“ startet.", job.close_name,
           job.then_name);
    return NULL;
  }

  /* The launcher refused for another reason — an image title that
     ShadowMountPlus has not mounted answers 0x80940033. Then the shell's own
     way, through the tile link, exactly as a start with no game running. */
  char icon[160];
  if(ps5tm_library_cover(job.then_id, icon, sizeof(icon)) != 0) icon[0] = 0;
  int nrc = ps5tm_notify_action(job.then_name, "Zum Spielen „Starten“ wählen",
                                icon[0] ? icon : NULL, "Starten", job.then_link);
  if(nrc == 0) {
    remember_started(job.then_id);
    PS5TM_INFO("library_launch_offered",
               "Start angeboten nach dem Beenden von %s: %s (%s) — der direkte "
               "Start ergab 0x%08X; %s, %d Startaufrufe.", job.close_name,
               job.then_name, job.then_id, (unsigned)lrc, waited, tries);
    sw_set(SW_DONE, "„%s“ wurde beendet. Auf der PS5 oben rechts „Starten“ "
           "wählen, dann startet „%s“.", job.close_name, job.then_name);
  } else {
    release_start(job.then_id);
    sw_set(SW_FAILED, "„%s“ wurde beendet, aber die Konsole nahm weder den "
           "Start (0x%08X) noch die Meldung (0x%08X) an.", job.close_name,
           (unsigned)lrc, (unsigned)nrc);
    if(early) ps5tm_notify("„%s“ ließ sich nicht starten (0x%08X).", job.then_name, (unsigned)lrc);
  }
  return NULL;
}

/* 1 while the app closes a game and perhaps starts another: a dump does not begin then. */
int
ps5tm_game_switching(void) {
  pthread_mutex_lock(&g_sw_lock);
  int busy = g_sw.state == SW_CLOSING || g_sw.state == SW_STARTING;
  pthread_mutex_unlock(&g_sw_lock);
  return busy;
}

/* 0 when the job runs; -1 when one is already running or no thread could be
   made, with `err` saying so. */
static int
sw_start(const char *close_id, const char *close_name, const char *then_id,
         const char *then_name, const char *then_link, int on_console,
         char *err, size_t err_len) {
  /* A dump reads the game's own mounts (/mnt/sandbox/pfsmnt/<ID>-app0-nest/pfs_image.dat). Closing the game while it copies took them away under
     the copy: on 16.11.2026 the PS5 (.52) went down with a kernel panic when the game was closed in the middle of a dump to a USB drive. So a
     game is not closed (by "Spiel beenden" or by a switch to another game) while a dump runs. */
  if(ps5tm_dump_source_busy()) {
    snprintf(err, err_len, "Ein Dump läuft und liest dieses Spiel. Das Spiel lässt sich erst nach dem Dump beenden; sonst kann die Konsole abstürzen.");
    return -1;
  }
  pthread_mutex_lock(&g_sw_lock);
  if(g_sw.state == SW_CLOSING || g_sw.state == SW_STARTING) {
    pthread_mutex_unlock(&g_sw_lock);
    snprintf(err, err_len, "Es wird gerade schon ein Spiel beendet.");
    return -1;
  }
  memset(&g_sw, 0, sizeof(g_sw));
  g_sw.state = SW_CLOSING;
  snprintf(g_sw.close_id, sizeof(g_sw.close_id), "%s", close_id);
  snprintf(g_sw.close_name, sizeof(g_sw.close_name), "%s", close_name);
  snprintf(g_sw.then_id, sizeof(g_sw.then_id), "%s", then_id ? then_id : "");
  snprintf(g_sw.then_name, sizeof(g_sw.then_name), "%s", then_name ? then_name : "");
  snprintf(g_sw.then_link, sizeof(g_sw.then_link), "%s", then_link ? then_link : "");
  g_sw.on_console = on_console;
  snprintf(g_sw.message, sizeof(g_sw.message), "„%s“ wird beendet …", close_name);
  pthread_mutex_unlock(&g_sw_lock);

  pthread_t t;
  if(pthread_create(&t, NULL, sw_thread, NULL) != 0) {
    sw_set(SW_FAILED, "Kein Thread für das Beenden verfügbar.");
    snprintf(err, err_len, "Die Konsole hat gerade keinen Platz für einen "
             "weiteren Vorgang.");
    return -1;
  }
  pthread_detach(t);
  return 0;
}

/* The dump queue (dump_queue.c) starts the next game itself, on its worker thread: a game running meanwhile — the one dumped
 * before — is closed first (the page asked the person at the queue's start), the shell is given time to let go (sw_wait_for_shell),
 * then the launcher is asked as sw_thread does it. A title that already runs is never launched again (START_GUARD_MS). 0 when the
 * title runs or was started; -1 with a sentence in err. */
int
ps5tm_library_switch(const char *id, char *err, size_t err_len) {
  char name[128], link[96];
  if(ps5tm_library_launch_info(id, name, sizeof(name), link, sizeof(link)) != 0) {
    snprintf(err, err_len, "Dieses Spiel steht nicht in der Spieleliste oder hat keinen Startlink.");
    return -1;
  }
  if(ps5tm_procmgr_title_running(id) == 1) return 0;
  if(start_image_settle(id, err, err_len) != 0) return -1;
  char rid[16] = "";
  if(ps5tm_procmgr_game_title(0, rid, sizeof(rid)) == 0 && rid[0] && strcmp(rid, id)) {
    int rc = ps5tm_procmgr_close_game(rid, 6000);
    if(rc < 0) {
      snprintf(err, err_len, "Das laufende Spiel ließ sich nicht beenden.");
      return -1;
    }
    if(rc == 0) PS5TM_INFO("game_closed", "Beendet: %s (für die Dump-Warteschlange).", rid);
    char waited[64] = "";
    sw_wait_for_shell(rid, waited, sizeof(waited));
  }
  if(!claim_start(id)) return 0;
  int lrc = -1, other = 0, anyway = 0, tries = 0, busy = 0;
  while(tries < SW_TRIES) {
    lrc = ps5tm_library_start(id);
    tries++;
    if(lrc >= 0) break;
    if((anyway = launched_anyway(id, lrc)) != 0) break;
    unsigned c = (unsigned)lrc;
    if(c == 0xFFFFFFFFu) break;
    if(c == START_BUSY_CODE) {                        /* ShadowMountPlus busy for a moment (start_retrying_busy) */
      if(++busy > START_BUSY_RETRIES) break;
      sw_pause(START_BUSY_GAP_MS);
      if(ps5tm_procmgr_title_running(id) == 1) { anyway = 1; break; }
      continue;
    }
    if(c != 0x80940010u && c != START_EBUSY_CODE && ++other >= SW_OTHER_TRIES) break;
    sw_pause(SW_RETRY_MS);
  }
  if(lrc >= 0 || anyway) {
    remember_started(id);
    PS5TM_INFO("library_started", "Gestartet: %s (%s) für die Dump-Warteschlange, %d. Startaufruf.", name, id, tries);
    return 0;
  }
  release_start(id);
  /* Said in plain words (16.11.2026): the codes alone told the person nothing. Only what is known is claimed: 0x8094000C and 0x80940010 are "the
     title runs already" (measured); for every other code the usual reasons are named without pretending to know which one it is. */
  if((unsigned)lrc == 0x8094000Cu || (unsigned)lrc == 0x80940010u)
    snprintf(err, err_len, "Das Spiel läuft schon (0x%08X).", (unsigned)lrc);
  else
    snprintf(err, err_len, "Die Konsole ließ das Spiel nicht starten (0x%08X). Häufige Gründe: die Disc ist noch nicht bereit, ein anderes Spiel wird gerade beendet oder gestartet, oder ShadowMountPlus hält einen Platz (Device busy).", (unsigned)lrc);
  return -1;
}

/* Another game is running: nothing is started or offered. The page shows the
   name in a notice; only a request naming that game closes it. */
static void
send_other_running(int fd, const char *run_id, const char *run_name,
                   const char *id, const char *name) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "ok", 0);
  cJSON_AddStringToObject(root, "code", "other_running");
  char msg[320];
  snprintf(msg, sizeof(msg), "„%s“ läuft noch und muss zuerst beendet werden.",
           run_name);
  cJSON_AddStringToObject(root, "message", msg);
  cJSON *r = cJSON_AddObjectToObject(root, "running");
  cJSON_AddStringToObject(r, "id", run_id);
  cJSON_AddStringToObject(r, "name", run_name);
  cJSON *t = cJSON_AddObjectToObject(root, "target");
  cJSON_AddStringToObject(t, "id", id);
  cJSON_AddStringToObject(t, "name", name);
  send_cjson(fd, 409, root);
}

/* The running game as the kernel sees it, when the game-state reading has
   none: the launcher said "another game is running" and is to be believed. */
static int
running_by_kernel(char *id, size_t id_len, char *name, size_t name_len) {
  if(ps5tm_procmgr_game_title(0, id, id_len) != 0 || !id[0]) return -1;
  char link[96];
  if(ps5tm_library_launch_info(id, name, name_len, link, sizeof(link)) != 0)
    snprintf(name, name_len, "%s", id);
  return 0;
}

/* The full-screen app of the tile (tvapp/) is a real title, so the kernel counts it as the running game and a start from it would
 * be refused as "another game is running" (console test 27.10.2026: the app offered to close itself and nothing started). It
 * therefore names itself in "after_exit": the start is answered at once, the app ends itself through the system, and only then
 * is the game launched. Closing it from here instead would kill a title that is rendering, which the kit's notes connect with
 * lost consoles. Only the app's own two title ids are accepted. */
#define TV_EXIT_WAIT_MS 20000
#define TV_EXIT_SETTLE_MS 1500

static int
tv_title(const char *id) {
  return ps5tm_is_own_tile(id);
}

typedef struct { char tv[16], id[16], name[128], link[96]; } after_exit_t;

static void *
after_exit_thread(void *arg) {
  after_exit_t *a = arg;
  if(!a) return NULL;
  int waited = 0;
  while(ps5tm_procmgr_title_running(a->tv) == 1 && waited < TV_EXIT_WAIT_MS) {
    usleep(200 * 1000);
    waited += 200;
  }
  if(waited >= TV_EXIT_WAIT_MS) {
    PS5TM_WARN("library_after_exit", "Start von %s abgebrochen: %s hat sich nicht beendet.", a->id, a->tv);
    ps5tm_notify("„%s“ wurde nicht gestartet: die Vollbild-App hat sich nicht beendet.", a->name);
    release_start(a->id);
    free(a);
    return NULL;
  }
  /* a title started in the middle of another one's teardown can leave that one's sandbox behind (starter.c, 12.10.2026) */
  usleep(TV_EXIT_SETTLE_MS * 1000);

  unsigned slow = slow_start_begin(a->name);
  int anyway = 0, calls = 1;
  int rc = start_retrying_busy(a->id, &anyway, &calls);
  slow_start_end(slow);
  if(rc >= 0 || anyway) {
    remember_started(a->id);
    PS5TM_INFO("library_started", "Gestartet: %s (%s) nach dem Ende der Vollbild-App (0x%08X, %d. Startaufruf).", a->name, a->id,
               (unsigned)rc, calls);
  } else if((unsigned)rc == 0x80940010u) {
    char run_id[16] = "", run_name[128] = "";
    release_start(a->id);
    if(running_by_kernel(run_id, sizeof(run_id), run_name, sizeof(run_name)) == 0)
      ps5tm_notify("„%s“ läuft noch und muss zuerst beendet werden.", run_name);
    else
      ps5tm_notify("Es läuft noch ein anderes Spiel. Bitte schließe es zuerst über das Menü der PS-Taste.");
  } else {
    char icon[160];
    if(ps5tm_library_cover(a->id, icon, sizeof(icon)) != 0) icon[0] = 0;
    if(ps5tm_notify_action(a->name, "Zum Spielen „Starten“ wählen", icon[0] ? icon : NULL, "Starten", a->link) == 0)
      remember_started(a->id);
    else {
      release_start(a->id);
      ps5tm_notify("„%s“ ließ sich nicht starten (0x%08X).", a->name, (unsigned)rc);
    }
  }
  free(a);
  return NULL;
}

static int
after_exit_spawn(const char *tv, const char *id, const char *name, const char *link) {
  after_exit_t *a = calloc(1, sizeof(*a));
  if(!a) return -1;
  snprintf(a->tv, sizeof(a->tv), "%s", tv);
  snprintf(a->id, sizeof(a->id), "%s", id);
  snprintf(a->name, sizeof(a->name), "%s", name);
  snprintf(a->link, sizeof(a->link), "%s", link);
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_attr_setstacksize(&attr, 256 * 1024);
  pthread_t th;
  int rc = pthread_create(&th, &attr, after_exit_thread, a);
  pthread_attr_destroy(&attr);
  if(rc != 0) { free(a); return -1; }
  return 0;
}

/* May a start of an unknown title read the game list afresh? Only for a title id as the console writes them (four capitals,
   five digits) and at most every 5 s: each reread reads the whole app database, and a page must not be able to make the
   app do that at every request. */
static int
launch_reread_ok(const char *id) {
  static uint64_t last_ms;
  for(int i = 0; i < 4; i++) if(id[i] < 'A' || id[i] > 'Z') return 0;
  for(int i = 4; i < 9; i++) if(id[i] < '0' || id[i] > '9') return 0;
  if(id[9]) return 0;
  uint64_t now = ps5tm_mono_ms(), last = __atomic_load_n(&last_ms, __ATOMIC_RELAXED);
  if(last && now - last < 5000) return 0;
  __atomic_store_n(&last_ms, now, __ATOMIC_RELAXED);
  return 1;
}


/* GET /api/v1/emu?refresh=N: the emulators of the catalog and what lies on the drives (emustore.c). refresh 1 reads the catalog when it is old,
   2 reads it now. */
static void
handle_emu_get(int fd, const ps5tm_request_t *req) {
  char r[8] = "";
  query_param(req->query, "refresh", r, sizeof(r));
  cJSON *o = ps5tm_emustore_json(atoi(r));
  if(!o) { ps5tm_http_send_error(fd, 503, "alloc_failed", "Kein Speicher."); return; }
  send_cjson(fd, 200, o);
}

/* POST /api/v1/emu {"action":"refresh|place|load|cancel|start|delete","id":"<record>"}. "start" answers with the title ID of the installed
   emulator ("launch"): the page then starts it with /api/v1/library/launch like any game. */
static void
handle_emu_post(int fd, const ps5tm_request_t *req) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  if(!body) { ps5tm_http_send_error(fd, 400, "bad_json", "Der Auftrag ist nicht lesbar."); return; }
  const cJSON *ja = cJSON_GetObjectItemCaseSensitive(body, "action");
  const cJSON *ji = cJSON_GetObjectItemCaseSensitive(body, "id");
  char msg[420] = "", tid[16] = "", name[96] = "";
  int status;
  if(cJSON_IsString(ja) && !strcmp(ja->valuestring, "start"))
    status = ps5tm_emustore_start(cJSON_IsString(ji) ? ji->valuestring : "", tid, sizeof(tid), name, sizeof(name), msg, sizeof(msg));
  else
    status = ps5tm_emustore_action(body, msg, sizeof(msg));
  cJSON_Delete(body);
  if(status != 200) { ps5tm_http_send_error(fd, status, "emu_refused", msg); return; }
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "message", msg);
  if(tid[0]) {
    cJSON_AddStringToObject(o, "launch", tid);
    cJSON_AddStringToObject(o, "name", name);
  }
  send_cjson(fd, 200, o);
}

/* GET /api/v1/emu/icon?id=<record>: the catalog's picture, kept on the console. */
static void
handle_emu_icon(int fd, const ps5tm_request_t *req) {
  char id[64] = "", path[256];
  query_param(req->query, "id", id, sizeof(id));              /* record ids are plain letters, digits and dashes */
  const char *ctype = "image/png";
  if(ps5tm_emustore_icon(id, path, sizeof(path), &ctype) != 0 || ps5tm_http_send_file(fd, path, ctype, 512 * 1024, 86400) != 0)
    ps5tm_http_send_error(fd, 404, "no_icon", "Kein Bild vorhanden.");
}

static void
handle_library_launch(int fd, const ps5tm_request_t *req) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *jid    = body ? cJSON_GetObjectItem(body, "id") : NULL;
  const cJSON *jclose = body ? cJSON_GetObjectItem(body, "close") : NULL;
  const cJSON *jafter = body ? cJSON_GetObjectItem(body, "after_exit") : NULL;
  char id[16] = "", close_id[16] = "", after_id[16] = "";
  if(cJSON_IsString(jid)) snprintf(id, sizeof(id), "%s", jid->valuestring);
  if(cJSON_IsString(jclose)) snprintf(close_id, sizeof(close_id), "%s", jclose->valuestring);
  if(cJSON_IsString(jafter)) snprintf(after_id, sizeof(after_id), "%s", jafter->valuestring);
  cJSON_Delete(body);
  if(after_id[0] && !tv_title(after_id)) {
    ps5tm_http_send_error(fd, 400, "bad_after_exit", "after_exit nennt nicht die Vollbild-App.");
    return;
  }

  char name[128], link[96], icon[160];
  int known = ps5tm_library_launch_info(id, name, sizeof(name), link, sizeof(link)) == 0;
  if(!known && launch_reread_ok(id)) {
    /* 23.11.2026: a title registered a moment ago (PS4Mount, a tile) may not be in the list the app read yet: read it
       afresh once before saying no (World War Z at the Slim: "steht nicht in der Spieleliste", a minute later fine) */
    ps5tm_library_forget();
    known = ps5tm_library_launch_info(id, name, sizeof(name), link, sizeof(link)) == 0;
  }
  if(!known) {
    ps5tm_http_send_error(fd, 404, "not_launchable",
                          "Dieser Titel steht nicht in der Spieleliste oder "
                          "hat keinen Startlink.");
    return;
  }

  /* The page in the console's own browser: a game started from there comes
     up behind the browser (the console does not take focus from the page in
     front, measured 29.09.2026), so the shell is asked to close it. Its
     requests come from 127.0.0.1 via the tile, or from the console's own LAN
     address when typed in. The browser's user agent turned out not to be a
     reliable sign. */
  char own_ip[16] = "";
  ps5tm_local_ip(own_ip, sizeof(own_ip));
  int on_console = !strcmp(req->peer, "127.0.0.1") ||
                   (req->peer[0] && !strcmp(req->peer, own_ip));
  int game_link  = !strncmp(link, "psgm:play?id=", 13);

  /* Only with no game running does the app start one itself. The same game
     already in front needs nothing — unless the request comes from the
     console's browser, which is then in front of it whatever the last focus
     reading said. In the background, its tile link brings it forward: that is
     what the shell does for a tile, not a second launch. A different game
     is closed only by a request that names exactly that game. */
  ps5tm_gamestate_t gs;
  ps5tm_gamestate_get(&gs);

  /* The reading is a few seconds old, so the kernel decides both ways. A game
     just closed lingers in it for up to one refresh: "Starten" right after
     "Spiel beenden" would ask about a game that is gone. And it has missed
     games: twice on 03.10.2026 it said "kein Spiel" — Tetris paused in the
     background, then Offroad Racing, which the shell had started behind the
     console's browser. The launcher did not refuse then: the shell closed the
     paused game for the start itself, without anyone being asked. */
  if(gs.title_id[0] && ps5tm_procmgr_title_running(gs.title_id) == 0)
    gs.title_id[0] = '\0';
  if(!gs.title_id[0]) {
    char kid[16] = "", kname[128] = "";
    if(running_by_kernel(kid, sizeof(kid), kname, sizeof(kname)) == 0) {
      snprintf(gs.title_id, sizeof(gs.title_id), "%s", kid);
      snprintf(gs.title_name, sizeof(gs.title_name), "%s", kname);
      gs.foreground = 0;
    }
  }

  /* The full-screen app asking for a start is not "another game": it is about to end itself (after_exit_thread). A real game
     paused behind it still is, if the reading names that one. */
  if(after_id[0] && gs.title_id[0] && (!strcmp(gs.title_id, after_id) || tv_title(gs.title_id)))
    gs.title_id[0] = '\0';

  int same_running  = gs.title_id[0] && !strcmp(gs.title_id, id);
  int other_running = gs.title_id[0] && !same_running;
  char out[256];

  /* A game is never started from an image a change left half written: it is taken back first, else the start is refused (imgundo.c, 17.12.2026) */
  if(!same_running) {
    char uerr[500];
    if(start_image_settle(id, uerr, sizeof(uerr)) != 0) {
      ps5tm_http_send_error(fd, 409, "image_unfinished", uerr);
      return;
    }
  }

  if(after_id[0] && !other_running) {
    /* The game asked for is the one that runs behind the full-screen app: nothing is started and the tile need not end, the game only
       comes to the front, as from the web page (hand-over). Until 04.12.2026 this was refused ("Dieser Titel lässt sich so nicht
       starten.") although the tile's hint under the game says "Nach vorn holen". */
    if(same_running && game_link && ps5tm_library_hand_over(id, 0) == 0) {
      PS5TM_INFO("library_front", "Nach vorn: %s (%s), angefragt von der Vollbild-App.", name, id);
      ps5tm_http_send_json(fd, 200, "{\"ok\":true,\"started\":false,\"brought_forward\":true}");
      return;
    }
    if(same_running || !game_link) {
      ps5tm_http_send_error(fd, 409, "not_after_exit", "Dieser Titel lässt sich so nicht starten.");
      return;
    }
    if(!claim_start(id)) {
      ps5tm_http_send_json(fd, 200, "{\"ok\":true,\"started\":true,\"already_starting\":true}");
      return;
    }
    if(after_exit_spawn(after_id, id, name, link) != 0) {
      release_start(id);
      ps5tm_http_send_error(fd, 503, "busy", "Der Start ließ sich nicht vormerken.");
      return;
    }
    PS5TM_INFO("library_after_exit", "Start von %s (%s) vorgemerkt, sobald %s beendet ist.", name, id, after_id);
    snprintf(out, sizeof(out), "{\"ok\":true,\"state\":\"after_exit\",\"then\":\"%s\"}", id);
    ps5tm_http_send_json(fd, 202, out);
    return;
  }

  if(same_running && gs.foreground && !on_console) {
    ps5tm_http_send_json(fd, 200,
        "{\"ok\":true,\"started\":false,\"already_front\":true}");
    return;
  }

  if(same_running && game_link && ps5tm_library_hand_over(id, on_console) == 0) {
    PS5TM_INFO("library_front", "Nach vorn: %s (%s), angefragt von %s%s.",
               name, id, req->peer[0] ? req->peer : "?",
               on_console ? " (Browser der Konsole, wird geschlossen)" : "");
    snprintf(out, sizeof(out),
             "{\"ok\":true,\"started\":false,\"brought_forward\":true,"
             "\"on_console\":%s,\"closing\":%s}",
             on_console ? "true" : "false", on_console ? "true" : "false");
    ps5tm_http_send_json(fd, 200, out);
    return;
  }

  /* Never twice — see START_GUARD_MS. Checked and marked in one step (claim_start). */
  if(!claim_start(id)) {
    ps5tm_http_send_json(fd, 200,
        "{\"ok\":true,\"started\":true,\"already_starting\":true}");
    return;
  }

  if(other_running) {
    const char *run_name = gs.title_name[0] ? gs.title_name : gs.title_id;
    if(close_id[0] && !strcmp(close_id, gs.title_id)) {
      char err[160];
      if(sw_start(gs.title_id, run_name, id, name, link, on_console, err,
                  sizeof(err)) != 0) {
        release_start(id);
        ps5tm_http_send_error(fd, 409, "busy", err);
        return;
      }
      PS5TM_INFO("game_switch", "Beenden von %s (%s) und Start von %s (%s) "
                 "bestätigt, angefragt von %s.", run_name, gs.title_id, name,
                 id, req->peer[0] ? req->peer : "?");
      snprintf(out, sizeof(out), "{\"ok\":true,\"state\":\"closing\","
               "\"closing\":\"%s\",\"then\":\"%s\"}", gs.title_id, id);
      ps5tm_http_send_json(fd, 202, out);
      return;
    }
    release_start(id);
    send_other_running(fd, gs.title_id, run_name, id, name);
    return;
  }

  /* Only with nothing running: a running title — the same one included, when
     handing it over failed — is never launched again (START_GUARD_MS). */
  int rc = -1;
  int calls = 0;                                  /* launcher calls (start_retrying_busy) */
  int early = 0;                                  /* the console's browser is being closed before the launch */
  if(game_link && !gs.title_id[0]) {
    /* From the console's browser the page goes at once, as if the PS button had been pressed at the tap: a launch that has to wait
       for ShadowMountPlus to mount the game takes seconds, and the page stood in front of all of them (13.10.2026). A refusal or an
       offer that the page would have shown goes out as a notification of the console instead. */
    early = on_console && ps5tm_library_close_browser() == 0;
    unsigned slow = early ? slow_start_begin(name) : 0;
    int anyway = 0;
    rc = start_retrying_busy(id, &anyway, &calls);
    if(early) slow_start_end(slow);
    if(rc >= 0 || anyway) {
      remember_started(id);
      int closing;
      if(early) { ps5tm_library_hand_over(id, 0); closing = 1; }                /* only the front is left */
      else closing = on_console && ps5tm_library_hand_over(id, 1) == 0;
      char how[48];
      if(anyway) snprintf(how, sizeof(how), "läuft (Antwort 0x%08X)", (unsigned)rc);
      else       snprintf(how, sizeof(how), "App-ID 0x%X", (unsigned)rc);
      PS5TM_INFO("library_started", "Gestartet: %s (%s), %s, %d. Startaufruf, angefragt von %s%s.",
                 name, id, how, calls, req->peer[0] ? req->peer : "?",
                 !on_console ? ""
                 : closing ? " (Browser der Konsole, wird geschlossen)"
                           : " (Browser der Konsole, bleibt offen)");
      snprintf(out, sizeof(out),
               "{\"ok\":true,\"started\":true,\"app_id\":%d,\"on_console\":%s,"
               "\"closing\":%s}",
               anyway ? -1 : rc, on_console ? "true" : "false",
               closing ? "true" : "false");
      ps5tm_http_send_json(fd, 200, out);
      return;
    }
  }

  /* 0x80940010: another game is running — the launcher refuses and closes
     nothing (test of 29.09.2026: Two Point Hospital while Tetris ran). The
     game-state reading can miss a game started behind the console's browser
     or across an app restart; the launcher's answer does not, and the kernel
     names the game. */
  if((unsigned)rc == 0x80940010u) {
    char run_id[16] = "", run_name[128] = "";
    if(running_by_kernel(run_id, sizeof(run_id), run_name, sizeof(run_name)) == 0 &&
       strcmp(run_id, id)) {
      if(close_id[0] && !strcmp(close_id, run_id)) {
        char err[160];
        if(sw_start(run_id, run_name, id, name, link, on_console, err,
                    sizeof(err)) != 0) {
          release_start(id);
          ps5tm_http_send_error(fd, 409, "busy", err);
          return;
        }
        snprintf(out, sizeof(out), "{\"ok\":true,\"state\":\"closing\","
                 "\"closing\":\"%s\",\"then\":\"%s\"}", run_id, id);
        ps5tm_http_send_json(fd, 202, out);
        return;
      }
      release_start(id);
      if(early) ps5tm_notify("„%s“ läuft noch und muss zuerst beendet werden.", run_name);   /* the page is gone */
      send_other_running(fd, run_id, run_name, id, name);
      return;
    }
    release_start(id);
    if(early) ps5tm_notify("Es läuft noch ein anderes Spiel. Bitte schließe es zuerst über das Menü der PS-Taste.");
    ps5tm_http_send_error(fd, 409, "other_running_unknown",
                          "Es läuft noch ein anderes Spiel. Bitte schließe es "
                          "zuerst über das Menü der PS-Taste.");
    return;
  }

  if(ps5tm_library_cover(id, icon, sizeof(icon)) != 0) icon[0] = 0;
  int nrc = ps5tm_notify_action(name, "Zum Spielen „Starten“ wählen",
                                icon[0] ? icon : NULL, "Starten", link);
  if(nrc != 0) {
    char msg[160];
    snprintf(msg, sizeof(msg), "Die Konsole hat weder den Start (0x%08X) noch die "
             "Meldung (0x%08X) angenommen.", (unsigned)rc, (unsigned)nrc);
    release_start(id);
    if(early) ps5tm_notify("„%s“ ließ sich nicht starten (0x%08X).", name, (unsigned)rc);
    ps5tm_http_send_error(fd, 503, "launch_refused", msg);
    return;
  }
  remember_started(id);
  PS5TM_INFO("library_launch_offered",
             "Start angeboten: %s (%s) über %s — der direkte Start ergab 0x%08X (%d Startaufrufe).",
             name, id, link, (unsigned)rc, calls);
  snprintf(out, sizeof(out),
           "{\"ok\":true,\"started\":false,\"via\":\"notification\","
           "\"already_running\":%s,\"other_running\":false,\"code\":\"0x%08X\"}",
           same_running ? "true" : "false", (unsigned)rc);
  ps5tm_http_send_json(fd, 200, out);
}


/* "Spiel beenden". The page names the game it shows as running; another one
   is never closed in its place. */
static void
handle_library_close(int fd, const ps5tm_request_t *req) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *jid = body ? cJSON_GetObjectItem(body, "id") : NULL;
  char id[16] = "";
  if(cJSON_IsString(jid)) snprintf(id, sizeof(id), "%s", jid->valuestring);
  cJSON_Delete(body);

  ps5tm_gamestate_t gs;
  ps5tm_gamestate_get(&gs);
  char run_id[16] = "", run_name[128] = "";
  if(gs.title_id[0]) {
    snprintf(run_id, sizeof(run_id), "%s", gs.title_id);
    snprintf(run_name, sizeof(run_name), "%s",
             gs.title_name[0] ? gs.title_name : gs.title_id);
  } else if(running_by_kernel(run_id, sizeof(run_id), run_name,
                              sizeof(run_name)) != 0) {
    ps5tm_http_send_error(fd, 409, "no_game", "Es läuft kein Spiel.");
    return;
  }
  if(!id[0] || strcmp(id, run_id)) {
    char msg[256];
    snprintf(msg, sizeof(msg), "Gerade läuft „%s“, nicht das genannte Spiel. "
             "Die Seite neu laden und erneut versuchen.", run_name);
    ps5tm_http_send_error(fd, 409, "not_running", msg);
    return;
  }

  char err[640];
  if(sw_start(run_id, run_name, "", "", "", 0, err, sizeof(err)) != 0) {
    ps5tm_http_send_error(fd, 409, "busy", err);
    return;
  }
  PS5TM_INFO("game_close_requested", "Beenden von %s (%s) angefordert von %s.",
             run_name, run_id, req->peer[0] ? req->peer : "?");
  char out[96];
  snprintf(out, sizeof(out), "{\"ok\":true,\"state\":\"closing\",\"closing\":\"%s\"}",
           run_id);
  ps5tm_http_send_json(fd, 202, out);
}

static void
handle_library_close_status(int fd) {
  sw_job_t job;
  pthread_mutex_lock(&g_sw_lock);
  job = g_sw;
  pthread_mutex_unlock(&g_sw_lock);
  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "ok", 1);
  cJSON_AddStringToObject(root, "state", k_sw_state[job.state]);
  cJSON_AddStringToObject(root, "closing", job.close_id);
  cJSON_AddStringToObject(root, "then", job.then_id);
  cJSON_AddStringToObject(root, "message", job.message);
  send_cjson(fd, 200, root);
}


/* Copying a game folder (gamecopy.c). The folder comes from the game list,
   never from the request; the request names only a drive the console has
   and one of two fixed destinations. */
static void
send_cjson(int fd, int status, cJSON *root) {
  char *txt = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if(!txt) {
    ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher.");
    return;
  }
  ps5tm_http_send_json(fd, status, txt);
  free(txt);
}

/* The value of a query parameter with its %XX escapes decoded (a path is sent as encodeURIComponent makes it: the slashes are %2F). */
static void
query_param_decoded(const char *query, const char *key, char *out, size_t out_len) {
  char raw[1024];                                            /* 320 characters of a path with every byte escaped (%XX) need 960 (audit 18.11.2026, F-316) */
  query_param(query, key, raw, sizeof(raw));
  size_t o = 0, i = 0;
  for(; raw[i] && o + 1 < out_len; i++) {
    if(raw[i] == '%' && isxdigit((unsigned char)raw[i + 1]) && isxdigit((unsigned char)raw[i + 2])) {
      char h[3] = { raw[i + 1], raw[i + 2], 0 };
      const long c = strtol(h, NULL, 16);
      if(c == 0) { raw[i] = '\0'; break; }                    /* %00 ends the value: it is no part of a path */
      out[o++] = (char)c;
      i += 2;
    } else {
      out[o++] = raw[i];
    }
  }
  out[o] = '\0';
  /* Too long for `out` (or already for `raw`): no value at all, as a POST with the same path gets. A shortened path would
     be judged as another folder (audit 28.11.2026). */
  if(raw[i] || strlen(raw) >= sizeof(raw) - 1) out[0] = '\0';
}

/* "Original danach" (origafter.c): what the person can choose for the original of a game after a conversion, a copy or an unpack. */
static void
handle_orig_plan(int fd, const ps5tm_request_t *req) {
  char id[16];
  query_title_id(req->query, id, sizeof(id));
  int http = 200;
  cJSON *root = ps5tm_orig_plan_json(id, &http);
  if(!root) {
    ps5tm_http_send_error(fd, http, "not_found", "Zu diesem Spiel gibt es kein Original, das sich löschen oder verschieben lässt.");
    return;
  }
  send_cjson(fd, 200, root);
}

/* GET ?id=&dest= (the path percent-encoded) or POST {id, dest}: may the original be moved there? */
static void
handle_orig_check(int fd, const ps5tm_request_t *req, int is_post) {
  char id[16] = "", dest[320] = "";
  if(is_post) {
    cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
    const cJSON *ji = body ? cJSON_GetObjectItem(body, "id") : NULL, *jd = body ? cJSON_GetObjectItem(body, "dest") : NULL;
    if(cJSON_IsString(ji) && strlen(ji->valuestring) < sizeof(id)) snprintf(id, sizeof(id), "%s", ji->valuestring);
    if(cJSON_IsString(jd) && strlen(jd->valuestring) < sizeof(dest)) snprintf(dest, sizeof(dest), "%s", jd->valuestring);
    cJSON_Delete(body);
  } else {
    query_title_id(req->query, id, sizeof(id));
    query_param_decoded(req->query, "dest", dest, sizeof(dest));
  }
  int http = 200;
  cJSON *root = ps5tm_orig_check_json(id, dest, &http);
  if(!root) {
    ps5tm_http_send_error(fd, http, "not_found", "Zu diesem Spiel gibt es kein Original, das sich löschen oder verschieben lässt.");
    return;
  }
  send_cjson(fd, 200, root);
}

/* Notes the choice for the original before a job is started (origafter.c): 1 when the request may go on, else the refusal has been sent. */
static int
orig_before(int fd, const char *kind, const char *id, const cJSON *body, ps5tm_orig_req_t *orq) {
  char oerr[400] = "";
  int ostat = ps5tm_orig_prepare_body(kind, id, body, orq, oerr, sizeof(oerr));
  if(ostat != 0) {
    ps5tm_http_send_error(fd, ostat, "orig_refused", oerr);
    return 0;
  }
  int arm = ps5tm_orig_arm(orq, kind);
  if(arm != 0) {
    if(arm == -2) ps5tm_http_send_error(fd, 409, "orig_open", "Für dieses Spiel läuft oder wartet schon ein Vorgang mit einer Wahl für das Original.");
    else ps5tm_http_send_error(fd, 409, "orig_full", "Zu viele offene Auswahlen für das Original.");
    return 0;
  }
  return 1;
}

static void
handle_copy_plan(int fd, const ps5tm_request_t *req) {
  char id[16], err[256] = "";
  query_title_id(req->query, id, sizeof(id));
  cJSON *root = ps5tm_gamecopy_plan(id, err, sizeof(err));
  if(!root) {
    ps5tm_http_send_error(fd, 409, "not_copyable", err);
    return;
  }
  send_cjson(fd, 200, root);
}

static void
handle_copy_start(int fd, const ps5tm_request_t *req) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *jid  = body ? cJSON_GetObjectItem(body, "id")     : NULL;
  const cJSON *jdst = body ? cJSON_GetObjectItem(body, "target") : NULL;
  const cJSON *jm   = body ? cJSON_GetObjectItem(body, "mode")   : NULL;
  char id[16] = "", target[40] = "", mode[12] = "";
  if(cJSON_IsString(jid))  snprintf(id, sizeof(id), "%s", jid->valuestring);
  if(cJSON_IsString(jdst)) snprintf(target, sizeof(target), "%s", jdst->valuestring);
  if(cJSON_IsString(jm))   snprintf(mode, sizeof(mode), "%s", jm->valuestring);
  ps5tm_orig_req_t orq;                       /* "orig_after" / "orig_dest": what to do with the original afterwards (origafter.c) */
  int orig_ok = orig_before(fd, "copy", id, body, &orq);
  cJSON_Delete(body);
  if(!orig_ok) return;

  char err[640] = "";
  int status = ps5tm_gamecopy_start(id, target, mode, err, sizeof(err));
  ps5tm_orig_commit(&orq, "copy", status == 200);
  if(status != 200) {
    ps5tm_http_send_error(fd, status, "copy_refused", err);
    return;
  }
  send_cjson(fd, 200, ps5tm_gamecopy_status());
}

/* Deleting a game or one of the app's backups (gamedelete.c). The plan is a POST: it hands out the token that a
   start must carry, so it is a step of its own and not something a link could do. Both name what to delete in the body
   ({"kind":"game"|"backup","id":title id or backup path}). */
static void
delete_args(const ps5tm_request_t *req, char *kind, size_t kl, char *id, size_t il, char *tok, size_t tl) {
  kind[0] = id[0] = tok[0] = 0;
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *k = body ? cJSON_GetObjectItem(body, "kind") : NULL;
  const cJSON *i = body ? cJSON_GetObjectItem(body, "id") : NULL;
  const cJSON *t = body ? cJSON_GetObjectItem(body, "confirm") : NULL;
  if(cJSON_IsString(k)) snprintf(kind, kl, "%s", k->valuestring);
  if(cJSON_IsString(i)) snprintf(id, il, "%s", i->valuestring);
  if(cJSON_IsString(t)) snprintf(tok, tl, "%s", t->valuestring);
  cJSON_Delete(body);
}

static void
handle_delete_plan(int fd, const ps5tm_request_t *req) {
  char kind[16], id[320], tok[40];
  delete_args(req, kind, sizeof(kind), id, sizeof(id), tok, sizeof(tok));
  int http = 0;
  cJSON *root = ps5tm_gamedelete_plan(kind, id, &http);
  if(!root) {
    ps5tm_http_send_error(fd, http == 404 ? 404 : 400, http == 404 ? "not_found" : "bad_request",
                          http == 404 ? "Das gibt es nicht (mehr)." : "Ungültige Angabe.");
    return;
  }
  send_cjson(fd, 200, root);
}

static void
handle_delete_start(int fd, const ps5tm_request_t *req) {
  char kind[16], id[320], tok[40], err[640] = "";
  delete_args(req, kind, sizeof(kind), id, sizeof(id), tok, sizeof(tok));
  int status = ps5tm_gamedelete_start(kind, id, tok, err, sizeof(err));
  if(status != 200) {
    ps5tm_http_send_error(fd, status, "delete_refused", err);
    return;
  }
  send_cjson(fd, 200, ps5tm_gamedelete_status());
}

/* Converting (gameconvert.c): the request names a title, "exfat" or
   "ffpfsc", a drive and one of the two destinations copying knows. */
static void
handle_convert_plan(int fd, const ps5tm_request_t *req) {
  char id[16], err[256] = "";
  query_title_id(req->query, id, sizeof(id));
  cJSON *root = ps5tm_gameconvert_plan(id, err, sizeof(err));
  if(!root) {
    ps5tm_http_send_error(fd, 409, "not_convertible", err);
    return;
  }
  send_cjson(fd, 200, root);
}

static void
handle_convert_start(int fd, const ps5tm_request_t *req) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *jid  = body ? cJSON_GetObjectItem(body, "id")     : NULL;
  const cJSON *jop  = body ? cJSON_GetObjectItem(body, "op")     : NULL;
  const cJSON *jdst = body ? cJSON_GetObjectItem(body, "target") : NULL;
  const cJSON *jm   = body ? cJSON_GetObjectItem(body, "mode")   : NULL;
  /* "name": a template for the result's name ({titel}, {id}, {version}, {quelle}, also {title} and {source}; empty = the name of the source), cvname.h */
  const cJSON *jn   = body ? cJSON_GetObjectItem(body, "name")   : NULL;
  char tpl[200] = "";
  if(cJSON_IsString(jn)) {
    if(strlen(jn->valuestring) >= sizeof(tpl)) {            /* refused, not cut: what was checked is what starts */
      cJSON_Delete(body);
      ps5tm_http_send_error(fd, 400, "name_too_long", "Die Vorlage für den Namen ist zu lang (höchstens 199 Bytes).");
      return;
    }
    snprintf(tpl, sizeof(tpl), "%s", jn->valuestring);
  }
  int ampr = body && cJSON_IsTrue(cJSON_GetObjectItem(body, "ampr_index"));
  /* "whole_game": true - a PS4 source marked as an update is the whole game with its update installed (op "ps4pkg", the plan's "ps4_update") */
  const int whole = body && cJSON_IsTrue(cJSON_GetObjectItem(body, "whole_game"));
  /* "pack": "lz4" | "zstd" (exfat and ffpkg only: Dump Forge writes the image with the game packed into asset packs on the way), "pack_level", "pack_runtime" (19.11.2026) */
  ps5tm_cvpack_t cvpack;
  char perr[200] = "";
  const int pst = ps5tm_cvpack_parse(body, &cvpack, perr, sizeof(perr));
  if(pst != 0) {
    cJSON_Delete(body);
    ps5tm_http_send_error(fd, pst, "convert_pack_invalid", perr);
    return;
  }
  /* "dlc": content ids that get a debug package of their own after the game's (format FPKG, Dump Forge 0.6.1, 30.11.2026) */
  ps5tm_cvdlc_t cvdlc;
  if(ps5tm_cvdlc_parse(body, &cvdlc, perr, sizeof(perr)) != 0) {
    cJSON_Delete(body);
    ps5tm_http_send_error(fd, 400, "convert_dlc_invalid", perr);
    return;
  }
  /* "verify": "full" (the default) reads the whole result back and writes the checksum file; "quick" checks the structure and a
     sample and writes no checksum file (10.11.2026) */
  const cJSON *jv = body ? cJSON_GetObjectItem(body, "verify") : NULL;
  int quick = cJSON_IsString(jv) && !strcmp(jv->valuestring, "quick");
  char id[16] = "", op[12] = "", target[40] = "", mode[12] = "";
  if(cJSON_IsString(jid))  snprintf(id, sizeof(id), "%s", jid->valuestring);
  if(cJSON_IsString(jop))  snprintf(op, sizeof(op), "%s", jop->valuestring);
  if(cJSON_IsString(jdst)) snprintf(target, sizeof(target), "%s", jdst->valuestring);
  if(cJSON_IsString(jm))   snprintf(mode, sizeof(mode), "%s", jm->valuestring);
  ps5tm_orig_req_t orq;                       /* "orig_after" / "orig_dest": what to do with the original afterwards (origafter.c) */
  int orig_ok = orig_before(fd, "convert", id, body, &orq);
  cJSON_Delete(body);
  if(!orig_ok) return;

  char err[640] = "";
  int status = ps5tm_gameconvert_start(id, op, ampr, target, mode, quick, whole, tpl, cvpack.kind ? &cvpack : NULL, cvdlc.n ? &cvdlc : NULL, 0, err, sizeof(err));
  ps5tm_orig_commit(&orq, "convert", status == 200);
  if(status != 200) {
    ps5tm_http_send_error(fd, status, "convert_refused", err);
    return;
  }
  send_cjson(fd, 200, ps5tm_gameconvert_status());
}

/* The check before the start: POST {id, op, target, mode, name[, whole_game, pack…, dlc]}; the answer lists everything that speaks for or against it (gameconvert.c).
   POST, not GET: the name is free text (a template), and the query of a GET is not decoded here. */
static void
handle_convert_check(int fd, const ps5tm_request_t *req) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  char id[16] = "", op[12] = "", target[40] = "", mode[12] = "", tpl[200] = "", err[400] = "";
  const char *keys[5] = { "id", "op", "target", "mode", "name" };
  char *dst[5] = { id, op, target, mode, tpl };
  const size_t cap[5] = { sizeof(id), sizeof(op), sizeof(target), sizeof(mode), sizeof(tpl) };
  for(int i = 0; i < 5; i++) {
    const cJSON *j = body ? cJSON_GetObjectItem(body, keys[i]) : NULL;
    if(cJSON_IsString(j)) {
      if(strlen(j->valuestring) >= cap[i]) {                 /* refused, not cut */
        cJSON_Delete(body);
        ps5tm_http_send_error(fd, 400, "value_too_long", i == 4 ? "Die Vorlage für den Namen ist zu lang (höchstens 199 Bytes)." : "Eine Angabe ist zu lang.");
        return;
      }
      snprintf(dst[i], cap[i], "%s", j->valuestring);
    }
  }
  ps5tm_cvpack_t cvpack;
  const int pst = ps5tm_cvpack_parse(body, &cvpack, err, sizeof(err));
  ps5tm_cvdlc_t cvdlc;
  const int dlc_st = pst != 0 ? pst : ps5tm_cvdlc_parse(body, &cvdlc, err, sizeof(err));
  const int whole = body && cJSON_IsTrue(cJSON_GetObjectItem(body, "whole_game"));
  cJSON_Delete(body);
  if(dlc_st != 0) {
    ps5tm_http_send_error(fd, dlc_st, pst != 0 ? "convert_pack_invalid" : "convert_dlc_invalid", err);
    return;
  }
  cJSON *root = ps5tm_gameconvert_check(id, op, target, mode, tpl, whole, cvpack.kind ? &cvpack : NULL, cvdlc.n ? &cvdlc : NULL, err, sizeof(err));
  if(!root) {
    ps5tm_http_send_error(fd, 409, "convert_check_failed", err);
    return;
  }
  send_cjson(fd, 200, root);
}

/* The queue of conversions (convqueue.c): GET the list, POST {action: add | remove | retry | start | stop | clear, ...}. */
static void
handle_convert_queue(int fd, const ps5tm_request_t *req, int is_post) {
  if(is_post) {
    cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
    char err[400] = "";
    int status = ps5tm_convqueue_action(body, err, sizeof(err));
    cJSON_Delete(body);
    if(status != 200) {
      ps5tm_http_send_error(fd, status, "convert_queue_refused", err);
      return;
    }
  }
  send_cjson(fd, 200, ps5tm_convqueue_status());
}

/* Moving and unpacking, done by ShadowMountPlus (gamemove.c). The request
   names a title, "move" or "unpack", and a destination the plan offered. */
static void
handle_storage_plan(int fd, const ps5tm_request_t *req) {
  char id[16], op[12], err[256] = "";
  query_title_id(req->query, id, sizeof(id));
  query_param(req->query, "op", op, sizeof(op));
  cJSON *root = ps5tm_gamemove_plan(id, op, err, sizeof(err));
  if(!root) {
    ps5tm_http_send_error(fd, 409, "not_possible", err);
    return;
  }
  send_cjson(fd, 200, root);
}

static void
handle_storage_start(int fd, const ps5tm_request_t *req) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *jid  = body ? cJSON_GetObjectItem(body, "id")     : NULL;
  const cJSON *jop  = body ? cJSON_GetObjectItem(body, "op")     : NULL;
  const cJSON *jdst = body ? cJSON_GetObjectItem(body, "target") : NULL;
  char id[16] = "", op[12] = "", target[128] = "";
  if(cJSON_IsString(jid))  snprintf(id, sizeof(id), "%s", jid->valuestring);
  if(cJSON_IsString(jop))  snprintf(op, sizeof(op), "%s", jop->valuestring);
  if(cJSON_IsString(jdst)) snprintf(target, sizeof(target), "%s", jdst->valuestring);
  /* An unpack leaves the image; what to do with it ("orig_after": keep | delete | move, and the older "delete_source": true = delete) is carried
     out by the app after the unpack ended well and was looked at (origafter.c), no longer by ShadowMountPlus (delete_source is not passed on). */
  const int unpack = !strcmp(op, "unpack");
  ps5tm_orig_req_t orq;
  memset(&orq, 0, sizeof(orq));
  int orig_ok = !unpack || orig_before(fd, "unpack", id, body, &orq);
  cJSON_Delete(body);
  if(!orig_ok) return;

  char err[256] = "";
  int status = ps5tm_gamemove_start(id, op, target, 0, err, sizeof(err));
  if(unpack) ps5tm_orig_commit(&orq, "unpack", status == 200);
  if(status != 200) {
    ps5tm_http_send_error(fd, status, "storage_refused", err);
    return;
  }
  cJSON *job = ps5tm_gamemove_status(err, sizeof(err));
  if(!job) {
    ps5tm_http_send_json(fd, 200, "{\"ok\":true,\"active\":true}");
    return;
  }
  send_cjson(fd, 200, job);
}

static void
handle_storage_status(int fd) {
  char err[256] = "";
  cJSON *job = ps5tm_gamemove_status(err, sizeof(err));
  if(!job) {
    /* No ShadowMountPlus on this console (its process is not there): then there is no job of its, and that is an answer, not a fault. The
       full-screen app asks this every 10 s, and each 503 went into the log as a warning: an hour without ShadowMountPlus washed everything else
       out of it (seen on the Slim, 05.12.2026). The record is the idle one of ShadowMountPlus, cut to the fields the pages read. A
       ShadowMountPlus that runs and does not answer, and a process table that cannot be read, stay a 503. */
    if(ps5tm_procmgr_pid_by_name("shadowmountplus.elf") == -1) {
      ps5tm_http_send_json(fd, 200, "{\"ok\":true,\"smp\":false,\"job_id\":0,\"operation\":\"\",\"state\":\"idle\",\"active\":false,"
                                    "\"cancellable\":false,\"title_id\":\"\"}");
      return;
    }
    ps5tm_http_send_error(fd, 503, "smp_unavailable", err);
    return;
  }
  send_cjson(fd, 200, job);
}

/* The job cards in one answer (12.12.2026): the full-screen app asked the five job routes and the queue one by one, every 10 s with
   nothing running (six requests) and every second while a job ran. Each part is exactly what its own route answers, so the client
   reads it the same way; a part that is null had no answer (ShadowMountPlus running but silent: storage_error says why, as the
   503 of its route did). Asking it has the same effects as asking the six routes. */
static void
jobs_cards_add(cJSON *o, const char *key, cJSON *part) {
  if(part) cJSON_AddItemToObject(o, key, part);
  else cJSON_AddNullToObject(o, key);
}

static void
handle_jobs_cards(int fd) {
  cJSON *o = cJSON_CreateObject();
  if(!o) { ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
  cJSON_AddBoolToObject(o, "ok", 1);
  jobs_cards_add(o, "copy", ps5tm_gamecopy_status());
  jobs_cards_add(o, "convert", ps5tm_gameconvert_status());
  jobs_cards_add(o, "image", ps5tm_imgjob_status());
  char err[256] = "";
  cJSON *move = ps5tm_gamemove_status(err, sizeof(err));
  if(!move && ps5tm_procmgr_pid_by_name("shadowmountplus.elf") == -1)        /* as handle_storage_status: no ShadowMountPlus, no job */
    move = cJSON_Parse("{\"ok\":true,\"smp\":false,\"job_id\":0,\"operation\":\"\",\"state\":\"idle\",\"active\":false,"
                       "\"cancellable\":false,\"title_id\":\"\"}");
  else if(!move) cJSON_AddStringToObject(o, "storage_error", err);
  jobs_cards_add(o, "storage", move);
  jobs_cards_add(o, "delete", ps5tm_gamedelete_status());
  jobs_cards_add(o, "queue", ps5tm_convqueue_status());
  send_cjson(fd, 200, o);
}


/* ------------------------------------------------------------------ system */

/* How many seconds ago the wall clock showed `then`; 0 when it was set back since (without this the page read an age of billions of years). */
static double
wall_age_s(uint64_t then) {
  const uint64_t now = ps5tm_now_ms();
  return now > then ? (double)((now - then) / 1000) : 0;
}

static void
handle_system(int fd) {
  ps5tm_sysinfo_t info;
  ps5tm_sysinfo_get(&info);

  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject  (root, "ok", 1);
  cJSON_AddStringToObject(root, "model", info.model);
  if(info.serial_masked[0])
    cJSON_AddStringToObject(root, "serial_masked", info.serial_masked);
  /* The whole serial number only when the person chose it (setting serial_full, off by default): the app has no login, so what is sent here
     can be read by every device on the home network. serial_full is always sent, so the pages know which way the switch stands. */
  ps5tm_config_lock();
  const int serial_full = g_config.serial_full ? 1 : 0;
  const unsigned probe_mask = g_config.probe_mask;            /* read under the lock: a PUT copies the whole config (F9) */
  ps5tm_config_unlock();
  cJSON_AddBoolToObject(root, "serial_full", serial_full);
  if(serial_full && info.serial[0])
    cJSON_AddStringToObject(root, "serial", info.serial);

  char fwstr[16];
  snprintf(fwstr, sizeof(fwstr), "0x%08X", info.firmware);
  cJSON_AddStringToObject(root, "firmware_raw", fwstr);

  char fwtext[24];
  ps5tm_platform_firmware_text(info.firmware, fwtext, sizeof(fwtext));
  cJSON_AddStringToObject(root, "firmware_version", fwtext);
  cJSON_AddStringToObject(root, "firmware_group",
                          ps5tm_platform_firmware_group(info.firmware));
  cJSON_AddStringToObject(root, "app_version", PS5TM_VERSION);
  /* The build mark of the page files (tools/gen_assets.py): the page compares it with its own, so a new ELF with the same version
     number still makes an open page say that it is old (08.12.2026) */
  cJSON_AddStringToObject(root, "app_build", ps5tm_assets_build);

  /* What the system itself calls its software version. Kept beside our own
     decode rather than replacing it — if the two ever disagree, that is a
     fact worth seeing, not one to paper over. */
  if(info.firmware_text_valid)
    cJSON_AddStringToObject(root, "firmware_reported", info.firmware_text);

  if(info.uptime_valid)
    cJSON_AddNumberToObject(root, "uptime_sec", (double)info.uptime_sec);

  /* operating_time_sec, boot_count, icc_raw, thermal_alert, power_up_cause,
     product_shape, ram and vram were removed on 31.07.2026 — the calls behind
     them succeed and return nothing on this firmware. See sysinfo.c. */

  {
    cJSON *net = cJSON_AddObjectToObject(root, "network");
    /* Whether the probe ran at all. Without this a console that was never
       asked looks exactly like one with no network — and the page said "keine
       Angaben verfügbar" while being served over that very network, with no
       hint that a switch under "Zusatzabfragen" was all it needed. The
       controller object has carried its probe_mask for this reason all along;
       the network object did not. */
    cJSON_AddBoolToObject(net, "probed",
                          (probe_mask & PS5TM_PROBE_NETDISP) != 0);
    cJSON_AddBoolToObject(net, "up", info.net_up);
    if(info.net_up) {
      cJSON_AddStringToObject(net, "kind", info.net_wifi ? "wlan" : "kabel");
      if(info.net_ip[0])   cJSON_AddStringToObject(net, "ip",   info.net_ip);
      if(info.net_ssid[0]) cJSON_AddStringToObject(net, "ssid", info.net_ssid);
      if(info.net_rssi_valid)
        cJSON_AddNumberToObject(net, "signal_pct", info.net_rssi_pct);
      if(info.net_link_valid)
        cJSON_AddNumberToObject(net, "link_mbit", info.net_link_mbit);
      if(info.net_band_valid)
        cJSON_AddNumberToObject(net, "band_ghz", info.net_band_ghz10 / 10.0);
    }
  }

  if(info.tv_name[0] || info.tv_resolution_valid) {
    cJSON *tv = cJSON_AddObjectToObject(root, "display");
    if(info.tv_name[0]) cJSON_AddStringToObject(tv, "name", info.tv_name);
    if(info.tv_resolution_valid) {
      cJSON_AddNumberToObject(tv, "width",  info.tv_width);
      cJSON_AddNumberToObject(tv, "height", info.tv_height);
    }
    if(info.tv_refresh_valid)
      cJSON_AddNumberToObject(tv, "refresh_hz", info.tv_refresh_hz);
    if(info.tv_hdr_valid) cJSON_AddBoolToObject(tv, "hdr", info.tv_hdr);
  }

  {
    ps5tm_pad_t pad;
    ps5tm_pad_get(&pad);

    cJSON *c = cJSON_AddObjectToObject(root, "controller");
    cJSON_AddNumberToObject(c, "probe_mask", probe_mask);
    cJSON_AddBoolToObject(c, "connected", pad.connected);
    /* Always, not only on success. "connected: false" on its own cannot say
       whether the symbols are missing, the open was refused, or there really
       is no controller — and on 01.08.2026 all three looked identical from
       outside while a game was being played with that controller. */
    cJSON_AddNumberToObject(c, "probe_rc", pad.probe_rc);

    /* Whether a controller is genuinely in use. "connected" above cannot say
       — scePad refuses this process, so it is false even with a game being
       played. A logged press of the PS button is real evidence. */
    if(pad.press_seen) {
      cJSON_AddBoolToObject  (c, "in_use", 1);
      cJSON_AddNumberToObject(c, "press_device_id", pad.press_device_id);
      cJSON_AddNumberToObject(c, "press_age_s",
        pad.last_press_ms
          ? wall_age_s(pad.last_press_ms) : -1);
    }

    /* Read out of the kernel log, so it is a last-known figure, not a live
       one. The age travels with it — a stale percentage presented as current
       would be worse than none. */
    if(pad.from_log) {
      cJSON_AddBoolToObject  (c, "from_log", 1);
      cJSON_AddBoolToObject  (c, "restored", pad.restored_from_disk != 0);
      cJSON_AddNumberToObject(c, "battery_pct", pad.battery_pct);
      cJSON_AddBoolToObject  (c, "charging", pad.charging);
      cJSON_AddNumberToObject(c, "age_s",
        pad.battery_seen_ms
          ? wall_age_s(pad.battery_seen_ms) : -1);
    }

    if(pad.battery_valid && !pad.from_log) {
      cJSON_AddNumberToObject(c, "battery_pct", pad.battery_pct);
      cJSON_AddBoolToObject  (c, "charging", pad.charging);
      cJSON_AddBoolToObject  (c, "full",     pad.full);
      /* Until the offset has been confirmed against a full and an empty
         controller, say so — a number nobody can check is worse than one
         that admits what it is. */
      cJSON_AddBoolToObject  (c, "calibrated", pad.candidates == 1);
      cJSON_AddNumberToObject(c, "status_offset", pad.status_offset);
      cJSON_AddNumberToObject(c, "candidates",    pad.candidates);
      char sb[8];
      snprintf(sb, sizeof(sb), "0x%02X", pad.status_byte);
      cJSON_AddStringToObject(c, "status_byte", sb);
    }
    if(pad.raw_len > 0) {
      char hex[2 * 96 + 1];
      int  o = 0;
      for(int i = 0; i < pad.raw_len && o + 2 < (int)sizeof(hex); i++)
        o += snprintf(hex + o, sizeof(hex) - (size_t)o, "%02x", pad.raw[i]);
      cJSON_AddStringToObject(c, "raw", hex);
    }
  }

  {
    ps5tm_user_t prof;
    ps5tm_user_get(&prof);

    cJSON *u = cJSON_AddObjectToObject(root, "user");
    cJSON_AddBoolToObject  (u, "valid",    prof.valid);
    cJSON_AddNumberToObject(u, "name_max", prof.name_max);
    if(prof.valid) {
      char uid_hex[16];
      snprintf(uid_hex, sizeof(uid_hex), "0x%08X", prof.uid);
      cJSON_AddNumberToObject(u, "uid",     (double)prof.uid);
      cJSON_AddStringToObject(u, "uid_hex", uid_hex);
      cJSON_AddStringToObject(u, "username", prof.username);
      cJSON_AddBoolToObject  (u, "can_rename", prof.can_rename);
    }
  }

  {
    ps5tm_regstats_t rs;
    ps5tm_regstats_get(&rs);
    if(rs.nickname[0])
      cJSON_AddStringToObject(root, "console_name", rs.nickname);

    if(rs.language_valid || rs.time_zone_valid || rs.timezone_offset_valid ||
       rs.region_valid) {
      cJSON *loc = cJSON_AddObjectToObject(root, "locale");
      if(rs.language_valid)
        cJSON_AddNumberToObject(loc, "language", rs.language_code);
      if(rs.time_zone_valid)
        cJSON_AddNumberToObject(loc, "time_zone", rs.time_zone_code);
      if(rs.timezone_offset_valid)
        cJSON_AddNumberToObject(loc, "timezone_offset_min",
                                rs.timezone_offset_min);   /* raw, despite the name (seconds on the Pro) */
      if(rs.utc_offset_valid)
        cJSON_AddNumberToObject(loc, "utc_offset_raw", rs.utc_offset_sec);
      if(rs.summer_time_valid)
        cJSON_AddBoolToObject(loc, "summer_time", rs.summer_time_now);
      if(rs.local_offset_valid)
        cJSON_AddNumberToObject(loc, "local_offset_min", rs.local_offset_min);
      if(rs.region_valid)
        cJSON_AddStringToObject(loc, "region_code", rs.region_code);
    }
  }

  /* Memory and power state, read out of the console's log. The syscall route
     for memory returned nothing on this firmware and was removed in 1.9.5 —
     these figures come from SceShellCore's own printout instead. */
  {
    ps5tm_sysstate_t st;
    ps5tm_sysstate_get(&st);
    if(st.valid) {
      cJSON *m = cJSON_AddObjectToObject(root, "memory");
      if(st.rss_mb    > 0) cJSON_AddNumberToObject(m, "rss_mb",    st.rss_mb);
      if(st.kernel_mb > 0) cJSON_AddNumberToObject(m, "kernel_mb", st.kernel_mb);
      if(st.wire_mb   > 0) cJSON_AddNumberToObject(m, "wire_mb",   st.wire_mb);
      cJSON_AddNumberToObject(m, "swap_mb", st.swap_mb);
      if(st.pt_cpu_total > 0) {
        cJSON_AddNumberToObject(m, "pt_cpu_used",  st.pt_cpu_used);
        cJSON_AddNumberToObject(m, "pt_cpu_total", st.pt_cpu_total);
        cJSON_AddNumberToObject(m, "pt_gpu_used",  st.pt_gpu_used);
        cJSON_AddNumberToObject(m, "pt_gpu_total", st.pt_gpu_total);
      }
      if(st.proc_count) {
        cJSON *pa = cJSON_AddArrayToObject(m, "processes");
        for(int i = 0; i < st.proc_count; i++) {
          cJSON *e = cJSON_CreateObject();
          cJSON_AddStringToObject(e, "name",     st.procs[i].name);
          cJSON_AddNumberToObject(e, "used_mb",  st.procs[i].used_mb);
          cJSON_AddNumberToObject(e, "total_mb", st.procs[i].total_mb);
          cJSON_AddItemToArray(pa, e);
        }
      }

      cJSON *pw = cJSON_AddObjectToObject(root, "power_state");
      if(st.power_mode[0])
        cJSON_AddStringToObject(pw, "mode", st.power_mode);
      /* the figure of a "No user input" line that has not changed for five minutes is an old one: left out */
      if(st.idle_sec >= 0 && st.idle_seen_ms && ps5tm_mono_ms() - st.idle_seen_ms < 300000u)
        cJSON_AddNumberToObject(pw, "idle_s", st.idle_sec);
      cJSON_AddNumberToObject(pw, "age_s",
        st.seen_ms ? wall_age_s(st.seen_ms) : -1);
    }
  }

  cJSON *vols = cJSON_AddArrayToObject(root, "volumes");
  for(unsigned i = 0; i < info.volume_count; i++) {
    if(!ps5tm_volume_mounted_now(info.volumes[i].path)) continue;     /* an ejected or pulled drive stays in the five-second-old list for a moment */
    cJSON *v = cJSON_CreateObject();
    cJSON_AddStringToObject(v, "label", info.volumes[i].label);
    cJSON_AddStringToObject(v, "path",  info.volumes[i].path);
    cJSON_AddNumberToObject(v, "total_bytes", (double)info.volumes[i].total_bytes);
    cJSON_AddNumberToObject(v, "used_bytes",  (double)info.volumes[i].used_bytes);
    cJSON_AddNumberToObject(v, "free_bytes",  (double)info.volumes[i].free_bytes);
    if(ps5tm_usbeject_path_ok(info.volumes[i].path)) cJSON_AddBoolToObject(v, "ejectable", 1);
    cJSON_AddItemToArray(vols, v);
  }
  cJSON_AddBoolToObject(root, "usb_eject_blocked", ps5tm_usbeject_blocked());   /* the last eject did not come back: off until it is allowed again (usbeject.c) */

  char *txt = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if(!txt) {
    ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher.");
    return;
  }
  ps5tm_http_send(fd, 200, "OK", "application/json", txt, strlen(txt), NULL);
  free(txt);
}


/* ------------------------------------------------------------------ profile */

/* Renaming the console user.
 *
 * The uid is not taken from the request. The browser has no business naming
 * which account gets renamed — it would be one typo away from renaming a
 * different profile — so the payload resolves the foreground user itself and
 * the request only carries the new name. */
static void
handle_profile_username(int fd, const ps5tm_request_t *req) {
  cJSON *root = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *n = root ? cJSON_GetObjectItem(root, "name") : NULL;

  if(!cJSON_IsString(n) || !n->valuestring) {
    cJSON_Delete(root);
    ps5tm_http_send_error(fd, 400, "missing_name", "Kein Name angegeben.");
    return;
  }

  char name[PS5TM_USERNAME_MAX + 1];
  snprintf(name, sizeof(name), "%s", n->valuestring);
  int too_long = (strlen(n->valuestring) > PS5TM_USERNAME_MAX);
  cJSON_Delete(root);

  if(too_long) {
    ps5tm_http_send_error(fd, 400, "name_too_long",
                          "Die PS5 erlaubt höchstens 16 Zeichen.");
    return;
  }

  ps5tm_user_t prof;
  ps5tm_user_get(&prof);
  if(!prof.valid) {
    ps5tm_http_send_error(fd, 409, "no_user",
                          "Es konnte kein angemeldeter Benutzer ermittelt "
                          "werden.");
    return;
  }

  const char *why = NULL;
  if(ps5tm_user_set_name(prof.uid, name, &why) != 0) {
    ps5tm_http_send_error(fd, 400, "rename_failed",
                          why ? why : "Umbenennen fehlgeschlagen.");
    return;
  }

  /* Read it back rather than echoing the request: the console is the
     authority on what the name ended up as. */
  char now[PS5TM_USERNAME_MAX + 1] = {0};
  ps5tm_user_read_name(prof.uid, now, sizeof(now));

  cJSON *out = cJSON_CreateObject();
  cJSON_AddBoolToObject  (out, "ok", 1);
  cJSON_AddStringToObject(out, "username", now[0] ? now : name);
  char *txt = cJSON_PrintUnformatted(out);
  cJSON_Delete(out);
  if(!txt) {
    ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher.");
    return;
  }
  ps5tm_http_send(fd, 200, "OK", "application/json", txt, strlen(txt), NULL);
  free(txt);
}


/* ------------------------------------------------------------ account (offline + fake-signin) */

static void
handle_account_status(int fd)
{
  ps5tm_account_status_t s = ps5tm_account_status();
  ps5tm_account_entry_t list[PS5TM_ACCOUNT_SLOTS];
  int n = s.valid ? ps5tm_account_list(list, PS5TM_ACCOUNT_SLOTS) : 0;

  char hex[24];
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "valid", s.valid);
  snprintf(hex, sizeof(hex), "0x%08X", s.uid);
  cJSON_AddStringToObject(o, "uid", hex);
  cJSON_AddBoolToObject(o, "activated", s.activated);
  cJSON_AddBoolToObject(o, "fakesignin", s.fakesignin);
  snprintf(hex, sizeof(hex), "0x%016llX", (unsigned long long)s.account_id);
  cJSON_AddStringToObject(o, "account_id", hex);
  cJSON_AddStringToObject(o, "username", s.username);
  /* the accounts that can be activated: the console's users (OffAct lists the same) */
  cJSON *arr = cJSON_AddArrayToObject(o, "accounts");
  for(int i = 0; i < n; i++) {
    cJSON *a = cJSON_CreateObject();
    cJSON_AddNumberToObject(a, "slot", list[i].slot);
    cJSON_AddStringToObject(a, "name", list[i].name);
    snprintf(hex, sizeof(hex), "0x%016llX", (unsigned long long)list[i].id);
    cJSON_AddStringToObject(a, "id", hex);
    cJSON_AddStringToObject(a, "type", list[i].type);
    cJSON_AddNumberToObject(a, "flags", list[i].flags);
    cJSON_AddBoolToObject(a, "active", list[i].active);
    cJSON_AddItemToArray(arr, a);
  }
  char *txt = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  if(!txt) { ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
  ps5tm_http_send_json(fd, 200, txt);
  free(txt);
}

/* {"slot":N} or, from older callers, {"username":"…"}; "id":"0x…" optionally sets the account id (OffAct lets one edit it). */
static void
handle_account_activate(int fd, const ps5tm_request_t *req)
{
  cJSON *root = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *js = root ? cJSON_GetObjectItem(root, "slot") : NULL;
  const cJSON *jn = root ? cJSON_GetObjectItem(root, "username") : NULL;
  const cJSON *ji = root ? cJSON_GetObjectItem(root, "id") : NULL;

  uint64_t id = 0;
  if(cJSON_IsString(ji) && ji->valuestring && ji->valuestring[0]) {
    char *end = NULL;
    id = strtoull(ji->valuestring, &end, 16);
    if(end == ji->valuestring || *end) {
      cJSON_Delete(root);
      ps5tm_http_send_error(fd, 400, "bad_id", "Ungültige Konto-ID (hexadezimal, z. B. 0x1234).");
      return;
    }
  }

  const char *why = NULL;
  int rc, slot = 0;
  char name[PS5TM_ACCOUNT_NAME_BUF] = "";
  if(cJSON_IsNumber(js)) {
    slot = ps5tm_num_i32(js->valuedouble);
    rc = ps5tm_account_activate_slot(slot, id, &why);
  } else if(cJSON_IsString(jn) && jn->valuestring && jn->valuestring[0]) {
    snprintf(name, sizeof(name), "%s", jn->valuestring);
    rc = ps5tm_account_activate(name, &why);
  } else {
    cJSON_Delete(root);
    ps5tm_http_send_error(fd, 400, "missing_account", "Kein Benutzer ausgewählt.");
    return;
  }
  cJSON_Delete(root);
  if(rc != 0) {
    ps5tm_http_send_error(fd, 400, "activate_failed", why ? why : "Aktivierung fehlgeschlagen.");
    return;
  }

  /* what the account looks like now */
  ps5tm_account_entry_t list[PS5TM_ACCOUNT_SLOTS];
  int n = ps5tm_account_list(list, PS5TM_ACCOUNT_SLOTS);
  char buf[160];
  snprintf(buf, sizeof(buf), "{\"ok\":true}");
  for(int i = 0; i < n; i++) {
    if(slot ? list[i].slot == slot : !strcmp(list[i].name, name))
      snprintf(buf, sizeof(buf), "{\"ok\":true,\"slot\":%d,\"account_id\":\"0x%016llX\"}",
               list[i].slot, (unsigned long long)list[i].id);
  }
  ps5tm_http_send_json(fd, 200, buf);
}

static void
handle_account_fakesignin(int fd, const ps5tm_request_t *req)
{
  (void)req;
  const char *why = NULL;
  if(ps5tm_account_fakesignin(&why) != 0) {
    ps5tm_http_send_error(fd, 400, "fakesignin_failed",
                          why ? why : "Fake-Signin fehlgeschlagen.");
    return;
  }
  ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
}

static void
handle_account_restore(int fd)
{
  const char *why = NULL;
  if(ps5tm_account_restore(&why) != 0) {
    ps5tm_http_send_error(fd, 400, "restore_failed",
                          why ? why : "Zuruecksetzen fehlgeschlagen.");
    return;
  }
  ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
}


/* -------------------------------------------------------------- fan self-test */

static const char *
selftest_state_name(int s) {
  return s == 1 ? "requested" : s == 2 ? "running" : s == 3 ? "finished" : "idle";
}

static const char *
selftest_verdict_name(int v) {
  return v == 1 ? "responds" : v == 2 ? "no_response" : v == 3 ? "aborted" : v == 4 ? "not_possible" : "none";
}

static void
handle_fan_selftest(int fd, const ps5tm_request_t *req, int is_get, int is_post) {
  if(is_get) {
    ps5tm_fan_selftest_t t;
    ps5tm_fan_selftest_get(&t);
    cJSON *o = cJSON_CreateObject();
    if(!o) { ps5tm_http_send_error(fd, 503, "no_memory", "Zu wenig Speicher."); return; }
    cJSON_AddBoolToObject  (o, "ok", 1);
    cJSON_AddStringToObject(o, "state",   selftest_state_name(t.state));
    cJSON_AddStringToObject(o, "verdict", selftest_verdict_name(t.verdict));
    cJSON_AddStringToObject(o, "why",     t.why);
    cJSON_AddNumberToObject(o, "baseline_pct", t.baseline_pct);
    cJSON_AddNumberToObject(o, "peak_pct",     t.peak_pct);
    cJSON_AddNumberToObject(o, "rise_pct",     t.rise_pct);
    cJSON_AddNumberToObject(o, "threshold_c",  t.threshold_c);
    cJSON_AddNumberToObject(o, "hottest_c",    t.hottest_c);
    cJSON_AddNumberToObject(o, "elapsed_s",    t.elapsed_s);
    cJSON_AddNumberToObject(o, "limit_s",      t.limit_s);
    cJSON_AddNumberToObject(o, "finished_ms",  (double)t.finished_ms);
    cJSON *a = cJSON_AddArrayToObject(o, "samples");
    for(int i = 0; a && i < t.nsamples && i < PS5TM_SELFTEST_SAMPLES; i++)
      cJSON_AddItemToArray(a, cJSON_CreateNumber(t.samples[i]));
    send_cjson(fd, 200, o);
    return;
  }
  if(!is_post) {
    ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST erlaubt.");
    return;
  }
  cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *ja = b ? cJSON_GetObjectItem(b, "action") : NULL;
  char action[16] = "";
  if(cJSON_IsString(ja)) snprintf(action, sizeof(action), "%s", ja->valuestring);
  cJSON_Delete(b);
  if(!strcmp(action, "abort")) {
    ps5tm_fan_selftest_abort();
    ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
    return;
  }
  if(strcmp(action, "start")) {
    ps5tm_http_send_error(fd, 400, "invalid_action", "action muss \"start\" oder \"abort\" sein.");
    return;
  }
  char why[112] = "";
  int rc = ps5tm_fan_selftest_start(why, sizeof(why));
  if(rc == -1) { ps5tm_http_send_error(fd, 409, "selftest_busy", "Der Lüftertest läuft schon."); return; }
  if(rc != 0)  { ps5tm_http_send_error(fd, 409, "selftest_refused", why); return; }
  ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
}


/* ------------------------------------------------------------------- config */

static void
handle_config_get(int fd) {
  char body[4096];
  char bind_esc[160];
  char revert[96] = "";
  size_t o = 0;

  /* While a timed probe session is running the page can pick it up again
     after a reload: how long is left, and the mask that comes back. */
  unsigned back_mask = 0, left_s = 0;
  if(ps5tm_config_probe_revert_state(&back_mask, &left_s))
    snprintf(revert, sizeof(revert),
             ",\"probe_revert_in_s\":%u,\"probe_revert_mask\":%u",
             left_s, back_mask);

  /* ShadowMountPlus's automatic fakelib update, read from its config.ini (read-only here; changed with
     POST /api/v1/ampr-emu/smp-update). Read before the lock: it takes the config lock itself. */
  const int smp_update = ps5tm_amprlib_smp_update_on() ? 1 : 0;

  ps5tm_config_lock();
  json_escape(g_config.bind_address, bind_esc, sizeof(bind_esc));
  o += (size_t)snprintf(body + o, sizeof(body) - o,
      "{\"ok\":true,\"schema_version\":%u,\"mode\":\"%s\","
      "\"fan_threshold_c\":%u,\"fan_reapply_sec\":%u,"
      "\"warning_cpu_c\":%u,\"warning_soc_c\":%u,"
      "\"http_port\":%u,\"bind_address\":\"%s\",\"probe_mask\":%u%s,"
      "\"target_temp_c\":%u,\"target_min_c\":%u,\"target_max_c\":%u,"
      "\"threshold_min_c\":%u,\"threshold_max_c\":%u,"
      "\"safety_min_c\":%u,\"safety_max_c\":%u,"
      /* The five below are reported, not offered. They follow the profile —
         see the PUT handler. band_min_c/band_max_c used to sit here too and
         advertised a range of 5..30 that nothing could actually select; a
         limit on a value you cannot set is an invitation to a bug report. */
      "\"control_band_c\":%u,"
      "\"deadband_c\":%u,\"control_interval_s\":%u,\"average_window_s\":%u,"
      "\"max_step_pct\":%u,\"profile_owns_control_values\":true,"
      "\"safety_temp_c\":%u,"
      "\"warning_countdown_s\":%u,"
      "\"telemetry_retention_days\":%u,"
      "\"lightbar_enabled\":%u,"
      "\"lightbar_warn_c\":%u,"
      "\"lightbar_hot_c\":%u,"
      "\"ps_button_status\":%u,"
      "\"bg_pause\":%u,"
      "\"web_fullscreen\":%u,"
      "\"serial_full\":%u,"
      "\"update_check\":%u,"
      "\"library_cache\":%u,"
      "\"night_enabled\":%u,\"night_start_min\":%u,\"night_end_min\":%u,"
      "\"night_target_c\":%u,\"night_tz_offset_min\":%d,"
      "\"fan_cap_pct\":%u,\"fan_cap_min_pct\":%u,"
      "\"overheat_shutdown\":%u,"
      "\"overheat_fast_c\":%u,\"overheat_fast_min_c\":%u,\"overheat_fast_max_c\":%u,"
      "\"overheat_fast_s\":%u,\"overheat_fast_min_s\":%u,\"overheat_fast_max_s\":%u,"
      "\"overheat_slow_c\":%u,\"overheat_slow_min_c\":%u,\"overheat_slow_max_c\":%u,"
      "\"overheat_slow_min\":%u,\"overheat_slow_min_min\":%u,\"overheat_slow_max_min\":%u,"
      "\"warning_follows_target\":%u,"
      "\"tv_language\":\"%s\","
      "\"smp_version\":\"%s\","
      "\"smp_update_emulators\":%s,"
      "\"profile\":\"%s\","
      "\"curve\":[",
      g_config.schema_version,
      g_config.mode == PS5TM_MODE_AUTOMATIC ? "automatic" : "observe",
      g_config.fan_threshold_c, g_config.fan_reapply_sec,
      g_config.warning_cpu_c,
      g_config.warning_soc_c, g_config.http_port, bind_esc,
      g_config.probe_mask, revert,
      g_config.target_temp_c, PS5TM_TARGET_MIN_C, PS5TM_TARGET_MAX_C,
      PS5TM_THRESHOLD_MIN_C, PS5TM_THRESHOLD_MAX_C,
      PS5TM_SAFETY_MIN_C, PS5TM_SAFETY_MAX_C,
      g_config.control_band_c,
      g_config.deadband_c, g_config.control_interval_s,
      g_config.average_window_s, g_config.max_step_pct,
      g_config.safety_temp_c,
      g_config.warning_countdown_s,
      g_config.telemetry_retention_days,
      g_config.lightbar_enabled,
      g_config.lightbar_warn_c,
      g_config.lightbar_hot_c,
      g_config.ps_button_status,
      g_config.bg_pause,
      g_config.web_fullscreen,
      g_config.serial_full,
      g_config.update_check,
      g_config.library_cache,
      g_config.night_enabled, g_config.night_start_min, g_config.night_end_min,
      g_config.night_target_c, g_config.night_tz_offset_min,
      g_config.fan_cap_pct, PS5TM_FAN_CAP_MIN_PCT,
      g_config.overheat_shutdown,
      g_config.overheat_fast_c, PS5TM_OVERHEAT_FAST_MIN_C, PS5TM_OVERHEAT_FAST_MAX_C,
      g_config.overheat_fast_s, PS5TM_OVERHEAT_FAST_MIN_S, PS5TM_OVERHEAT_FAST_MAX_S,
      g_config.overheat_slow_c, PS5TM_OVERHEAT_SLOW_MIN_C, PS5TM_OVERHEAT_SLOW_MAX_C,
      g_config.overheat_slow_min, PS5TM_OVERHEAT_SLOW_MIN_MIN, PS5TM_OVERHEAT_SLOW_MAX_MIN,
      g_config.warning_follows_target,
      g_config.tv_language,
      g_config.smp_version,
      smp_update ? "true" : "false",
      g_config.profile == PS5TM_PROFILE_COOL       ? "cool"
      : g_config.profile == PS5TM_PROFILE_BALANCED ? "balanced"
                                                   : "comfort");

  for(unsigned i = 0; i < g_config.curve_len && o < sizeof(body) - 64; i++) {
    o += (size_t)snprintf(body + o, sizeof(body) - o,
                          "%s{\"temperature_c\":%u,\"duty_pct\":%u}",
                          i ? "," : "",
                          g_config.curve[i].temperature_c,
                          g_config.curve[i].duty_pct);
  }
  ps5tm_config_unlock();

  snprintf(body + o, sizeof(body) - o, "]}");
  ps5tm_http_send_json(fd, 200, body);
}


/* The answer to a saved change of the settings (PUT, import). A changed bind address is taken over by the accept loop
   within a second (http.c); the answer waits for that, so that it can say whether the page is now reachable only where the
   setting says. "127.0.0.1" used to be answered with a plain "ok" while the home network stayed in until the next start
   (audit 03.12.2026, H-1). The connection of this request runs on when the listener changes. */
static void
send_config_saved(int fd, const char *before_bind, const char *after_bind) {
  if(!strcmp(before_bind, after_bind)) {
    ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
    return;
  }
  if(ps5tm_http_wait_bind(after_bind, 3000) == 1) {
    ps5tm_http_send_json(fd, 200, "{\"ok\":true,\"bind_applied\":true}");
    return;
  }
  ps5tm_http_send_json(fd, 200,
      "{\"ok\":true,\"bind_applied\":false,\"restart_required\":true,\"code\":\"bind_restart_required\","
      "\"message\":\"Die Bind-Adresse ist gespeichert, ließ sich aber nicht sofort übernehmen: Bis zum nächsten Start "
      "der App lauscht die Weboberfläche weiter auf der bisherigen Adresse.\"}");
}

static void
handle_config_put(int fd, const ps5tm_request_t *req) {
  if(!req->body || !req->body_len) {
    ps5tm_http_send_error(fd, 400, "empty_body",
                          "Es wurden keine Daten übermittelt.");
    return;
  }

  cJSON *root = cJSON_Parse(req->body);
  if(!root) {
    ps5tm_http_send_error(fd, 400, "invalid_json",
                          "Die Konfiguration ist kein gültiges JSON.");
    return;
  }

  /* Refused before anything is touched: a bind address that cannot be bound
     would otherwise be accepted, saved, and only found out at the next start. */
  const cJSON *bind = cJSON_GetObjectItem(root, "bind_address");
  if(cJSON_IsString(bind) && !ps5tm_config_bind_valid(bind->valuestring)) {
    cJSON_Delete(root);
    ps5tm_http_send_error(fd, 400, "invalid_bind_address",
                          "bind_address muss eine IPv4-Adresse sein, "
                          "zum Beispiel 0.0.0.0.");
    return;
  }

  /* The port is where the page itself lives: a value the console cannot use
     leaves the person with no page to correct it on, and the tile fixed on
     8086 with nothing behind it. 0 and the like also arrive when a form sends
     an empty field as a number. */
  const cJSON *port = cJSON_GetObjectItem(root, "http_port");
  if(cJSON_IsNumber(port)) {
    if(port->valuedouble < 1024 || port->valuedouble > 65535) {
      cJSON_Delete(root);
      ps5tm_http_send_error(fd, 400, "invalid_port",
                            "http_port muss zwischen 1024 und 65535 liegen.");
      return;
    }
    unsigned want = ps5tm_num_u32(port->valuedouble);
    ps5tm_config_lock();
    unsigned have = g_config.http_port;
    ps5tm_config_unlock();
    if(want != have && !ps5tm_http_port_free(want)) {
      cJSON_Delete(root);
      char msg[96];
      snprintf(msg, sizeof(msg), "Port %u ist auf der Konsole schon belegt.", want);
      ps5tm_http_send_error(fd, 409, "port_in_use", msg);
      return;
    }
  }

  /* A timed probe session: probe_mask with probe_revert_after_s. */
  const cJSON *jmask   = cJSON_GetObjectItem(root, "probe_mask");
  const cJSON *jrevert = cJSON_GetObjectItem(root, "probe_revert_after_s");
  int      has_probe   = cJSON_IsNumber(jmask);
  unsigned revert_secs = 0;
  if(jrevert) {
    if(!has_probe || !cJSON_IsNumber(jrevert) ||
       jrevert->valuedouble < 10 || jrevert->valuedouble > 900) {
      cJSON_Delete(root);
      ps5tm_http_send_error(fd, 400, "invalid_probe_revert",
                            "probe_revert_after_s braucht probe_mask und "
                            "muss zwischen 10 und 900 liegen.");
      return;
    }
    revert_secs = ps5tm_num_u32(jrevert->valuedouble);
  }

  ps5tm_config_lock();
  ps5tm_config_t next = g_config;   /* anything absent keeps its old value */

  const cJSON *it;
  if(cJSON_IsString(it = cJSON_GetObjectItem(root, "mode")))
    next.mode = strcmp(it->valuestring, "automatic") == 0
                  ? PS5TM_MODE_AUTOMATIC : PS5TM_MODE_OBSERVE;
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "fan_threshold_c")))
    next.fan_threshold_c = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "fan_reapply_sec")))
    next.fan_reapply_sec = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "warning_cpu_c")))
    next.warning_cpu_c = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "warning_soc_c")))
    next.warning_soc_c = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "http_port")))
    next.http_port = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsString(it = cJSON_GetObjectItem(root, "bind_address")))
    snprintf(next.bind_address, sizeof(next.bind_address), "%s", it->valuestring);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "probe_mask")))
    next.probe_mask = ps5tm_num_u32(it->valuedouble);

  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "target_temp_c")))
    next.target_temp_c = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "safety_temp_c")))
    next.safety_temp_c = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "warning_countdown_s")))
    next.warning_countdown_s = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "telemetry_retention_days")))
    next.telemetry_retention_days = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "lightbar_enabled")))
    next.lightbar_enabled = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "lightbar_warn_c")))
    next.lightbar_warn_c = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "lightbar_hot_c")))
    next.lightbar_hot_c = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "ps_button_status")))
    next.ps_button_status = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "bg_pause")))
    next.bg_pause = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "web_fullscreen")))
    next.web_fullscreen = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "serial_full")))
    next.serial_full = ps5tm_num_u32(it->valuedouble) ? 1u : 0u;
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "update_check")))
    next.update_check = ps5tm_num_u32(it->valuedouble) ? 1u : 0u;
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "library_cache")))
    next.library_cache = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "night_enabled")))
    next.night_enabled = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "night_start_min")))
    next.night_start_min = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "night_end_min")))
    next.night_end_min = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "night_target_c")))
    next.night_target_c = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "night_tz_offset_min")))
    next.night_tz_offset_min = ps5tm_num_i32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "fan_cap_pct")))
    next.fan_cap_pct = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "overheat_shutdown")))
    next.overheat_shutdown = ps5tm_num_u32(it->valuedouble) ? 1u : 0u;
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "overheat_fast_c")))
    next.overheat_fast_c = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "overheat_fast_s")))
    next.overheat_fast_s = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "overheat_slow_c")))
    next.overheat_slow_c = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "overheat_slow_min")))
    next.overheat_slow_min = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(root, "warning_follows_target")))
    next.warning_follows_target = ps5tm_num_u32(it->valuedouble);
  /* an unknown language falls back to "" (follow the console) in ps5tm_config_clamp */
  if(cJSON_IsString(it = cJSON_GetObjectItem(root, "tv_language")))
    snprintf(next.tv_language, sizeof(next.tv_language), "%s",
             ps5tm_tv_language_ok(it->valuestring) ? it->valuestring : "");
  /* the version of ShadowMountPlus the person named; an unknown word is the default "auto" */
  if(cJSON_IsString(it = cJSON_GetObjectItem(root, "smp_version")))
    snprintf(next.smp_version, sizeof(next.smp_version), "%s",
             ps5tm_smp_version_ok(it->valuestring) ? it->valuestring : "auto");

  /* control_band_c, deadband_c, control_interval_s, average_window_s and
     max_step_pct are deliberately NOT read here.
     They belong to the profile. ps5tm_config_clamp() calls
     apply_profile_presets() unconditionally, so anything accepted here was
     overwritten a few lines later — the request was stored, saved to disk,
     answered with 200 OK, and silently discarded. Taking a value the caller
     cannot influence is worse than refusing it, so the pretence is gone. The
     GET response still reports the effective five, which is the honest half:
     it says what the profile chose, not what may be chosen. */
  if(cJSON_IsString(it = cJSON_GetObjectItem(root, "profile"))) {
    next.profile = !strcmp(it->valuestring, "cool")     ? PS5TM_PROFILE_COOL
                 : !strcmp(it->valuestring, "balanced") ? PS5TM_PROFILE_BALANCED
                 : PS5TM_PROFILE_COMFORT;
  }

  const cJSON *curve = cJSON_GetObjectItem(root, "curve");
  if(cJSON_IsArray(curve)) {
    unsigned len = 0;
    const cJSON *pt;
    cJSON_ArrayForEach(pt, curve) {
      if(len >= PS5TM_CURVE_MAX) break;
      const cJSON *t = cJSON_GetObjectItem(pt, "temperature_c");
      const cJSON *d = cJSON_GetObjectItem(pt, "duty_pct");
      if(!cJSON_IsNumber(t) || !cJSON_IsNumber(d)) continue;
      next.curve[len].temperature_c = ps5tm_num_u32(t->valuedouble);
      next.curve[len].duty_pct      = ps5tm_num_u32(d->valuedouble);
      len++;
    }
    if(len >= 2) next.curve_len = len;
  }
  cJSON_Delete(root);

  ps5tm_mode_t before = g_config.mode;
  unsigned before_probe = g_config.probe_mask;
  unsigned before_cache = g_config.library_cache;
  ps5tm_profile_t before_profile = g_config.profile;     /* said in the log when it changes (16.11.2026: the changes of profile and target were not in it) */
  unsigned before_target = g_config.target_temp_c;
  char before_bind[sizeof(g_config.bind_address)], after_bind[sizeof(g_config.bind_address)];
  snprintf(before_bind, sizeof(before_bind), "%s", g_config.bind_address);
  g_config = next;
  ps5tm_config_clamp(&g_config);
  snprintf(after_bind, sizeof(after_bind), "%s", g_config.bind_address);
  if(has_probe) {
    if(revert_secs) ps5tm_config_probe_revert_arm(before_probe, revert_secs);
    else            ps5tm_config_probe_revert_cancel();   /* a plain change wins */
  }
  ps5tm_mode_t after = g_config.mode;
  unsigned after_cache = g_config.library_cache;
  ps5tm_profile_t after_profile = g_config.profile;
  unsigned after_target = g_config.target_temp_c;
  ps5tm_config_unlock();
  ps5tm_fan_pin_from_config();            /* the fixed threshold of observe mode follows the settings (fan.c) */
  ps5tm_fanguard_overheat_from_config();  /* at once, not only with the next normal pass of the fan loop (fanguard.c) */
  int saved = (ps5tm_config_save() == 0);
  if(before_profile != after_profile)
    PS5TM_INFO("profile_changed", "Profil gewechselt: %s → %s.", profile_name(before_profile), profile_name(after_profile));
  if(before_target != after_target)
    PS5TM_INFO("target_temp_changed", "Zieltemperatur von %u auf %u °C gesetzt.", before_target, after_target);

  if(before_cache != after_cache) {
    ps5tm_library_forget();               /* the next list is read afresh: it fills (or stops filling) the folder */
    PS5TM_INFO("library_cache_switched", "Covers & Metadaten speichern: %s.", after_cache ? "an" : "aus");
  }
  if(before != after) {
    PS5TM_INFO("mode_changed", "Betriebsart: %s",
               after == PS5TM_MODE_AUTOMATIC
                 ? "automatische Regelung" : "nur beobachten");
  }

  if(!saved) {
    ps5tm_http_send_error(fd, 500, "config_save_failed",
                          "Die Konfiguration konnte nicht gespeichert werden.");
    return;
  }
  send_config_saved(fd, before_bind, after_bind);
}


static void
handle_config_export(int fd) {
  ps5tm_config_lock();

  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "ok", 1);
  cJSON_AddStringToObject(root, "format", "ps5tm-config-v1");
  cJSON_AddNumberToObject(root, "exported_at_ms", (double)ps5tm_now_ms());

  cJSON *cfg = cJSON_AddObjectToObject(root, "config");
  cJSON_AddStringToObject(cfg, "mode",
      g_config.mode == PS5TM_MODE_AUTOMATIC ? "automatic" : "observe");
  cJSON_AddNumberToObject(cfg, "fan_threshold_c", g_config.fan_threshold_c);
  cJSON_AddBoolToObject(cfg, "fan_threshold_pinned", g_config.fan_threshold_pinned != 0);
  cJSON_AddNumberToObject(cfg, "fan_reapply_sec", g_config.fan_reapply_sec);
  cJSON_AddNumberToObject(cfg, "warning_cpu_c", g_config.warning_cpu_c);
  cJSON_AddNumberToObject(cfg, "warning_soc_c", g_config.warning_soc_c);
  cJSON_AddNumberToObject(cfg, "http_port", g_config.http_port);
  cJSON_AddStringToObject(cfg, "bind_address", g_config.bind_address);
  cJSON_AddNumberToObject(cfg, "probe_mask", g_config.probe_mask);
  cJSON_AddNumberToObject(cfg, "target_temp_c", g_config.target_temp_c);
  cJSON_AddNumberToObject(cfg, "safety_temp_c", g_config.safety_temp_c);
  cJSON_AddNumberToObject(cfg, "warning_countdown_s", g_config.warning_countdown_s);
  cJSON_AddNumberToObject(cfg, "telemetry_retention_days",
                          g_config.telemetry_retention_days);
  cJSON_AddNumberToObject(cfg, "lightbar_enabled", g_config.lightbar_enabled);
  cJSON_AddNumberToObject(cfg, "lightbar_warn_c", g_config.lightbar_warn_c);
  cJSON_AddNumberToObject(cfg, "lightbar_hot_c", g_config.lightbar_hot_c);
  cJSON_AddNumberToObject(cfg, "ps_button_status", g_config.ps_button_status);
  cJSON_AddNumberToObject(cfg, "bg_pause", g_config.bg_pause);
  cJSON_AddNumberToObject(cfg, "web_fullscreen", g_config.web_fullscreen);
  cJSON_AddNumberToObject(cfg, "serial_full", g_config.serial_full);
  cJSON_AddNumberToObject(cfg, "update_check", g_config.update_check);
  cJSON_AddNumberToObject(cfg, "library_cache", g_config.library_cache);
  cJSON_AddNumberToObject(cfg, "night_enabled", g_config.night_enabled);
  cJSON_AddNumberToObject(cfg, "night_start_min", g_config.night_start_min);
  cJSON_AddNumberToObject(cfg, "night_end_min", g_config.night_end_min);
  cJSON_AddNumberToObject(cfg, "night_target_c", g_config.night_target_c);
  cJSON_AddNumberToObject(cfg, "night_tz_offset_min", g_config.night_tz_offset_min);
  cJSON_AddNumberToObject(cfg, "fan_cap_pct", g_config.fan_cap_pct);
  cJSON_AddNumberToObject(cfg, "overheat_shutdown", g_config.overheat_shutdown);
  cJSON_AddNumberToObject(cfg, "overheat_fast_c", g_config.overheat_fast_c);
  cJSON_AddNumberToObject(cfg, "overheat_fast_s", g_config.overheat_fast_s);
  cJSON_AddNumberToObject(cfg, "overheat_slow_c", g_config.overheat_slow_c);
  cJSON_AddNumberToObject(cfg, "overheat_slow_min", g_config.overheat_slow_min);
  cJSON_AddNumberToObject(cfg, "warning_follows_target", g_config.warning_follows_target);
  cJSON_AddStringToObject(cfg, "tv_language", g_config.tv_language);
  cJSON_AddStringToObject(cfg, "smp_version", g_config.smp_version);
  cJSON_AddStringToObject(cfg, "profile",
      g_config.profile == PS5TM_PROFILE_COOL ? "cool"
      : g_config.profile == PS5TM_PROFILE_BALANCED ? "balanced"
      : "comfort");

  cJSON *curve = cJSON_AddArrayToObject(cfg, "curve");
  for(unsigned i = 0; i < g_config.curve_len; i++) {
    cJSON *pt = cJSON_CreateObject();
    cJSON_AddNumberToObject(pt, "temperature_c", g_config.curve[i].temperature_c);
    cJSON_AddNumberToObject(pt, "duty_pct",      g_config.curve[i].duty_pct);
    cJSON_AddItemToArray(curve, pt);
  }

  cJSON *rules = cJSON_AddArrayToObject(cfg, "game_rules");
  for(unsigned i = 0; i < g_config.game_rule_count; i++) {
    const ps5tm_game_rule_t *g = &g_config.game_rules[i];
    cJSON *e = cJSON_CreateObject();
    cJSON_AddStringToObject(e, "title_id", g->title_id);
    cJSON_AddStringToObject(e, "title_name", g->title_name);
    cJSON_AddNumberToObject(e, "target_temp_c", g->target_temp_c);
    cJSON_AddStringToObject(e, "profile",
      g->profile == PS5TM_PROFILE_COOL ? "cool"
      : g->profile == PS5TM_PROFILE_BALANCED ? "balanced"
      : "comfort");
    cJSON_AddItemToArray(rules, e);
  }

  ps5tm_config_unlock();

  char *txt = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if(!txt) {
    ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher.");
    return;
  }
  ps5tm_http_send(fd, 200, "OK", "application/json", txt, strlen(txt),
                  "Content-Disposition: attachment; "
                  "filename=ps5tm-config.json\r\n");
  free(txt);
}


static void
handle_config_import(int fd, const ps5tm_request_t *req) {
  if(!req->body || !req->body_len) {
    ps5tm_http_send_error(fd, 400, "empty_body",
                          "Es wurden keine Daten übermittelt.");
    return;
  }

  cJSON *root = cJSON_Parse(req->body);
  if(!root) {
    ps5tm_http_send_error(fd, 400, "invalid_json",
                          "Die Importdatei ist kein gültiges JSON.");
    return;
  }

  cJSON *cfg = cJSON_GetObjectItem(root, "config");
  if(!cJSON_IsObject(cfg)) cfg = root; /* kompatibel zu nacktem Config-JSON */

  ps5tm_config_lock();
  ps5tm_config_t next = g_config;

  const cJSON *it;
  if(cJSON_IsString(it = cJSON_GetObjectItem(cfg, "mode")))
    next.mode = strcmp(it->valuestring, "automatic") == 0
                  ? PS5TM_MODE_AUTOMATIC : PS5TM_MODE_OBSERVE;
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "fan_threshold_c")))
    next.fan_threshold_c = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsBool(it = cJSON_GetObjectItem(cfg, "fan_threshold_pinned")))
    next.fan_threshold_pinned = cJSON_IsTrue(it) ? 1u : 0u;
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "fan_reapply_sec")))
    next.fan_reapply_sec = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "warning_cpu_c")))
    next.warning_cpu_c = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "warning_soc_c")))
    next.warning_soc_c = ps5tm_num_u32(it->valuedouble);
  /* Someone else's file must never take the page away from this console: its
     port is only taken over when it is a usable one and nothing else holds it. */
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "http_port"))) {
    unsigned want = ps5tm_num_u32(it->valuedouble);
    if(want >= 1024 && want <= 65535 &&
       (want == next.http_port || ps5tm_http_port_free(want)))
      next.http_port = want;
  }
  /* checked as PUT does (audit 03.12.2026, H-6): an address that is no IPv4 is left out. The clamp below would have made
     "0.0.0.0" of it - a broken file must not open the page to the home network when "127.0.0.1" was set. */
  if(cJSON_IsString(it = cJSON_GetObjectItem(cfg, "bind_address")) && ps5tm_config_bind_valid(it->valuestring))
    snprintf(next.bind_address, sizeof(next.bind_address), "%s", it->valuestring);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "probe_mask")))
    next.probe_mask = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "target_temp_c")))
    next.target_temp_c = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "safety_temp_c")))
    next.safety_temp_c = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "warning_countdown_s")))
    next.warning_countdown_s = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "telemetry_retention_days")))
    next.telemetry_retention_days = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "lightbar_enabled")))
    next.lightbar_enabled = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "lightbar_warn_c")))
    next.lightbar_warn_c = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "lightbar_hot_c")))
    next.lightbar_hot_c = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "ps_button_status")))
    next.ps_button_status = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "bg_pause")))
    next.bg_pause = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "web_fullscreen")))
    next.web_fullscreen = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "serial_full")))
    next.serial_full = ps5tm_num_u32(it->valuedouble) ? 1u : 0u;
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "update_check")))
    next.update_check = ps5tm_num_u32(it->valuedouble) ? 1u : 0u;
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "library_cache")))
    next.library_cache = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "night_enabled")))
    next.night_enabled = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "night_start_min")))
    next.night_start_min = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "night_end_min")))
    next.night_end_min = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "night_target_c")))
    next.night_target_c = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "night_tz_offset_min")))
    next.night_tz_offset_min = ps5tm_num_i32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "fan_cap_pct")))
    next.fan_cap_pct = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "overheat_shutdown")))
    next.overheat_shutdown = ps5tm_num_u32(it->valuedouble) ? 1u : 0u;
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "overheat_fast_c")))
    next.overheat_fast_c = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "overheat_fast_s")))
    next.overheat_fast_s = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "overheat_slow_c")))
    next.overheat_slow_c = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "overheat_slow_min")))
    next.overheat_slow_min = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsNumber(it = cJSON_GetObjectItem(cfg, "warning_follows_target")))
    next.warning_follows_target = ps5tm_num_u32(it->valuedouble);
  if(cJSON_IsString(it = cJSON_GetObjectItem(cfg, "tv_language")) && ps5tm_tv_language_ok(it->valuestring))
    snprintf(next.tv_language, sizeof(next.tv_language), "%s", it->valuestring);
  if(cJSON_IsString(it = cJSON_GetObjectItem(cfg, "smp_version")) && ps5tm_smp_version_ok(it->valuestring))
    snprintf(next.smp_version, sizeof(next.smp_version), "%s", it->valuestring);
  if(cJSON_IsString(it = cJSON_GetObjectItem(cfg, "profile"))) {
    next.profile = !strcmp(it->valuestring, "cool")     ? PS5TM_PROFILE_COOL
                 : !strcmp(it->valuestring, "balanced") ? PS5TM_PROFILE_BALANCED
                 : PS5TM_PROFILE_COMFORT;
  }

  const cJSON *curve = cJSON_GetObjectItem(cfg, "curve");
  if(cJSON_IsArray(curve)) {
    unsigned len = 0;
    const cJSON *pt;
    cJSON_ArrayForEach(pt, curve) {
      if(len >= PS5TM_CURVE_MAX) break;
      const cJSON *t = cJSON_GetObjectItem(pt, "temperature_c");
      const cJSON *d = cJSON_GetObjectItem(pt, "duty_pct");
      if(!cJSON_IsNumber(t) || !cJSON_IsNumber(d)) continue;
      next.curve[len].temperature_c = ps5tm_num_u32(t->valuedouble);
      next.curve[len].duty_pct      = ps5tm_num_u32(d->valuedouble);
      len++;
    }
    if(len >= 2) next.curve_len = len;
  }

  const cJSON *rules = cJSON_GetObjectItem(cfg, "game_rules");
  if(!cJSON_IsArray(rules)) rules = cJSON_GetObjectItem(cfg, "rules");
  if(cJSON_IsArray(rules)) {
    memset(next.game_rules, 0, sizeof(next.game_rules));
    next.game_rule_count = 0;
    const cJSON *e;
    cJSON_ArrayForEach(e, rules) {
      if(next.game_rule_count >= PS5TM_MAX_GAME_RULES) break;
      const cJSON *tid = cJSON_GetObjectItem(e, "title_id");
      if(!cJSON_IsString(tid) || !rule_id_ok(tid->valuestring))
        continue;

      ps5tm_game_rule_t *g = &next.game_rules[next.game_rule_count];
      snprintf(g->title_id, sizeof(g->title_id), "%s", tid->valuestring);

      const cJSON *nm = cJSON_GetObjectItem(e, "title_name");
      if(cJSON_IsString(nm) && nm->valuestring)
        ps5tm_copy_utf8(g->title_name, sizeof(g->title_name), nm->valuestring);

      const cJSON *tt = cJSON_GetObjectItem(e, "target_temp_c");
      g->target_temp_c = cJSON_IsNumber(tt)
        ? ps5tm_num_u32(tt->valuedouble)
        : next.target_temp_c;

      const cJSON *pf = cJSON_GetObjectItem(e, "profile");
      g->profile = cJSON_IsString(pf)
        ? (!strcmp(pf->valuestring, "cool") ? PS5TM_PROFILE_COOL
          : !strcmp(pf->valuestring, "balanced") ? PS5TM_PROFILE_BALANCED
          : PS5TM_PROFILE_COMFORT)
        : next.profile;

      next.game_rule_count++;
    }
  }

  unsigned before_cache = g_config.library_cache;
  char before_bind[sizeof(g_config.bind_address)], after_bind[sizeof(g_config.bind_address)];
  snprintf(before_bind, sizeof(before_bind), "%s", g_config.bind_address);
  g_config = next;
  ps5tm_config_clamp(&g_config);
  snprintf(after_bind, sizeof(after_bind), "%s", g_config.bind_address);
  ps5tm_config_probe_revert_cancel();     /* an import is an explicit setting */
  unsigned after_cache = g_config.library_cache;
  ps5tm_config_unlock();
  cJSON_Delete(root);
  ps5tm_fan_pin_from_config();            /* an import may take the fixed threshold of observe mode away or change it (fan.c) */
  ps5tm_fanguard_overheat_from_config();
  int saved = (ps5tm_config_save() == 0);
  if(before_cache != after_cache) ps5tm_library_forget();   /* as PUT does: the switch takes effect now */

  if(!saved) {
    ps5tm_http_send_error(fd, 500, "config_save_failed",
                          "Die importierte Konfiguration konnte nicht "
                          "gespeichert werden.");
    return;
  }

  send_config_saved(fd, before_bind, after_bind);
}


/* -------------------------------------------------------------- fan control */

static void
handle_fan_threshold(int fd, const ps5tm_request_t *req) {
  if(!req->body) {
    ps5tm_http_send_error(fd, 400, "empty_body", "Es fehlt der Anfragetext.");
    return;
  }

  cJSON *root = cJSON_Parse(req->body);
  const cJSON *th = root ? cJSON_GetObjectItem(root, "threshold_c") : NULL;
  if(!cJSON_IsNumber(th)) {
    cJSON_Delete(root);
    ps5tm_http_send_error(fd, 400, "invalid_threshold",
                          "threshold_c muss eine ganze Zahl sein.");
    return;
  }
  int requested = ps5tm_num_i32(th->valuedouble);
  cJSON_Delete(root);

  ps5tm_config_lock();
  int automatic = (g_config.mode == PS5TM_MODE_AUTOMATIC);
  ps5tm_config_unlock();

  /* In automatic mode the slider no longer sets a raw ICC threshold — the
     controller owns that — but the temperature the console should be held
     at, which is the number users actually care about. */
  if(automatic) {
    int clamped = requested;
    if(clamped < PS5TM_TARGET_MIN_C) clamped = PS5TM_TARGET_MIN_C;
    if(clamped > PS5TM_TARGET_MAX_C) clamped = PS5TM_TARGET_MAX_C;

    ps5tm_config_lock();
    g_config.target_temp_c = (unsigned)clamped;
    /* Now, not only when the save gets its turn: the fan reads the pair every pass, and a target above the safety
       limit would send it into safety mode until then. */
    ps5tm_config_clamp(&g_config);
    ps5tm_config_unlock();
    int saved = (ps5tm_config_save() == 0);

    if(!saved) {
      ps5tm_http_send_error(fd, 500, "threshold_save_failed",
                            "Die Zieltemperatur konnte nicht gespeichert "
                            "werden.");
      return;
    }

    PS5TM_INFO("target_temp_changed", "Zieltemperatur auf %d °C gesetzt.",
               clamped);

    char body[224];
    snprintf(body, sizeof(body),
             "{\"ok\":true,\"threshold_c\":%d,\"target_temp_c\":%d,"
             "\"message\":\"Zieltemperatur %d °C (Bereich %d–%d °C). Der "
             "Lüfter wird sanft nachgeführt.\"}",
             clamped, clamped, clamped,
             PS5TM_TARGET_MIN_C, PS5TM_TARGET_MAX_C);
    ps5tm_http_send_json(fd, 200, body);
    return;
  }

  /* Observe mode: the value really is a raw threshold, pinned as given. */
  int clamped = requested;
  if(clamped < PS5TM_THRESHOLD_MIN_C) clamped = PS5TM_THRESHOLD_MIN_C;
  if(clamped > PS5TM_THRESHOLD_MAX_C) clamped = PS5TM_THRESHOLD_MAX_C;

  int eno = 0;
  if(ps5tm_fanguard_holding()) {
    ps5tm_http_send_error(fd, 409, "fanguard_holding",
                          "Der Lüfterwächter hält gerade die volle Kühlung. Eine feste Schwelle lässt sich "
                          "setzen, sobald er wieder freigibt.");
    return;
  }
  ps5tm_fan_pin_lock();                     /* the write and the settings as one step: a PUT of the settings in between would take the pin away */
  /* The mode once more under the pin lock: a PUT of the settings that switched to automatic since the look above has written the settings
     and waits for this lock (ps5tm_fan_pin_from_config), so a fixed threshold must not go out now (audit 03.12.2026). */
  ps5tm_config_lock();
  int still_observe = (g_config.mode != PS5TM_MODE_AUTOMATIC);
  ps5tm_config_unlock();
  if(!still_observe) {
    ps5tm_fan_pin_unlock();
    ps5tm_http_send_error(fd, 409, "mode_changed",
                          "Die Betriebsart wurde gerade auf Automatik umgestellt. Die Schwelle wurde nicht übernommen.");
    return;
  }
  if(ps5tm_fan_apply_manual(clamped, &eno) != 0) {
    ps5tm_fan_pin_unlock();
    ps5tm_http_send_error(fd, 500, "icc_fan_ioctl_failed",
                          ps5tm_platform_fan_message());
    return;
  }

  ps5tm_config_lock();
  still_observe = (g_config.mode != PS5TM_MODE_AUTOMATIC);   /* a PUT between the look and the write: it waits for the pin lock and takes the pin back */
  if(still_observe) {
    g_config.fan_threshold_c = (unsigned)clamped;
    g_config.fan_threshold_pinned = 1;      /* the person's own: observe mode keeps it, also after a restart (fan.c) */
  }
  ps5tm_config_unlock();
  ps5tm_fan_pin_unlock();
  if(!still_observe) {
    ps5tm_http_send_error(fd, 409, "mode_changed",
                          "Die Betriebsart wurde gerade auf Automatik umgestellt. Die Schwelle wurde nicht übernommen.");
    return;
  }
  int saved = (ps5tm_config_save() == 0);

  if(!saved) {
    ps5tm_http_send_error(fd, 500, "threshold_save_failed",
                          "Die Schwelle wurde gesetzt, konnte aber nicht "
                          "dauerhaft gespeichert werden.");
    return;
  }

  char body[192];
  snprintf(body, sizeof(body),
           "{\"ok\":true,\"threshold_c\":%d,"
           "\"message\":\"Feste Schwelle %d °C (Bereich %d–%d °C).\"}",
           clamped, clamped, PS5TM_THRESHOLD_MIN_C, PS5TM_THRESHOLD_MAX_C);
  ps5tm_http_send_json(fd, 200, body);
}


/* --------------------------------------------------------------------- tile */

/* Only queues the job.
 *
 * Installing takes the ShellCore identity, loads a module and waits on a
 * service that is free to take fifteen seconds — none of which may happen on
 * a request thread. Doing so once wedged the entire server. The background
 * thread picks this up within a second and writes every step to the log. */
static void
handle_tile_ensure(int fd) {
  ps5tm_tile_request_install();
  ps5tm_http_send_json(fd, 202,
      "{\"ok\":true,\"state\":\"installing\",\"message\":"
      "\"Installation angestoßen. Der Verlauf steht im Protokoll.\"}");
}


/* --------------------------------------------------------------------- logs */

#define LOG_PAGE 150

static void
handle_logs(int fd) {
  ps5tm_log_entry_t *entries = malloc(sizeof(*entries) * LOG_PAGE);
  char              *body    = malloc(96 * 1024);
  if(!entries || !body) {
    free(entries); free(body);
    ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher.");
    return;
  }

  unsigned n = ps5tm_log_snapshot(entries, LOG_PAGE);
  size_t   o = (size_t)snprintf(body, 96 * 1024, "{\"ok\":true,\"entries\":[");

  for(unsigned i = 0; i < n; i++) {
    char esc_msg[512], esc_code[128];
    json_escape(entries[i].message, esc_msg,  sizeof(esc_msg));
    json_escape(entries[i].code,    esc_code, sizeof(esc_code));
    o += (size_t)snprintf(body + o, 96 * 1024 - o,
        "%s{\"timestamp_ms\":%llu,\"level\":\"%s\",\"code\":\"%s\","
        "\"message\":\"%s\"}",
        i ? "," : "", (unsigned long long)entries[i].timestamp_ms,
        entries[i].level, esc_code, esc_msg);
    if(o > 96 * 1024 - 1024) break;
  }
  snprintf(body + o, 96 * 1024 - o, "]}");

  ps5tm_http_send_json(fd, 200, body);
  free(entries);
  free(body);
}


static void
handle_logs_export(int fd) {
  /* Room for the whole ring at the longest lines (stamp, level, code and message at their field sizes plus the gaps):
     96 KiB held about 210 of them, and the loop stopped before the newest - the ones the export is made for (audit
     03.12.2026, H-5). */
  enum { EXPORT_LINE_MAX = 32 + sizeof(((ps5tm_log_entry_t *)0)->level) + 28 + sizeof(((ps5tm_log_entry_t *)0)->code)
                  + sizeof(((ps5tm_log_entry_t *)0)->message) + 8 };
  const size_t cap = (size_t)PS5TM_LOG_CAPACITY * EXPORT_LINE_MAX + 1;
  ps5tm_log_entry_t *entries = malloc(sizeof(*entries) * PS5TM_LOG_CAPACITY);
  char              *body    = malloc(cap);
  if(!entries || !body) {
    free(entries); free(body);
    ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher.");
    return;
  }

  unsigned n = ps5tm_log_snapshot(entries, PS5TM_LOG_CAPACITY);
  size_t   o = 0;
  for(unsigned i = 0; i < n && o + EXPORT_LINE_MAX < cap; i++) {
    char stamp[32];
    ps5tm_log_stamp(entries[i].timestamp_ms, stamp, sizeof(stamp));      /* the console's clock, as in app.log; UTC is marked with a Z */
    o += (size_t)snprintf(body + o, cap - o, "%s  %-5s  %-28s  %s\n",
                          stamp, entries[i].level, entries[i].code,
                          entries[i].message);
  }

  ps5tm_http_send(fd, 200, "OK", "text/plain; charset=utf-8", body, o,
                  "Content-Disposition: attachment; "
                  "filename=ps5-temperature-manager.log\r\n");
  free(entries);
  free(body);
}

/* The kernel log, live (klog.c): the lines newer than `after`, at most `max`
   (default 500, up to 1000). The page asks again with the number of the last
   line it got. A line is {n, t, s} — number, wall clock in ms, text — and a
   note of ours, such as the one that says lines were lost, also carries m:1. */
#define KLOG_BODY_MAX (1024 * 1024)
#define KLOG_HDR_ROOM 192            /* in front of the lines: the head is written last */

static void
handle_klog(int fd, const ps5tm_request_t *req) {
  char     val[24];
  uint64_t after = 0;
  unsigned want  = 500;

  query_param(req->query, "after", val, sizeof(val));
  if(val[0]) after = strtoull(val, NULL, 10);
  query_param(req->query, "max", val, sizeof(val));
  if(val[0]) {
    unsigned long v = strtoul(val, NULL, 10);
    if(v >= 1 && v <= 1000) want = (unsigned)v;
  }

  ps5tm_klog_line_t *lines = malloc(sizeof(*lines) * want);
  char              *body  = malloc(KLOG_BODY_MAX);
  if(!lines || !body) {
    free(lines); free(body);
    ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher.");
    return;
  }

  uint64_t newest = 0;
  int      more = 0, lost = 0;
  unsigned n = ps5tm_klog_fetch(after, want, lines, &newest, &more, &lost);

  /* The lines first, from KLOG_HDR_ROOM on: whether lines are left over is only
     known once they are written (the answer may be cut short by its size). The
     head then goes right in front of them. */
  char  *arr = body + KLOG_HDR_ROOM;
  size_t cap = KLOG_BODY_MAX - KLOG_HDR_ROOM;
  size_t o   = 0;
  char   esc[PS5TM_KLOG_LINE * 6 + 8];
  for(unsigned i = 0; i < n; i++) {
    json_escape(lines[i].text, esc, sizeof(esc));
    if(o + strlen(esc) + 128 > cap) { more = 1; break; }
    o += (size_t)snprintf(arr + o, cap - o,
                          "%s{\"n\":%llu,\"t\":%llu,%s\"s\":\"%s\"}",
                          i ? "," : "", (unsigned long long)lines[i].seq,
                          (unsigned long long)lines[i].t_ms,
                          lines[i].marker ? "\"m\":1," : "", esc);
  }
  snprintf(arr + o, cap - o, "]}");

  char head[KLOG_HDR_ROOM];
  int  hl = snprintf(head, sizeof(head),
                     "{\"ok\":true,\"newest\":%llu,\"lost\":%s,\"more\":%s,"
                     "\"lines\":[", (unsigned long long)newest,
                     lost ? "true" : "false", more ? "true" : "false");
  if(hl < 0 || hl >= KLOG_HDR_ROOM) {
    free(lines); free(body);
    ps5tm_http_send_error(fd, 500, "klog_head", "Antwort zu lang.");
    return;
  }
  memcpy(arr - hl, head, (size_t)hl);

  ps5tm_http_send_json(fd, 200, arr - hl);
  free(lines);
  free(body);
}


/* Play time (playtime.c): the saved sessions, newest first, the one in progress
   and the name of each title. `max` limits the sessions; the default is every
   one the file keeps, which is what the page needs for its totals. */
static void
handle_playtime(int fd, const ps5tm_request_t *req) {
  char     val[16];
  unsigned want = 3500;

  query_param(req->query, "max", val, sizeof(val));
  if(val[0]) {
    unsigned long v = strtoul(val, NULL, 10);
    if(v >= 1 && v <= 3500) want = (unsigned)v;
  }

  cJSON *root = ps5tm_playtime_json(want);
  char  *txt  = root ? cJSON_PrintUnformatted(root) : NULL;
  cJSON_Delete(root);
  if(!txt) {
    ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher.");
    return;
  }
  ps5tm_http_send_json(fd, 200, txt);
  free(txt);
}


/* Saved games (savebackup.c). The page asks for the whole picture when it opens
   and then only for the job; every start answers with the job. */
static void
saves_started(int fd, int status, const char *code, const char *err) {
  if(status != 200) {
    ps5tm_http_send_error(fd, status, code, err);
    return;
  }
  send_cjson(fd, 200, ps5tm_saves_job_json());
}

static void
handle_saves_backup(int fd, const ps5tm_request_t *req) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *jt = body ? cJSON_GetObjectItem(body, "target") : NULL;
  char target[40] = "";
  if(cJSON_IsString(jt)) snprintf(target, sizeof(target), "%s", jt->valuestring);

  /* users and titles: strings, a handful of them; anything else is not a name */
  const char *users[17], *titles[400];                    /* the sixteen accounts and the emulator ProsperoEden */
  unsigned nu = 0, nt = 0;
  const cJSON *ju = body ? cJSON_GetObjectItem(body, "users") : NULL;
  const cJSON *jl = body ? cJSON_GetObjectItem(body, "titles") : NULL;
  const cJSON *x;
  int bad_list = (ju && !cJSON_IsArray(ju)) || (jl && !cJSON_IsArray(jl));
  cJSON_ArrayForEach(x, ju) {
    if(!cJSON_IsString(x) || nu >= 17) { bad_list = 1; break; }
    users[nu++] = x->valuestring;
  }
  cJSON_ArrayForEach(x, jl) {
    if(!cJSON_IsString(x) || nt >= 400) { bad_list = 1; break; }
    titles[nt++] = x->valuestring;
  }
  if(bad_list) {
    /* a list that is silently cut or has other things in it would turn into "everything" */
    cJSON_Delete(body);
    ps5tm_http_send_error(fd, 400, "bad_request", "Benutzer und Titel müssen Listen aus Texten sein (höchstens 17 Benutzer, 400 Titel).");
    return;
  }

  char err[640] = "";
  int status = ps5tm_saves_backup_start(target, users, nu, titles, nt, err, sizeof(err));
  cJSON_Delete(body);
  saves_started(fd, status, "saves_refused", err);
}

/* ------------------------------------------------------------ packages (pkgscan.c, pkgparse.c, pkgsplit.c) */

/* The icon of a package the last search listed. The id is a hash of the path, so a page can only ask for what the
   list handed out; no path travels in the request. */
static void
handle_packages_icon(int fd, const ps5tm_request_t *req) {
  char id[24];
  query_param(req->query, "id", id, sizeof(id));
  ps5tm_pkg_t p;
  uint8_t *data = NULL;
  size_t n = 0;
  if(ps5tm_pkgscan_find(id, &p) != 0 || ps5tm_pkg_icon(&p, &data, &n) != 0) {
    ps5tm_http_send_error(fd, 404, "no_icon", "Für dieses Paket liegt kein Bild vor.");
    return;
  }
  ps5tm_http_send_cached(fd, "image/png", data, n, 300);
  free(data);
}

static void
handle_packages_split(int fd, const ps5tm_request_t *req) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *ji = body ? cJSON_GetObjectItem(body, "id") : NULL;
  const cJSON *jt = body ? cJSON_GetObjectItem(body, "target") : NULL;
  const cJSON *jm = body ? cJSON_GetObjectItem(body, "part_mb") : NULL;
  char id[24] = "", target[40] = "", err[320] = "";
  if(cJSON_IsString(ji)) snprintf(id, sizeof(id), "%s", ji->valuestring);
  if(cJSON_IsString(jt)) snprintf(target, sizeof(target), "%s", jt->valuestring);
  double mb = cJSON_IsNumber(jm) ? jm->valuedouble : 0;
  cJSON_Delete(body);
  if(!(mb >= 1 && mb <= 1048576)) {
    ps5tm_http_send_error(fd, 400, "bad_request", "Die Größe eines Teils (part_mb, in MB) fehlt oder ist unzulässig.");
    return;
  }
  int status = ps5tm_pkgsplit_start(id, target, (uint64_t)mb << 20, err, sizeof(err));
  if(status != 200) {
    ps5tm_http_send_error(fd, status, "packages_refused", err);
    return;
  }
  send_cjson(fd, 200, ps5tm_pkgsplit_job_json());
}

/* Installing a package the last search listed (pkginstall.c). What would happen first (the plan), then the start, the
   state, the stop. The id is the one the list handed out, so no path travels in the request. */
static void
handle_packages_install_plan(int fd, const ps5tm_request_t *req) {
  char id[24];
  query_param(req->query, "id", id, sizeof(id));
  int http = 200;
  cJSON *j = ps5tm_pkginst_plan_json(id, &http);
  if(!j) { ps5tm_http_send_error(fd, 503, "no_memory", "Zu wenig Speicher."); return; }
  if(http == 404) {
    const cJSON *m = cJSON_GetObjectItem(j, "blocked");
    ps5tm_http_send_error(fd, 404, "packages_unknown", cJSON_IsString(m) ? m->valuestring : "Dieses Paket gibt es nicht.");
    cJSON_Delete(j);
    return;
  }
  send_cjson(fd, 200, j);
}

static void
handle_packages_install(int fd, const ps5tm_request_t *req) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *ji = body ? cJSON_GetObjectItem(body, "id") : NULL;
  char id[24] = "", err[600] = "";
  if(cJSON_IsString(ji)) snprintf(id, sizeof(id), "%s", ji->valuestring);
  cJSON_Delete(body);
  int status = ps5tm_pkginst_start(id, err, sizeof(err));
  if(status != 200) {
    ps5tm_http_send_error(fd, status, "install_refused", err);
    return;
  }
  send_cjson(fd, 200, ps5tm_pkginst_job_json());
}

/* The queue of installations (pkgqueue.c). Packages are named by the ids the last search handed out; no path travels. */
static void
handle_pkgqueue_add(int fd, const ps5tm_request_t *req) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  const char *ids[64];
  unsigned n = 0;
  const cJSON *list = body ? cJSON_GetObjectItem(body, "ids") : NULL;
  const cJSON *one = body ? cJSON_GetObjectItem(body, "id") : NULL;
  if(cJSON_IsArray(list)) {
    const cJSON *it;
    cJSON_ArrayForEach(it, list)
      if(cJSON_IsString(it) && n < 64) ids[n++] = it->valuestring;
  } else if(cJSON_IsString(one)) {
    ids[n++] = one->valuestring;
  }
  unsigned added = 0, ignored = 0;
  char err[200];
  int status = ps5tm_pkgqueue_add(ids, n, &added, &ignored, err, sizeof(err));
  cJSON_Delete(body);
  if(status != 200) { ps5tm_http_send_error(fd, status, "queue_refused", err); return; }
  cJSON *o = ps5tm_pkgqueue_json();
  if(!o) { ps5tm_http_send_error(fd, 503, "no_memory", "Zu wenig Speicher."); return; }
  cJSON_AddNumberToObject(o, "added", added);
  cJSON_AddNumberToObject(o, "ignored", ignored);
  cJSON_AddStringToObject(o, "message", err);
  send_cjson(fd, 200, o);
}

static void
handle_pkgqueue_post(int fd, const ps5tm_request_t *req, const char *what) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *ji = body ? cJSON_GetObjectItem(body, "id") : NULL;
  const cJSON *ja = body ? cJSON_GetObjectItem(body, "all") : NULL;
  char id[24] = "", err[300] = "";
  int has_id = 0;
  if(cJSON_IsString(ji)) { snprintf(id, sizeof(id), "%s", ji->valuestring); has_id = 1; }
  int all = cJSON_IsTrue(ja);
  cJSON_Delete(body);
  if(!strcmp(what, "start")) {
    int st = ps5tm_pkgqueue_start(err, sizeof(err));
    if(st != 200) { ps5tm_http_send_error(fd, st, "queue_refused", err); return; }
  } else if(!strcmp(what, "pause")) {
    ps5tm_pkgqueue_pause();
  } else if(!strcmp(what, "cancel")) {
    ps5tm_pkgqueue_cancel();
  } else if(!strcmp(what, "remove")) {
    int st = ps5tm_pkgqueue_remove(id);
    if(st == 404) { ps5tm_http_send_error(fd, 404, "queue_unknown", "Dieses Paket steht nicht in der Warteschlange."); return; }
    if(st == 409) { ps5tm_http_send_error(fd, 409, "queue_busy", "Das Paket wird gerade installiert. Erst abbrechen."); return; }
  } else if(!strcmp(what, "retry")) {
    ps5tm_pkgqueue_retry(has_id ? id : NULL);
  } else if(!strcmp(what, "clear")) {
    ps5tm_pkgqueue_clear(all);
  }
  cJSON *o = ps5tm_pkgqueue_json();
  if(!o) { ps5tm_http_send_error(fd, 503, "no_memory", "Zu wenig Speicher."); return; }
  send_cjson(fd, 200, o);
}

static void
handle_saves_delete(int fd, const ps5tm_request_t *req) {
  cJSON *root = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *u = root ? cJSON_GetObjectItem(root, "uid") : NULL, *i = root ? cJSON_GetObjectItem(root, "id") : NULL,
              *m = root ? cJSON_GetObjectItem(root, "mount") : NULL;
  char err[640] = "";
  int st = ps5tm_saves_delete_start(cJSON_IsString(u) ? u->valuestring : NULL, cJSON_IsString(i) ? i->valuestring : NULL,
                                    cJSON_IsString(m) ? m->valuestring : "",
                                    cJSON_IsTrue(root ? cJSON_GetObjectItem(root, "no_backup") : NULL), err, sizeof(err));
  cJSON_Delete(root);
  saves_started(fd, st, "saves_refused", err);
}

/* "titles": ["uid/TITLEID", ...] of a series request (22.12.2026): the strings (pointing into body) in *keys, a list the caller frees, and
   the count; -1 when the field is there but not such a list (or there is no memory), 0 and no list when there is no such field. Not on the
   stack: the list has room for PS5TM_SAVES_SERIES_MAX pointers. */
static int
saves_title_keys(const cJSON *body, const char ***keys) {
  *keys = NULL;
  const cJSON *jl = body ? cJSON_GetObjectItem(body, "titles") : NULL;
  if(!jl) return 0;
  if(!cJSON_IsArray(jl)) return -1;
  const char **v = calloc(PS5TM_SAVES_SERIES_MAX, sizeof(*v));
  if(!v) return -1;
  unsigned n = 0;
  const cJSON *it;
  cJSON_ArrayForEach(it, jl) {
    if(!cJSON_IsString(it) || n >= PS5TM_SAVES_SERIES_MAX) { free(v); return -1; }
    v[n++] = it->valuestring;
  }
  if(!n) { free(v); return -1; }
  *keys = v;
  return (int)n;
}

#define SAVES_TITLES_BAD "\"titles\" muss eine Liste von höchstens 256 Titeln (\"uid/TITEL\") sein."
_Static_assert(PS5TM_SAVES_SERIES_MAX == 256, "SAVES_TITLES_BAD names the number");

/* A save read out into a ZIP for another console: {"user": "<8 hex>", "title": "PPSA...", "slot": "<slot>", "mount": "<drive>"?}; with a drive the ZIP is written
   to its ZIP folder (a stick goes to the other console), else it stays in the export folder of the console. */
static void
handle_saves_export(int fd, const ps5tm_request_t *req) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *ju = body ? cJSON_GetObjectItem(body, "user") : NULL;
  const cJSON *jt = body ? cJSON_GetObjectItem(body, "title") : NULL;
  const cJSON *js = body ? cJSON_GetObjectItem(body, "slot") : NULL;
  const cJSON *jm = body ? cJSON_GetObjectItem(body, "mount") : NULL;
  char uid[16] = "", title[16] = "", slot[80] = "", mount[40] = "", err[640] = "";
  if(cJSON_IsString(ju) && strlen(ju->valuestring) < sizeof(uid)) snprintf(uid, sizeof(uid), "%s", ju->valuestring);
  if(cJSON_IsString(jt) && strlen(jt->valuestring) < sizeof(title)) snprintf(title, sizeof(title), "%s", jt->valuestring);
  if(cJSON_IsString(js) && strlen(js->valuestring) < sizeof(slot)) snprintf(slot, sizeof(slot), "%s", js->valuestring);
  if(cJSON_IsString(jm) && strlen(jm->valuestring) < sizeof(mount)) snprintf(mount, sizeof(mount), "%s", jm->valuestring);
  const char **keys;
  const int nk = saves_title_keys(body, &keys);
  if(nk < 0) {
    cJSON_Delete(body);
    ps5tm_http_send_error(fd, 400, "bad_request", SAVES_TITLES_BAD);
    return;
  }
  const int rc = nk > 0 ? ps5tm_saves_export_many_start(keys, (unsigned)nk, mount, err, sizeof(err))
                        : ps5tm_saves_export_start(uid, title, slot, mount, err, sizeof(err));
  free(keys);
  cJSON_Delete(body);                                     /* after the start: keys point into it */
  saves_started(fd, rc, "saves_refused", err);
}

/* A finished ZIP as a download: GET ?name=<file name>. */
static void
handle_saves_export_download(int fd, const ps5tm_request_t *req) {
  char name[160] = "", path[400];
  query_param(req->query, "name", name, sizeof(name));
  if(ps5tm_saves_export_path(name, path, sizeof(path)) != 0 ||
     ps5tm_http_send_download(fd, path, "application/zip", name, 4ull << 30) != 0)
    ps5tm_http_send_error(fd, 404, "not_found", "Diese Datei gibt es nicht (mehr).");
}

/* {"name": "<file name>"[, "mount": "<drive>"]}: deletes a finished ZIP (with mount: the one in that drive's ZIP folder). */
static void
handle_saves_export_delete(int fd, const ps5tm_request_t *req) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *jn = body ? cJSON_GetObjectItem(body, "name") : NULL, *jm = body ? cJSON_GetObjectItem(body, "mount") : NULL;
  char name[160] = "", mount[40] = "", err[256] = "";
  if(cJSON_IsString(jn) && strlen(jn->valuestring) < sizeof(name)) snprintf(name, sizeof(name), "%s", jn->valuestring);
  if(cJSON_IsString(jm) && strlen(jm->valuestring) < sizeof(mount)) snprintf(mount, sizeof(mount), "%s", jm->valuestring);
  const int bad_mount = cJSON_IsString(jm) && jm->valuestring[0] && !mount[0];
  cJSON_Delete(body);
  if(bad_mount) { ps5tm_http_send_error(fd, 404, "saves_refused", "Dieses Laufwerk gibt es an der Konsole gerade nicht."); return; }
  const int st = ps5tm_saves_export_delete(name, mount, err, sizeof(err));
  if(st != 200) { ps5tm_http_send_error(fd, st, "saves_refused", err); return; }
  ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
}

/* {"name": "<file in the inbox>"}: what the uploaded ZIP is and where it could go. */
static void
handle_saves_import_plan(int fd, const ps5tm_request_t *req) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *jn = body ? cJSON_GetObjectItem(body, "name") : NULL, *jf = body ? cJSON_GetObjectItem(body, "from") : NULL;
  char name[160] = "", from[40] = "", err[400] = "";
  if(cJSON_IsString(jn) && strlen(jn->valuestring) < sizeof(name)) snprintf(name, sizeof(name), "%s", jn->valuestring);
  if(cJSON_IsString(jf) && strlen(jf->valuestring) < sizeof(from)) snprintf(from, sizeof(from), "%s", jf->valuestring);
  cJSON_Delete(body);
  int st = 200;
  cJSON *o = ps5tm_saves_import_plan_json(name, from, err, sizeof(err), &st);
  if(!o) { ps5tm_http_send_error(fd, st, "saves_refused", err); return; }
  send_cjson(fd, 200, o);
}

/* {"name": ..., "user": "<8 hex>", "mount": "<drive>"?, "no_backup": true?, "from": "<drive>"?}: start the import; "mount" is where the backup of the present state goes,
   "from" the drive whose ZIP folder holds the file (else the inbox of an upload). "names": [...] instead of "name" puts in the slots of one title, one after the other. */
static void
handle_saves_import(int fd, const ps5tm_request_t *req) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *jn = body ? cJSON_GetObjectItem(body, "name") : NULL, *ju = body ? cJSON_GetObjectItem(body, "user") : NULL,
              *jm = body ? cJSON_GetObjectItem(body, "mount") : NULL, *jf = body ? cJSON_GetObjectItem(body, "from") : NULL,
              *jl = body ? cJSON_GetObjectItem(body, "names") : NULL;
  char name[16 * 141 + 1] = "", uid[16] = "", mount[40] = "", from[40] = "", err[640] = "";
  if(cJSON_IsString(jn) && strlen(jn->valuestring) < 160) snprintf(name, sizeof(name), "%s", jn->valuestring);
  if(cJSON_IsArray(jl)) {                                  /* the slots of one title: the file names, joined by "," (a file name has none) */
    size_t used = 0;
    const cJSON *it = NULL;
    cJSON_ArrayForEach(it, jl) {
      if(!cJSON_IsString(it) || strlen(it->valuestring) >= 140 || used + strlen(it->valuestring) + 2 >= sizeof(name)) { name[0] = 0; break; }
      used += (size_t)snprintf(name + used, sizeof(name) - used, "%s%s", used ? "," : "", it->valuestring);
    }
  }
  if(cJSON_IsString(ju) && strlen(ju->valuestring) < sizeof(uid)) snprintf(uid, sizeof(uid), "%s", ju->valuestring);
  if(cJSON_IsString(jm) && strlen(jm->valuestring) < sizeof(mount)) snprintf(mount, sizeof(mount), "%s", jm->valuestring);
  if(cJSON_IsString(jf) && strlen(jf->valuestring) < sizeof(from)) snprintf(from, sizeof(from), "%s", jf->valuestring);
  const int no_backup = body && cJSON_IsTrue(cJSON_GetObjectItem(body, "no_backup"));
  cJSON_Delete(body);
  saves_started(fd, ps5tm_saves_import_start(name, from, uid, mount, no_backup, err, sizeof(err)), "saves_refused", err);
}

/* {"name": ...}: deletes an uploaded ZIP that is not going to be used. */
static void
handle_saves_import_discard(int fd, const ps5tm_request_t *req) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *jn = body ? cJSON_GetObjectItem(body, "name") : NULL;
  char name[160] = "", err[256] = "";
  if(cJSON_IsString(jn) && strlen(jn->valuestring) < sizeof(name)) snprintf(name, sizeof(name), "%s", jn->valuestring);
  cJSON_Delete(body);
  const int st = ps5tm_saves_import_discard(name, err, sizeof(err));
  if(st != 200) { ps5tm_http_send_error(fd, st, "saves_refused", err); return; }
  ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
}

/* Makes the folder the uploaded ZIP goes into; answers its path. */
static void
handle_saves_import_inbox(int fd) {
  char p[200];
  if(ps5tm_saves_import_inbox(p, sizeof(p)) != 0) { ps5tm_http_send_error(fd, 503, "no_inbox", "Der Ordner für die ZIP-Datei ließ sich nicht anlegen."); return; }
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "path", p);
  send_cjson(fd, 200, o);
}

static void
handle_saves_verify(int fd, const ps5tm_request_t *req) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *jp = body ? cJSON_GetObjectItem(body, "path") : NULL;
  char path[320] = "", err[256] = "";
  if(cJSON_IsString(jp)) snprintf(path, sizeof(path), "%s", jp->valuestring);
  cJSON_Delete(body);
  saves_started(fd, ps5tm_saves_verify_start(path, err, sizeof(err)), "saves_refused", err);
}

/* "confirm": true is part of the request, so that nothing that merely finds this
   address can put a save back; the page sends it after its second click. */
static void
handle_saves_restore(int fd, const ps5tm_request_t *req) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *jp = body ? cJSON_GetObjectItem(body, "path")  : NULL;
  const cJSON *ju = body ? cJSON_GetObjectItem(body, "user")  : NULL;
  const cJSON *jt = body ? cJSON_GetObjectItem(body, "title") : NULL;
  int confirmed = body && cJSON_IsTrue(cJSON_GetObjectItem(body, "confirm"));
  char path[320] = "", uid[16] = "", title[16] = "", err[256] = "";
  if(cJSON_IsString(jp)) snprintf(path, sizeof(path), "%s", jp->valuestring);
  if(cJSON_IsString(ju)) snprintf(uid, sizeof(uid), "%s", ju->valuestring);
  if(cJSON_IsString(jt)) snprintf(title, sizeof(title), "%s", jt->valuestring);
  if(!confirmed) {
    cJSON_Delete(body);
    ps5tm_http_send_error(fd, 400, "confirm_missing",
                          "Zurückspielen braucht die Bestätigung (\"confirm\": true).");
    return;
  }
  /* "titles": several of this backup, one after the other (22.12.2026) */
  const char **keys;
  const int nk = saves_title_keys(body, &keys);
  if(nk < 0) {
    cJSON_Delete(body);
    ps5tm_http_send_error(fd, 400, "bad_request", SAVES_TITLES_BAD);
    return;
  }
  const int rc = nk > 0 ? ps5tm_saves_restore_many_start(path, keys, (unsigned)nk, err, sizeof(err))
                        : ps5tm_saves_restore_start(path, uid, title, err, sizeof(err));
  free(keys);
  cJSON_Delete(body);                                     /* after the start: keys point into it */
  saves_started(fd, rc, "saves_refused", err);
}

static void
handle_logs_tail(int fd, const ps5tm_request_t *req) {
  unsigned want = 40;
  if(req->query[0]) {
    char cnt[16];
    query_param(req->query, "count", cnt, sizeof(cnt));        /* the whole key, not "discount=" */
    if(cnt[0]) {
      unsigned v = (unsigned)strtoul(cnt, NULL, 10);
      if(v >= 1 && v <= LOG_PAGE) want = v;
    }
  }

  ps5tm_log_entry_t *entries = malloc(sizeof(*entries) * LOG_PAGE);
  char              *body    = malloc(96 * 1024);
  if(!entries || !body) {
    free(entries); free(body);
    ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher.");
    return;
  }

  unsigned n = ps5tm_log_snapshot(entries, LOG_PAGE);
  unsigned start = (n > want) ? (n - want) : 0;

  size_t o = (size_t)snprintf(body, 96 * 1024,
                              "{\"ok\":true,\"count\":%u,\"entries\":[",
                              n - start);
  for(unsigned i = start; i < n; i++) {
    char esc_msg[512], esc_code[128];
    json_escape(entries[i].message, esc_msg,  sizeof(esc_msg));
    json_escape(entries[i].code,    esc_code, sizeof(esc_code));
    o += (size_t)snprintf(body + o, 96 * 1024 - o,
        "%s{\"timestamp_ms\":%llu,\"level\":\"%s\",\"code\":\"%s\","
        "\"message\":\"%s\"}",
        i == start ? "" : ",", (unsigned long long)entries[i].timestamp_ms,
        entries[i].level, esc_code, esc_msg);
    if(o > 96 * 1024 - 1024) break;
  }
  snprintf(body + o, 96 * 1024 - o, "]}");
  ps5tm_http_send_json(fd, 200, body);
  free(entries);
  free(body);
}


/* -------------------------------------------------------------- tile upload */

/* Takes the package straight from the browser onto the console.
 *
 * The separate installer payload never produced a single line of output on the
 * test console — not even a notification issued as its first action — so there
 * was no way to tell whether it ran at all. This path runs inside the app,
 * which demonstrably works and whose log can be read remotely, so every step
 * is visible instead of guessed at.
 *
 * The body is written in small pieces as it arrives; ten megabytes never sit
 * in memory at once.
 */

/* Both uploads write to a fixed temporary name, so two at once would end up
   interleaved in one file and still report success. One at a time; the page
   never sends two, so a second caller is a stray tab or a second tool. */
static pthread_mutex_t g_upload_lock = PTHREAD_MUTEX_INITIALIZER;

/* Whole-transfer ceilings. The socket's receive timeout only catches a sender
   that goes quiet; one that trickles a byte every few seconds would hold the
   thread, the lock and a half-written file indefinitely. */
#define TILE_UPLOAD_BUDGET_MS   (10u * 60 * 1000)
#define AVATAR_UPLOAD_BUDGET_MS (2u * 60 * 1000)

/* Puts the body on disk: what already arrived together with the headers, then
   the rest from the socket. Returns how many bytes made it. A file that cannot
   take more (full disk) has the rest read off and dropped, so that the error
   answer reaches the sender instead of a connection reset (audit 30.11.2026). */
static size_t
receive_body(int fd, FILE *f, const char *prefix, size_t prefix_len,
             size_t total, uint64_t budget_ms) {
  size_t written = 0, taken = prefix_len < total ? prefix_len : total;
  if(taken) written = fwrite(prefix, 1, taken, f);
  if(written != taken) { ps5tm_http_drain(fd, prefix_len, total); return written; }

  uint64_t deadline = ps5tm_mono_ms() + budget_ms;
  char     buf[16384];
  while(written < total && ps5tm_mono_ms() < deadline) {
    size_t chunk = total - written;
    if(chunk > sizeof(buf)) chunk = sizeof(buf);
    ssize_t n = read(fd, buf, chunk);
    if(n < 0 && errno == EINTR) continue;
    if(n <= 0) break;
    taken += (size_t)n;
    if(fwrite(buf, 1, (size_t)n, f) != (size_t)n) { ps5tm_http_drain(fd, taken, total); break; }
    written += (size_t)n;
  }
  return written;
}

/* A full disk shows up in the stream's error flag and in fclose(), not
   necessarily in fflush(). */
static int
close_file_ok(FILE *f) {
  int ok = (fflush(f) == 0 && !ferror(f));
  if(fclose(f) != 0) ok = 0;
  return ok;
}

static void
receive_tile_package(int fd, const char *prefix, size_t prefix_len,
                     size_t total) {
  if(total == 0 || total > 64u * 1024 * 1024) {
    ps5tm_http_drain(fd, prefix_len, total);
    ps5tm_http_send_error(fd, 400, "bad_upload",
                          "Ungültige Paketgröße.");
    return;
  }

  mkdir(PS5TM_DATA_DIR, 0755);

  const char *tmp = PS5TM_DATA_DIR "/tile.pkg.part";
  FILE *f = fopen(tmp, "wb");
  if(!f) {
    PS5TM_ERROR("upload_open_failed", "%s ist nicht beschreibbar.", tmp);
    ps5tm_http_drain(fd, prefix_len, total);
    ps5tm_http_send_error(fd, 500, "write_failed",
                          "Datei konnte nicht angelegt werden.");
    return;
  }

  size_t written = receive_body(fd, f, prefix, prefix_len, total,
                                TILE_UPLOAD_BUDGET_MS);
  int    flushed = close_file_ok(f);

  if(written != total || !flushed) {
    unlink(tmp);
    PS5TM_ERROR("upload_incomplete",
                "Nur %zu von %zu Bytes empfangen.", written, total);
    ps5tm_http_send_error(fd, 500, "upload_incomplete",
                          "Die Übertragung wurde abgebrochen.");
    return;
  }

  unlink(PS5TM_DATA_DIR "/tile.pkg");
  if(rename(tmp, PS5TM_DATA_DIR "/tile.pkg") != 0) {
    unlink(tmp);
    ps5tm_http_send_error(fd, 500, "rename_failed",
                          "Paket konnte nicht abgelegt werden.");
    return;
  }

  PS5TM_INFO("upload_ok",
             "Kachel-Paket empfangen (%zu KiB) und unter %s/tile.pkg "
             "abgelegt.", total / 1024, PS5TM_DATA_DIR);

  char body[224];
  snprintf(body, sizeof(body),
           "{\"ok\":true,\"bytes\":%zu,\"message\":\"Paket empfangen. "
           "POST /api/v1/tile/ensure meldet es an.\"}", total);
  ps5tm_http_send_json(fd, 200, body);
}

void
ps5tm_api_receive_upload(int fd, const char *prefix, size_t prefix_len,
                         size_t total) {
  if(pthread_mutex_trylock(&g_upload_lock) != 0) {
    ps5tm_http_drain(fd, prefix_len, total);
    ps5tm_http_send_error(fd, 409, "upload_busy",
                          "Es läuft bereits eine Übertragung.");
    return;
  }
  receive_tile_package(fd, prefix, prefix_len, total);
  pthread_mutex_unlock(&g_upload_lock);
}


/* ------------------------------------------------------------ avatar upload */

/* The browser generates eleven files — four texture sizes, each written twice
 * as avatar<N>.dds and picture<N>.dds, the squared source as PNG, and
 * online.json — and sends them here one at a time before asking for them to
 * be applied.
 *
 * Staging first and applying second is not ceremony. The profile cache is
 * live: a set that is only half uploaded when the connection drops would
 * leave the console with a broken picture. Nothing goes near the cache until
 * every file has arrived and the browser says so.
 */

/* A whitelist, not a filter.
 *
 * This writes a file under a name the browser chose, and the only safe way to
 * do that is to accept nothing except the exact names the pipeline produces.
 * No separators to escape, no traversal to reason about, no argument. */
static int
avatar_name_ok(const char *name) {
  static const char *allowed[] = {
    "avatar64.dds",  "avatar128.dds",  "avatar260.dds",  "avatar440.dds",
    "picture64.dds", "picture128.dds", "picture260.dds", "picture440.dds",
    "avatar.png", "picture.png", "online.json",
  };
  for(unsigned i = 0; i < sizeof(allowed) / sizeof(allowed[0]); i++)
    if(!strcmp(name, allowed[i])) return 1;
  return 0;
}

/* Pulls name=<value> out of the query string. Matches only a whole parameter,
   so a hypothetical "filename=" cannot be mistaken for it. */
static int
query_name(const char *query, char *out, size_t out_size) {
  out[0] = 0;
  if(!query) return -1;

  for(const char *p = query; p && *p; ) {
    if(!strncmp(p, "name=", 5)) {
      const char *v = p + 5;
      size_t i = 0;
      while(v[i] && v[i] != '&' && i + 1 < out_size) { out[i] = v[i]; i++; }
      out[i] = 0;
      return out[0] ? 0 : -1;
    }
    p = strchr(p, '&');
    if(p) p++;
  }
  return -1;
}

static void
receive_avatar_file(int fd, const char *query, const char *prefix,
                    size_t prefix_len, size_t total) {
  char name[64];
  if(query_name(query, name, sizeof(name)) != 0 || !avatar_name_ok(name)) {
    ps5tm_http_drain(fd, prefix_len, total);
    ps5tm_http_send_error(fd, 400, "bad_name",
                          "Unbekannter Dateiname.");
    return;
  }

  /* 440×440 as DXT5 is 189 KiB; the PNG is capped well below this. Anything
     larger is not something this pipeline produced. */
  if(total == 0 || total > 4u * 1024 * 1024) {
    ps5tm_http_drain(fd, prefix_len, total);
    ps5tm_http_send_error(fd, 400, "bad_upload", "Ungültige Dateigröße.");
    return;
  }

  mkdir(PS5TM_DATA_DIR, 0755);
  mkdir(ps5tm_avatar_stage_dir(), 0755);

  char path[256], tmp[280];
  snprintf(path, sizeof(path), "%s/%s", ps5tm_avatar_stage_dir(), name);
  snprintf(tmp,  sizeof(tmp),  "%s.part", path);

  FILE *f = fopen(tmp, "wb");
  if(!f) {
    ps5tm_http_drain(fd, prefix_len, total);
    ps5tm_http_send_error(fd, 500, "write_failed",
                          "Datei konnte nicht angelegt werden.");
    return;
  }

  size_t written = receive_body(fd, f, prefix, prefix_len, total,
                                AVATAR_UPLOAD_BUDGET_MS);
  int    flushed = close_file_ok(f);

  if(written != total || !flushed) {
    unlink(tmp);
    ps5tm_http_send_error(fd, 500, "upload_incomplete",
                          "Die Übertragung wurde abgebrochen.");
    return;
  }

  unlink(path);
  if(rename(tmp, path) != 0) {
    unlink(tmp);
    ps5tm_http_send_error(fd, 500, "rename_failed",
                          "Datei konnte nicht abgelegt werden.");
    return;
  }

  /* Protokolliert, weil dies der einzige Beleg dafür ist, wie weit ein
     Übernehmen gekommen ist — der Browser sieht seine eigenen Fehler, die
     Konsole nicht. */
  PS5TM_INFO("avatar_file", "Bilddatei empfangen: %s (%zu Bytes).",
             name, total);

  char body[128];
  snprintf(body, sizeof(body), "{\"ok\":true,\"bytes\":%zu}", total);
  ps5tm_http_send_json(fd, 200, body);
}

void
ps5tm_api_receive_avatar_file(int fd, const char *query, const char *prefix,
                              size_t prefix_len, size_t total) {
  if(pthread_mutex_trylock(&g_upload_lock) != 0) {
    ps5tm_http_drain(fd, prefix_len, total);
    ps5tm_http_send_error(fd, 409, "upload_busy",
                          "Es läuft bereits eine Übertragung.");
    return;
  }
  receive_avatar_file(fd, query, prefix, prefix_len, total);
  pthread_mutex_unlock(&g_upload_lock);
}


/* --------------------------------------------- kernel-log files (klogfiles.c) */

/* The page's own time zone, minutes east of UTC, as tz=<n>; no tz is UTC. */
static int
query_tz(const char *query) {
  for(const char *p = query; p && *p; ) {
    if(!strncmp(p, "tz=", 3)) {
      char *end = NULL;
      long  v = strtol(p + 3, &end, 10);
      if(end == p + 3) return 0;
      return v < -840 ? -840 : v > 840 ? 840 : (int)v;
    }
    p = strchr(p, '&');
    if(p) p++;
  }
  return 0;
}

#define KLOG_SAVE_MAX           (8u * 1024 * 1024)
#define KLOG_UPLOAD_BUDGET_MS   (2u * 60 * 1000)

static void
receive_klog_save(int fd, const char *query, const char *prefix, size_t prefix_len, size_t total) {
  if(total == 0 || total > KLOG_SAVE_MAX) {
    ps5tm_http_drain(fd, prefix_len, total);
    ps5tm_http_send_error(fd, 400, "bad_upload", "Ungültige Größe (höchstens 8 MB).");
    return;
  }
  char name[64], path[320];
  int  ofd = ps5tm_klogfiles_create("klog", query_tz(query), name, sizeof(name));
  if(ofd < 0) {
    ps5tm_http_drain(fd, prefix_len, total);
    char msg[160];
    snprintf(msg, sizeof(msg), "Die Datei ließ sich nicht anlegen: %s", ps5tm_io_strerror(-ofd));
    ps5tm_http_send_error(fd, 500, "write_failed", msg);
    return;
  }
  if(ps5tm_klogfiles_path(name, path, sizeof(path)) != 0) path[0] = 0;
  FILE *f = fdopen(ofd, "wb");
  if(!f) {
    close(ofd);
    if(path[0]) unlink(path);
    ps5tm_http_drain(fd, prefix_len, total);
    ps5tm_http_send_error(fd, 500, "write_failed", "Die Datei ließ sich nicht öffnen.");
    return;
  }
  size_t written = receive_body(fd, f, prefix, prefix_len, total, KLOG_UPLOAD_BUDGET_MS);
  int    flushed = close_file_ok(f);
  if(written != total || !flushed) {
    if(path[0]) unlink(path);                  /* no half file */
    ps5tm_http_send_error(fd, 500, "upload_incomplete", "Die Übertragung wurde abgebrochen.");
    return;
  }
  PS5TM_INFO("klog_saved", "Kernel-Log gespeichert: %s (%zu KB).", name, total / 1024);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "name", name);
  cJSON_AddNumberToObject(o, "bytes", (double)total);
  send_cjson(fd, 200, o);
}

void
ps5tm_api_receive_klog_save(int fd, const char *query, const char *prefix, size_t prefix_len, size_t total) {
  if(pthread_mutex_trylock(&g_upload_lock) != 0) {
    ps5tm_http_drain(fd, prefix_len, total);
    ps5tm_http_send_error(fd, 409, "upload_busy", "Es läuft bereits eine Übertragung.");
    return;
  }
  receive_klog_save(fd, query, prefix, prefix_len, total);
  pthread_mutex_unlock(&g_upload_lock);
}

/* ------------------------------------------- full-screen pictures (backdrops.c) */

#define BACKDROP_MAX (3u * 1024 * 1024)

static void
receive_backdrop(int fd, const char *query, const char *prefix, size_t prefix_len, size_t total) {
  char name[24], path[160], part[176];
  query_param(query, "area", name, sizeof(name));
  int area = ps5tm_backdrops_area(name);
  if(area < 0 || ps5tm_backdrops_path(area, path, sizeof(path)) != 0) {
    ps5tm_http_drain(fd, prefix_len, total);
    ps5tm_http_send_error(fd, 400, "bad_area", "Unbekannter Bereich.");
    return;
  }
  if(total == 0 || total > BACKDROP_MAX) {
    ps5tm_http_drain(fd, prefix_len, total);
    ps5tm_http_send_error(fd, 400, "bad_upload", "Ungültige Größe (höchstens 3 MB).");
    return;
  }
  mkdir(PS5TM_DATA_DIR, 0755);
  mkdir(PS5TM_DATA_DIR "/backdrops", 0755);
  snprintf(part, sizeof(part), "%s.part", path);
  FILE *f = fopen(part, "wb");
  if(!f) {
    ps5tm_http_drain(fd, prefix_len, total);
    ps5tm_http_send_error(fd, 500, "write_failed", "Die Datei ließ sich nicht anlegen.");
    return;
  }
  size_t written = receive_body(fd, f, prefix, prefix_len, total, AVATAR_UPLOAD_BUDGET_MS);
  int    flushed = close_file_ok(f);
  if(written != total || !flushed) {
    unlink(part);
    ps5tm_http_send_error(fd, 500, "upload_incomplete", "Die Übertragung wurde abgebrochen.");
    return;
  }
  int rc = ps5tm_backdrops_take(area, part);
  if(rc == EILSEQ) { ps5tm_http_send_error(fd, 400, "not_jpeg", "Das ist kein JPEG-Bild."); return; }
  if(rc) {
    char msg[160];
    snprintf(msg, sizeof(msg), "Das Bild ließ sich nicht ablegen: %s", ps5tm_io_strerror(rc));
    ps5tm_http_send_error(fd, 500, "write_failed", msg);
    return;
  }
  send_cjson(fd, 200, ps5tm_backdrops_json());
}

void
ps5tm_api_receive_backdrop(int fd, const char *query, const char *prefix, size_t prefix_len, size_t total) {
  if(pthread_mutex_trylock(&g_upload_lock) != 0) {
    ps5tm_http_drain(fd, prefix_len, total);
    ps5tm_http_send_error(fd, 409, "upload_busy", "Es läuft bereits eine Übertragung.");
    return;
  }
  receive_backdrop(fd, query, prefix, prefix_len, total);
  pthread_mutex_unlock(&g_upload_lock);
}

static void
handle_backdrop_image(int fd, const char *query) {
  char name[24], path[160];
  query_param(query, "area", name, sizeof(name));
  int area = ps5tm_backdrops_area(name);
  if(area < 0 || ps5tm_backdrops_path(area, path, sizeof(path)) != 0 ||
     ps5tm_http_send_download(fd, path, "image/jpeg", "hintergrund.jpg", BACKDROP_MAX) != 0)
    ps5tm_http_send_error(fd, 404, "no_backdrop", "Für diesen Bereich gibt es kein eigenes Bild.");
}

/* {"mount":"/mnt/usb0"}: the drive ejected through ShadowMountPlus, or by the app itself when none runs, unless a job of the app runs (usbeject.c). */
static void
handle_usb_eject(int fd, const ps5tm_request_t *req) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *jm = body ? cJSON_GetObjectItem(body, "mount") : NULL;
  const cJSON *ja = body ? cJSON_GetObjectItem(body, "action") : NULL;
  char mount[16] = "", msg[640];                      /* as usbeject.c keeps it: a cut refusal would not be translated */
  if(cJSON_IsString(jm)) snprintf(mount, sizeof(mount), "%s", jm->valuestring);
  /* {"action":"rearm"}: the person allows ejecting again after the last eject did not come back (usbeject.c, 21.11.2026) */
  if(cJSON_IsString(ja) && !strcmp(ja->valuestring, "rearm")) {
    cJSON_Delete(body);
    int was = ps5tm_usbeject_rearm();
    cJSON *o = ps5tm_usbeject_json();
    cJSON_AddBoolToObject(o, "was_blocked", was);
    send_cjson(fd, 200, o);
    return;
  }
  cJSON_Delete(body);
  int rc = ps5tm_usbeject_start(mount, msg, sizeof(msg));
  if(rc != 202) { ps5tm_http_send_error(fd, rc, rc == 400 ? "bad_mount" : "eject_refused", msg); return; }
  cJSON *o = ps5tm_usbeject_json();
  cJSON_AddStringToObject(o, "started", msg);
  send_cjson(fd, 202, o);
}

/* {"area":"spiele","mode":"standard"|"custom"|"off"} or {"area":"spiele","delete":true}. */
static void
handle_backdrop_post(int fd, const ps5tm_request_t *req) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *ja = body ? cJSON_GetObjectItem(body, "area") : NULL;
  const cJSON *jm = body ? cJSON_GetObjectItem(body, "mode") : NULL;
  int area = cJSON_IsString(ja) ? ps5tm_backdrops_area(ja->valuestring) : -1;
  int del = body && cJSON_IsTrue(cJSON_GetObjectItem(body, "delete"));
  char mode[16] = "";
  if(cJSON_IsString(jm)) snprintf(mode, sizeof(mode), "%s", jm->valuestring);
  cJSON_Delete(body);
  if(area < 0) { ps5tm_http_send_error(fd, 400, "bad_area", "Unbekannter Bereich."); return; }
  int rc = del ? ps5tm_backdrops_remove(area) : ps5tm_backdrops_set_mode(area, mode);
  if(rc == EINVAL) { ps5tm_http_send_error(fd, 400, "bad_mode", "Unbekannte Einstellung."); return; }
  if(rc == ENOENT) { ps5tm_http_send_error(fd, 409, "no_backdrop", "Für diesen Bereich ist noch kein eigenes Bild hochgeladen."); return; }
  if(rc) {
    char msg[160];
    snprintf(msg, sizeof(msg), "Die Einstellung ließ sich nicht speichern: %s", ps5tm_io_strerror(rc));
    ps5tm_http_send_error(fd, 500, "write_failed", msg);
    return;
  }
  send_cjson(fd, 200, ps5tm_backdrops_json());
}

/* One of our log files as a download. Only names klogfiles.c itself makes. */
static void
handle_klog_file(int fd, const ps5tm_request_t *req) {
  char name[80], path[320];
  if(query_name(req->query, name, sizeof(name)) != 0 || ps5tm_klogfiles_path(name, path, sizeof(path)) != 0 ||
     ps5tm_http_send_download(fd, path, "text/plain; charset=utf-8", name, 128ull << 20) != 0)
    ps5tm_http_send_error(fd, 404, "not_found", "Diese Datei gibt es nicht (mehr).");
}

static void
handle_klog_files_clear(int fd) {
  unsigned deleted = 0, kept = 0;
  uint64_t bytes = 0;
  int rc = ps5tm_klogfiles_clear(&deleted, &bytes, &kept);
  if(rc) {
    char msg[160];
    snprintf(msg, sizeof(msg), "Der Ordner ließ sich nicht lesen: %s", ps5tm_io_strerror(rc));
    ps5tm_http_send_error(fd, 500, "clear_failed", msg);
    return;
  }
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddNumberToObject(o, "deleted", deleted);
  cJSON_AddNumberToObject(o, "bytes", (double)bytes);
  cJSON_AddNumberToObject(o, "kept", kept);
  send_cjson(fd, 200, o);
}

/* {"on": true, "tz": <minutes east of UTC>} starts a recording, {"on": false} ends it. */
static void
handle_klog_record_post(int fd, const ps5tm_request_t *req) {
  cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *jon = body ? cJSON_GetObjectItem(body, "on") : NULL;
  const cJSON *jtz = body ? cJSON_GetObjectItem(body, "tz") : NULL;
  int on = cJSON_IsTrue(jon);
  int off = cJSON_IsFalse(jon);
  int tz = cJSON_IsNumber(jtz) ? ps5tm_num_i32(jtz->valuedouble) : 0;
  cJSON_Delete(body);
  if(!on && !off) {
    ps5tm_http_send_error(fd, 400, "bad_request", "Es fehlt \"on\": true oder false.");
    return;
  }
  if(on) {
    char err[200] = "";
    int  st = ps5tm_klogrec_start(tz, err, sizeof(err));
    if(st != 200) { ps5tm_http_send_error(fd, st, "klog_record_refused", err); return; }
  } else {
    ps5tm_klogrec_stop();
  }
  cJSON *o = ps5tm_klogrec_json();
  if(o) cJSON_AddBoolToObject(o, "ok", 1);
  send_cjson(fd, 200, o);
}

/* Applying, and undoing it. Both resolve the user themselves for the same
   reason the rename does: the browser must not get to name the account. */
/* The picture the console currently shows for the signed-in user, so the
 * profile page can greet them with it. Read-only: it is the square PNG the
 * shell keeps beside the DDS set in the profile cache (the same directory
 * ps5tm_avatar_apply() writes to). A user without a custom picture has no
 * such file, which is normal — 404, and the page falls back to an initial. */
static void
handle_avatar_current(int fd) {
  ps5tm_user_t prof;
  ps5tm_user_get(&prof);
  if(!prof.valid) {
    ps5tm_http_send_error(fd, 409, "no_user",
                          "Es konnte kein angemeldeter Benutzer ermittelt "
                          "werden.");
    return;
  }

  static const char *const names[] = { "avatar.png", "picture.png" };
  for(size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
    char path[160];
    snprintf(path, sizeof(path), "/system_data/priv/cache/profile/0x%08X/%s",
             prof.uid, names[i]);
    FILE *f = fopen(path, "rb");
    if(!f) continue;

    struct stat st;
    if(fstat(fileno(f), &st) != 0 || st.st_size <= 0
       || st.st_size > 4 * 1024 * 1024) {
      fclose(f);
      continue;
    }
    unsigned char *buf = malloc((size_t)st.st_size);
    if(!buf) { fclose(f); break; }
    size_t n = fread(buf, 1, (size_t)st.st_size, f);
    fclose(f);
    if(n == (size_t)st.st_size) {
      ps5tm_http_send(fd, 200, "OK", "image/png", buf, n, NULL);
      free(buf);
      return;
    }
    free(buf);
  }

  ps5tm_http_send_error(fd, 404, "no_avatar",
                        "Für diesen Benutzer liegt kein Profilbild vor.");
}


/* The picture of one of the users whose saved games the page lists: ?uid=<8 hex digits>. Read-only, the same file as
   above; a user without a custom picture has none (404, the page shows an initial). */
static void
handle_saves_avatar(int fd, const char *query) {
  char uid[16];
  query_param(query, "uid", uid, sizeof(uid));
  if(strlen(uid) != 8 || strspn(uid, "0123456789abcdefABCDEF") != 8) {
    ps5tm_http_send_error(fd, 400, "bad_uid", "Ungültige Benutzerkennung.");
    return;
  }
  for(int i = 0; i < 8; i++) uid[i] = (char)(uid[i] >= 'a' && uid[i] <= 'f' ? uid[i] - 32 : uid[i]);
  static const char *const names[] = { "avatar.png", "picture.png" };
  for(size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
    char path[160];
    snprintf(path, sizeof(path), "/system_data/priv/cache/profile/0x%s/%s", uid, names[i]);
    FILE *f = fopen(path, "rb");
    if(!f) continue;
    struct stat st;
    if(fstat(fileno(f), &st) != 0 || st.st_size <= 0 || st.st_size > 4 * 1024 * 1024) { fclose(f); continue; }
    unsigned char *buf = malloc((size_t)st.st_size);
    if(!buf) { fclose(f); break; }
    size_t n = fread(buf, 1, (size_t)st.st_size, f);
    fclose(f);
    if(n == (size_t)st.st_size) {
      ps5tm_http_send(fd, 200, "OK", "image/png", buf, n, NULL);
      free(buf);
      return;
    }
    free(buf);
  }
  ps5tm_http_send_error(fd, 404, "no_avatar", "Für diesen Benutzer liegt kein Profilbild vor.");
}


static void
handle_avatar_commit(int fd, int restore) {
  ps5tm_user_t prof;
  ps5tm_user_get(&prof);
  if(!prof.valid) {
    ps5tm_http_send_error(fd, 409, "no_user",
                          "Es konnte kein angemeldeter Benutzer ermittelt "
                          "werden.");
    return;
  }

  int         copied = 0;
  const char *why    = NULL;
  int rc = restore ? ps5tm_avatar_restore(prof.uid, &copied, &why)
                   : ps5tm_avatar_apply  (prof.uid, &copied, &why);

  if(rc != 0) {
    ps5tm_http_send_error(fd, 400,
                          restore ? "restore_failed" : "apply_failed",
                          why ? why : "Vorgang fehlgeschlagen.");
    return;
  }

  char uid_hex[16];
  snprintf(uid_hex, sizeof(uid_hex), "0x%08X", prof.uid);

  cJSON *out = cJSON_CreateObject();
  cJSON_AddBoolToObject  (out, "ok", 1);
  cJSON_AddNumberToObject(out, "copied", copied);
  cJSON_AddStringToObject(out, "uid_hex", uid_hex);
  char *txt = cJSON_PrintUnformatted(out);
  cJSON_Delete(out);
  if(!txt) {
    ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher.");
    return;
  }
  ps5tm_http_send(fd, 200, "OK", "application/json", txt, strlen(txt), NULL);
  free(txt);
}

/* --------------------------------------------------------------------- power */

/* Every one of these interrupts whatever the console is doing, so the action
   has to be named explicitly in the request body — there is no default, and a
   typo cannot accidentally shut the machine down. */
static void
handle_power(int fd, ps5tm_request_t *req) {
  cJSON *root = req->body ? cJSON_Parse(req->body) : NULL;
  const cJSON *act = root ? cJSON_GetObjectItem(root, "action") : NULL;

  if(!cJSON_IsString(act)) {
    cJSON_Delete(root);
    ps5tm_http_send_error(fd, 400, "missing_action",
                          "Es fehlt die Angabe, was geschehen soll "
                          "(\"off\", \"reboot\", \"standby\" oder "
                          "\"safemode\").");
    return;
  }

  char action[16];
  snprintf(action, sizeof(action), "%s", act->valuestring);
  cJSON_Delete(root);

  /* Who asked (audit 11.11.2026): a safe-mode request 5 s after the app started could not be attributed to anyone. Only the known words are
     logged, with the peer, the Origin and the User-Agent of the request. */
  if(!strcmp(action, "off") || !strcmp(action, "reboot") || !strcmp(action, "standby") || !strcmp(action, "safemode"))
    PS5TM_WARN("power_request", "Energie-Befehl %s von %s (Origin %s, Gerät %s).", action, req->peer,
               req->origin[0] ? req->origin : "-", req->agent[0] ? req->agent : "-");

  int         rc  = -1;
  const char *msg = NULL;

  if(!strcmp(action, "off")) {
    rc  = ps5tm_power_off();
    msg = "Die Konsole wird ausgeschaltet.";
  } else if(!strcmp(action, "reboot")) {
    rc  = ps5tm_power_reboot();
    msg = "Die Konsole startet neu.";
  } else if(!strcmp(action, "standby")) {
    rc  = ps5tm_power_standby();
    msg = "Die Konsole geht in den Ruhemodus.";
    if(rc == -2) {
      ps5tm_http_send_error(fd, 409, "standby_disabled",
                            "Der Ruhemodus ist in den Energieeinstellungen "
                            "der PS5 abgeschaltet. Dort zuerst aktivieren.");
      return;
    }
  } else if(!strcmp(action, "safemode")) {
    rc  = ps5tm_power_safemode();
    msg = "Die Konsole startet in den abgesicherten Modus.";
  } else {
    ps5tm_http_send_error(fd, 400, "unknown_action",
                          "Unbekannte Aktion.");
    return;
  }

  if(rc != 0) {
    ps5tm_http_send_error(fd, 503, "power_action_failed",
                          "Die Konsole hat den Befehl nicht angenommen. "
                          "Möglicherweise unterstützt diese Firmware ihn "
                          "nicht — Einzelheiten stehen im Protokoll.");
    return;
  }

  char body[192];
  snprintf(body, sizeof(body), "{\"ok\":true,\"message\":\"%s\"}", msg);
  ps5tm_http_send_json(fd, 200, body);
}


/* -------------------------------------------------------------------- router */

void
ps5tm_api_handle(int fd, ps5tm_request_t *req) {
  int is_get  = !strcmp(req->method, "GET");
  int is_post = !strcmp(req->method, "POST");
  int is_put  = !strcmp(req->method, "PUT");

  if(ps5tm_filemgr_api(fd, req)) return;              /* /api/v1/files/... */

  if(!strcmp(req->path, "/api/v1/status")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_status(fd);
    return;
  }

  if(!strcmp(req->path, "/api/v1/history")) {
    if(is_get) { handle_history(fd); return; }
    if(is_post) { ps5tm_history_reset();
                  ps5tm_http_send_json(fd, 200, "{\"ok\":true}"); return; }
    ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST.");
    return;
  }

  if(!strcmp(req->path, "/api/v1/cooling-health")) {
    if(is_post) { ps5tm_thermal_restart();
                  ps5tm_http_send_json(fd, 200, "{\"ok\":true}"); return; }
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET und POST."); return; }
    handle_thermal(fd);
    return;
  }

  if(!strcmp(req->path, "/api/v1/channels")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_channels(fd);
    return;
  }

  if(!strcmp(req->path, "/api/v1/sensors/risky")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_risky_sensors(fd);
    return;
  }

  if(!strcmp(req->path, "/api/v1/drives")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_drives(fd);
    return;
  }

  if(!strcmp(req->path, "/api/v1/games")) {
    if(is_get) { handle_game_rules_get(fd); return; }
    if(is_put) { handle_game_rules_put(fd, req); return; }
    ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und PUT.");
    return;
  }

  if(!strcmp(req->path, "/api/v1/games/export")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_game_rules_export(fd);
    return;
  }

  if(!strcmp(req->path, "/api/v1/games/import")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    handle_game_rules_import(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/library")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_library(fd);
    return;
  }

  if(!strcmp(req->path, "/api/v1/diag/requests")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    cJSON *o = ps5tm_reqstats_json();
    if(!o) { ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
    send_cjson(fd, 200, o);
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/stamp")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    char stamp[96];
    ps5tm_library_stamp(stamp, sizeof(stamp));
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddStringToObject(o, "stamp", stamp);
    send_cjson(fd, 200, o);
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/cache")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    send_cjson(fd, 200, ps5tm_libcache_json());
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/cache/clear")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    handle_library_cache_clear(fd);
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/probe")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    if(ps5tm_library_probe_now() != 0) {
      ps5tm_http_send_error(fd, 503, "probe_not_running", "Die Prüfung der Abbilder läuft nicht.");
      return;
    }
    ps5tm_http_send_json(fd, 202, "{\"ok\":true,\"message\":\"Die Prüfung der Abbilder wurde angefordert.\"}");
    return;
  }

  /* AMPR index of a game (amprindex.c): GET ?id= says what is there, POST {id} builds it, .../job follows the job. */
  if(!strcmp(req->path, "/api/v1/library/ampr")) {
    if(is_get) {
      char id[16] = "";
      query_param(req->query, "id", id, sizeof(id));
      int http = 200;
      cJSON *o = ps5tm_ampr_info(id, &http);
      if(!o) { ps5tm_http_send_error(fd, http, "not_found", "Das Spiel ist nicht in der Liste."); return; }
      send_cjson(fd, 200, o);
      return;
    }
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST erlaubt."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    const cJSON *jid = b ? cJSON_GetObjectItem(b, "id") : NULL;
    char id[16] = "";
    if(cJSON_IsString(jid)) snprintf(id, sizeof(id), "%s", jid->valuestring);
    cJSON_Delete(b);
    char err[400] = "";
    int http = ps5tm_ampr_start(id, err, sizeof(err));
    if(http != 200) { ps5tm_http_send_error(fd, http, "ampr_refused", err); return; }
    send_cjson(fd, 200, ps5tm_ampr_status());
    return;
  }
  if(!strcmp(req->path, "/api/v1/library/ampr/job")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET erlaubt."); return; }
    send_cjson(fd, 200, ps5tm_ampr_status());
    return;
  }

  /* The APR-EMU file and the PlayGo file of a game (amprlib.c): GET /api/v1/ampr-emu (or /api/v1/playgo) lists the versions
     the person keeps, GET .../library/emu?id=&lib= says what a game has and where a change would go, POST {id, lib, action:
     apply|restore|remove, name} changes it (the AMPR job .../library/ampr/job follows it). lib is "ampr" (default) or "playgo". */
  int lib_pg = !strcmp(req->path, "/api/v1/playgo") || !strcmp(req->path, "/api/v1/playgo/install");
  if(!strcmp(req->path, "/api/v1/ampr-emu") || !strcmp(req->path, "/api/v1/playgo")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET erlaubt."); return; }
    send_cjson(fd, 200, ps5tm_amprlib_versions(lib_pg ? "playgo" : "ampr"));
    return;
  }
  if(!strcmp(req->path, "/api/v1/ampr-emu/install") || !strcmp(req->path, "/api/v1/playgo/install")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur POST erlaubt."); return; }
    char why[300] = "";
    cJSON *o = ps5tm_amprlib_install_bundled(lib_pg ? "playgo" : "ampr", why, sizeof(why));
    if(!o) { ps5tm_http_send_error(fd, 500, "ampr_emu_install_failed", why[0] ? why : "Die Versionen ließen sich nicht ablegen."); return; }
    send_cjson(fd, 200, o);
    return;
  }
  /* ampr-emu-ng (amprng.c): the known release from GitHub into AMPR_EMU, only when the person asks */
  if(!strcmp(req->path, "/api/v1/ampr-emu/fetch-ng")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur POST erlaubt."); return; }
    char why[300] = "";
    int http = 200;
    cJSON *o = ps5tm_amprng_fetch(why, sizeof(why), &http);
    if(!o) { ps5tm_http_send_error(fd, http, http == 409 ? "busy" : "ampr_ng_fetch_failed", why[0] ? why : "ampr-emu-ng ließ sich nicht laden."); return; }
    send_cjson(fd, 200, o);
    return;
  }
  /* The question that comes with AMPR EMU NG (06.11.2026): ShadowMountPlus replaces the file at the start of a game unless its
     automatic fakelib update is off. {"enabled": false} switches it off in its config.ini (only that line, smpcfg.c); only on
     the person's "yes". GET tells how it stands. */
  if(!strcmp(req->path, "/api/v1/ampr-emu/smp-update")) {
    if(is_get) {
      cJSON *o = cJSON_CreateObject();
      cJSON_AddBoolToObject(o, "ok", 1);
      cJSON_AddBoolToObject(o, "update_emulators", ps5tm_amprlib_smp_update_on());
      ps5tm_amprlib_smp_info(o);                        /* key, format, smp_version, warning */
      send_cjson(fd, 200, o);
      return;
    }
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST erlaubt."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    const cJSON *je = b ? cJSON_GetObjectItem(b, "enabled") : NULL;
    if(!cJSON_IsBool(je)) { cJSON_Delete(b); ps5tm_http_send_error(fd, 400, "bad_request", "{\"enabled\": true|false} fehlt."); return; }
    int want = cJSON_IsTrue(je);
    cJSON_Delete(b);
    char why[300] = "";
    const char *smp_key = ps5tm_amprlib_smp_key();      /* the line this write changes: by the file, by the named version for an empty one */
    int rc = ps5tm_amprlib_smp_update(want, why, sizeof(why));
    if(rc) {
      PS5TM_WARN("smp_update_emulators", "%s in ShadowMountPlus ließ sich nicht ändern: %s", smp_key, why);
      ps5tm_http_send_error(fd, rc == ENOENT ? 404 : 500, "smp_config_failed", why[0] ? why : "Die Einstellung ließ sich nicht ändern.");
      return;
    }
    PS5TM_INFO("smp_update_emulators", "ShadowMountPlus: automatische Fakelib-Aktualisierung %s (%s=%d).", want ? "eingeschaltet" : "abgeschaltet", smp_key, want);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddBoolToObject(o, "update_emulators", ps5tm_amprlib_smp_update_on());
    ps5tm_amprlib_smp_info(o);                          /* key, format, smp_version, warning (the named version and the file do not fit) */
    cJSON_AddStringToObject(o, "message", want ? "Die automatische Fakelib-Aktualisierung in ShadowMountPlus ist wieder eingeschaltet."
                                              : "Die automatische Fakelib-Aktualisierung in ShadowMountPlus ist abgeschaltet.");
    send_cjson(fd, 200, o);
    return;
  }
  if(!strcmp(req->path, "/api/v1/library/emu")) {
    if(is_get) {
      char id[16] = "", lib[8] = "", place[12] = "";
      query_param(req->query, "id", id, sizeof(id));
      query_param(req->query, "lib", lib, sizeof(lib));
      query_param(req->query, "place", place, sizeof(place));        /* "game" or "backport": where a change would go if the person chooses */
      int http = 200;
      cJSON *o = ps5tm_amprlib_state(lib, id, place, &http);
      if(!o) { ps5tm_http_send_error(fd, http, http == 400 ? "bad_request" : "not_found", http == 400 ? "Unbekannte Bibliothek." : "Das Spiel ist nicht in der Liste."); return; }
      send_cjson(fd, 200, o);
      return;
    }
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST erlaubt."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    const cJSON *jid = b ? cJSON_GetObjectItem(b, "id") : NULL;
    const cJSON *ja = b ? cJSON_GetObjectItem(b, "action") : NULL;
    const cJSON *jn = b ? cJSON_GetObjectItem(b, "name") : NULL;
    const cJSON *jl = b ? cJSON_GetObjectItem(b, "lib") : NULL;
    const cJSON *jp = b ? cJSON_GetObjectItem(b, "place") : NULL;
    char id[16] = "", action[12] = "", store[100] = "", lib[8] = "", place[12] = "";
    if(cJSON_IsString(jl)) snprintf(lib, sizeof(lib), "%s", jl->valuestring);
    if(cJSON_IsString(jp)) snprintf(place, sizeof(place), "%s", jp->valuestring);
    if(cJSON_IsString(jid)) snprintf(id, sizeof(id), "%s", jid->valuestring);
    if(cJSON_IsString(ja)) snprintf(action, sizeof(action), "%s", ja->valuestring);
    if(cJSON_IsString(jn)) snprintf(store, sizeof(store), "%s", jn->valuestring);
    cJSON_Delete(b);
    char err[400] = "";
    int http = ps5tm_ampr_emu_start(lib, action, store, id, place, err, sizeof(err));
    if(http != 200) { ps5tm_http_send_error(fd, http, "ampr_emu_refused", err); return; }
    send_cjson(fd, 200, ps5tm_ampr_status());
    return;
  }

  /* Check, unpack and repair the image of a game (imgjob.c): GET ?id= says what can be done, .../plan?id= is the unpack plan
     with the drives, POST {kind, id, target} starts, .../job follows, .../cancel stops. */
  if(!strcmp(req->path, "/api/v1/library/image")) {
    if(is_get) {
      char id[16] = "";
      query_param(req->query, "id", id, sizeof(id));
      int http = 200;
      cJSON *o = ps5tm_imgjob_info(id, &http);
      if(!o) { ps5tm_http_send_error(fd, http, "not_found", "Das Spiel ist nicht in der Liste."); return; }
      send_cjson(fd, 200, o);
      return;
    }
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST erlaubt."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    const cJSON *jk = b ? cJSON_GetObjectItem(b, "kind") : NULL;
    const cJSON *jid = b ? cJSON_GetObjectItem(b, "id") : NULL;
    const cJSON *jt = b ? cJSON_GetObjectItem(b, "target") : NULL;
    char kind[12] = "", id[16] = "", target[64] = "";
    if(cJSON_IsString(jk)) snprintf(kind, sizeof(kind), "%s", jk->valuestring);
    if(cJSON_IsString(jid)) snprintf(id, sizeof(id), "%s", jid->valuestring);
    if(cJSON_IsString(jt)) snprintf(target, sizeof(target), "%s", jt->valuestring);
    cJSON_Delete(b);
    char err[400] = "";
    int http = ps5tm_imgjob_start(kind, id, target, err, sizeof(err));
    if(http != 200) { ps5tm_http_send_error(fd, http, "image_refused", err); return; }
    send_cjson(fd, 200, ps5tm_imgjob_status());
    return;
  }
  /* LZ4 asset packs of a game (imgjob_lz4.inc): GET ?id= is the state of the packs and the profiles on offer, .../plan?id=&level=&profile=
     says what a profile would pack, POST {id, kind: pack|copy|verify|unpack, level, profile} starts a job of the slot of the image
     jobs (.../library/image/job follows it, .../library/image/cancel stops it). */
  if(!strcmp(req->path, "/api/v1/library/lz4")) {
    if(is_get) {
      char id[16] = "";
      query_param(req->query, "id", id, sizeof(id));
      int http = 200;
      cJSON *o = ps5tm_lz4_info(id, &http);
      if(!o) { ps5tm_http_send_error(fd, http, "not_found", "Das Spiel ist nicht in der Liste."); return; }
      send_cjson(fd, 200, o);
      return;
    }
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST erlaubt."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    const cJSON *jk = b ? cJSON_GetObjectItem(b, "kind") : NULL;
    const cJSON *jid = b ? cJSON_GetObjectItem(b, "id") : NULL;
    const cJSON *jl = b ? cJSON_GetObjectItem(b, "level") : NULL;
    const cJSON *jp = b ? cJSON_GetObjectItem(b, "profile") : NULL;
    const cJSON *jf = b ? cJSON_GetObjectItem(b, "format") : NULL;                    /* "lz4" (default) or "zstd" (06.11.2026) */
    const cJSON *jsg = b ? cJSON_GetObjectItem(b, "sign") : NULL;                      /* zstd: sign the executables in the game's folder (07.11.2026) */
    char kind[12] = "", id[16] = "", profile[128] = "", format[8] = "";
    int level = cJSON_IsNumber(jl) ? ps5tm_num_i32(jl->valuedouble) : 9;
    if(cJSON_IsString(jk)) snprintf(kind, sizeof(kind), "%s", jk->valuestring);
    if(cJSON_IsString(jid)) snprintf(id, sizeof(id), "%s", jid->valuestring);
    if(cJSON_IsString(jp)) snprintf(profile, sizeof(profile), "%s", jp->valuestring);
    if(cJSON_IsString(jf)) snprintf(format, sizeof(format), "%s", jf->valuestring);
    const int sign = cJSON_IsTrue(jsg);
    cJSON_Delete(b);
    char err[400] = "";
    int http = ps5tm_lz4_start(kind, id, level, profile, format, sign, err, sizeof(err));
    if(http != 200) { ps5tm_http_send_error(fd, http, "lz4_refused", err); return; }
    send_cjson(fd, 200, ps5tm_imgjob_status());
    return;
  }
  /* Optimization by recording (trace.c): GET ?id= the state, POST {id, action: start|stop|collect|generate}. */
  if(!strcmp(req->path, "/api/v1/library/trace")) {
    if(is_get) {
      char id[16] = "";
      query_param(req->query, "id", id, sizeof(id));
      int http = 200;
      cJSON *o = ps5tm_trace_info(id, &http);
      if(!o) { ps5tm_http_send_error(fd, http, "not_found", "Das Spiel ist nicht in der Liste."); return; }
      send_cjson(fd, 200, o);
      return;
    }
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST erlaubt."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    const cJSON *jid = b ? cJSON_GetObjectItem(b, "id") : NULL;
    const cJSON *ja = b ? cJSON_GetObjectItem(b, "action") : NULL;
    char id[16] = "", action[12] = "", msg[500] = "";
    if(cJSON_IsString(jid)) snprintf(id, sizeof(id), "%s", jid->valuestring);
    if(cJSON_IsString(ja)) snprintf(action, sizeof(action), "%s", ja->valuestring);
    cJSON_Delete(b);
    int http = ps5tm_trace_action(id, action, msg, sizeof(msg));
    if(http != 200) { ps5tm_http_send_error(fd, http, "trace_refused", msg); return; }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddStringToObject(o, "message", msg);
    send_cjson(fd, 200, o);
    return;
  }
  /* KrakenMount (kraken.c): Kraken Mount started, asked and stopped; GET the state with its game list, POST {action: start|stop|rescan|rebuild|
     rebuild_all|playgo|delete, id?, path?, off?}. */
  if(!strcmp(req->path, "/api/v1/kraken")) {
    if(is_get) { send_cjson(fd, 200, ps5tm_kraken_state()); return; }
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST erlaubt."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    if(!cJSON_IsObject(b)) { cJSON_Delete(b); ps5tm_http_send_error(fd, 400, "bad_request", "Ungültige Anfrage."); return; }
    char msg[400] = "";
    int http = ps5tm_kraken_action(b, msg, sizeof(msg));
    cJSON_Delete(b);
    if(http != 200) { ps5tm_http_send_error(fd, http, http == 409 ? "busy" : "kraken_failed", msg); return; }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddStringToObject(o, "message", msg);
    send_cjson(fd, 200, o);
    return;
  }
  /* Dump Forge, the engine of the format "FPKG (Debug-.pkg)" (dumpforge.c): GET the state, POST {action: start|stop}. */
  if(!strcmp(req->path, "/api/v1/dumpforge")) {
    if(is_get) { send_cjson(fd, 200, ps5tm_dumpforge_state()); return; }
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST erlaubt."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    const cJSON *ja = b ? cJSON_GetObjectItem(b, "action") : NULL;
    char action[16] = "", msg[400] = "";
    if(cJSON_IsString(ja)) snprintf(action, sizeof(action), "%s", ja->valuestring);
    cJSON_Delete(b);
    int http = 200;
    if(!strcmp(action, "start")) { if(ps5tm_dumpforge_start(msg, sizeof(msg)) != 0) http = 502; }
    else if(!strcmp(action, "stop")) {
      if(ps5tm_gameconvert_busy()) { http = 409; snprintf(msg, sizeof(msg), "Es läuft gerade eine Konvertierung."); }
      else if(ps5tm_dumpforge_probe() < 0) { http = 409; snprintf(msg, sizeof(msg), "Dump Forge antwortet gerade nicht (es arbeitet vermutlich). Bitte gleich noch einmal versuchen."); }   /* listens, stays silent: not "ended" (audit F-264) */
      else if(ps5tm_dumpforge_stop(0)) { http = 409; snprintf(msg, sizeof(msg), "Dump Forge arbeitet gerade (ein Auftrag läuft oder ein Gerät überträgt). Es lässt sich erst danach beenden."); }
      else if(ps5tm_dumpforge_probe() != 0) { http = 502; snprintf(msg, sizeof(msg), "Dump Forge hat sich nach 30 Sekunden noch nicht beendet."); }   /* not "ended" when it is still there (core audit 01.12.2026) */
      else snprintf(msg, sizeof(msg), "Dump Forge ist beendet.");
    } else { http = 400; snprintf(msg, sizeof(msg), "Diese Aktion kennt die App nicht."); }
    if(http != 200) { ps5tm_http_send_error(fd, http, http == 409 ? "busy" : "dumpforge_failed", msg); return; }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddStringToObject(o, "message", msg);
    send_cjson(fd, 200, o);
    return;
  }
  if(!strcmp(req->path, "/api/v1/kraken/icon")) {
    char id[16];
    query_param(req->query, "id", id, sizeof(id));
    unsigned char *png = NULL;
    size_t len = 0;
    if(ps5tm_kraken_icon(id, &png, &len) != 0) { ps5tm_http_send_error(fd, 404, "no_icon", "Kein Symbol vorhanden."); return; }
    ps5tm_http_send_cached(fd, "image/png", png, len, 3600);
    free(png);
    return;
  }
  /* The games PS4Mount registered before it left the app (ps4old.c, 13.12.2026): GET the list and the hand-over job, POST {"all":true} or
     {"ids":[…]} hands them over to Kraken Mount (the old registration out, the packages into Kraken-Games). */
  if(!strcmp(req->path, "/api/v1/ps4handover")) {
    if(is_get) {
      send_cjson(fd, 200, ps5tm_ps4old_json());
      return;
    }
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST erlaubt."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    char msg[300] = "";
    int http = cJSON_IsObject(b) ? ps5tm_ps4old_start(b, msg, sizeof(msg)) : 400;
    if(!cJSON_IsObject(b)) snprintf(msg, sizeof(msg), "Ungültige Anfrage.");
    cJSON_Delete(b);
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", http == 202);
    cJSON_AddStringToObject(o, "message", msg);
    send_cjson(fd, http, o);
    return;
  }
  /* A long press of the Circle button in the console's browser (web/app.js, 08.12.2026): the app closes the browser the way the
     hand-over to a game does (the home screen comes to the front). Only the console's own browser may ask.
     Opened from the full-screen app ({"back":"fullscreen"}, the page had ?vollbild=1): the full-screen app comes to the front
     again after the browser is gone, as a game does after its hand-over. Before, only the home screen came, and the full-screen
     app looked closed with the browser (user, 12.12.2026). */
  if(!strcmp(req->path, "/api/v1/browser/close")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur POST erlaubt."); return; }
    if(strcmp(req->peer, "127.0.0.1")) { ps5tm_http_send_error(fd, 403, "forbidden", "Nur vom Browser der Konsole selbst."); return; }
    int back_tv = 0;
    if(req->body && req->body_len) {
      cJSON *b = cJSON_Parse(req->body);
      const cJSON *jb = b ? cJSON_GetObjectItem(b, "back") : NULL;
      back_tv = cJSON_IsString(jb) && !strcmp(jb->valuestring, "fullscreen");
      if(b) cJSON_Delete(b);
    }
    /* only while it still runs: the page remembers where it came from for the whole visit, and a full-screen app ended meanwhile ("App beenden")
       would be started anew by the hand-over (review 13.12.2026). Unknown (-1): as asked. */
    if(back_tv && ps5tm_procmgr_title_running(PS5TM_TV_TITLE_ID) == 0) back_tv = 0;
    int rc = back_tv ? ps5tm_library_hand_over(PS5TM_TV_TITLE_ID, 1) : ps5tm_library_close_browser();
    if(rc == 0 && back_tv) PS5TM_INFO("browser_close", "Browser der Konsole wird geschlossen (O-Taste lang gedrückt), danach kommt die Vollbild-App nach vorn.");
    else if(rc == 0) PS5TM_INFO("browser_close", "Browser der Konsole wird geschlossen (O-Taste lang gedrückt).");
    else PS5TM_WARN("browser_close", "Browser der Konsole ließ sich nicht schließen (keine Benutzer-Sitzung oder ein Wechsel läuft).");
    if(rc == 0) ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
    else ps5tm_http_send_error(fd, 503, "busy", "Der Browser ließ sich gerade nicht schließen. Bitte über die PS-Taste schließen.");
    return;
  }
  /* The starter app (starter/, a tile that starts this payload) asks for the web UI in the console's browser. Only the page of this
     very app can be opened, whatever the request says. */
  if(!strcmp(req->path, "/api/v1/open-ui")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur POST erlaubt."); return; }
    if(strcmp(req->peer, "127.0.0.1")) { ps5tm_http_send_error(fd, 403, "forbidden", "Nur von der Konsole selbst."); return; }
    /* The full-screen app says so ({"from":"fullscreen"}): the page then carries ?vollbild=1 and shows the card for the full-screen app's
       background pictures (System page), which is of no use to anyone who only opens the browser app (11.11.2026). */
    int from_fullscreen = 0, kraken_page = 0;
    if(req->body && req->body_len) {
      cJSON *b = cJSON_Parse(req->body);
      const cJSON *jf = b ? cJSON_GetObjectItem(b, "from") : NULL, *jp = b ? cJSON_GetObjectItem(b, "page") : NULL;
      from_fullscreen = cJSON_IsString(jf) && !strcmp(jf->valuestring, "fullscreen");
      /* {"page":"kraken"}: Kraken Mount's own page on its fixed port (user, 30.11.2026); no other address can be asked for */
      kraken_page = cJSON_IsString(jp) && !strcmp(jp->valuestring, "kraken");
      if(b) cJSON_Delete(b);
    }
    char url[64];
    const unsigned long long token = (unsigned long long)ps5tm_mono_ms();
    /* a changing ?t=: the PS5's browser showed an old stored copy of the page ("v0.1.0") although 0.4.3 ran (30.11.2026) */
    if(kraken_page) snprintf(url, sizeof(url), "http://127.0.0.1:8097/?t=%llu", token);
    /* The same for this app's own page: a tap on the tile showed the page from before a new ELF (08.12.2026: the new O button did
       nothing at all on the Slim, the stored page had none) */
    else snprintf(url, sizeof(url), "http://127.0.0.1:%d/?%st=%llu", PS5TM_TILE_DEEPLINK_PORT, from_fullscreen ? "vollbild=1&" : "", token);
    /* The app's own page: with the square button for the whole TV, or at once over the whole TV when the setting says so (webfull.c,
       17.12.2026). When the menu of the console does not allow it, the page opens as it always did. */
    int rc = -1;
    if(!kraken_page) {
      ps5tm_config_lock();
      const int full = g_config.web_fullscreen != 0;
      ps5tm_config_unlock();
      rc = ps5tm_webfull_open(url, token, full);
      if(rc == -EBUSY) rc = 0;                       /* a second tap while the page comes up; after that (-EALREADY) it opens the usual way */
    }
    if(rc != 0) rc = ps5tm_open_ui(url);
    ps5tm_http_send_json(fd, rc == 0 ? 200 : 503, rc == 0 ? "{\"ok\":true}" : "{\"ok\":false}");
    return;
  }
  /* The button "Vollbild"/"Fenster" of the page in the console's browser: the page opens anew over the whole TV or in the window, on the
     tab it was on (webfull.c). {"full":true|false,"page":"games","vollbild":true} - vollbild is the mark of open-ui above. */
  if(!strcmp(req->path, "/api/v1/web-fullscreen")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur POST erlaubt."); return; }
    if(strcmp(req->peer, "127.0.0.1")) { ps5tm_http_send_error(fd, 403, "forbidden", "Nur im Browser der Konsole."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    const cJSON *jf = b ? cJSON_GetObjectItem(b, "full") : NULL, *jp = b ? cJSON_GetObjectItem(b, "page") : NULL;
    if(!cJSON_IsBool(jf)) {
      if(b) cJSON_Delete(b);
      ps5tm_http_send_error(fd, 400, "bad_request", "Vollbild oder Fenster?");
      return;
    }
    const int full = cJSON_IsTrue(jf), from_fullscreen = cJSON_IsTrue(cJSON_GetObjectItem(b, "vollbild"));
    char page[40] = "";
    const char *name = cJSON_IsString(jp) ? jp->valuestring : "";
    const size_t len = strspn(name, "abcdefghijklmnopqrstuvwxyz-");
    if(len > 0 && len <= 24 && !name[len]) snprintf(page, sizeof(page), "&seite=%s", name);
    cJSON_Delete(b);
    char url[128];
    const unsigned long long token = (unsigned long long)ps5tm_mono_ms();
    snprintf(url, sizeof(url), "http://127.0.0.1:%d/?%st=%llu%s", PS5TM_TILE_DEEPLINK_PORT, from_fullscreen ? "vollbild=1&" : "", token, page);
    int rc = ps5tm_webfull_open(url, token, full);
    if(rc == -EALREADY) rc = -EBUSY;
    if(rc != 0 && rc != -EBUSY && !full) rc = ps5tm_open_ui(url);          /* back to the window also without the square button */
    if(rc == 0) ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
    else if(rc == -EBUSY) ps5tm_http_send_error(fd, 409, "busy", "Die Seite wird gerade geöffnet.");
    else if(rc == -ENOTSUP) ps5tm_http_send_error(fd, 501, "not_supported", "Auf dieser Firmware ist das Vollbild im Browser noch nicht möglich.");
    else ps5tm_http_send_error(fd, 503, "menu_refused", "Das Menü der Konsole hat das Vollbild nicht angenommen. Versuche es noch einmal.");
    return;
  }
  /* A script error of the page (window.onerror): into the log, so that a dead button in the PS5's browser leaves a trace
     (review 15.10.2026). The page sends at most a few a minute; the text is plain data and shortened. */
  if(!strcmp(req->path, "/api/v1/log/client")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur POST erlaubt."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    const cJSON *jm = b ? cJSON_GetObjectItem(b, "msg") : NULL, *jw = b ? cJSON_GetObjectItem(b, "where") : NULL;
    static uint64_t last_ms;
    static unsigned in_window;
    uint64_t now = ps5tm_mono_ms();
    if(now - __atomic_load_n(&last_ms, __ATOMIC_RELAXED) > 60000) { __atomic_store_n(&last_ms, now, __ATOMIC_RELAXED); __atomic_store_n(&in_window, 0, __ATOMIC_RELAXED); }
    if(__atomic_add_fetch(&in_window, 1, __ATOMIC_RELAXED) <= 10 && cJSON_IsString(jm)) {
      /* Log lines reach the kernel message buffer, which the button and game parsers read for markers: only plain
         text goes in (as http.c does for refused requests), never brackets or "Name(0x…)". */
      char msg[151], wh[61];
      const char *src[2] = { jm->valuestring, cJSON_IsString(jw) ? jw->valuestring : "?" };
      char *dst[2] = { msg, wh };
      size_t cap[2] = { sizeof msg, sizeof wh };
      for(int k = 0; k < 2; k++) {
        size_t o = 0;
        for(const char *s = src[k]; *s && o + 1 < cap[k]; s++) {
          unsigned char c = (unsigned char)*s;
          int plain = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                      c == ' ' || c == '.' || c == ',' || c == '-' || c == '_' || c == '/' || c == ':';
          dst[k][o++] = plain ? (char)c : '?';
        }
        dst[k][o] = 0;
      }
      /* the scroll test of the expert mode reports its frame statistics the same way: a measurement, not an error */
      if(!strcmp(wh, "perf")) PS5TM_INFO("ui_perf", "Messung in der Weboberfläche (%s): %s", req->peer, msg);
      /* the Circle button of the console's browser reports how a press arrived (keyup, repeats): a measurement, not an error */
      else if(!strcmp(wh, "otaste")) PS5TM_INFO("ui_otaste", "O-Taste in der Weboberfläche (%s): %s", req->peer, msg);
      /* the first arrivals of the pointer that the page guides with the d-pad (web/app.js, padStage) */
      else if(!strcmp(wh, "steuerkreuz")) PS5TM_INFO("ui_steuerkreuz", "Steuerkreuz in der Weboberfläche (%s): %s", req->peer, msg);
      else PS5TM_WARN("ui_error", "Fehler in der Weboberfläche (%s, %s): %s", req->peer, wh, msg);
    }
    cJSON_Delete(b);
    ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
    return;
  }
  /* The plugins of a game (plugins.c): GET ?id= the state, POST {id, action: apply} brings them up to date. */
  /* One game taken out of ShadowMountPlus and put back (smpremount.c): {"id", "action": mount|unmount|remount}. */
  if(!strcmp(req->path, "/api/v1/library/remount")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur POST erlaubt."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    const cJSON *jid = b ? cJSON_GetObjectItem(b, "id") : NULL;
    const cJSON *jact = b ? cJSON_GetObjectItem(b, "action") : NULL;
    char id[16] = "", action[12] = "", msg[400] = "";
    if(cJSON_IsString(jid)) snprintf(id, sizeof(id), "%s", jid->valuestring);
    if(cJSON_IsString(jact)) snprintf(action, sizeof(action), "%s", jact->valuestring);
    cJSON_Delete(b);
    int http = ps5tm_smpremount(id, action, msg, sizeof(msg));
    if(http != 200) { ps5tm_http_send_error(fd, http, "remount_refused", msg); return; }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddStringToObject(o, "message", msg);
    send_cjson(fd, 200, o);
    return;
  }
  if(!strcmp(req->path, "/api/v1/library/plugins")) {
    if(is_get) {
      char id[16] = "";
      query_param(req->query, "id", id, sizeof(id));
      int http = 200;
      cJSON *o = ps5tm_plugins_info(id, &http);
      if(!o) { ps5tm_http_send_error(fd, http, "not_found", "Das Spiel ist nicht in der Liste."); return; }
      send_cjson(fd, 200, o);
      return;
    }
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST erlaubt."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    const cJSON *jid = b ? cJSON_GetObjectItem(b, "id") : NULL;
    char id[16] = "", msg[500] = "";
    if(cJSON_IsString(jid)) snprintf(id, sizeof(id), "%s", jid->valuestring);
    cJSON_Delete(b);
    cJSON *detail = NULL;
    int http = ps5tm_plugins_apply(id, msg, sizeof(msg), &detail);
    if(http != 200) { ps5tm_http_send_error(fd, http, "plugins_refused", msg); return; }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddStringToObject(o, "message", msg);
    if(detail) cJSON_AddItemToObject(o, "detail", detail);
    send_cjson(fd, 200, o);
    return;
  }
  /* Images of the same game (dupimg.c): GET the titles with two or more sources and what is set aside; POST {path, undo}
     renames one to <name>.off or back. */
  /* The optical drive (disc.c): GET the state, POST {action, ...} */
  if(!strcmp(req->path, "/api/v1/disc")) {
    if(is_get) { send_cjson(fd, 200, ps5tm_disc_json()); return; }
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST erlaubt."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    if(!cJSON_IsObject(b)) { cJSON_Delete(b); ps5tm_http_send_error(fd, 400, "bad_request", "Kein gültiger Auftrag."); return; }
    char msg[400];
    int http = ps5tm_disc_action(b, msg, sizeof(msg));
    cJSON_Delete(b);
    if(http != 200) { ps5tm_http_send_error(fd, http, "disc_refused", msg); return; }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddStringToObject(o, "message", msg);
    send_cjson(fd, 200, o);
    return;
  }
  /* The cached GitHub picture of a store payload's developer (paystore.c) */
  if(!strcmp(req->path, "/api/v1/paystore/avatar")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET erlaubt."); return; }
    char owner[48] = "", path[160];
    const char *ctype = "image/png";
    query_param(req->query, "owner", owner, sizeof(owner));
    int rc = ps5tm_paystore_avatar(owner, path, sizeof(path), &ctype);
    if(rc == -2) { ps5tm_http_send_error(fd, 400, "bad_owner", "Ungültiger Name."); return; }
    if(rc != 0 || ps5tm_http_send_file(fd, path, ctype, 256u * 1024, 86400) != 0)
      ps5tm_http_send_error(fd, 404, "no_avatar", "Für diesen Entwickler liegt kein Bild vor.");
    return;
  }
  /* Self-update from the GitHub releases (selfupdate.c, 08.12.2026): GET the state, POST {action: check | install | later | cancel} */
  if(!strcmp(req->path, "/api/v1/update")) {
    if(is_get) {
      cJSON *o = ps5tm_selfupdate_json();
      if(!o) { ps5tm_http_send_error(fd, 500, "no_memory", "Kein Speicher."); return; }
      send_cjson(fd, 200, o);
      return;
    }
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST erlaubt."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    if(!cJSON_IsObject(b)) { cJSON_Delete(b); ps5tm_http_send_error(fd, 400, "bad_request", "Kein gültiger Auftrag."); return; }
    char msg[400];
    int http = ps5tm_selfupdate_action(b, msg, sizeof(msg));
    cJSON_Delete(b);
    if(http != 200) { ps5tm_http_send_error(fd, http, http == 409 ? "update_conflict" : "update_failed", msg); return; }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddStringToObject(o, "message", msg);
    send_cjson(fd, 200, o);
    return;
  }
  /* Payload store (paystore.c): GET the list (?refresh=1 when old, 2 always), POST {action, id, force} */
  if(!strcmp(req->path, "/api/v1/paystore")) {
    if(is_get) {
      char rf[4] = "";
      query_param(req->query, "refresh", rf, sizeof(rf));
      int mode = rf[0] == '2' ? 2 : rf[0] == '1' ? 1 : 0;
      cJSON *o = ps5tm_paystore_json(mode);
      if(!o) { ps5tm_http_send_error(fd, 500, "no_memory", "Kein Speicher."); return; }
      send_cjson(fd, 200, o);
      return;
    }
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST erlaubt."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    if(!cJSON_IsObject(b)) { cJSON_Delete(b); ps5tm_http_send_error(fd, 400, "bad_request", "Kein gültiger Auftrag."); return; }
    char msg[400];
    int http = ps5tm_paystore_action(b, msg, sizeof(msg));
    cJSON_Delete(b);
    /* a foreign file of that name has its own code: only that one may be answered with "force" (review of 23.11.2026: the
       browser replaced the file on any 409, a running download too, without a question) */
    if(http == PS5TM_PAYSTORE_EXISTS) { ps5tm_http_send_error(fd, 409, "paystore_exists", msg); return; }
    if(http != 200) { ps5tm_http_send_error(fd, http, http == 409 ? "paystore_conflict" : "paystore_refused", msg); return; }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddStringToObject(o, "message", msg);
    send_cjson(fd, 200, o);
    return;
  }
  if(!strcmp(req->path, "/api/v1/library/duplicates")) {
    if(is_get) {
      cJSON *o = ps5tm_dupimg_list();
      if(!o) { ps5tm_http_send_error(fd, 500, "no_memory", "Die Suche ließ sich nicht starten."); return; }
      send_cjson(fd, 200, o);
      return;
    }
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST erlaubt."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    const cJSON *jp = b ? cJSON_GetObjectItem(b, "path") : NULL;
    int undo = b && cJSON_IsTrue(cJSON_GetObjectItem(b, "undo"));
    char path[512] = "", msg[400] = "";
    if(cJSON_IsString(jp) && strlen(jp->valuestring) < sizeof(path)) snprintf(path, sizeof(path), "%s", jp->valuestring);
    cJSON_Delete(b);
    int http = ps5tm_dupimg_set_aside(path, undo, msg, sizeof(msg));
    if(http != 200) { ps5tm_http_send_error(fd, http, "set_aside_refused", msg); return; }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddStringToObject(o, "message", msg);
    send_cjson(fd, 200, o);
    return;
  }
  if(!strcmp(req->path, "/api/v1/library/lz4/plan")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET erlaubt."); return; }
    char id[16] = "", lv[8] = "", profile[128] = "", format[8] = "";
    query_param(req->query, "id", id, sizeof(id));
    query_param(req->query, "level", lv, sizeof(lv));
    /* decoded: the ids of the built-in profiles are "builtin:<id>", and the pages send the colon as %3A (review 01.12.2026: the plan of the
       default mode "Getestetes Profil" answered 400, and the full-screen view waited for ever) */
    query_param_decoded(req->query, "profile", profile, sizeof(profile));
    query_param(req->query, "format", format, sizeof(format));
    int http = 200;
    cJSON *o = ps5tm_lz4_plan(id, atoi(lv), profile, format, &http);
    if(!o) { ps5tm_http_send_error(fd, http, http == 400 ? "bad_request" : "not_found", http == 400 ? "Das Profil gibt es nicht." : "Das Spiel ist nicht in der Liste oder liegt nicht als Ordner vor."); return; }
    send_cjson(fd, 200, o);
    return;
  }
  if(!strcmp(req->path, "/api/v1/library/image/plan")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET erlaubt."); return; }
    char id[16] = "", err[300] = "";
    query_param(req->query, "id", id, sizeof(id));
    cJSON *o = ps5tm_imgjob_plan(id, err, sizeof(err));
    if(!o) { ps5tm_http_send_error(fd, 409, "image_plan_refused", err); return; }
    send_cjson(fd, 200, o);
    return;
  }
  if(!strcmp(req->path, "/api/v1/library/image/job")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET erlaubt."); return; }
    send_cjson(fd, 200, ps5tm_imgjob_status());
    return;
  }
  if(!strcmp(req->path, "/api/v1/library/image/cancel")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur POST erlaubt."); return; }
    ps5tm_imgjob_cancel();
    ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
    return;
  }

  /* The history of the app's jobs (jobhist.c). */
  if(!strcmp(req->path, "/api/v1/jobs/history")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET erlaubt."); return; }
    send_cjson(fd, 200, ps5tm_hist_json());
    return;
  }
  if(!strcmp(req->path, "/api/v1/jobs/history/clear")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur POST erlaubt."); return; }
    if(ps5tm_hist_clear() != 0) { ps5tm_http_send_error(fd, 500, "clear_failed", "Der Verlauf ließ sich nicht leeren."); return; }
    ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/cover")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_library_cover(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/emu")) {
    if(is_get)  { handle_emu_get(fd, req); return; }
    if(is_post) { handle_emu_post(fd, req); return; }
    ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST.");
    return;
  }

  if(!strcmp(req->path, "/api/v1/emu/icon")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET erlaubt."); return; }
    handle_emu_icon(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/launch")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    handle_library_launch(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/close")) {
    if(is_get)  { handle_library_close_status(fd); return; }
    if(is_post) { handle_library_close(fd, req); return; }
    ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST.");
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/delete/plan")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur POST erlaubt."); return; }
    handle_delete_plan(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/delete")) {
    if(is_get)  { send_cjson(fd, 200, ps5tm_gamedelete_status()); return; }
    if(is_post) { handle_delete_start(fd, req); return; }
    ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST.");
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/backups")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET erlaubt."); return; }
    send_cjson(fd, 200, ps5tm_gamedelete_backups_json());
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/orig/plan")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET erlaubt."); return; }
    handle_orig_plan(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/orig/check")) {
    if(!is_get && !is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST."); return; }
    handle_orig_check(fd, req, is_post);
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/orig/status")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET erlaubt."); return; }
    send_cjson(fd, 200, ps5tm_orig_status_json());
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/copy/plan")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_copy_plan(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/copy")) {
    if(is_get)  { send_cjson(fd, 200, ps5tm_gamecopy_status()); return; }
    if(is_post) { handle_copy_start(fd, req); return; }
    ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST.");
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/copy/cancel")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    if(ps5tm_gamecopy_cancel() != 0) {
      ps5tm_http_send_error(fd, 409, "no_copy", "Es läuft keine Kopie.");
      return;
    }
    ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/convert/plan")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_convert_plan(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/convert")) {
    if(is_get)  { send_cjson(fd, 200, ps5tm_gameconvert_status()); return; }
    if(is_post) { handle_convert_start(fd, req); return; }
    ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST.");
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/convert/check")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    handle_convert_check(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/convert/queue")) {
    if(!is_get && !is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST."); return; }
    handle_convert_queue(fd, req, is_post);
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/convert/cancel")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    /* {"queue_id": n}: only the job the person saw (0 = one that is not from the queue); no body = the job that runs (older clients) */
    int expect = -1;
    {
      cJSON *cb = req->body ? cJSON_Parse(req->body) : NULL;
      const cJSON *jq = cb ? cJSON_GetObjectItem(cb, "queue_id") : NULL;
      if(cJSON_IsNumber(jq) && jq->valuedouble >= 0 && jq->valuedouble <= 2147483647.0) expect = (int)jq->valuedouble;
      cJSON_Delete(cb);
    }
    int cr = ps5tm_gameconvert_cancel(expect);
    if(cr == -2) {
      ps5tm_http_send_error(fd, 409, "other_convert", "Dieser Auftrag ist schon zu Ende, der nächste läuft. Der nächste wurde nicht abgebrochen.");
      return;
    }
    if(cr != 0) {
      ps5tm_http_send_error(fd, 409, "no_convert", "Es läuft keine Konvertierung.");
      return;
    }
    ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/storage/plan")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_storage_plan(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/storage")) {
    if(is_get)  { handle_storage_status(fd); return; }
    if(is_post) { handle_storage_start(fd, req); return; }
    ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST.");
    return;
  }

  if(!strcmp(req->path, "/api/v1/library/storage/cancel")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    char err[256] = "";
    int st = ps5tm_gamemove_cancel(err, sizeof(err));
    if(st != 200) { ps5tm_http_send_error(fd, st, "no_job", err); return; }
    ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
    return;
  }

  if(!strcmp(req->path, "/api/v1/payloads")) {
    if(is_get) { handle_payloads_get(fd); return; }
    ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET erlaubt.");
    return;
  }

  if(!strcmp(req->path, "/api/v1/payloads/kill")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    handle_payload_kill(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/payload-profiles")) {
    if(is_get) {
      char *txt = ps5tm_payprof_get_json();
      if(!txt) { ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
      ps5tm_http_send(fd, 200, "OK", "application/json", txt, strlen(txt), NULL);
      free(txt);
      return;
    }
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET oder POST erlaubt."); return; }
    char err[256] = "", *out = NULL;
    int st = ps5tm_payprof_save(req->body ? req->body : "", &out, err, sizeof(err));
    if(st != 200) { ps5tm_http_send_error(fd, st, "profiles_refused", err); return; }
    ps5tm_http_send(fd, 200, "OK", "application/json", out, strlen(out), NULL);
    free(out);
    return;
  }

  if(!strcmp(req->path, "/api/v1/payload-profiles/status")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET erlaubt."); return; }
    char *txt = ps5tm_payprof_status_json();
    if(!txt) { ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
    ps5tm_http_send(fd, 200, "OK", "application/json", txt, strlen(txt), NULL);
    free(txt);
    return;
  }

  if(!strcmp(req->path, "/api/v1/payload-profiles/run") || !strcmp(req->path, "/api/v1/payload-profiles/stop")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur POST erlaubt."); return; }
    if(!strcmp(req->path, "/api/v1/payload-profiles/stop")) {
      ps5tm_payprof_stop();
      ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
      return;
    }
    cJSON *root = req->body ? cJSON_Parse(req->body) : NULL;
    const char *id = json_text(root, "id");
    char err[160] = "";
    int st = ps5tm_payprof_run(id, 0, err, sizeof(err));
    cJSON_Delete(root);
    if(st != 200) { ps5tm_http_send_error(fd, st, "profile_not_started", err); return; }
    ps5tm_http_send_json(fd, 202, "{\"ok\":true}");
    return;
  }

  if(!strcmp(req->path, "/api/v1/payload-files")) {
    if(is_get) { handle_payload_files_get(fd); return; }
    ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET erlaubt.");
    return;
  }

  if(!strcmp(req->path, "/api/v1/payload-files/start") ||
     !strcmp(req->path, "/api/v1/payload-files/copy") ||
     !strcmp(req->path, "/api/v1/payload-files/delete")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    int op = !strcmp(req->path, "/api/v1/payload-files/start") ? PLOP_START
           : !strcmp(req->path, "/api/v1/payload-files/copy")  ? PLOP_COPY
           : PLOP_DELETE;
    handle_payload_files_op(fd, req, op);
    return;
  }

  /* The address of this web interface as a QR code, for a phone (qr.c). Only this address: the route takes no text. (The file manager's QR code of a folder,
     for the Vollbild-App, is /api/v1/files/handoff: filemgr.c.) */
  if(!strcmp(req->path, "/api/v1/qr")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET erlaubt."); return; }
    char url[64];
    if(ps5tm_web_url(url, sizeof(url)) != 0) {
      ps5tm_http_send_error(fd, 404, "no_address", "Die Konsole hat gerade keine Netzwerkadresse.");
      return;
    }
    char *svg = malloc(8192);
    if(!svg || ps5tm_qr_svg(url, svg, 8192) != 0) {
      free(svg);
      ps5tm_http_send_error(fd, 500, "qr_failed", "Der QR-Code ließ sich nicht erzeugen.");
      return;
    }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddStringToObject(o, "url", url);
    cJSON_AddStringToObject(o, "svg", svg);
    free(svg);
    send_cjson(fd, 200, o);
    return;
  }

  if(!strcmp(req->path, "/api/v1/system")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_system(fd);
    return;
  }

  /* One answer to "is any job of the app under way?": the Fullscreen tile asks it before it replaces the app with a newer one
     (audit 11.11.2026, F-02). Same list as for ejecting a drive. */
  if(!strcmp(req->path, "/api/v1/jobs/cards")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET erlaubt."); return; }
    handle_jobs_cards(fd);
    return;
  }

  if(!strcmp(req->path, "/api/v1/jobs/active")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    char why[200] = "";
    int active = ps5tm_any_job_running(why, sizeof(why));       /* an eject too: the tile must not replace the app inside one (F3) */
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddBoolToObject(o, "active", active);
    cJSON_AddStringToObject(o, "what", active ? why : "");
    send_cjson(fd, 200, o);
    return;
  }

  if(!strcmp(req->path, "/api/v1/controller/diag")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_controller_diag(fd);
    return;
  }

  if(!strcmp(req->path, "/api/v1/power")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    handle_power(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/profile/username")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    handle_profile_username(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/profile/avatar/current")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_avatar_current(fd);
    return;
  }

  if(!strcmp(req->path, "/api/v1/profile/avatar/apply")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    handle_avatar_commit(fd, 0);
    return;
  }

  if(!strcmp(req->path, "/api/v1/profile/avatar/restore")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    handle_avatar_commit(fd, 1);
    return;
  }

  if(!strcmp(req->path, "/api/v1/profile/account/status")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_account_status(fd);
    return;
  }

  if(!strcmp(req->path, "/api/v1/profile/account/activate")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    handle_account_activate(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/profile/account/fakesignin")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    handle_account_fakesignin(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/profile/account/restore")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    handle_account_restore(fd);
    return;
  }

  if(!strcmp(req->path, "/api/v1/config")) {
    if(is_get) { handle_config_get(fd); return; }
    if(is_put) { handle_config_put(fd, req); return; }
    ps5tm_http_send_error(fd, 405, "method_not_allowed",
                          "Nur GET und PUT erlaubt.");
    return;
  }

  if(!strcmp(req->path, "/api/v1/config/export")) {
    if(is_get) { handle_config_export(fd); return; }
    ps5tm_http_send_error(fd, 405, "method_not_allowed",
                          "Nur GET erlaubt.");
    return;
  }

  if(!strcmp(req->path, "/api/v1/config/import")) {
    if(is_post) { handle_config_import(fd, req); return; }
    ps5tm_http_send_error(fd, 405, "method_not_allowed",
                          "Nur POST erlaubt.");
    return;
  }

  if(!strcmp(req->path, "/api/v1/fan/selftest")) {
    handle_fan_selftest(fd, req, is_get, is_post);
    return;
  }

  if(!strcmp(req->path, "/api/v1/fan/threshold")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    handle_fan_threshold(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/tile/ensure")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    handle_tile_ensure(fd);
    return;
  }

  if(!strcmp(req->path, "/api/v1/logs")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_logs(fd);
    return;
  }

  if(!strcmp(req->path, "/api/v1/logs/export")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_logs_export(fd);
    return;
  }

  if(!strcmp(req->path, "/api/v1/klog")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_klog(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/klog/files")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    send_cjson(fd, 200, ps5tm_klogfiles_json());
    return;
  }

  if(!strcmp(req->path, "/api/v1/klog/file")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_klog_file(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/storage/holders") && is_get) {          /* who has a file open on a drive (read-only, usbeject.c) */
    char mount[32] = "";
    query_param_decoded(req->query, "mount", mount, sizeof(mount));
    cJSON *ho = ps5tm_usbeject_holders_json(mount);
    send_cjson(fd, cJSON_IsTrue(cJSON_GetObjectItem(ho, "ok")) ? 200 : 400, ho);   /* a wrong mount is a bad request */
    return;
  }

  if(!strcmp(req->path, "/api/v1/storage/eject")) {
    if(is_get) { send_cjson(fd, 200, ps5tm_usbeject_json()); return; }
    if(is_post) { handle_usb_eject(fd, req); return; }
    ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET oder POST erlaubt.");
    return;
  }

  if(!strcmp(req->path, "/api/v1/backdrops")) {
    if(is_get) { send_cjson(fd, 200, ps5tm_backdrops_json()); return; }
    if(is_post) { handle_backdrop_post(fd, req); return; }
    ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET oder POST erlaubt.");
    return;
  }

  if(!strcmp(req->path, "/api/v1/backdrops/image")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_backdrop_image(fd, req->query);
    return;
  }

  if(!strcmp(req->path, "/api/v1/fan/curve")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET erlaubt."); return; }
    ps5tm_config_t c;
    ps5tm_config_lock();
    c = g_config;
    ps5tm_config_unlock();
    ps5tm_snapshot_t sn;
    ps5tm_fan_snapshot(&sn);
    /* The curve the controller runs: the target and profile in force (a game's own rule or the night target, fan.c), not the global ones
       (audit 03.12.2026). The snapshot has them from the last pass; before the first one the global ones stand. */
    const int pass_done = sn.effective_target_c >= PS5TM_TARGET_MIN_C && sn.effective_target_c <= PS5TM_TARGET_MAX_C;   /* a snapshot before the first pass is all zero: its profile 0 would read as COMFORT */
    if(pass_done)
      c.target_temp_c = (unsigned)sn.effective_target_c;
    if(pass_done && (sn.effective_profile == PS5TM_PROFILE_COMFORT || sn.effective_profile == PS5TM_PROFILE_BALANCED || sn.effective_profile == PS5TM_PROFILE_COOL) &&
       sn.effective_profile != (int)c.profile) {
      c.profile = (ps5tm_profile_t)sn.effective_profile;
      ps5tm_config_apply_profile(&c);                 /* the rule's whole profile, as fan.c takes it */
    }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "profile", profile_name(c.profile));
    cJSON_AddNumberToObject(o, "target_c", c.target_temp_c);
    if(c.safety_temp_c < c.target_temp_c + 4) c.safety_temp_c = c.target_temp_c + 4;      /* the limit in force, as in fan.c */
    cJSON_AddNumberToObject(o, "safety_c", c.safety_temp_c);
    cJSON_AddNumberToObject(o, "cap_pct", c.fan_cap_pct);
    cJSON_AddBoolToObject(o, "automatic", c.mode == PS5TM_MODE_AUTOMATIC);
    cJSON_AddNumberToObject(o, "now_c10", sn.samples > 0 ? sn.avg_temp_c10 : -1);      /* the controller's average, tenths of a degree */
    cJSON_AddNumberToObject(o, "now_fan_pct", sn.sensors.fan_duty_valid ? sn.sensors.fan_duty_pct : -1);
    cJSON *pts = cJSON_AddArrayToObject(o, "points");
    int from = (int)c.target_temp_c - 14, to = (int)c.safety_temp_c;
    if(from < 30) from = 30;
    if(to > 110) to = 110;
    for(int t = from; t <= to; t++) {
      int w = ps5tm_fan_curve_wish(&c, t * 100);
      cJSON *p = cJSON_CreateObject();
      cJSON_AddNumberToObject(p, "c", t);
      cJSON_AddNumberToObject(p, "pct", w);
      cJSON_AddItemToArray(pts, p);
    }
    send_cjson(fd, 200, o);
    return;
  }

  if(!strcmp(req->path, "/api/v1/fan/trace")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET erlaubt."); return; }
    size_t tl = 0;
    char *csv = ps5tm_fantrace_csv(&tl);
    if(!csv) { ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
    ps5tm_http_send(fd, 200, "OK", "text/csv; charset=utf-8", csv, tl,
                    "Content-Disposition: attachment; filename=regelaufzeichnung.csv\r\n");
    free(csv);
    return;
  }

  if(!strcmp(req->path, "/api/v1/fan/trace/save")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur POST erlaubt."); return; }
    char nm[96] = "";
    int e = ps5tm_fantrace_save(nm, sizeof(nm));
    if(e == EAGAIN) {
      ps5tm_http_send_error(fd, 409, "trace_too_often", "Die Regelaufzeichnung wurde eben erst gespeichert. Bitte ein paar Sekunden warten.");
      return;
    }
    if(e) {
      ps5tm_http_send_error(fd, 500, "trace_save_failed", "Die Regelaufzeichnung ließ sich nicht speichern.");
      return;
    }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddStringToObject(o, "name", nm);
    cJSON_AddStringToObject(o, "dir", PS5TM_DATA_DIR);
    char msg[220];
    snprintf(msg, sizeof(msg), "Regelaufzeichnung gespeichert: %s/%s", PS5TM_DATA_DIR, nm);
    cJSON_AddStringToObject(o, "message", msg);
    PS5TM_INFO("fan_trace_saved", "%s", msg);
    send_cjson(fd, 200, o);
    return;
  }

  if(!strcmp(req->path, "/api/v1/klog/files/clear")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    handle_klog_files_clear(fd);
    return;
  }

  if(!strcmp(req->path, "/api/v1/klog/record")) {
    if(is_get) {
      cJSON *o = ps5tm_klogrec_json();
      if(o) cJSON_AddBoolToObject(o, "ok", 1);
      send_cjson(fd, 200, o);
      return;
    }
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur GET oder POST erlaubt."); return; }
    handle_klog_record_post(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/klog/save")) {
    /* POST arrives at the receiver in http.c before it gets here. */
    ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur POST erlaubt.");
    return;
  }

  if(!strcmp(req->path, "/api/v1/playtime")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_playtime(fd, req);
    return;
  }

  /* Profile suggestions per game from the measured sessions (coolsuggest.c, 28.11.2026). POST {"title_id":…,"hide":true}
     hides the game's current suggestion; nothing else is written. */
  if(!strcmp(req->path, "/api/v1/cooling/suggestions")) {
    if(is_get) {
      cJSON *j = ps5tm_cs_json();
      if(!j) { ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
      send_cjson(fd, 200, j);
      return;
    }
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST erlaubt."); return; }
    cJSON *root = req->body ? cJSON_Parse(req->body) : NULL;
    const cJSON *tid = root ? cJSON_GetObjectItem(root, "title_id") : NULL;
    int hide = root ? cJSON_IsTrue(cJSON_GetObjectItem(root, "hide")) : 0;
    char id[16] = "";
    if(cJSON_IsString(tid)) snprintf(id, sizeof(id), "%s", tid->valuestring);
    cJSON_Delete(root);
    if(!hide || !id[0]) {
      ps5tm_http_send_error(fd, 400, "bad_request", "Erwartet: {\"title_id\":…, \"hide\":true}.");
      return;
    }
    int rc = ps5tm_cs_hide(id);
    if(rc == -EINVAL) { ps5tm_http_send_error(fd, 400, "missing_title", "title_id fehlt oder ist ungültig."); return; }
    if(rc == -ENOENT) { ps5tm_http_send_error(fd, 404, "no_suggestion", "Für dieses Spiel gibt es gerade keinen Vorschlag."); return; }
    if(rc != 0) { ps5tm_http_send_error(fd, 500, "write_failed", "Die Auswahl ließ sich nicht speichern."); return; }
    ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
    return;
  }

  if(!strcmp(req->path, "/api/v1/playtime/reset")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    if(ps5tm_playtime_reset() != 0) {
      ps5tm_http_send_error(fd, 500, "playtime_reset_failed",
                            "Der Spielzeit-Verlauf ließ sich nicht löschen.");
      return;
    }
    ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
    return;
  }

  if(!strcmp(req->path, "/api/v1/saves")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    send_cjson(fd, 200, ps5tm_saves_json());
    return;
  }

  if(!strcmp(req->path, "/api/v1/saves/avatar")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_saves_avatar(fd, req->query);
    return;
  }

  if(!strcmp(req->path, "/api/v1/saves/job")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    send_cjson(fd, 200, ps5tm_saves_job_json());
    return;
  }

  /* the automatic backup after a game (07.12.2026): GET its setting and state, POST {"enabled":bool,"target":"/user"|"/mnt/...","keep":0..100} (each optional) */
  if(!strcmp(req->path, "/api/v1/saves/auto")) {
    if(is_get) { send_cjson(fd, 200, ps5tm_saves_auto_json()); return; }
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET oder POST erlaubt."); return; }
    cJSON *body = req->body ? cJSON_Parse(req->body) : NULL;
    if(!cJSON_IsObject(body)) { cJSON_Delete(body); ps5tm_http_send_error(fd, 400, "bad_request", "Erwartet wird ein JSON-Objekt."); return; }
    const cJSON *je = cJSON_GetObjectItem(body, "enabled"), *jt = cJSON_GetObjectItem(body, "target"), *jk = cJSON_GetObjectItem(body, "keep");
    if((je && !cJSON_IsBool(je)) || (jt && !cJSON_IsString(jt)) || (jk && (!cJSON_IsNumber(jk) || jk->valuedouble < 0 || jk->valuedouble > 1000 || jk->valuedouble != (double)(int)jk->valuedouble))) {
      cJSON_Delete(body);
      ps5tm_http_send_error(fd, 400, "bad_request", "enabled ist ja/nein, target ein Laufwerk, keep eine ganze Zahl ab 0.");
      return;
    }
    char err[300] = "";
    const int st = ps5tm_saves_auto_set(je ? cJSON_IsTrue(je) : -1, jt ? jt->valuestring : NULL, jk ? (int)jk->valuedouble : -1, err, sizeof(err));
    cJSON_Delete(body);
    if(st != 200) { ps5tm_http_send_error(fd, st, st == 400 ? "bad_request" : "save_failed", err); return; }
    send_cjson(fd, 200, ps5tm_saves_auto_json());
    return;
  }

  if(!strcmp(req->path, "/api/v1/saves/export/download")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET erlaubt."); return; }
    handle_saves_export_download(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/saves/export") ||
     !strcmp(req->path, "/api/v1/saves/export/delete") ||
     !strcmp(req->path, "/api/v1/saves/import") ||
     !strcmp(req->path, "/api/v1/saves/import/plan") ||
     !strcmp(req->path, "/api/v1/saves/import/discard") ||
     !strcmp(req->path, "/api/v1/saves/import/inbox")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur POST erlaubt."); return; }
    if(!strcmp(req->path, "/api/v1/saves/export")) handle_saves_export(fd, req);
    else if(!strcmp(req->path, "/api/v1/saves/export/delete")) handle_saves_export_delete(fd, req);
    else if(!strcmp(req->path, "/api/v1/saves/import")) handle_saves_import(fd, req);
    else if(!strcmp(req->path, "/api/v1/saves/import/plan")) handle_saves_import_plan(fd, req);
    else if(!strcmp(req->path, "/api/v1/saves/import/discard")) handle_saves_import_discard(fd, req);
    else handle_saves_import_inbox(fd);
    return;
  }

  if(!strcmp(req->path, "/api/v1/saves/backup") ||
     !strcmp(req->path, "/api/v1/saves/verify") ||
     !strcmp(req->path, "/api/v1/saves/restore") ||
     !strcmp(req->path, "/api/v1/saves/delete") ||
     !strcmp(req->path, "/api/v1/saves/cancel")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    if(!strcmp(req->path, "/api/v1/saves/backup"))       handle_saves_backup(fd, req);
    else if(!strcmp(req->path, "/api/v1/saves/verify"))  handle_saves_verify(fd, req);
    else if(!strcmp(req->path, "/api/v1/saves/restore")) handle_saves_restore(fd, req);
    else if(!strcmp(req->path, "/api/v1/saves/delete"))  handle_saves_delete(fd, req);
    else { ps5tm_saves_cancel(); send_cjson(fd, 200, ps5tm_saves_job_json()); }
    return;
  }

  /* The dumps that exist on the drives (dump_lib.c): GET the list of the last search, POST /scan starts a new one
     ({"measure":true} also counts the bytes of each dump). Read only. */
  if(!strcmp(req->path, "/api/v1/dumps")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET erlaubt."); return; }
    send_cjson(fd, 200, ps5tm_dumplib_json());
    return;
  }
  /* Dumping a running game (dump_job.c): GET the settings, drives and job (?title= adds that game), POST {action, ...}. */
  if(!strcmp(req->path, "/api/v1/dump")) {
    if(is_get) {
      char tid[16] = "";
      query_param(req->query, "title", tid, sizeof(tid));
      send_cjson(fd, 200, ps5tm_dump_json(tid));
      return;
    }
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET und POST erlaubt."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    if(!cJSON_IsObject(b)) { cJSON_Delete(b); ps5tm_http_send_error(fd, 400, "bad_request", "Kein gültiger Auftrag."); return; }
    char msg[400];
    int http = ps5tm_dump_action(b, msg, sizeof(msg));
    cJSON_Delete(b);
    if(http != 200) { ps5tm_http_send_error(fd, http, "dump_refused", msg); return; }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddStringToObject(o, "message", msg);
    send_cjson(fd, 200, o);
    return;
  }
  if(!strcmp(req->path, "/api/v1/dumps/scan")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur POST erlaubt."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    int measure = b && cJSON_IsTrue(cJSON_GetObjectItem(b, "measure"));
    cJSON_Delete(b);
    int started = ps5tm_dumplib_start(measure);
    if(started == -2) {
      ps5tm_http_send_error(fd, 409, "drive_ejecting", "Ein Laufwerk wird gerade ausgeworfen. Die Suche startet erst danach.");
      return;
    }
    if(started < 0) {
      ps5tm_http_send_error(fd, 503, "scan_failed", "Die Suche ließ sich nicht starten.");
      return;
    }
    send_cjson(fd, 200, ps5tm_dumplib_json());
    return;
  }
  /* Deletes one dump of the Disc tab's list, named by the three fields of its list entry (dump_job.c). */
  if(!strcmp(req->path, "/api/v1/dumps/delete")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur POST erlaubt."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    char mount[40] = "", dir[128] = "", folder[64] = "";
    const cJSON *v;
    if(cJSON_IsObject(b)) {
      if(cJSON_IsString(v = cJSON_GetObjectItem(b, "mount")) && strlen(v->valuestring) < sizeof(mount)) snprintf(mount, sizeof(mount), "%s", v->valuestring);
      if(cJSON_IsString(v = cJSON_GetObjectItem(b, "dir")) && strlen(v->valuestring) < sizeof(dir)) snprintf(dir, sizeof(dir), "%s", v->valuestring);
      if(cJSON_IsString(v = cJSON_GetObjectItem(b, "folder")) && strlen(v->valuestring) < sizeof(folder)) snprintf(folder, sizeof(folder), "%s", v->valuestring);
    }
    cJSON_Delete(b);
    char msg[400] = "";
    int http = ps5tm_dump_delete(mount, dir, folder, msg, sizeof(msg));
    if(http != 200) { ps5tm_http_send_error(fd, http, "dump_delete_refused", msg); return; }
    cJSON *o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddStringToObject(o, "message", msg);
    send_cjson(fd, 200, o);
    return;
  }
  if(!strcmp(req->path, "/api/v1/packages")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    send_cjson(fd, 200, ps5tm_pkgscan_json());
    return;
  }

  if(!strcmp(req->path, "/api/v1/packages/scan")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    int started = ps5tm_pkgscan_start();
    if(started == -2) {
      ps5tm_http_send_error(fd, 409, "drive_ejecting", "Ein Laufwerk wird gerade ausgeworfen. Die Suche startet erst danach.");
      return;
    }
    if(started < 0) {
      ps5tm_http_send_error(fd, 503, "scan_failed", "Die Suche ließ sich nicht starten.");
      return;
    }
    send_cjson(fd, 200, ps5tm_pkgscan_json());
    return;
  }

  if(!strcmp(req->path, "/api/v1/packages/icon")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_packages_icon(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/packages/job")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    send_cjson(fd, 200, ps5tm_pkgsplit_job_json());
    return;
  }

  if(!strcmp(req->path, "/api/v1/packages/split") ||
     !strcmp(req->path, "/api/v1/packages/cancel")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    if(!strcmp(req->path, "/api/v1/packages/split")) handle_packages_split(fd, req);
    else { ps5tm_pkgsplit_cancel(); send_cjson(fd, 200, ps5tm_pkgsplit_job_json()); }
    return;
  }

  /* A package from the PC (pkglive.c); the pieces themselves come in through http.c. */
  if(!strcmp(req->path, "/api/v1/packages/live/init")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur POST erlaubt."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    const cJSON *jn = b ? cJSON_GetObjectItem(b, "name") : NULL, *js = b ? cJSON_GetObjectItem(b, "size") : NULL;
    char err[300] = "";
    int http = 200;
    uint64_t size = cJSON_IsNumber(js) && js->valuedouble >= 0 && js->valuedouble < 1e13 ? (uint64_t)js->valuedouble : 0;
    cJSON *j = ps5tm_pkglive_init(cJSON_IsString(jn) ? jn->valuestring : NULL, size, &http, err, sizeof(err));
    cJSON_Delete(b);
    if(!j) { ps5tm_http_send_error(fd, http, "live_refused", err); return; }
    send_cjson(fd, 200, j);
    return;
  }

  if(!strcmp(req->path, "/api/v1/packages/live/state")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur GET erlaubt."); return; }
    char id[24], since_s[16], wait_s[8];
    query_param(req->query, "id", id, sizeof(id));
    query_param(req->query, "since", since_s, sizeof(since_s));          /* long poll: answer when the version moved on */
    query_param(req->query, "wait", wait_s, sizeof(wait_s));
    long since = since_s[0] ? strtol(since_s, NULL, 10) : -1;
    unsigned wait_ms = wait_s[0] ? (unsigned)strtoul(wait_s, NULL, 10) : 0;
    int http = 200;
    cJSON *j = ps5tm_pkglive_state(id, since, wait_ms, &http);
    if(!j) { ps5tm_http_send_error(fd, http == 200 ? 404 : http, "live_unknown", "Diese Übertragung gibt es nicht (mehr)."); return; }
    send_cjson(fd, 200, j);
    return;
  }

  if(!strcmp(req->path, "/api/v1/packages/live/cancel")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed", "Nur POST erlaubt."); return; }
    cJSON *b = req->body ? cJSON_Parse(req->body) : NULL;
    const cJSON *ji = b ? cJSON_GetObjectItem(b, "id") : NULL;
    int rc = ps5tm_pkglive_cancel(cJSON_IsString(ji) ? ji->valuestring : "");
    cJSON_Delete(b);
    if(rc != 0) { ps5tm_http_send_error(fd, 404, "live_unknown", "Diese Übertragung gibt es nicht (mehr)."); return; }
    ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
    return;
  }

  if(!strcmp(req->path, "/api/v1/packages/install/plan")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_packages_install_plan(fd, req);
    return;
  }

  if(!strcmp(req->path, "/api/v1/packages/install/job")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    send_cjson(fd, 200, ps5tm_pkginst_job_json());
    return;
  }

  if(!strcmp(req->path, "/api/v1/packages/queue")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    cJSON *o = ps5tm_pkgqueue_json();
    if(!o) { ps5tm_http_send_error(fd, 503, "no_memory", "Zu wenig Speicher."); return; }
    send_cjson(fd, 200, o);
    return;
  }

  if(!strncmp(req->path, "/api/v1/packages/queue/", 23)) {
    const char *what = req->path + 23;
    if(strcmp(what, "add") && strcmp(what, "start") && strcmp(what, "pause") && strcmp(what, "cancel") &&
       strcmp(what, "remove") && strcmp(what, "retry") && strcmp(what, "clear")) {
      ps5tm_http_send_error(fd, 404, "not_found", "Diese Adresse gibt es nicht.");
      return;
    }
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    if(!strcmp(what, "add")) handle_pkgqueue_add(fd, req);
    else handle_pkgqueue_post(fd, req, what);
    return;
  }

  if(!strcmp(req->path, "/api/v1/packages/install") ||
     !strcmp(req->path, "/api/v1/packages/install/cancel")) {
    if(!is_post) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                         "Nur POST erlaubt."); return; }
    if(!strcmp(req->path, "/api/v1/packages/install")) handle_packages_install(fd, req);
    else { ps5tm_pkginst_cancel(); send_cjson(fd, 200, ps5tm_pkginst_job_json()); }
    return;
  }

  if(!strcmp(req->path, "/api/v1/logs/tail")) {
    if(!is_get) { ps5tm_http_send_error(fd, 405, "method_not_allowed",
                                        "Nur GET erlaubt."); return; }
    handle_logs_tail(fd, req);
    return;
  }

  if(is_get && ps5tm_asset_serve(fd, req)) return;

  ps5tm_http_send_error(fd, 404, "not_found",
                        "Diese Adresse existiert nicht.");
}
