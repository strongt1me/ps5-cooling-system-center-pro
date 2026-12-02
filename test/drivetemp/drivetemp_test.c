/* Host test of src/drivetemp.c: the temperature of a USB drive through SCSI LOG SENSE (02.12.2026). Needs gcc/clang and pthreads on Linux/WSL.
   The command itself (ioctl CAMIOCOMMAND) cannot run here; a hook stands in for it. */
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "ps5tm.h"

/* ps5tm.h routes pthread_create through the app's wrapper (a stack size for every thread); here the plain call */
#undef pthread_create
int ps5tm_thread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start)(void *), void *arg) { return pthread_create(thread, attr, start, arg); }
#define pthread_create(t, a, f, x) ps5tm_thread_create((t), (a), (f), (x))

extern int (*ps5tm_drivetemp_test_hook)(int da, int *temp);

/* ---- what drivetemp.c asks of the rest of the app */
static atomic_int g_settling;           /* the eject of /mnt/usb0 is under way */
static atomic_int g_blocked;            /* the last eject did not come back */
static atomic_ullong g_now;             /* the monotonic clock, set by the test */
int  ps5tm_usbeject_settling(const char *path) { return atomic_load(&g_settling) && path && !strncmp(path, "/mnt/usb0", 9); }
int  ps5tm_usbeject_active(void) { return atomic_load(&g_settling); }
int  ps5tm_usbeject_blocked(void) { return atomic_load(&g_blocked); }
uint64_t ps5tm_mono_ms(void) { return atomic_load(&g_now); }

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
  out[0] = ps5tm_drivetemp_read("/mnt/usb0", 0, &t, NULL, 0);
  out[1] = t;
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
  CHECK(ps5tm_drivetemp_read("/user", 0, &t, NULL, 0) == PS5TM_DT_FAILED);        /* not a removable drive: not asked */
  CHECK(ps5tm_drivetemp_read("/mnt/ext1", 0, &t, NULL, 0) == PS5TM_DT_FAILED);    /* the M.2 expansion is not asked either */
  CHECK(ps5tm_drivetemp_read("/mnt/usb0", -1, &t, NULL, 0) == PS5TM_DT_FAILED);
  CHECK(ps5tm_drivetemp_read("/mnt/usb0", 99, &t, NULL, 0) == PS5TM_DT_FAILED);
  CHECK(atomic_load(&g_cmds) == 0);

  CHECK(ps5tm_drivetemp_read("/mnt/usb0", 0, &t, NULL, 0) == PS5TM_DT_OK && t == 37);
  CHECK(atomic_load(&g_cmds) == 1);
  atomic_store(&g_temp, 44);
  atomic_store(&g_now, 100000 + 19000);
  t = 0;
  CHECK(ps5tm_drivetemp_read("/mnt/usb0", 0, &t, NULL, 0) == PS5TM_DT_OK && t == 37);   /* within 20 s: remembered, no command */
  CHECK(atomic_load(&g_cmds) == 1);
  atomic_store(&g_now, 100000 + 21000);
  CHECK(ps5tm_drivetemp_read("/mnt/usb0", 0, &t, NULL, 0) == PS5TM_DT_OK && t == 44);   /* after 20 s: asked again */
  CHECK(atomic_load(&g_cmds) == 2);
  CHECK(ps5tm_drivetemp_read("/mnt/usb0", 1, &t, NULL, 0) == PS5TM_DT_OK && t == 44);   /* another device on the same mount: asked afresh */
  CHECK(atomic_load(&g_cmds) == 3);

  /* a drive that does not report: remembered for half an hour */
  atomic_store(&g_answer, PS5TM_DT_UNSUPPORTED);
  CHECK(ps5tm_drivetemp_read("/mnt/usb1", 2, &t, NULL, 0) == PS5TM_DT_UNSUPPORTED);
  CHECK(atomic_load(&g_cmds) == 4);
  atomic_store(&g_now, 100000 + 21000 + 1700000);
  CHECK(ps5tm_drivetemp_read("/mnt/usb1", 2, &t, NULL, 0) == PS5TM_DT_UNSUPPORTED);
  CHECK(atomic_load(&g_cmds) == 4);
  atomic_store(&g_now, 100000 + 21000 + 1801000);
  CHECK(ps5tm_drivetemp_read("/mnt/usb1", 2, &t, NULL, 0) == PS5TM_DT_UNSUPPORTED);
  CHECK(atomic_load(&g_cmds) == 5);

  /* a failure: asked again after a minute, not at once */
  atomic_store(&g_answer, PS5TM_DT_FAILED);
  atomic_store(&g_now, 2000000);
  CHECK(ps5tm_drivetemp_read("/mnt/ext0", 3, &t, NULL, 0) == PS5TM_DT_FAILED);
  CHECK(atomic_load(&g_cmds) == 6);
  atomic_store(&g_now, 2000000 + 59000);
  CHECK(ps5tm_drivetemp_read("/mnt/ext0", 3, &t, NULL, 0) == PS5TM_DT_FAILED);
  CHECK(atomic_load(&g_cmds) == 6);
  atomic_store(&g_now, 2000000 + 61000);
  atomic_store(&g_answer, PS5TM_DT_OK);
  CHECK(ps5tm_drivetemp_read("/mnt/ext0", 3, &t, NULL, 0) == PS5TM_DT_OK);
  CHECK(atomic_load(&g_cmds) == 7);

  /* ---- an eject: the drive is not touched, and what was remembered is dropped */
  int before = atomic_load(&g_cmds);
  atomic_store(&g_settling, 1);
  CHECK(ps5tm_drivetemp_read("/mnt/usb0", 1, &t, NULL, 0) == PS5TM_DT_EJECT);
  CHECK(atomic_load(&g_cmds) == before);
  atomic_store(&g_settling, 0);
  CHECK(ps5tm_drivetemp_read("/mnt/usb0", 1, &t, NULL, 0) == PS5TM_DT_OK);        /* the memory was dropped: a command */
  CHECK(atomic_load(&g_cmds) == before + 1);
  atomic_store(&g_blocked, 1);                                           /* the last eject did not come back: nothing is asked */
  CHECK(ps5tm_drivetemp_read("/mnt/usb1", 2, &t, NULL, 0) == PS5TM_DT_EJECT);
  CHECK(atomic_load(&g_cmds) == before + 1);
  atomic_store(&g_blocked, 0);

  /* ---- a command under way: a second asker for another drive gets "under way" and no command; an eject waits for the gate */
  atomic_store(&g_now, 9000000);
  atomic_store(&g_hold, 1);
  int res[2] = {-1, 0};
  pthread_t th;
  int base = atomic_load(&g_cmds);
  CHECK(pthread_create(&th, NULL, ask_usb0, res) == 0);
  for(int i = 0; i < 2000 && !atomic_load(&g_in_cmd); i++) usleep(1000);
  CHECK(atomic_load(&g_in_cmd) == 1);
  CHECK(ps5tm_drivetemp_read("/mnt/usb1", 5, &t, NULL, 0) == PS5TM_DT_PENDING);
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

  printf("drivetemp: %d checks, %d failed\n", g_n, g_fail);
  return g_fail ? 1 : 0;
}
