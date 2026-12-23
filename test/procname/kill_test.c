/* Host test of ps5tm_procmgr_kill() (src/procmgr.c): what the app says when a payload does not go away (23.12.2026). The process table, kill() and the
   waiting are stand-ins; the code that decides is the console's own, so this is built without PS5TM_HOST_TEST. A payload that hangs for good was seen
   once on a console (FW 12.00) and only a restart removed it, which is why it is acted out here. */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>

#define kill   fake_kill
#define usleep fake_usleep
#include "../../src/procmgr.c"

#undef pthread_create
int ps5tm_thread_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *x) { return pthread_create(t, a, f, x); }
uint64_t ps5tm_mono_ms(void) { return 1000; }
static char g_log[64];
void ps5tm_log(const char *level, const char *code, const char *fmt, ...) { (void)fmt; snprintf(g_log, sizeof g_log, "%s %s", level, code); }

static int g_checks, g_bad;
#define CHECK(c) do { g_checks++; if(!(c)) { g_bad++; printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while(0)

#define TOOL 200
static int g_state;                 /* of the payload; -1: not in the table */
static int g_after, g_then;         /* so many readings after the signal it goes over to the state g_then */
static int g_kill_rc, g_kills, g_kill_pid, g_sig, g_table_fails;
static unsigned g_slept_us;

int fake_usleep(useconds_t us) { g_slept_us += us; return 0; }
int fake_kill(pid_t pid, int sig) { g_kills++; g_kill_pid = (int)pid; g_sig = sig; return g_kill_rc; }

static void
row(struct kinfo_proc *k, int pid, int ppid, const char *name, int state) {
  memset(k, 0, sizeof *k);
  k->ki_structsize = (int)sizeof *k;
  k->ki_pid = pid;
  k->ki_ppid = ppid;
  k->ki_stat = (char)state;
  k->ki_start.tv_sec = pid;
  snprintf(k->ki_comm, sizeof k->ki_comm, "%s", name);
}

int
sysctl(const int *name, unsigned namelen, void *old, size_t *oldlen, const void *newp, size_t newlen) {
  (void)newp; (void)newlen;
  if(namelen != 4 || name[1] != KERN_PROC || name[2] != KERN_PROC_PROC) return -1;
  if(old && g_kills && g_table_fails) return -1;
  if(old && g_kills && g_after > 0 && --g_after == 0) g_state = g_then;
  struct kinfo_proc t[3];
  int n = 0;
  row(&t[n++], 1, 0, "mini-syscore.elf", SSLEEP);
  row(&t[n++], 97, 1, "elfldr.elf", SSLEEP);
  if(g_state >= 0) row(&t[n++], TOOL, 97, "tool.elf", g_state);
  size_t len = (size_t)n * sizeof t[0];
  if(old) {
    if(*oldlen < len) return -1;
    memcpy(old, t, len);
  }
  *oldlen = len;
  return 0;
}

/* The payload is there and runs; after the signal it is in `state`, and `after` readings later in `then`. */
static int
stop(int state, int after, int then, const char **why) {
  g_state = state;
  g_after = after;
  g_then = then;
  g_kills = g_kill_pid = g_sig = 0;
  g_slept_us = 0;
  g_log[0] = 0;
  return ps5tm_procmgr_kill(TOOL, why);
}

int
main(void) {
  const char *why;

  CHECK(stop(SRUN, 1, -1, &why) == 0 && !why);                                     /* gone at once */
  CHECK(g_kills == 1 && g_kill_pid == TOOL && g_sig == SIGKILL && g_slept_us == 0);
  CHECK(!strcmp(g_log, "INFO payload_killed"));
  CHECK(stop(SRUN, 1, SZOMB, &why) == 0 && !why && g_slept_us == 0);               /* over, only not collected yet */
  CHECK(stop(SSTOP, 6, -1, &why) == 0 && !why && g_slept_us == 500000);            /* stopped, but it goes after half a second */

  CHECK(stop(SSTOP, 0, 0, &why) == -1);                                            /* it hangs: the console keeps it */
  CHECK(why && strstr(why, "hängt") && strstr(why, "Neustart der Konsole"));
  CHECK(g_kills == 1 && g_slept_us == 1500000);                                    /* asked once, waited a second and a half, no longer */
  CHECK(!strcmp(g_log, "WARN payload_stuck"));

  g_table_fails = 1;                                                               /* the table cannot be read afterwards: no wrong alarm */
  CHECK(stop(SSTOP, 0, 0, &why) == 0 && !why);
  g_table_fails = 0;

  g_kill_rc = -1;
  CHECK(stop(SRUN, 0, 0, &why) == -1 && why && strstr(why, "ließ sich nicht beenden") && g_slept_us == 0);
  g_kill_rc = 0;

  g_state = -1;                                                                    /* never a process that is no payload, nor this app */
  g_kills = 0;
  CHECK(ps5tm_procmgr_kill(TOOL, &why) == -1 && why && g_kills == 0);
  CHECK(ps5tm_procmgr_kill(1, &why) == -1 && why && g_kills == 0);
  CHECK(ps5tm_procmgr_kill((int)getpid(), &why) == -1 && why && g_kills == 0);

  printf("%d checks, %d failed\n", g_checks, g_bad);
  return g_bad != 0;
}
