/* Host test of src/drivetemp.c: the temperature of a USB drive through SCSI LOG SENSE (02.12.2026). Needs gcc/clang and pthreads on Linux/WSL.
   The command itself (ioctl CAMIOCOMMAND) cannot run here; a hook stands in for it. */
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "ps5tm.h"

#define WHY_N 128

/* ps5tm.h routes pthread_create through the app's wrapper (a stack size for every thread); here the plain call */
#undef pthread_create
int ps5tm_thread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start)(void *), void *arg) { return pthread_create(thread, attr, start, arg); }
#define pthread_create(t, a, f, x) ps5tm_thread_create((t), (a), (f), (x))

extern int (*ps5tm_drivetemp_test_hook)(int da, int *temp);
extern int (*ps5tm_drivetemp_m2_test_hook)(uint8_t *buf, int *err);

/* ---- what drivetemp.c asks of the rest of the app */
static atomic_int g_settling;           /* the eject of /mnt/usb0 is under way */
static atomic_int g_blocked;            /* the last eject did not come back */
static atomic_ullong g_now;             /* the monotonic clock, set by the test */
static atomic_int g_settle_from;        /* > 0: the eject of /mnt/usb0 begins with this ask of "settling?" (counted from when the test sets it) */
static atomic_int g_settle_asks;
int
ps5tm_usbeject_settling(const char *path) {
  if(!path || strncmp(path, "/mnt/usb0", 9)) return 0;
  if(atomic_load(&g_settle_from) && atomic_fetch_add(&g_settle_asks, 1) + 1 >= atomic_load(&g_settle_from)) return 1;
  return atomic_load(&g_settling);
}
#define SZ 64000000000ull                /* the size of the drive's file system */
static atomic_int g_quiet;               /* some USB drive is being ejected, or was a moment ago */
int  ps5tm_usbeject_active(void) { return atomic_load(&g_settling); }
int  ps5tm_usbeject_quiet(void) { return atomic_load(&g_settling) || atomic_load(&g_quiet); }
int  ps5tm_usbeject_blocked(void) { return atomic_load(&g_blocked); }
uint64_t ps5tm_mono_ms(void) { return atomic_load(&g_now); }
static atomic_int g_warns;
void ps5tm_log(const char *level, const char *code, const char *fmt, ...) {
  (void)fmt;
  if(!strcmp(level, "WARN") && !strcmp(code, "drive_temp_timeout")) atomic_fetch_add(&g_warns, 1);
}
extern int ps5tm_drivetemp_test_hung;

/* the clock moves on by itself (for ps5tm_drivetemp_wait_quiet, which sleeps) */
static atomic_int g_tick;
static void *
ticker(void *arg) {
  (void)arg;
  while(atomic_load(&g_tick)) { atomic_fetch_add(&g_now, 10); usleep(1000); }   /* about ten times as fast as the real clock */
  return NULL;
}

static int g_fail, g_n;
#define CHECK(c) do { g_n++; if(!(c)) { g_fail++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while(0)

/* ---- the hook: counts the commands and answers what the test says */
static atomic_int g_cmds;
static atomic_int g_answer = PS5TM_DT_OK;
static atomic_int g_temp = 37;
static atomic_int g_hold;               /* the command waits while this is 1 */
static atomic_int g_in_cmd;             /* a command is inside the hook */
static int
hook(int da, int *temp) {
  (void)da;
  atomic_fetch_add(&g_cmds, 1);
  atomic_store(&g_in_cmd, 1);
  while(atomic_load(&g_hold)) usleep(1000);
  atomic_store(&g_in_cmd, 0);
  *temp = atomic_load(&g_temp);
  return atomic_load(&g_answer);
}

static void *
ask_usb0(void *arg) {
  int *out = arg;
  int t = 0;
  out[0] = ps5tm_drivetemp_read("/mnt/usb0", 0, SZ, &t, NULL, 0);
  out[1] = t;
  return NULL;
}

/* ---- the M.2 control node: what the test says it returns */
static atomic_int g_m2_cmds;
static atomic_int g_m2_err;             /* != 0: the read fails with this errno */
static atomic_int g_m2_kelvin = 329;
static atomic_int g_m2_hold;
static atomic_int g_m2_in;
static int
m2_hook(uint8_t *buf, int *err) {
  atomic_fetch_add(&g_m2_cmds, 1);
  atomic_store(&g_m2_in, 1);
  while(atomic_load(&g_m2_hold)) usleep(500);
  atomic_store(&g_m2_in, 0);
  if(atomic_load(&g_m2_err)) { *err = atomic_load(&g_m2_err); return -1; }
  int k = atomic_load(&g_m2_kelvin);
  buf[0] = (uint8_t)(k & 0xFF);
  buf[1] = (uint8_t)(k >> 8);
  static const uint8_t rest[14] = {0x75, 0x01, 0x7F, 0x01, 0x75, 0x01, 0x7F, 0x01, 0x71, 0x01, 0x01, 0, 0, 0};   /* what the Slim returned (02.12.2026) */
  memcpy(buf + 2, rest, sizeof(rest));
  return 0;
}

static void *
ask_m2(void *arg) {
  int *r = arg;
  int t = 0;
  r[0] = ps5tm_drivetemp_read_m2(&t, NULL, 0);
  r[1] = t;
  return NULL;
}

int
main(void) {
  /* ---- the page LOG SENSE returns */
  uint8_t pg[64];
  memset(pg, 0, sizeof(pg));
  pg[0] = 0x0D; pg[3] = 0x06; pg[7] = 0x02; pg[9] = 41;
  CHECK(ps5tm_drivetemp_parse_page(pg, 64) == 41);
  pg[0] = 0x4D;                                            /* page code with the page-saved bit: the code is the low six bits */
  CHECK(ps5tm_drivetemp_parse_page(pg, 64) == 41);
  pg[0] = 0x0E;
  CHECK(ps5tm_drivetemp_parse_page(pg, 64) == -1);         /* another page */
  pg[0] = 0x0D; pg[9] = 0xFF;
  CHECK(ps5tm_drivetemp_parse_page(pg, 64) == -2);         /* the drive has no reading */
  pg[9] = 0;
  CHECK(ps5tm_drivetemp_parse_page(pg, 64) == -3);         /* a bridge's filler */
  pg[9] = 121;
  CHECK(ps5tm_drivetemp_parse_page(pg, 64) == -3);
  pg[9] = 120;
  CHECK(ps5tm_drivetemp_parse_page(pg, 64) == 120);
  pg[9] = 41; pg[5] = 1;
  CHECK(ps5tm_drivetemp_parse_page(pg, 64) == -1);         /* not the temperature parameter */
  pg[5] = 0; pg[7] = 1;
  CHECK(ps5tm_drivetemp_parse_page(pg, 64) == -1);         /* the value is shorter than the two bytes */
  pg[7] = 2; pg[3] = 5;
  CHECK(ps5tm_drivetemp_parse_page(pg, 64) == -1);         /* the page does not hold the whole parameter */
  pg[3] = 0xF0;
  CHECK(ps5tm_drivetemp_parse_page(pg, 64) == -1);         /* it claims more than was returned */
  pg[3] = 6;
  CHECK(ps5tm_drivetemp_parse_page(pg, 9) == -1);          /* too short */
  CHECK(ps5tm_drivetemp_parse_page(NULL, 64) == -1);

  /* ---- SMART READ DATA */
  uint8_t sm[512];
  memset(sm, 0, sizeof(sm));
  sm[0] = 0x10;
  uint8_t *at = sm + 2;
  at[0] = 5;   at[3] = 100; at[5] = 0;                       /* reallocated sectors: raw 0 */
  at += 12;
  at[0] = 190; at[3] = 70;  at[5] = 33;                      /* airflow temperature 33 */
  at += 12;
  at[0] = 194; at[3] = 65;  at[5] = 35; at[6] = 0x1C;        /* temperature 35 (the raw value's upper bytes hold min/max in many drives) */
  unsigned sum = 0;
  for(int i = 0; i < 511; i++) sum += sm[i];
  sm[511] = (uint8_t)(0x100 - (sum & 0xFF));
  CHECK(ps5tm_drivetemp_parse_smart(sm, 512) == 35);         /* 194 first */
  sm[2 + 24] = 0; sm[511] = (uint8_t)(sm[511] + 194);        /* attribute 194 gone: the sum still holds */
  CHECK(ps5tm_drivetemp_parse_smart(sm, 512) == 33);         /* then 190 */
  sm[2 + 12] = 0; sm[511] = (uint8_t)(sm[511] + 190);
  CHECK(ps5tm_drivetemp_parse_smart(sm, 512) == -2);         /* no temperature attribute */
  sm[2 + 12] = 231; sm[2 + 12 + 5] = 0; sm[511] = (uint8_t)(sm[511] - 231 + 33);   /* id 231 in, its raw value 33 out */
  CHECK(ps5tm_drivetemp_parse_smart(sm, 512) == -3);         /* an attribute with filler */
  sm[100] ^= 1;
  CHECK(ps5tm_drivetemp_parse_smart(sm, 512) == -1);         /* the checksum does not hold: not a SMART page */
  CHECK(ps5tm_drivetemp_parse_smart(sm, 511) == -1);
  CHECK(ps5tm_drivetemp_parse_smart(NULL, 512) == -1);

  /* ---- the additional sense code: fixed format bytes 12 and 13 (when byte 7 says they are there), descriptor format bytes 2 and 3 */
  uint8_t fx[18] = {0x70, 0, 0x05, 0, 0, 0, 0, 10, 0, 0, 0, 0, 0x20, 0x00};
  CHECK(ps5tm_drivetemp_sense_asc(fx, sizeof(fx)) == 0x2000);
  fx[12] = 0x24; fx[13] = 0x01;
  CHECK(ps5tm_drivetemp_sense_asc(fx, sizeof(fx)) == 0x2401);
  fx[7] = 5;                                                 /* the additional length stops before the qualifier */
  CHECK(ps5tm_drivetemp_sense_asc(fx, sizeof(fx)) == 0x2400);
  fx[7] = 4;                                                 /* and before the code */
  CHECK(ps5tm_drivetemp_sense_asc(fx, sizeof(fx)) == -1);
  CHECK(ps5tm_drivetemp_sense_asc(fx, 13) == -1);
  uint8_t dx[8] = {0x72, 0x05, 0x24, 0x00};
  CHECK(ps5tm_drivetemp_sense_asc(dx, sizeof(dx)) == 0x2400);
  CHECK(ps5tm_drivetemp_sense_asc(NULL, 18) == -1);

  /* ---- the sense key */
  uint8_t fixed[18] = {0x70, 0, 0x05, 0};
  CHECK(ps5tm_drivetemp_sense_key(fixed, sizeof(fixed)) == 5);
  fixed[0] = 0xF0;                                         /* the valid bit does not matter */
  CHECK(ps5tm_drivetemp_sense_key(fixed, sizeof(fixed)) == 5);
  fixed[0] = 0x71; fixed[2] = 0x2B;                        /* the upper bits of byte 2 are flags */
  CHECK(ps5tm_drivetemp_sense_key(fixed, sizeof(fixed)) == 0x0B);
  uint8_t desc[8] = {0x72, 0x05, 0x20, 0x00};
  CHECK(ps5tm_drivetemp_sense_key(desc, sizeof(desc)) == 5);
  desc[0] = 0x73; desc[1] = 0xF3;
  CHECK(ps5tm_drivetemp_sense_key(desc, sizeof(desc)) == 3);
  uint8_t odd[4] = {0x55, 1, 2, 3};
  CHECK(ps5tm_drivetemp_sense_key(odd, sizeof(odd)) == -1);
  CHECK(ps5tm_drivetemp_sense_key(fixed, 2) == -1);
  CHECK(ps5tm_drivetemp_sense_key(NULL, 18) == -1);

  /* ---- the read: the memory, the refusals */
  ps5tm_drivetemp_test_hook = hook;
  atomic_store(&g_now, 100000);
  int t = 0;
  CHECK(ps5tm_drivetemp_read("/user", 0, SZ, &t, NULL, 0) == PS5TM_DT_FAILED);        /* not a removable drive: not asked */
  CHECK(ps5tm_drivetemp_read("/mnt/ext1", 0, SZ, &t, NULL, 0) == PS5TM_DT_FAILED);    /* the M.2 expansion is no CAM drive: it has its own reader */
  CHECK(ps5tm_drivetemp_read("/mnt/usb0", -1, SZ, &t, NULL, 0) == PS5TM_DT_FAILED);
  CHECK(ps5tm_drivetemp_read("/mnt/usb0", 99, SZ, &t, NULL, 0) == PS5TM_DT_FAILED);
  CHECK(atomic_load(&g_cmds) == 0);

  CHECK(ps5tm_drivetemp_read("/mnt/usb0", 0, SZ, &t, NULL, 0) == PS5TM_DT_OK && t == 37);
  CHECK(atomic_load(&g_cmds) == 1);
  atomic_store(&g_temp, 44);
  atomic_store(&g_now, 100000 + 19000);
  t = 0;
  CHECK(ps5tm_drivetemp_read("/mnt/usb0", 0, SZ, &t, NULL, 0) == PS5TM_DT_OK && t == 37);   /* within 20 s: remembered, no command */
  CHECK(atomic_load(&g_cmds) == 1);
  atomic_store(&g_now, 100000 + 21000);
  CHECK(ps5tm_drivetemp_read("/mnt/usb0", 0, SZ, &t, NULL, 0) == PS5TM_DT_OK && t == 44);   /* after 20 s: asked again */
  CHECK(atomic_load(&g_cmds) == 2);
  CHECK(ps5tm_drivetemp_read("/mnt/usb0", 1, SZ, &t, NULL, 0) == PS5TM_DT_OK && t == 44);   /* another device on the same mount: asked afresh */
  CHECK(atomic_load(&g_cmds) == 3);

  /* a drive that does not report: remembered for half an hour */
  atomic_store(&g_answer, PS5TM_DT_UNSUPPORTED);
  CHECK(ps5tm_drivetemp_read("/mnt/usb1", 2, SZ, &t, NULL, 0) == PS5TM_DT_UNSUPPORTED);
  CHECK(atomic_load(&g_cmds) == 4);
  atomic_store(&g_now, 100000 + 21000 + 1700000);
  CHECK(ps5tm_drivetemp_read("/mnt/usb1", 2, SZ, &t, NULL, 0) == PS5TM_DT_UNSUPPORTED);
  CHECK(atomic_load(&g_cmds) == 4);
  atomic_store(&g_now, 100000 + 21000 + 1801000);
  CHECK(ps5tm_drivetemp_read("/mnt/usb1", 2, SZ, &t, NULL, 0) == PS5TM_DT_UNSUPPORTED);
  CHECK(atomic_load(&g_cmds) == 5);

  /* a failure: asked again after a minute, not at once */
  atomic_store(&g_answer, PS5TM_DT_FAILED);
  atomic_store(&g_now, 2000000);
  CHECK(ps5tm_drivetemp_read("/mnt/ext0", 3, SZ, &t, NULL, 0) == PS5TM_DT_FAILED);
  CHECK(atomic_load(&g_cmds) == 6);
  atomic_store(&g_now, 2000000 + 59000);
  CHECK(ps5tm_drivetemp_read("/mnt/ext0", 3, SZ, &t, NULL, 0) == PS5TM_DT_FAILED);
  CHECK(atomic_load(&g_cmds) == 6);
  atomic_store(&g_now, 2000000 + 61000);
  atomic_store(&g_answer, PS5TM_DT_OK);
  CHECK(ps5tm_drivetemp_read("/mnt/ext0", 3, SZ, &t, NULL, 0) == PS5TM_DT_OK);
  CHECK(atomic_load(&g_cmds) == 7);

  /* ---- an eject: the drive is not touched, and what was remembered is dropped */
  int before = atomic_load(&g_cmds);
  atomic_store(&g_settling, 1);
  CHECK(ps5tm_drivetemp_read("/mnt/usb0", 1, SZ, &t, NULL, 0) == PS5TM_DT_EJECT);
  CHECK(atomic_load(&g_cmds) == before);
  atomic_store(&g_settling, 0);
  CHECK(ps5tm_drivetemp_read("/mnt/usb0", 1, SZ, &t, NULL, 0) == PS5TM_DT_OK);        /* the memory was dropped: a command */
  CHECK(atomic_load(&g_cmds) == before + 1);
  atomic_store(&g_blocked, 1);                                           /* the last eject did not come back: nothing is asked, and it says so */
  CHECK(ps5tm_drivetemp_read("/mnt/usb1", 2, SZ, &t, NULL, 0) == PS5TM_DT_BLOCKED);
  CHECK(atomic_load(&g_cmds) == before + 1);
  atomic_store(&g_blocked, 0);

  /* ---- another drive on the same mount and the same da (pulled and another put in while no page asked): not the answer of the one before (03.12.2026) */
  atomic_store(&g_now, 3000000);
  atomic_store(&g_temp, 30);
  CHECK(ps5tm_drivetemp_read("/mnt/usb2", 4, SZ, &t, NULL, 0) == PS5TM_DT_OK && t == 30);
  before = atomic_load(&g_cmds);
  atomic_store(&g_temp, 51);
  CHECK(ps5tm_drivetemp_read("/mnt/usb2", 4, SZ, &t, NULL, 0) == PS5TM_DT_OK && t == 30);          /* the same drive: remembered */
  CHECK(atomic_load(&g_cmds) == before);
  CHECK(ps5tm_drivetemp_read("/mnt/usb2", 4, SZ / 2, &t, NULL, 0) == PS5TM_DT_OK && t == 51);      /* another size: asked afresh */
  CHECK(atomic_load(&g_cmds) == before + 1);

  /* ---- an eject that begins after the reader got through the gate: no command, and nothing remembered (03.12.2026) */
  atomic_store(&g_now, 4000000);
  before = atomic_load(&g_cmds);
  atomic_store(&g_settle_asks, 0);
  atomic_store(&g_settle_from, 3);                                       /* asked 1. by the read, 2. by the gate, 3. before the command */
  CHECK(ps5tm_drivetemp_read("/mnt/usb0", 6, SZ, &t, NULL, 0) == PS5TM_DT_EJECT);
  CHECK(atomic_load(&g_cmds) == before);
  atomic_store(&g_settle_from, 0);
  CHECK(ps5tm_drivetemp_read("/mnt/usb0", 6, SZ, &t, NULL, 0) == PS5TM_DT_OK);                     /* asked afresh once it is over */
  CHECK(atomic_load(&g_cmds) == before + 1);

  /* ---- a command under way: a second asker for another drive gets "under way" and no command; an eject waits for the gate */
  atomic_store(&g_now, 9000000);
  atomic_store(&g_hold, 1);
  int res[2] = {-1, 0};
  pthread_t th;
  int base = atomic_load(&g_cmds);
  CHECK(pthread_create(&th, NULL, ask_usb0, res) == 0);
  for(int i = 0; i < 2000 && !atomic_load(&g_in_cmd); i++) usleep(1000);
  CHECK(atomic_load(&g_in_cmd) == 1);
  CHECK(ps5tm_drivetemp_read("/mnt/usb1", 5, SZ, &t, NULL, 0) == PS5TM_DT_PENDING);
  CHECK(atomic_load(&g_cmds) == base + 1);
  int per[9], any = 0;
  ps5tm_drive_counts(per, &any);
  CHECK(per[0] == 1 && any == 0);                                        /* the command is counted on its drive */
  CHECK(ps5tm_drive_wait_idle("/mnt/usb0", 30) == -1);                   /* an eject would still have to wait */
  atomic_store(&g_hold, 0);
  pthread_join(th, NULL);
  CHECK(res[0] == PS5TM_DT_OK);
  ps5tm_drive_counts(per, &any);
  CHECK(per[0] == 0);                                                    /* and let go when it ended */
  CHECK(ps5tm_drive_wait_idle("/mnt/usb0", 30) == 0);

  /* ---- the eject of ANOTHER drive: no command to any drive (they share the USB stack), what is remembered is still shown, and it stays remembered (03.12.2026) */
  atomic_store(&g_now, 10000000);
  atomic_store(&g_temp, 40);
  CHECK(ps5tm_drivetemp_read("/mnt/usb3", 7, SZ, &t, NULL, 0) == PS5TM_DT_OK && t == 40);
  before = atomic_load(&g_cmds);
  atomic_store(&g_quiet, 1);
  CHECK(ps5tm_drivetemp_read("/mnt/usb3", 7, SZ, &t, NULL, 0) == PS5TM_DT_OK && t == 40);          /* remembered: shown, no command */
  CHECK(ps5tm_drivetemp_read("/mnt/usb4", 8, SZ, &t, NULL, 0) == PS5TM_DT_EJECT);                  /* nothing remembered: not asked */
  atomic_store(&g_now, 10000000 + 21000);
  CHECK(ps5tm_drivetemp_read("/mnt/usb3", 7, SZ, &t, NULL, 0) == PS5TM_DT_EJECT);                  /* expired: not asked either */
  CHECK(atomic_load(&g_cmds) == before);
  atomic_store(&g_quiet, 0);
  CHECK(ps5tm_drivetemp_read("/mnt/usb3", 7, SZ, &t, NULL, 0) == PS5TM_DT_OK);                     /* asked once the quiet time is over */
  CHECK(atomic_load(&g_cmds) == before + 1);

  /* ---- a command that ran into its time limit: the drive is left alone for half an hour, and the log says it once */
  atomic_store(&g_now, 11000000);
  atomic_store(&g_answer, PS5TM_DT_FAILED);
  ps5tm_drivetemp_test_hung = 1;
  before = atomic_load(&g_cmds);
  CHECK(ps5tm_drivetemp_read("/mnt/usb5", 9, SZ, &t, NULL, 0) == PS5TM_DT_FAILED);
  CHECK(atomic_load(&g_cmds) == before + 1 && atomic_load(&g_warns) == 1);
  atomic_store(&g_now, 11000000 + 61000);
  CHECK(ps5tm_drivetemp_read("/mnt/usb5", 9, SZ, &t, NULL, 0) == PS5TM_DT_FAILED);                 /* after a minute: still remembered */
  atomic_store(&g_now, 11000000 + 1700000);
  CHECK(ps5tm_drivetemp_read("/mnt/usb5", 9, SZ, &t, NULL, 0) == PS5TM_DT_FAILED);
  CHECK(atomic_load(&g_cmds) == before + 1);
  atomic_store(&g_now, 11000000 + 1801000);
  CHECK(ps5tm_drivetemp_read("/mnt/usb5", 9, SZ, &t, NULL, 0) == PS5TM_DT_FAILED);                 /* asked again after the half hour */
  CHECK(atomic_load(&g_cmds) == before + 2 && atomic_load(&g_warns) == 1);                         /* the same drive again: no second line */
  ps5tm_drivetemp_test_hung = 0;
  atomic_store(&g_answer, PS5TM_DT_OK);

  /* ---- the eject waits until the drives have been left alone for a while: gap after the last command, twice that after one that hung */
  atomic_store(&g_now, 12000000);
  CHECK(ps5tm_drivetemp_read("/mnt/usb6", 10, SZ, &t, NULL, 0) == PS5TM_DT_OK);                    /* the last command ends at 12000000 */
  int ago = 0;
  atomic_store(&g_now, 12000000 + 9000);
  CHECK(ps5tm_drivetemp_wait_quiet(5000, 12000, &ago) == 0 && ago == 9);                          /* 9 s ago: nothing to wait for */
  atomic_store(&g_now, 12000000 + 120000);
  CHECK(ps5tm_drivetemp_wait_quiet(5000, 12000, &ago) == 0 && ago == -1);                         /* two minutes ago: not even named */
  atomic_store(&g_now, 12000000 + 1000);
  pthread_t tk;
  atomic_store(&g_tick, 1);
  CHECK(pthread_create(&tk, NULL, ticker, NULL) == 0);
  int w = ps5tm_drivetemp_wait_quiet(5000, 12000, &ago);
  CHECK(w >= 4000 && w <= 5500);                                                                  /* 1 s ago: waits the 4 s left */
  atomic_store(&g_now, 12000000 + 1000);
  CHECK(ps5tm_drivetemp_wait_quiet(5000, 2000, &ago) == -1);                                      /* not enough time: refused */
  atomic_store(&g_tick, 0);
  pthread_join(tk, NULL);
  atomic_store(&g_now, 13000000);
  atomic_store(&g_answer, PS5TM_DT_FAILED);
  ps5tm_drivetemp_test_hung = 1;
  CHECK(ps5tm_drivetemp_read("/mnt/usb7", 11, SZ, &t, NULL, 0) == PS5TM_DT_FAILED);                /* hung, ends at 13000000 */
  ps5tm_drivetemp_test_hung = 0;
  atomic_store(&g_answer, PS5TM_DT_OK);
  atomic_store(&g_now, 13000000 + 6000);
  atomic_store(&g_tick, 1);
  CHECK(pthread_create(&tk, NULL, ticker, NULL) == 0);
  w = ps5tm_drivetemp_wait_quiet(5000, 12000, &ago);
  CHECK(w >= 4000 && w <= 5500);                                                                  /* 10 s after one that hung: 4 s left */
  atomic_store(&g_tick, 0);
  pthread_join(tk, NULL);

  /* ---- the M.2 expansion: the 16 bytes of /dev/m2.ctl, the first 16-bit word is Kelvin */
  static const uint8_t slim[16] = {0x49, 0x01, 0x75, 0x01, 0x7F, 0x01, 0x75, 0x01, 0x7F, 0x01, 0x71, 0x01, 0x01, 0, 0, 0};   /* as the Slim returned it */
  CHECK(ps5tm_drivetemp_parse_m2(slim, 16) == 56);                       /* 329 K */
  uint8_t m2b[16];
  memcpy(m2b, slim, sizeof(m2b));
  m2b[0] = 0x12; m2b[1] = 0x01;                                           /* 274 K: the lowest accepted, 1 degree */
  CHECK(ps5tm_drivetemp_parse_m2(m2b, 16) == 1);
  m2b[0] = 0x11; m2b[1] = 0x01;                                           /* 273 K = 0 degrees: not a reading */
  CHECK(ps5tm_drivetemp_parse_m2(m2b, 16) == -3);
  m2b[0] = 0x89; m2b[1] = 0x01;                                           /* 393 K = 120 degrees: the highest accepted */
  CHECK(ps5tm_drivetemp_parse_m2(m2b, 16) == 120);
  m2b[0] = 0x8A; m2b[1] = 0x01;
  CHECK(ps5tm_drivetemp_parse_m2(m2b, 16) == -3);
  m2b[0] = 0; m2b[1] = 0;
  CHECK(ps5tm_drivetemp_parse_m2(m2b, 16) == -2);                         /* 0 K: no reading */
  m2b[0] = 0xFF; m2b[1] = 0xFF;
  CHECK(ps5tm_drivetemp_parse_m2(m2b, 16) == -3);
  CHECK(ps5tm_drivetemp_parse_m2(slim, 15) == -1);                        /* short */
  CHECK(ps5tm_drivetemp_parse_m2(NULL, 16) == -1);

  char why[WHY_N];
  ps5tm_drivetemp_m2_test_hook = m2_hook;
  atomic_store(&g_now, 20000000);
  t = 0;
  CHECK(ps5tm_drivetemp_read_m2(&t, why, sizeof(why)) == PS5TM_DT_OK && t == 56 && !strcmp(why, "m2_ctl"));
  CHECK(atomic_load(&g_m2_cmds) == 1);
  atomic_store(&g_m2_kelvin, 335);
  atomic_store(&g_now, 20000000 + 9000);
  t = 0;
  CHECK(ps5tm_drivetemp_read_m2(&t, NULL, 0) == PS5TM_DT_OK && t == 56);  /* within 10 s: remembered, no read */
  CHECK(atomic_load(&g_m2_cmds) == 1);
  atomic_store(&g_now, 20000000 + 11000);
  CHECK(ps5tm_drivetemp_read_m2(&t, NULL, 0) == PS5TM_DT_OK && t == 62);  /* after 10 s: read again */
  CHECK(atomic_load(&g_m2_cmds) == 2);
  CHECK(ps5tm_drivetemp_read_m2(NULL, NULL, 0) == PS5TM_DT_OK);           /* no place for the value: still fine */

  /* a node that is not there or refuses (another firmware): half an hour */
  atomic_store(&g_m2_err, 1);                                             /* EPERM */
  atomic_store(&g_now, 20000000 + 25000);
  CHECK(ps5tm_drivetemp_read_m2(&t, why, sizeof(why)) == PS5TM_DT_UNSUPPORTED && strstr(why, "errno 1") != NULL);
  int c = atomic_load(&g_m2_cmds);
  atomic_store(&g_now, 20000000 + 25000 + 1700000);
  CHECK(ps5tm_drivetemp_read_m2(&t, NULL, 0) == PS5TM_DT_UNSUPPORTED);
  CHECK(atomic_load(&g_m2_cmds) == c);
  atomic_store(&g_m2_err, 0);
  atomic_store(&g_now, 20000000 + 25000 + 1801000);
  CHECK(ps5tm_drivetemp_read_m2(&t, NULL, 0) == PS5TM_DT_OK && t == 62);  /* asked again after the half hour */

  /* any other failure: one minute */
  atomic_store(&g_m2_err, 5);                                             /* EIO */
  atomic_store(&g_now, 30000000);
  CHECK(ps5tm_drivetemp_read_m2(&t, why, sizeof(why)) == PS5TM_DT_FAILED && strstr(why, "errno 5") != NULL);
  c = atomic_load(&g_m2_cmds);
  atomic_store(&g_now, 30000000 + 59000);
  CHECK(ps5tm_drivetemp_read_m2(&t, NULL, 0) == PS5TM_DT_FAILED);
  CHECK(atomic_load(&g_m2_cmds) == c);
  atomic_store(&g_m2_err, 0);
  atomic_store(&g_now, 30000000 + 61000);
  CHECK(ps5tm_drivetemp_read_m2(&t, NULL, 0) == PS5TM_DT_OK);

  /* an answer that is no temperature (0 K): a failure that names the bytes */
  atomic_store(&g_m2_kelvin, 0);
  atomic_store(&g_now, 40000000);
  CHECK(ps5tm_drivetemp_read_m2(&t, why, sizeof(why)) == PS5TM_DT_FAILED && strstr(why, "not a temperature") != NULL);
  atomic_store(&g_m2_kelvin, 329);

  /* a read under way: a second asker gets "under way" and no second read */
  atomic_store(&g_now, 50000000);
  atomic_store(&g_m2_hold, 1);
  int m2res[2] = {-1, 0};
  pthread_t m2th;
  c = atomic_load(&g_m2_cmds);
  CHECK(pthread_create(&m2th, NULL, ask_m2, m2res) == 0);
  for(int i = 0; i < 2000 && !atomic_load(&g_m2_in); i++) usleep(1000);
  CHECK(atomic_load(&g_m2_in) == 1);
  CHECK(ps5tm_drivetemp_read_m2(&t, NULL, 0) == PS5TM_DT_PENDING);
  CHECK(atomic_load(&g_m2_cmds) == c + 1);
  atomic_store(&g_m2_hold, 0);
  pthread_join(m2th, NULL);
  CHECK(m2res[0] == PS5TM_DT_OK && m2res[1] == 56);

  printf("drivetemp: %d checks, %d failed\n", g_n, g_fail);
  return g_fail ? 1 : 0;
}
