/* Running payloads: list them, and stop the ones that should not be there.
 *
 * A payload cannot be "unloaded" on the PS5 — once elfldr has started it, it
 * runs until the console reboots. What can be done is to kill the process,
 * which is what every payload manager means by unloading. That matters here
 * in particular: two copies of this app each drive the fan from their own
 * control loop and fight each other, and until now the only cure was a
 * reboot.
 *
 * Deciding what may be killed is the delicate part. The rule is the one
 * ps5-payload-manager established: the process name ends in .elf and it has
 * no application id (games and system apps have one), with mini-syscore.elf
 * excluded by name because it satisfies both conditions and is essential.
 * A payload may rename its process, though ("HomeScreenManager"), or carry a
 * name the kernel cut off before the ending; those are told by who started
 * them (is_renamed_payload).
 */

#include <dlfcn.h>
#include <pthread.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>
#ifndef PS5TM_HOST_TEST
#include <sys/proc.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#endif
#include <unistd.h>

#include "ps5tm.h"
#include "titleid.h"

/* Layout from ps5-payload-manager; only app_id is actually read. */
typedef struct {
  uint32_t app_id;
  uint64_t unknown1;
  char     title_id[14];
  char     unknown2[0x3c];
} app_info_t;

typedef int (*fn_get_app_info_t)(pid_t, app_info_t *);
static fn_get_app_info_t p_sceKernelGetAppInfo = NULL;
static int               g_resolved = 0;

static void
resolve(void) {
  if(g_resolved) return;
  g_resolved = 1;
#ifndef PS5TM_HOST_TEST
  p_sceKernelGetAppInfo =
      (fn_get_app_info_t)dlsym(RTLD_DEFAULT, "sceKernelGetAppInfo");
#endif
}


/* True when the process is a loaded payload rather than part of the system. */
static int
is_payload(const char *name, uint32_t app_id, pid_t pid) {
  /* This app is a payload whatever the kernel happens to call it, so say so
     before the general tests get a chance to disagree.
     It was missing from its own list until 01.08.2026, and the omission was
     quiet but real: the "you cannot stop this app" guard in
     ps5tm_procmgr_kill() could never fire, because the pid it protects was
     never offered in the first place. Which of the two tests below rejected
     us is recorded by ps5tm_procmgr_log_identity() at startup. */
  if(pid == getpid()) return 1;

  if(!name || !name[0]) return 0;

  /* Essential, and it would otherwise pass both tests below. */
  if(!strcmp(name, "mini-syscore.elf")) return 0;

  /* Anything Sony launched as an application carries an id. */
  if(app_id != 0) return 0;

  const char *ext = strrchr(name, '.');
  return (ext && !strcasecmp(ext, ".elf")) ? 1 : 0;
}


/* What one reading of the process table says about the console as a whole; is_renamed_payload() needs it. */
#define LOADERS_MAX  8
typedef struct {
  int       loader[LOADERS_MAX];   /* the pids of the payload loaders (elfldr.elf, pldmgr.elf) */
  int       nloader;
  int       ids_work;              /* some process has an application id: "no id" then means "no application", not "could not ask" */
  long long core_start_us;         /* when SceSysCore.elf started, the parent of the system's programs; 0 unknown */
} proc_ctx_t;

/* True for a payload whose process name does not end in ".elf". Until 23.12.2026 such a one was missing from the list and could not be stopped:
   Home Screen Manager renames its process, and the kernel keeps only the first 19 characters of a name.
   A payload is a child of the loader, or of process 1 once the program that loaded it is gone (the Payload Manager's autoload), and has no
   application id and no title. Read on a console with FW 12.00: the system's programs hang below SceSysCore.elf or process 1 and carry an id,
   the kernel's own tasks hang below process 0. For a child of process 1 it must also have started after SceSysCore.elf, and nothing called
   "Sce..." is ever taken, so that a firmware with one system program more does not put it up for killing. */
static int
is_renamed_payload(const char *name, uint32_t app_id, const char *title_id, int ppid, long long start_us, const proc_ctx_t *c) {
  if(!name || !name[0] || !strncmp(name, "Sce", 3) || !strcmp(name, "mini-syscore.elf")) return 0;
  if(!c->ids_work || app_id != 0 || (title_id && title_id[0])) return 0;
  for(int i = 0; i < c->nloader; i++) if(ppid > 1 && ppid == c->loader[i]) return 1;
  return ppid == 1 && c->core_start_us > 0 && start_us > c->core_start_us;
}

/* One process of the table, for the facts above. */
static void
proc_ctx_add(proc_ctx_t *c, const char *name, int pid, uint32_t app_id, long long start_us) {
  if(app_id != 0) c->ids_work = 1;
  if(!strcmp(name, "SceSysCore.elf")) c->core_start_us = start_us;
  if(app_id == 0 && (!strcmp(name, "elfldr.elf") || !strcmp(name, "pldmgr.elf")) && c->nloader < LOADERS_MAX) c->loader[c->nloader++] = pid;
}


#ifndef PS5TM_HOST_TEST
/* The whole process table: variable-size kinfo_proc records back to back, each
 * one carrying its own length in ki_structsize. The caller frees; NULL when the
 * kernel will not hand it over.
 *
 * The size the kernel reports is the size of the table at that instant. A game
 * spawns whole families of processes while it starts, so the table can outgrow
 * the buffer before the second call — which then fails with ENOMEM instead of
 * returning less. Every reader used to take that failure for "nothing there":
 * an empty payload list, or one pass of "kein Spiel" in the game detection,
 * which switches the per-game fan profile off and on again a few seconds
 * later. Hence some slack, and a fresh start when it was still too small. Any
 * other failure is retried too; a persistent one costs two more calls. */
static void *
read_proc_table(size_t *len_out) {
  int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0 };

  for(int attempt = 0; attempt < 3; attempt++) {
    size_t need = 0;
    if(sysctl(mib, 4, NULL, &need, NULL, 0) != 0 || need == 0) return NULL;

    need += need / 8 + sizeof(struct kinfo_proc);
    void *buf = malloc(need);
    if(!buf) return NULL;

    if(sysctl(mib, 4, buf, &need, NULL, 0) == 0) {
      *len_out = need;
      return buf;
    }
    free(buf);
  }
  return NULL;
}

/* The application id and title of a process; zeroes when the kernel names none. */
static void
app_info_of(pid_t pid, app_info_t *info) {
  memset(info, 0, sizeof(*info));
  if(p_sceKernelGetAppInfo && p_sceKernelGetAppInfo(pid, info) != 0) memset(info, 0, sizeof(*info));
}

static long long
start_us_of(const struct kinfo_proc *ki) {
  return (long long)ki->ki_start.tv_sec * 1000000 + (long long)ki->ki_start.tv_usec;
}

static void
proc_ctx_read(proc_ctx_t *c, const void *buf, size_t len) {
  memset(c, 0, sizeof(*c));
  for(const char *p = buf; p < (const char *)buf + len; ) {
    const struct kinfo_proc *ki = (const struct kinfo_proc *)p;
    if(ki->ki_structsize == 0) break;
    p += ki->ki_structsize;
    app_info_t info;
    app_info_of(ki->ki_pid, &info);
    proc_ctx_add(c, ki->ki_comm, (int)ki->ki_pid, info.app_id, start_us_of(ki));
  }
}

/* The state of the process (SSTOP, SZOMB, ...); -1 when it is gone or the table cannot be read. */
static int
proc_state(int pid) {
  size_t len = 0;
  void *buf = read_proc_table(&len);
  int st = -1;
  for(const char *p = buf; p && p < (const char *)buf + len; ) {
    const struct kinfo_proc *ki = (const struct kinfo_proc *)p;
    if(ki->ki_structsize == 0) break;
    p += ki->ki_structsize;
    if((int)ki->ki_pid == pid) { st = ki->ki_stat; break; }
  }
  free(buf);
  return st;
}
#endif


/* ------------------------------------------------------- names of our own payloads */

#define LOADER_NAME  "payload.elf"
#define NAMED_MAX    8
#define NAMED_FILE   PS5TM_DATA_DIR "/payload-names2.txt"
#define NAMED_OLD    PS5TM_DATA_DIR "/payload-names.txt"     /* absolute start times (until 30.11.2026): no longer read, removed */
/* start_ms: when the process started, in ms since the boot. The kernel's start time is the boot time plus the uptime at the start, and the boot
   time moves with every step of the clock (the network time set after the app started): the absolute start of the same process changed, and
   its name was lost (audit 30.11.2026, C4). */
typedef struct { int pid; long long start_ms; char label[64]; } named_t;
static named_t         g_named[NAMED_MAX];
static int             g_named_n, g_named_loaded;
static pthread_mutex_t g_named_lock = PTHREAD_MUTEX_INITIALIZER;

/* Caller holds g_named_lock. */
static void
named_load_locked(void) {
  if(g_named_loaded) return;
  g_named_loaded = 1;
  unlink(NAMED_OLD);
  FILE *f = fopen(NAMED_FILE, "r");
  if(!f) return;
  char line[160];
  while(g_named_n < NAMED_MAX && fgets(line, sizeof(line), f)) {
    named_t e;
    memset(&e, 0, sizeof(e));
    int used = 0;
    if(sscanf(line, "%d %lld %n", &e.pid, &e.start_ms, &used) < 2 || used <= 0) continue;
    snprintf(e.label, sizeof(e.label), "%s", line + used);
    size_t l = strlen(e.label);
    while(l && (e.label[l - 1] == '\n' || e.label[l - 1] == '\r')) e.label[--l] = 0;
    if(e.pid > 0 && e.label[0]) g_named[g_named_n++] = e;
  }
  fclose(f);
}

/* Caller holds g_named_lock. Written to a file of its own and renamed (a reader never sees half of it). */
static void
named_save_locked(void) {
  FILE *f = fopen(NAMED_FILE ".tmp", "w");
  if(!f) return;
  for(int i = 0; i < g_named_n; i++) fprintf(f, "%d %lld %s\n", g_named[i].pid, g_named[i].start_ms, g_named[i].label);
  if(fclose(f) != 0 || rename(NAMED_FILE ".tmp", NAMED_FILE) != 0) unlink(NAMED_FILE ".tmp");
}

/* Caller holds g_named_lock. The entry of pid with this start (a second either way: the two clocks are read apart), else -1. */
static int
named_find_locked(int pid, long long start_ms) {
  for(int i = 0; i < g_named_n; i++)
    if(g_named[i].pid == pid && g_named[i].start_ms - start_ms <= 1000 && start_ms - g_named[i].start_ms <= 1000) return i;
  return -1;
}

/* The label of pid when it was named and still has the same start, else 0 (into out). */
static int
named_label(int pid, long long start_ms, char *out, size_t n) {
  if(start_ms < 0) return 0;
  pthread_mutex_lock(&g_named_lock);
  named_load_locked();
  const int i = named_find_locked(pid, start_ms);
  if(i >= 0) snprintf(out, n, "%s", g_named[i].label);
  pthread_mutex_unlock(&g_named_lock);
  return i >= 0;
}

#ifndef PS5TM_HOST_TEST
/* When the process started, in ms since the boot (see named_t); -1 when the boot time cannot be read. */
static long long
start_since_boot_ms(const struct kinfo_proc *ki) {
  struct timeval bt;
  size_t sz = sizeof(bt);
  int mib[2] = { CTL_KERN, KERN_BOOTTIME };
  if(sysctl(mib, 2, &bt, &sz, NULL, 0) != 0 || sz != sizeof(bt)) return -1;
  return ((long long)ki->ki_start.tv_sec - (long long)bt.tv_sec) * 1000 + ((long long)ki->ki_start.tv_usec - (long long)bt.tv_usec) / 1000;
}
#endif

/* The names to be given, one after another in the order they were sent (one worker): two payloads sent a moment apart (Kraken Mount and Dump
   Forge at the start) each looked for "the lowest new payload.elf" at once, and both could take the same one (audit 30.11.2026, C4). A process a
   name is given to is skipped by the next; a process that started long before or after this send is not this one. */
typedef struct name_job { struct name_job *next; int before[64]; int nbefore; char label[64]; uint64_t sent_ms; } name_job_t;
static name_job_t *g_nq_head, *g_nq_tail;                     /* under g_named_lock */
static int         g_nq_worker;

static void
name_one(const name_job_t *j) {
#ifndef PS5TM_HOST_TEST
  for(int tries = 0; tries < 40; tries++) {                 /* 10 s: the loader starts it within a second or two */
    usleep(250 * 1000);
    size_t need = 0;
    void *buf = read_proc_table(&need);
    if(!buf) continue;
    int best = -1;
    long long best_start = 0;
    /* the next send, when it came a good while after this one: a process started after it is that one's, not this one's (a payload that never
       came up must not take the next one's name; review 30.11.2026 abends) */
    pthread_mutex_lock(&g_named_lock);
    const uint64_t next_sent = j->next && j->next->sent_ms >= j->sent_ms + 2000 ? j->next->sent_ms : 0;
    pthread_mutex_unlock(&g_named_lock);
    for(char *p = buf; p < (char *)buf + need; ) {
      struct kinfo_proc *ki = (struct kinfo_proc *)p;
      if(ki->ki_structsize == 0) break;
      p += ki->ki_structsize;
      if(strcmp(ki->ki_comm, LOADER_NAME)) continue;
      int seen = 0;
      for(int k = 0; k < j->nbefore && !seen; k++) seen = j->before[k] == (int)ki->ki_pid;
      if(seen) continue;
      const long long st = start_since_boot_ms(ki);
      if(st < 0 || st + 10000 < (long long)j->sent_ms || st > (long long)j->sent_ms + 15000) continue;   /* not started around this send */
      if(next_sent && st >= (long long)next_sent) continue;                                              /* the next send's */
      pthread_mutex_lock(&g_named_lock);
      named_load_locked();
      const int taken = named_find_locked((int)ki->ki_pid, st) >= 0;                                   /* named already (an earlier send's) */
      pthread_mutex_unlock(&g_named_lock);
      if(taken) continue;
      if(best < 0 || (int)ki->ki_pid < best) { best = (int)ki->ki_pid; best_start = st; }   /* the first sent is the lowest */
    }
    free(buf);
    if(best < 0) continue;
    pthread_mutex_lock(&g_named_lock);
    named_load_locked();
    /* the same pid named before (used again): replaced; else the oldest entry makes room */
    int at = -1;
    for(int i = 0; i < g_named_n; i++) if(g_named[i].pid == best) at = i;
    if(at < 0 && g_named_n == NAMED_MAX) { memmove(&g_named[0], &g_named[1], sizeof(g_named[0]) * (NAMED_MAX - 1)); g_named_n--; }
    if(at < 0) at = g_named_n++;
    g_named[at].pid = best;
    g_named[at].start_ms = best_start;
    snprintf(g_named[at].label, sizeof(g_named[at].label), "%s", j->label);
    named_save_locked();
    pthread_mutex_unlock(&g_named_lock);
    return;
  }
#else
  (void)j;
#endif
}

static void *
name_worker(void *arg) {
  (void)arg;
  for(;;) {
    pthread_mutex_lock(&g_named_lock);
    name_job_t *j = g_nq_head;
    if(!j) { g_nq_worker = 0; pthread_mutex_unlock(&g_named_lock); return NULL; }
    pthread_mutex_unlock(&g_named_lock);
    name_one(j);
    pthread_mutex_lock(&g_named_lock);
    g_nq_head = j->next;
    if(!g_nq_head) g_nq_tail = NULL;
    pthread_mutex_unlock(&g_named_lock);
    free(j);
  }
}

int
ps5tm_procmgr_unnamed_pids(int *pids, int max) {
  int n = 0;
#ifndef PS5TM_HOST_TEST
  size_t need = 0;
  void *buf = read_proc_table(&need);
  if(!buf) return 0;
  for(char *p = buf; p < (char *)buf + need && n < max; ) {
    struct kinfo_proc *ki = (struct kinfo_proc *)p;
    if(ki->ki_structsize == 0) break;
    p += ki->ki_structsize;
    if(!strcmp(ki->ki_comm, LOADER_NAME)) pids[n++] = (int)ki->ki_pid;
  }
  free(buf);
#else
  (void)pids;
  (void)max;
#endif
  return n;
}

void
ps5tm_procmgr_name_next(const int *before, int nbefore, const char *label) {
  name_job_t *j = calloc(1, sizeof(*j));
  if(!j || !label) { free(j); return; }
  j->nbefore = nbefore < 0 ? 0 : nbefore > 64 ? 64 : nbefore;
  if(j->nbefore) memcpy(j->before, before, sizeof(int) * (size_t)j->nbefore);
  snprintf(j->label, sizeof(j->label), "%s", label);
  j->sent_ms = ps5tm_mono_ms();
  pthread_mutex_lock(&g_named_lock);
  if(g_nq_tail) g_nq_tail->next = j;
  else g_nq_head = j;
  g_nq_tail = j;
  const int start = !g_nq_worker;
  if(start) g_nq_worker = 1;
  pthread_mutex_unlock(&g_named_lock);
  if(!start) return;
  pthread_t th;
  if(ps5tm_thread_create(&th, NULL, name_worker, NULL) == 0) { pthread_detach(th); return; }
  /* no worker: the names wait for the next send, which tries again */
  pthread_mutex_lock(&g_named_lock);
  g_nq_worker = 0;
  pthread_mutex_unlock(&g_named_lock);
}

/* The name of a process as the payload list shows it: the label of a payload this app sent (Dump Forge; a Kraken Mount before 0.4.5), else the kernel's name.
   0, or -1 when there is no such process. For the log lines that name a process by its number alone (cpu_hog, audit 30.11.2026, L6). */
int
ps5tm_procmgr_name_of(int pid, char *out, size_t n) {
  if(!out || !n) return -1;
  out[0] = 0;
#ifdef PS5TM_HOST_TEST
  (void)pid;
  return -1;
#else
  /* room for a record larger than the SDK's (the table is read by ki_structsize for that reason): only the fields read here must be in it
     (second review 30.11.2026: "the whole struct" refused the record when the console's is another size) */
  union { struct kinfo_proc ki; unsigned char raw[8192]; } u;
  size_t sz = sizeof(u);
  int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, pid };
  memset(&u, 0, sizeof(u));
  const size_t need_comm = offsetof(struct kinfo_proc, ki_comm) + sizeof(u.ki.ki_comm);
  const size_t need_start = offsetof(struct kinfo_proc, ki_start) + sizeof(u.ki.ki_start);
  if(pid <= 0 || sysctl(mib, 4, &u, &sz, NULL, 0) != 0 || sz < need_comm || sz < need_start || (int)u.ki.ki_pid != pid) return -1;
  u.ki.ki_comm[sizeof(u.ki.ki_comm) - 1] = 0;
  if(strcmp(u.ki.ki_comm, LOADER_NAME) || !named_label(pid, start_since_boot_ms(&u.ki), out, n)) snprintf(out, n, "%s", u.ki.ki_comm);
  return 0;
#endif
}

unsigned
ps5tm_procmgr_list(ps5tm_process_t *out, unsigned max) {
#ifdef PS5TM_HOST_TEST
  (void)out; (void)max;
  return 0;
#else
  resolve();

  size_t need = 0;
  void  *buf  = read_proc_table(&need);
  if(!buf) return 0;

  unsigned n    = 0;
  pid_t    self = getpid();
  proc_ctx_t ctx;
  proc_ctx_read(&ctx, buf, need);

  for(char *p = buf; p < (char *)buf + need && n < max; ) {
    struct kinfo_proc *ki = (struct kinfo_proc *)p;
    if(ki->ki_structsize == 0) break;          /* records are variable-size */
    p += ki->ki_structsize;

    app_info_t info;
    app_info_of(ki->ki_pid, &info);

    if(!is_payload(ki->ki_comm, info.app_id, ki->ki_pid) &&
       !is_renamed_payload(ki->ki_comm, info.app_id, info.title_id, (int)ki->ki_ppid, start_us_of(ki), &ctx)) continue;

    ps5tm_process_t *e = &out[n++];
    memset(e, 0, sizeof(*e));
    e->pid = (int)ki->ki_pid;

    /* Our own entry gets a name a person can read. The kernel knows us as
       "ps5tm.elf", which is correct but not what someone scanning a list is
       looking for. It used to be "ps5tm-fan" — the fan worker renamed the
       whole process, because SYS_thr_set_name sets ki_comm on this platform.
       That is fixed at the source now; see main(). */
    if(ki->ki_pid == self)
      snprintf(e->name, sizeof(e->name), "%s (diese App)", PS5TM_APP_NAME);
    else if(strcmp(ki->ki_comm, LOADER_NAME) || !named_label((int)ki->ki_pid, start_since_boot_ms(ki), e->name, sizeof(e->name)))
      snprintf(e->name, sizeof(e->name), "%s", ki->ki_comm);
    e->memory_mb = (int)((double)ki->ki_rssize * (double)PAGE_SIZE /
                         (1024.0 * 1024.0));
    e->is_self   = (ki->ki_pid == self);
    e->start_s   = (long long)ki->ki_start.tv_sec;
  }

  free(buf);
  return n;
#endif
}


/* Records how this process looks to the kernel: the name the payload list
   decides on, the thread name the kernel puts in front of every klog line,
   and whether an application id is attached.

   Written once at startup because none of it can be seen from outside. The
   app was absent from its own payload list and there was no way to tell which
   of the two tests in is_payload() had rejected it — ki_comm is not exposed
   over the network, and the one list that would have shown it is the list we
   were missing from. */
void
ps5tm_procmgr_log_identity(void) {
#ifndef PS5TM_HOST_TEST
  resolve();

  /* Asking about a single process with KERN_PROC_PID is the obvious way and
     simply does not answer on this kernel — it failed on every start of
     v1.10.3. Walking the whole list does work, since that is what the payload
     list has always done, so reuse it and pick our own entry out. */
  size_t need = 0;
  void  *buf  = read_proc_table(&need);
  if(!buf) return;

  pid_t self = getpid();

  for(char *p = buf; p < (char *)buf + need; ) {
    struct kinfo_proc *ki = (struct kinfo_proc *)p;
    if(ki->ki_structsize == 0) break;
    p += ki->ki_structsize;
    if(ki->ki_pid != self) continue;

    app_info_t info;
    memset(&info, 0, sizeof(info));
    if(p_sceKernelGetAppInfo && p_sceKernelGetAppInfo(self, &info) != 0)
      memset(&info, 0, sizeof(info));

    PS5TM_INFO("self_identity",
               "Eigener Prozess: PID %d, Prozessname \"%s\", Threadname "
               "\"%s\", App-ID %u, sceKernelGetAppInfo %s.",
               (int)self, ki->ki_comm, ki->ki_tdname, (unsigned)info.app_id,
               p_sceKernelGetAppInfo ? "aufgelöst" : "nicht aufgelöst");
    break;
  }

  free(buf);
#endif
}


/* A real game's title id (titleid.h): PPSA or CUSA followed by five digits. */
static int
is_game_title_id(const char *s) {
  return ps5tm_is_game_title_id(s);
}


/* The title id of a running game, straight from the kernel.
 *
 * sceKernelGetAppInfo() fills an app_info_t whose second field is the title
 * id — the very thing the message-buffer route cannot supply on this
 * firmware. It has been sitting in a struct this file already reads, next to
 * the app_id we did use, behind a comment saying "only app_id is actually
 * read". Found on 01.08.2026 in ShadowMountPlus (sm_game_lifecycle.c,
 * resolve_game_title_id), which does exactly this and runs on this console.
 *
 * The distinction that matters: this is a **kernel call**, not the LNC/IPMI
 * service call that killed the payload within seconds whenever a game was
 * actually running (see gamestate.c). Same goal, different subsystem.
 *
 * `want_app_id` picks the process carrying that application id; zero takes
 * the first process with a plausible game title. Returns 0 on success. */
int
ps5tm_procmgr_game_info(uint32_t want_app_id, char *out, size_t out_len, uint32_t *app_id_out) {
  if(app_id_out) *app_id_out = 0;
  if(!out || out_len == 0) return -1;
  out[0] = '\0';

#ifdef PS5TM_HOST_TEST
  (void)want_app_id;
  return -1;
#else
  resolve();
  if(!p_sceKernelGetAppInfo) return -1;

  size_t need = 0;
  void  *buf  = read_proc_table(&need);
  if(!buf) return -1;

  int rc = -1;
  int starter_has_focus = 0;
  /* A second pass only when the focus holder asked for in the first one is the starter tile (titleid.h): it holds the pad for
     the few seconds it takes to hand the app over, and a game that is resident meanwhile stays the game, as if the tile were
     not there (the play-time record would otherwise end its session and begin it again). Any other focus holder that is no
     game - the store, the settings - still means "no game". */
  for(int pass = 0; pass < 2 && rc != 0; pass++) {
    if(pass == 1 && !starter_has_focus) break;
    const uint32_t want = pass ? 0 : want_app_id;
    for(char *p = buf; p < (char *)buf + need; ) {
      struct kinfo_proc *ki = (struct kinfo_proc *)p;
      if(ki->ki_structsize == 0) break;
      p += ki->ki_structsize;

      app_info_t info;
      memset(&info, 0, sizeof(info));
      if(p_sceKernelGetAppInfo(ki->ki_pid, &info) != 0) continue;
      if(info.app_id == 0) continue;
      if(want && info.app_id != want) continue;

      /* title_id is not guaranteed to be terminated inside its 14 bytes. */
      char t[sizeof(info.title_id) + 1];
      memcpy(t, info.title_id, sizeof(info.title_id));
      t[sizeof(info.title_id)] = '\0';

      if(!ps5tm_counts_as_game(t)) {            /* the app's tiles are no games, see titleid.h */
        if(want && ps5tm_is_own_tile(t)) starter_has_focus = 1;
        continue;
      }

      snprintf(out, out_len, "%s", t);
      if(app_id_out) *app_id_out = info.app_id;
      rc = 0;
      break;
    }
  }

  free(buf);
  return rc;
#endif
}

int
ps5tm_procmgr_game_title(uint32_t want_app_id, char *out, size_t out_len) {
  return ps5tm_procmgr_game_info(want_app_id, out, out_len, NULL);
}


/* Closing a running game.
 *
 * The way Elf Arsenal's "Close App" does it (src/ps5/sys.c, sys_kill_title):
 * SIGKILL the game's eboot.bin, look again every 100 ms, and repeat until it
 * is gone. Its author notes that sceSystemServiceKillApp, the service call
 * meant for this, was unreliable and made the button appear to do nothing —
 * and the service calls of that family are the ones that killed this payload
 * whenever a game ran (gamestate.c). A signal to a process is what this file
 * already does for payloads, and it involves no service at all.
 *
 * Only the process the kernel names as that title's eboot.bin is touched:
 * the title id comes from sceKernelGetAppInfo, as in ps5tm_procmgr_game_title,
 * and it must be a game id (PPSA/CUSA). What the game had not saved is lost —
 * the page says so before anyone presses the button.
 *
 * 0 when the game was running and is gone now, 1 when it was not running at
 * all, -1 when it is still there after `timeout_ms` or cannot be looked up. */
static int g_closing;                       /* closes of a game under way: whoever closes it (the page, a switch of games, PS4Mount) is in here, not only the switch */

/* 1 while some close_game below runs (audit 17.11.2026): a dump that starts now stands down, for every way a game is closed - dump_start only knew
   the switch of games (ps5tm_game_switching), not PS4Mount's own closing. */
int
ps5tm_procmgr_closing(void) {
  return __atomic_load_n(&g_closing, __ATOMIC_SEQ_CST) > 0;
}

#ifndef PS5TM_HOST_TEST
static int close_game_body(const char *title_id, unsigned timeout_ms);
#endif

int
ps5tm_procmgr_close_game(const char *title_id, unsigned timeout_ms) {
#ifdef PS5TM_HOST_TEST
  (void)title_id;
  (void)timeout_ms;
  return -1;
#else
  if(!is_game_title_id(title_id)) return -1;
  /* Counted BEFORE the dump is looked at: a dump that sets its job after this sees the count, one that set it before is seen below (each looks at the
     other's mark after setting its own). */
  __atomic_add_fetch(&g_closing, 1, __ATOMIC_SEQ_CST);
  int rc = close_game_body(title_id, timeout_ms);
  __atomic_sub_fetch(&g_closing, 1, __ATOMIC_SEQ_CST);
  return rc;
#endif
}

#ifndef PS5TM_HOST_TEST
static int
close_game_body(const char *title_id, unsigned timeout_ms) {
  /* A dump reads the game's own mounts; they go with the game. The PS5 went down with a kernel panic when a game was closed in the middle of a dump
     (16.11.2026). Whoever asks - the page, a switch of games, PS4Mount - is refused while one runs. */
  if(ps5tm_dump_source_busy()) return -1;
  resolve();
  if(!p_sceKernelGetAppInfo) return -1;

  uint64_t start  = ps5tm_mono_ms();
  int      killed = 0;
  for(;;) {
    size_t need = 0;
    void  *buf  = read_proc_table(&need);
    if(!buf) return -1;

    int found = 0;
    for(char *p = buf; p < (char *)buf + need; ) {
      struct kinfo_proc *ki = (struct kinfo_proc *)p;
      if(ki->ki_structsize == 0) break;
      p += ki->ki_structsize;
      if(ki->ki_pid == getpid() || strcmp(ki->ki_comm, "eboot.bin")) continue;

      app_info_t info;
      memset(&info, 0, sizeof(info));
      if(p_sceKernelGetAppInfo(ki->ki_pid, &info) != 0 || info.app_id == 0)
        continue;
      char t[sizeof(info.title_id) + 1];
      memcpy(t, info.title_id, sizeof(info.title_id));
      t[sizeof(info.title_id)] = '\0';
      if(strcmp(t, title_id)) continue;

      found++;
      if(kill(ki->ki_pid, SIGKILL) == 0 && killed++ == 0)
        PS5TM_INFO("game_kill", "Spiel %s wird beendet (eboot.bin, PID %d, "
                   "App-ID 0x%X).", title_id, (int)ki->ki_pid,
                   (unsigned)info.app_id);
    }
    free(buf);

    if(!found) return killed ? 0 : 1;
    if(ps5tm_mono_ms() - start >= timeout_ms) return -1;
    usleep(100 * 1000);
  }
}
#endif


/* Whether that title's eboot.bin is running: the lookup above, touching
   nothing. 1 yes, 0 no, -1 when the kernel cannot be asked. */
int
ps5tm_procmgr_title_running(const char *title_id) {
#ifdef PS5TM_HOST_TEST
  (void)title_id;
  return -1;
#else
  if(!is_game_title_id(title_id) && !ps5tm_is_own_tile(title_id)) return -1;
  resolve();
  if(!p_sceKernelGetAppInfo) return -1;

  size_t need = 0;
  void  *buf  = read_proc_table(&need);
  if(!buf) return -1;

  int found = 0;
  for(char *p = buf; !found && p < (char *)buf + need; ) {
    struct kinfo_proc *ki = (struct kinfo_proc *)p;
    if(ki->ki_structsize == 0) break;
    p += ki->ki_structsize;
    if(strcmp(ki->ki_comm, "eboot.bin")) continue;

    app_info_t info;
    memset(&info, 0, sizeof(info));
    if(p_sceKernelGetAppInfo(ki->ki_pid, &info) != 0 || info.app_id == 0)
      continue;
    char t[sizeof(info.title_id) + 1];
    memcpy(t, info.title_id, sizeof(info.title_id));
    t[sizeof(info.title_id)] = '\0';
    found = !strcmp(t, title_id);
  }
  free(buf);
  return found;
#endif
}


/* Whether any process of that title is alive (an eboot2.bin, a child of a homebrew, ...): the same lookup without the name, for every kind of title id
   (sandboxrest.c). 1 yes, 0 no, -1 when the kernel cannot be asked. */
int
ps5tm_procmgr_title_alive(const char *title_id) {
#ifdef PS5TM_HOST_TEST
  (void)title_id;
  return -1;
#else
  resolve();
  if(!p_sceKernelGetAppInfo) return -1;
  size_t need = 0;
  void  *buf  = read_proc_table(&need);
  if(!buf) return -1;
  int found = 0;
  for(char *p = buf; !found && p < (char *)buf + need; ) {
    struct kinfo_proc *ki = (struct kinfo_proc *)p;
    if(ki->ki_structsize == 0) break;
    p += ki->ki_structsize;
    app_info_t info;
    memset(&info, 0, sizeof(info));
    if(p_sceKernelGetAppInfo(ki->ki_pid, &info) != 0) continue;
    char t[sizeof(info.title_id) + 1];
    memcpy(t, info.title_id, sizeof(info.title_id));
    t[sizeof(info.title_id)] = '\0';
    found = !strcmp(t, title_id);
  }
  free(buf);
  return found;
#endif
}


/* Every game whose eboot.bin runs now, in focus or in the background (the app's tiles are no games): their title ids, at most max. The count, or -1
   when the kernel cannot be asked. The eject without ShadowMountPlus asks it (usbeject.c, 03.12.2026), as ShadowMountPlus asks for its background title. */
int
ps5tm_procmgr_games_running(char (*ids)[16], int max) {
#ifdef PS5TM_HOST_TEST
  (void)ids;
  (void)max;
  return -1;
#else
  if(!ids || max <= 0) return -1;
  resolve();
  if(!p_sceKernelGetAppInfo) return -1;

  size_t need = 0;
  void  *buf  = read_proc_table(&need);
  if(!buf) return -1;

  int n = 0;
  for(char *p = buf; p < (char *)buf + need && n < max; ) {
    struct kinfo_proc *ki = (struct kinfo_proc *)p;
    if(ki->ki_structsize == 0) break;
    p += ki->ki_structsize;
    if(strcmp(ki->ki_comm, "eboot.bin")) continue;

    app_info_t info;
    memset(&info, 0, sizeof(info));
    if(p_sceKernelGetAppInfo(ki->ki_pid, &info) != 0 || info.app_id == 0)
      continue;
    char t[sizeof(info.title_id) + 1];
    memcpy(t, info.title_id, sizeof(info.title_id));
    t[sizeof(info.title_id)] = '\0';
    if(!ps5tm_counts_as_game(t)) continue;
    int seen = 0;
    for(int i = 0; i < n && !seen; i++) seen = !strcmp(ids[i], t);
    if(!seen) snprintf(ids[n++], 16, "%s", t);
  }
  free(buf);
  return n;
#endif
}


int
ps5tm_procmgr_own_tile_running(char *out, size_t out_len) {
  static const char *const ids[] = { PS5TM_TV_TITLE_ID, PS5TM_BROWSER_TITLE_ID, "PPSA86921", "PPSA86922" };
  for(size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); i++)
    if(ps5tm_procmgr_title_running(ids[i]) == 1) {
      if(out && out_len) snprintf(out, out_len, "%s", ids[i]);
      return 1;
    }
  return 0;
}


/* Whether the kernel route above can answer at all. gamestate.c needs to tell
   "that process is not a game" apart from "there is no way to ask", and a
   failed ps5tm_procmgr_game_title() alone means either. */
int
ps5tm_procmgr_appinfo_ready(void) {
#ifdef PS5TM_HOST_TEST
  return 0;
#else
  resolve();
  return p_sceKernelGetAppInfo != NULL;
#endif
}


/* Used to see the console's browser close: it runs as SceNKWebProcess, a
   process of the shell, not an application with its own id (library.c). */
int
ps5tm_procmgr_pid_by_name(const char *name) {
#ifdef PS5TM_HOST_TEST
  (void)name;
  return -1;
#else
  if(!name || !name[0]) return -2;

  /* Failing to read the table at all is -2, not -1: a caller waiting for a
     process to go must not take "could not look" for "gone". */
  size_t need = 0;
  void  *buf  = read_proc_table(&need);
  if(!buf) return -2;

  int pid = -1;
  for(char *p = buf; p < (char *)buf + need; ) {
    struct kinfo_proc *ki = (struct kinfo_proc *)p;
    if(ki->ki_structsize == 0) break;
    p += ki->ki_structsize;
    if(!strcmp(ki->ki_comm, name)) { pid = (int)ki->ki_pid; break; }
  }

  free(buf);
  return pid;
#endif
}


/* 1 when the process `pid` exists and passes the strict test (is_payload: a name ending in ".elf", not mini-syscore.elf, no app id; a renamed payload is not taken here) and is not this app; 0 when it is something else or gone; -1 when the
   process table could not be read. main.c asks this before it signals a pid it was TOLD by a program on a port. */
int
ps5tm_procmgr_pid_is_payload(int pid) {
#ifdef PS5TM_HOST_TEST
  (void)pid;
  return -1;
#else
  if(pid == (int)getpid()) return 0;               /* never this app itself, whatever a stranger on the port names */
  resolve();
  size_t need = 0;
  void  *buf  = read_proc_table(&need);
  if(!buf) return -1;
  int found = 0;
  for(char *p = buf; p < (char *)buf + need; ) {
    struct kinfo_proc *ki = (struct kinfo_proc *)p;
    if(ki->ki_structsize == 0) break;
    p += ki->ki_structsize;
    if((int)ki->ki_pid != pid) continue;
    /* the very tests of the payload list, the app id included: system programs are called *.elf too, and they carry an id
       (review 08.12.2026, K-3: only the name was looked at) */
    app_info_t info;
    memset(&info, 0, sizeof(info));
    if(p_sceKernelGetAppInfo && p_sceKernelGetAppInfo(ki->ki_pid, &info) != 0) memset(&info, 0, sizeof(info));
    found = is_payload(ki->ki_comm, info.app_id, ki->ki_pid);
    break;
  }
  free(buf);
  return found;
#endif
}


int
ps5tm_procmgr_kill(int pid, const char **why) {
  if(why) *why = NULL;

  if(pid <= 1) {
    if(why) *why = "Diese Prozessnummer ist nicht zulässig.";
    return -1;
  }
  if(pid == (int)getpid()) {
    /* Killing ourselves would stop the fan regulation with no way back short
       of resending the payload — refuse and say so plainly. */
    if(why) *why = "Das ist diese App selbst. Nutze stattdessen den "
                   "Automatik-Schalter, um die Regelung abzugeben.";
    return -1;
  }

#ifdef PS5TM_HOST_TEST
  if(why) *why = "Im Testbetrieb nicht möglich.";
  return -1;
#else
  /* Only processes that pass the payload test may be stopped, even if the
     caller hands us an arbitrary pid. */
  ps5tm_process_t list[64];
  unsigned n = ps5tm_procmgr_list(list, 64);
  const char *name = NULL;
  for(unsigned i = 0; i < n; i++)
    if(list[i].pid == pid) { name = list[i].name; break; }

  if(!name) {
    if(why) *why = "Dieser Prozess ist kein Payload oder läuft nicht mehr.";
    return -1;
  }

  if(kill(pid, SIGKILL) != 0) {
    if(why) *why = "Der Prozess ließ sich nicht beenden.";
    return -1;
  }

  /* A crashed payload can stay behind, stopped: the console keeps it, and SIGKILL is accepted without any effect (Home Screen Manager 2.4 on
     23.12.2026; only a restart of the console removed it). "Beendet" would be wrong then. */
  int st = proc_state(pid);
  for(int i = 0; i < 15 && st >= 0 && st != SZOMB; i++) { usleep(100 * 1000); st = proc_state(pid); }
  if(st == SSTOP) {
    PS5TM_WARN("payload_stuck", "Payload %s (PID %d) hängt und ließ sich nicht beenden.", name, pid);
    if(why) *why = "Das Programm hängt und die Konsole gibt es nicht frei. Erst ein Neustart der Konsole beendet es.";
    return -1;
  }

  PS5TM_INFO("payload_killed", "Payload %s (PID %d) beendet.", name, pid);
  return 0;
#endif
}
