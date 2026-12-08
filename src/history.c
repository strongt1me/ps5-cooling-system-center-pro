/* Long-term temperature history.
 *
 * The dashboard's live chart covers two minutes and is gone on restart, which
 * is useless for the question a thermal manager actually has to answer: "does
 * this console run hot over an evening, and when?" One sample per minute for
 * a day is small enough to keep in memory and to rewrite to disk whole, and
 * coarse enough that a long session still fits on one screen.
 *
 * All-time peaks are tracked separately so a single spike is never lost to
 * averaging.
 */

#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ps5tm.h"

#define HISTORY_PATH      PS5TM_DATA_DIR "/history.csv"
#define HISTORY_SLOTS     1440            /* one day at one sample a minute */
#define HISTORY_PERIOD_MS 60000
#define HISTORY_FLUSH_MS  300000          /* rewrite the file every 5 min   */
#define PS5TM_HISTORY_SANE_MS 1767225600000ull   /* 01.01.2026: a wall clock before it is not set yet */

typedef struct {
  uint64_t t_ms;
  uint64_t m_ms;                          /* the monotonic clock at the sample, for the samples of this run (0: read from the file) */
  int16_t  cpu_c, soc_c;
  int16_t  fan_pct;
  int16_t  target_c;
} sample_t;

static sample_t       g_ring[HISTORY_SLOTS];
static unsigned       g_count = 0, g_head = 0;
static uint64_t       g_last_sample_ms = 0, g_last_flush_ms = 0;   /* monotonic: a step of the clock does not move them */
static int64_t        g_clock_off;                                 /* wall clock minus monotonic clock at the last sample */
static int            g_clock_off_set;
static int            g_clock_unset;         /* the wall clock read no plausible date at the first tick (not set yet) */
static int            g_dirty = 0;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

/* Peaks survive the ring: a spike that scrolled out is still worth knowing. */
static int      g_peak_cpu = -1, g_peak_soc = -1, g_peak_fan = -1;
static uint64_t g_peak_cpu_at = 0;
static int      g_peak_this_run = 0;      /* the CPU peak was taken in this run (its time moves with a step of the clock) */


static void
push(const sample_t *s) {
  g_ring[g_head] = *s;
  g_head = (g_head + 1) % HISTORY_SLOTS;
  if(g_count < HISTORY_SLOTS) g_count++;
  g_dirty = 1;
}

static int
cmp_sample_t(const void *a, const void *b) {
  const sample_t *x = a, *y = b;
  return x->t_ms < y->t_ms ? -1 : x->t_ms > y->t_ms;
}

/* The ring again in time order, oldest first (the slots from 0), after the clock stepped: this run's samples moved by `delta` (their wall time
   is their monotonic time plus the clock's new offset), a sample from the file newer than `now` dropped (stamped by a clock that was wrong
   then). Seen on the Slim on 30.11.2026: 64 samples a day ahead (the clock before the network set it), then the rest; the page's chart ran
   backwards and its span said a day too much (audit 30.11.2026, L4). Caller holds g_lock. */
static sample_t g_tmp[HISTORY_SLOTS];

static void
ring_retime_locked(int64_t delta, uint64_t now) {
  const unsigned start = (g_count == HISTORY_SLOTS) ? g_head : 0;
  unsigned k = 0;
  for(unsigned i = 0; i < g_count; i++) {
    sample_t smp = g_ring[(start + i) % HISTORY_SLOTS];
    if(smp.m_ms) smp.t_ms = (uint64_t)((int64_t)smp.t_ms + delta);
    else if(smp.t_ms > now + 60000) continue;
    g_tmp[k++] = smp;
  }
  qsort(g_tmp, k, sizeof(g_tmp[0]), cmp_sample_t);
  memcpy(g_ring, g_tmp, sizeof(g_tmp[0]) * k);
  g_count = k;
  g_head = k % HISTORY_SLOTS;
  g_dirty = 1;
}


/* Whether the last attempt to write the file failed, so that a full drive is
   reported once and not every five minutes. */
static int g_flush_failed;

/* Writes ring (count samples, oldest at start) and the peaks to the file. The
 * old one is replaced only by a new one that got all the way through — flush,
 * stream error flag and close, every one of which can be where a full drive
 * shows up — and stays as it is otherwise. Returns 1 when written.
 *
 * With fsync before the rename (since 30.11.2026; the writer thread does it, so
 * a busy drive delays nobody). */
static int
write_file(const sample_t *ring, unsigned count, unsigned start,
           int peak_cpu, int peak_soc, int peak_fan, uint64_t peak_cpu_at) {
  mkdir(PS5TM_DATA_DIR, 0755);

  char tmp[sizeof(HISTORY_PATH) + 8];
  snprintf(tmp, sizeof(tmp), "%s.tmp", HISTORY_PATH);

  int ok  = 0;
  int eno = 0;
  FILE *f = fopen(tmp, "w");
  if(!f) {
    eno = errno;
  } else {
    fprintf(f, "# t_ms,cpu_c,soc_c,fan_pct,target_c\n");
    fprintf(f, "# peak %d %d %d %llu\n", peak_cpu, peak_soc, peak_fan,
            (unsigned long long)peak_cpu_at);
    for(unsigned i = 0; i < count; i++) {
      const sample_t *s = &ring[(start + i) % HISTORY_SLOTS];
      fprintf(f, "%llu,%d,%d,%d,%d\n", (unsigned long long)s->t_ms,
              s->cpu_c, s->soc_c, s->fan_pct, s->target_c);
    }
    /* fsync before the rename (own writer thread, so a slow drive delays nobody): without it a console switched off right after a save
       came back with an empty history.csv – the rename had reached the drive, the data had not (Slim, 30.11.2026 14:05: 1440 values and
       the peaks gone) */
    ok  = (fflush(f) == 0 && !ferror(f) && fsync(fileno(f)) == 0);
    eno = errno;
    if(fclose(f) != 0 && ok) { ok = 0; eno = errno; }
    if(ok && rename(tmp, HISTORY_PATH) != 0) { ok = 0; eno = errno; }
    if(!ok) unlink(tmp);
  }
  if(ok) {
    g_flush_failed = 0;
  } else if(!g_flush_failed) {
    g_flush_failed = 1;
    PS5TM_WARN("history_save_failed",
               "Der Verlauf konnte nicht gespeichert werden (Fehler %d: %s) – "
               "die vorhandene Datei bleibt unverändert, im Speicher läuft er "
               "weiter.", eno, strerror(eno));
  }
  return ok;
}

/* The regular save runs on a thread of its own (review 31.10.2026): before, the fan thread wrote the file itself, and a
 * drive that a copy job keeps busy could hold the regulation for seconds. The fan thread only marks it due; the writer
 * copies the ring under the lock (a memcpy) and writes without it. The copy is static: one writer, and 1440 samples do
 * not belong on a thread's stack. */
static pthread_cond_t g_due_cond = PTHREAD_COND_INITIALIZER;
static int            g_due = 0;
static unsigned       g_started = 0;         /* turns of the writer that took a copy of the history */
static unsigned       g_finished = 0;        /* the number of the last of them that is over (written or failed); the reset waits for one that
                                                began after it: a turn still writing the old history is not enough (review 08.12.2026, K-11) */
static sample_t       g_copy[HISTORY_SLOTS];

static void *
writer_main(void *arg) {
  (void)arg;
  for(;;) {
    pthread_mutex_lock(&g_lock);
    while(!g_due) pthread_cond_wait(&g_due_cond, &g_lock);
    g_due = 0;
    if(!g_dirty) { pthread_mutex_unlock(&g_lock); continue; }
    memcpy(g_copy, g_ring, sizeof(g_ring));
    unsigned count = g_count, start = (g_count == HISTORY_SLOTS) ? g_head : 0;
    int pc = g_peak_cpu, ps = g_peak_soc, pf = g_peak_fan;
    uint64_t at = g_peak_cpu_at;
    g_dirty = 0;                       /* a sample arriving while the file is written marks it again */
    const unsigned turn = ++g_started;
    pthread_mutex_unlock(&g_lock);

    int wrote = write_file(g_copy, count, start, pc, ps, pf, at);
    pthread_mutex_lock(&g_lock);
    if(!wrote) g_dirty = 1;            /* kept in memory for the next turn */
    g_finished = turn;
    pthread_mutex_unlock(&g_lock);
  }
  return NULL;
}

static pthread_once_t g_writer_once = PTHREAD_ONCE_INIT;
static int            g_writer_ok = 0;

static void
writer_start(void) {
  pthread_t t;
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  g_writer_ok = (pthread_create(&t, &attr, writer_main, NULL) == 0);
  pthread_attr_destroy(&attr);
  if(!g_writer_ok)
    PS5TM_WARN("history_writer_failed", "Der Verlauf wird ohne eigenen Schreib-Faden gespeichert.");
}

/* Rewrites the whole file right away, under the lock (only the fallback when the writer thread could not start). */
static void
flush_locked(void) {
  if(!g_dirty) return;
  if(write_file(g_ring, g_count, (g_count == HISTORY_SLOTS) ? g_head : 0,
                g_peak_cpu, g_peak_soc, g_peak_fan, g_peak_cpu_at))
    g_dirty = 0;
}

/* Says the file is due. The writer thread writes it; the caller (the fan thread, or a request) never waits for the drive, and
 * only one thread at a time touches history.csv.tmp. */
static void
request_flush(void) {
  pthread_once(&g_writer_once, writer_start);
  pthread_mutex_lock(&g_lock);
  if(g_writer_ok) {
    g_due = 1;
    pthread_cond_signal(&g_due_cond);
  } else {
    flush_locked();
  }
  pthread_mutex_unlock(&g_lock);
}

void
ps5tm_history_load(void) {
  FILE *f = fopen(HISTORY_PATH, "r");
  if(!f) return;

  uint64_t keep_ms = 0;
  {
    ps5tm_config_lock();
    unsigned days = g_config.telemetry_retention_days;
    ps5tm_config_unlock();
    if(days > 0)
      keep_ms = (uint64_t)days * 24ull * 3600ull * 1000ull;
  }
  /* now < keep_ms (clock not set yet, or clock_gettime failed and gave 0) must not wrap to a huge cutoff: that would drop
     every stored row, and the next flush would overwrite history.csv with nothing. */
  uint64_t now_ms = ps5tm_now_ms();
  uint64_t cutoff = (keep_ms && now_ms > keep_ms) ? (now_ms - keep_ms) : 0;

  pthread_mutex_lock(&g_lock);
  char line[128];
  while(fgets(line, sizeof(line), f)) {
    if(line[0] == '#') {
      int pc, ps, pf; unsigned long long at;
      if(sscanf(line, "# peak %d %d %d %llu", &pc, &ps, &pf, &at) == 4) {
        g_peak_cpu = pc; g_peak_soc = ps; g_peak_fan = pf;
        g_peak_cpu_at = at;
      }
      continue;
    }
    sample_t s;
    unsigned long long t;
    int cpu, soc, fan, tgt;
    if(sscanf(line, "%llu,%d,%d,%d,%d", &t, &cpu, &soc, &fan, &tgt) != 5)
      continue;
    if(cutoff && t < cutoff) continue;
    s.t_ms     = t;
    s.m_ms     = 0;
    s.cpu_c    = (int16_t)cpu;
    s.soc_c    = (int16_t)soc;
    s.fan_pct  = (int16_t)fan;
    s.target_c = (int16_t)tgt;
    push(&s);
  }
  /* in time order: a file written under a clock that stepped holds rows out of order (L4); sorted, it is written so at the next save */
  int sorted = 1;
  for(unsigned i = 1; i < g_count && sorted; i++) sorted = g_ring[i - 1].t_ms <= g_ring[i].t_ms;
  if(!sorted) ring_retime_locked(0, UINT64_MAX - 60000);   /* nothing dropped here: the clock may not be set yet */
  g_dirty = !sorted;      /* what we just read is what is on disk, unless it had to be sorted */
  pthread_mutex_unlock(&g_lock);
  fclose(f);

  PS5TM_INFO("history_loaded", "%u gespeicherte Messwerte geladen.", g_count);
}


void
ps5tm_history_tick(int cpu_c, int cpu_valid, int soc_c, int soc_valid,
                   int fan_pct, int fan_valid, int target_c) {
  uint64_t now = ps5tm_now_ms();
  const uint64_t mono = ps5tm_mono_ms();

  pthread_mutex_lock(&g_lock);

  /* The wall clock stepped back (the network corrected a clock that ran ahead): the samples of this run move with it, and the ring stays in
     time order (L4). Only a step back: the wall clock goes on in rest mode while the monotonic one stands, so the offset grows by every rest,
     and those samples were right (second review 30.11.2026); a clock set forward leaves the order as it is. A step under a minute is none. */
  const int64_t off = (int64_t)now - (int64_t)mono;
  if(!g_clock_off_set) {
    g_clock_off = off;
    g_clock_off_set = 1;
    g_clock_unset = now <= PS5TM_HISTORY_SANE_MS;
    /* samples of an earlier run from the future (taken under a clock that ran ahead): they go, at the first tick, once the clock reads a
       plausible date (a clock not set yet would take every stored sample for one) */
    if(now > PS5TM_HISTORY_SANE_MS) {
      int future = 0;
      for(unsigned i = 0; i < g_count && !future; i++) future = !g_ring[i].m_ms && g_ring[i].t_ms > now + 60000;
      if(future) ring_retime_locked(0, now);
    }
  } else if(g_clock_off - off > 60000) {
    ring_retime_locked(off - g_clock_off, now);
    if(g_peak_this_run && g_peak_cpu_at) g_peak_cpu_at = (uint64_t)((int64_t)g_peak_cpu_at + (off - g_clock_off));
    g_clock_off = off;
  } else if(off - g_clock_off > 60000) {
    if(g_clock_unset && now > PS5TM_HISTORY_SANE_MS) {
      /* the clock was not set at the start and is now: the samples of this run (stamped near 1970) move to the real time, and stored
         ones from the future go, as at a first tick under a set clock (audit 30.11.2026 abends) */
      ring_retime_locked(off - g_clock_off, now);
      if(g_peak_this_run && g_peak_cpu_at) g_peak_cpu_at = (uint64_t)((int64_t)g_peak_cpu_at + (off - g_clock_off));
      g_clock_unset = 0;
    }
    g_clock_off = off;                     /* rest mode, or a clock set forward: the samples keep their times */
  }

  /* Peaks are updated on every tick, not just when a sample is stored. */
  if(cpu_valid && cpu_c > g_peak_cpu) { g_peak_cpu = cpu_c; g_peak_cpu_at = now; g_peak_this_run = 1; g_dirty = 1; }
  if(soc_valid && soc_c > g_peak_soc) { g_peak_soc = soc_c; g_dirty = 1; }
  if(fan_valid && fan_pct > g_peak_fan) { g_peak_fan = fan_pct; g_dirty = 1; }

  if(g_last_sample_ms == 0 || mono - g_last_sample_ms >= HISTORY_PERIOD_MS) {
    sample_t s;
    s.t_ms     = now;
    s.m_ms     = mono ? mono : 1;
    s.cpu_c    = cpu_valid ? (int16_t)cpu_c   : -1;
    s.soc_c    = soc_valid ? (int16_t)soc_c   : -1;
    s.fan_pct  = fan_valid ? (int16_t)fan_pct : -1;
    s.target_c = (int16_t)target_c;
    push(&s);
    g_last_sample_ms = mono;
  }

  if(g_last_flush_ms == 0) g_last_flush_ms = mono;
  int due = (mono - g_last_flush_ms >= HISTORY_FLUSH_MS);
  if(due) g_last_flush_ms = mono;

  pthread_mutex_unlock(&g_lock);

  if(due) request_flush();             /* the fan thread only says it is due, it never waits for the drive */
}


unsigned
ps5tm_history_snapshot(ps5tm_history_entry_t *out, unsigned max,
                       ps5tm_history_peaks_t *peaks) {
  pthread_mutex_lock(&g_lock);

  if(peaks) {
    peaks->cpu_c    = g_peak_cpu;
    peaks->soc_c    = g_peak_soc;
    peaks->fan_pct  = g_peak_fan;
    peaks->cpu_at_ms = g_peak_cpu_at;
  }

  unsigned n     = g_count < max ? g_count : max;
  unsigned start = (g_count == HISTORY_SLOTS)
                     ? (g_head + (g_count - n)) % HISTORY_SLOTS
                     : (g_count - n);

  for(unsigned i = 0; i < n; i++) {
    const sample_t *s = &g_ring[(start + i) % HISTORY_SLOTS];
    out[i].t_ms     = s->t_ms;
    out[i].cpu_c    = s->cpu_c;
    out[i].soc_c    = s->soc_c;
    out[i].fan_pct  = s->fan_pct;
    out[i].target_c = s->target_c;
  }

  pthread_mutex_unlock(&g_lock);
  return n;
}


void
ps5tm_history_reset(void) {
  pthread_mutex_lock(&g_lock);
  g_count = g_head = 0;
  g_peak_cpu = g_peak_soc = g_peak_fan = -1;
  g_peak_cpu_at = 0;
  g_dirty = 1;
  const unsigned need = g_started + 1;   /* the first turn that copies the emptied history */
  pthread_mutex_unlock(&g_lock);
  request_flush();                     /* the empty file is written by the writer thread: no drive access under the lock the fan thread takes */
  /* the answer goes out when the empty file is on the drive (at most 3 s; a drive held busy by a copy does not hold this up for good): a restart right
     after the click must not bring the old history back (audit 11.11.2026) */
  for(int i = 0; i < 150; i++) {
    pthread_mutex_lock(&g_lock);
    int over = (int)(g_finished - need) >= 0 || !g_writer_ok;   /* without a writer thread the file was written synchronously */
    pthread_mutex_unlock(&g_lock);
    if(over) break;
    usleep(20 * 1000);
  }
  PS5TM_INFO("history_reset", "Verlauf zurückgesetzt.");
}
