/* Host test of src/fskind.c: FAT32 behind the console's exFAT driver (05.12.2026). Needs gcc/clang and pthreads on Linux/WSL. */
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "ps5tm.h"

#undef pthread_create
int ps5tm_thread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start)(void *), void *arg) { return pthread_create(thread, attr, start, arg); }
#define pthread_create(t, a, f, x) ps5tm_thread_create((t), (a), (f), (x))

/* ---- what fskind.c and drivegate.c ask of the rest of the app */
static atomic_int       g_settling_usb1, g_active, g_quiet, g_blocked;
static atomic_ullong    g_now = 1000;
static atomic_int       g_logs_info, g_logs_warn;
int ps5tm_usbeject_settling(const char *path) {
  return atomic_load(&g_settling_usb1) && path && !strncmp(path, "/mnt/usb1", 9) && (path[9] == '/' || path[9] == 0);
}
int      ps5tm_usbeject_active(void)  { return atomic_load(&g_active) || atomic_load(&g_settling_usb1); }
int      ps5tm_usbeject_quiet(void)   { return atomic_load(&g_quiet) || ps5tm_usbeject_active(); }
int      ps5tm_usbeject_blocked(void) { return atomic_load(&g_blocked); }
uint64_t ps5tm_mono_ms(void)          { return atomic_load(&g_now); }
void ps5tm_log(const char *level, const char *code, const char *fmt, ...) {
  (void)code; (void)fmt;
  if(!strcmp(level, "WARN")) atomic_fetch_add(&g_logs_warn, 1); else atomic_fetch_add(&g_logs_info, 1);
}

extern int     (*g_fskind_test_read)(const char *from, uint8_t *buf, size_t n);
extern int64_t (*g_fskind_test_stamp)(const char *from);

static int g_fail, g_n;
#define CHECK(c) do { g_n++; if(!(c)) { g_fail++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while(0)

/* ---- boot sectors */
static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, unsigned v) { put16(p, v & 0xFFFF); put16(p + 2, v >> 16); }

static void sec_exfat(uint8_t *b) {
  memset(b, 0, 4096);
  b[0] = 0xEB; b[1] = 0x76; b[2] = 0x90;
  memcpy(b + 3, "EXFAT   ", 8);
  b[510] = 0x55; b[511] = 0xAA;
}
static void sec_fat32(uint8_t *b, int named) {
  memset(b, 0, 4096);
  b[0] = 0xEB; b[1] = 0x58; b[2] = 0x90;
  memcpy(b + 3, "MSDOS5.0", 8);
  put16(b + 11, 512); b[13] = 64; put16(b + 14, 32); b[16] = 2;
  b[21] = 0xF8;
  put32(b + 32, 121 * 1000 * 1000); put32(b + 36, 14000); put32(b + 44, 2);
  if(named) memcpy(b + 0x52, "FAT32   ", 8);
  b[510] = 0x55; b[511] = 0xAA;
}
static void sec_fat16(uint8_t *b) {
  memset(b, 0, 4096);
  b[0] = 0xEB; b[1] = 0x3C; b[2] = 0x90;
  put16(b + 11, 512); b[13] = 4; put16(b + 14, 1); b[16] = 2; put16(b + 17, 512);
  put16(b + 19, 40000); b[21] = 0xF8; put16(b + 22, 40);
  memcpy(b + 0x36, "FAT16   ", 8);
  b[510] = 0x55; b[511] = 0xAA;
}

/* ---- the drive of the test */
static uint8_t       g_disk[4096];
static atomic_int    g_reads, g_read_fails, g_inside_gate, g_read_ms, g_stamp_asks;
static atomic_llong  g_stamp = 77;
static char          g_last_from[64];
static int
test_read(const char *from, uint8_t *buf, size_t n) {
  int any = 0;
  ps5tm_drive_counts(NULL, &any);
  if(any == 1) atomic_fetch_add(&g_inside_gate, 1);
  atomic_fetch_add(&g_reads, 1);
  snprintf(g_last_from, sizeof(g_last_from), "%s", from);
  if(atomic_load(&g_read_ms)) usleep((useconds_t)atomic_load(&g_read_ms) * 1000);
  if(atomic_load(&g_read_fails)) return -1;
  memcpy(buf, g_disk, n < sizeof(g_disk) ? n : sizeof(g_disk));
  return (int)(n < sizeof(g_disk) ? n : sizeof(g_disk));
}
static int64_t test_stamp(const char *from) { (void)from; atomic_fetch_add(&g_stamp_asks, 1); return atomic_load(&g_stamp); }

static const char *usb1(void) { return ps5tm_fskind_resolve("exfatfs", "/mnt/usb1", "/dev/da2s1", 0x1111, 1000, 32768); }

static void *
ask(void *arg) {
  *(const char **)arg = usb1();
  return NULL;
}

int
main(void) {
  static uint8_t b[4096];
  g_fskind_test_read = test_read;
  g_fskind_test_stamp = test_stamp;

  /* what a first sector says */
  sec_exfat(b);      CHECK(ps5tm_fskind_boot(b, 4096) == PS5TM_FSKIND_EXFAT);
  sec_fat32(b, 1);   CHECK(ps5tm_fskind_boot(b, 4096) == PS5TM_FSKIND_FAT);
  sec_fat32(b, 1);   CHECK(ps5tm_fskind_boot(b, 512) == PS5TM_FSKIND_FAT);
  sec_fat32(b, 0);   CHECK(ps5tm_fskind_boot(b, 4096) == PS5TM_FSKIND_FAT);        /* without the name: the parameter block */
  sec_fat16(b);      CHECK(ps5tm_fskind_boot(b, 4096) == PS5TM_FSKIND_FAT);
  sec_fat32(b, 1); b[511] = 0;                 CHECK(ps5tm_fskind_boot(b, 4096) == PS5TM_FSKIND_OTHER);   /* no signature */
  sec_fat32(b, 0); put16(b + 11, 500);         CHECK(ps5tm_fskind_boot(b, 4096) == PS5TM_FSKIND_OTHER);   /* no sector size */
  sec_fat32(b, 0); b[13] = 3;                  CHECK(ps5tm_fskind_boot(b, 4096) == PS5TM_FSKIND_OTHER);   /* no cluster size */
  sec_fat32(b, 0); b[0] = 0x33;                CHECK(ps5tm_fskind_boot(b, 4096) == PS5TM_FSKIND_OTHER);   /* a partition table's code, no jump */
  sec_exfat(b); memcpy(b + 0x52, "FAT32   ", 8); CHECK(ps5tm_fskind_boot(b, 4096) == PS5TM_FSKIND_EXFAT); /* exFAT is asked first */
  memset(b, 0, sizeof(b));                     CHECK(ps5tm_fskind_boot(b, 4096) == PS5TM_FSKIND_OTHER);
  memset(b, 0, sizeof(b)); memcpy(b + 3, "NTFS    ", 8); b[510] = 0x55; b[511] = 0xAA;
  CHECK(ps5tm_fskind_boot(b, 4096) == PS5TM_FSKIND_OTHER);
  sec_fat32(b, 1);   CHECK(ps5tm_fskind_boot(b, 511) == PS5TM_FSKIND_OTHER);
  CHECK(ps5tm_fskind_boot(NULL, 4096) == PS5TM_FSKIND_OTHER);

  /* what is not a USB drive that statfs calls exfatfs is never read */
  sec_fat32(g_disk, 1);
  CHECK(!strcmp(ps5tm_fskind_resolve("ufs", "/mnt/usb1", "/dev/da2s1", 1, 2, 3), "ufs"));
  CHECK(!strcmp(ps5tm_fskind_resolve("msdosfs", "/mnt/usb1", "/dev/da2s1", 1, 2, 3), "msdosfs"));
  CHECK(!strcmp(ps5tm_fskind_resolve("exfatfs", "/mnt/ext0", "/dev/nvme1", 1, 2, 3), "exfatfs"));
  CHECK(!strcmp(ps5tm_fskind_resolve("exfatfs", "/system_ex", "/dev/ssd0.system_ex", 1, 2, 3), "exfatfs"));
  CHECK(!strcmp(ps5tm_fskind_resolve("exfatfs", "/mnt/usb1", "/data/image.exfat", 1, 2, 3), "exfatfs"));
  CHECK(!strcmp(ps5tm_fskind_resolve("exfatfs", "/mnt/usb8", "/dev/da2s1", 1, 2, 3), "exfatfs"));
  CHECK(!strcmp(ps5tm_fskind_resolve("exfatfs", "/mnt/usb1", "/dev/da2s1aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", 1, 2, 3), "exfatfs"));
  CHECK(atomic_load(&g_reads) == 0 && atomic_load(&g_stamp_asks) == 0);

  /* a FAT32 stick: read once, inside the gate, then remembered */
  CHECK(!strcmp(usb1(), "msdosfs"));
  CHECK(atomic_load(&g_reads) == 1 && atomic_load(&g_inside_gate) == 1 && !strcmp(g_last_from, "/dev/da2s1"));
  int any = -1;
  ps5tm_drive_counts(NULL, &any);
  CHECK(any == 0);                                              /* the gate was left */
  CHECK(!strcmp(usb1(), "msdosfs") && !strcmp(usb1(), "msdosfs"));
  CHECK(atomic_load(&g_reads) == 1 && atomic_load(&g_logs_info) == 1);

  /* around an eject nothing is read; what was remembered still answers, except for the drive that is going: that one is "not known right now"
     (PS5TM_FS_UNSURE since 05.12.2026: a check of the 4-GiB limit refuses a big file for it with "try again", it let it through before) */
  atomic_store(&g_quiet, 1);
  CHECK(!strcmp(usb1(), "msdosfs") && atomic_load(&g_reads) == 1);
  atomic_store(&g_quiet, 0);
  atomic_store(&g_settling_usb1, 1);
  int asks = atomic_load(&g_stamp_asks);
  CHECK(!strcmp(usb1(), PS5TM_FS_UNSURE) && ps5tm_fs_unsure(usb1()) && atomic_load(&g_reads) == 1 && atomic_load(&g_stamp_asks) == asks);   /* not even the node is looked at */
  atomic_store(&g_settling_usb1, 0);

  /* the drive taken out, an exFAT one in its place (same device name, same id and size: only the node is new) */
  sec_exfat(g_disk);
  atomic_store(&g_stamp, 78);
  atomic_store(&g_quiet, 1);                                    /* ... in the quiet time after an eject: not read, not remembered, "not known right now" */
  CHECK(!strcmp(usb1(), PS5TM_FS_UNSURE) && atomic_load(&g_reads) == 1);
  atomic_store(&g_quiet, 0);
  atomic_store(&g_blocked, 1);                                  /* ... while the eject is blocked (until the user allows it again): not read, the name stays */
  CHECK(!strcmp(usb1(), "exfatfs") && !ps5tm_fs_unsure(usb1()) && atomic_load(&g_reads) == 1);
  atomic_store(&g_quiet, 1);                                    /* ... blocked and in the quiet time: the quiet time ends soon, so "not known right now" */
  CHECK(!strcmp(usb1(), PS5TM_FS_UNSURE) && atomic_load(&g_reads) == 1);
  atomic_store(&g_quiet, 0);
  atomic_store(&g_blocked, 0);
  atomic_store(&g_active, 1);                                   /* ... while another drive is being ejected: the gate refuses, "not known right now" */
  CHECK(!strcmp(usb1(), PS5TM_FS_UNSURE) && atomic_load(&g_reads) == 1);
  atomic_store(&g_active, 0);
  CHECK(!ps5tm_fs_unsure("exfatfs") && !ps5tm_fs_unsure("msdosfs") && !ps5tm_fs_unsure("") && !ps5tm_fs_unsure(NULL) && !ps5tm_fs_unsure("ufs"));
  CHECK(!strcmp(usb1(), "exfatfs") && atomic_load(&g_reads) == 2);   /* now it is read */
  CHECK(!strcmp(usb1(), "exfatfs") && atomic_load(&g_reads) == 2);   /* and remembered */

  /* back to a FAT32 one whose node has the same stamp but another id, another size, another device */
  sec_fat32(g_disk, 1);
  CHECK(!strcmp(ps5tm_fskind_resolve("exfatfs", "/mnt/usb1", "/dev/da2s1", 0x2222, 1000, 32768), "msdosfs") && atomic_load(&g_reads) == 3);
  CHECK(!strcmp(ps5tm_fskind_resolve("exfatfs", "/mnt/usb1", "/dev/da2s1", 0x2222, 1001, 32768), "msdosfs") && atomic_load(&g_reads) == 4);
  CHECK(!strcmp(ps5tm_fskind_resolve("exfatfs", "/mnt/usb1", "/dev/da2s1", 0x2222, 1001, 65536), "msdosfs") && atomic_load(&g_reads) == 5);
  CHECK(!strcmp(ps5tm_fskind_resolve("exfatfs", "/mnt/usb1", "/dev/da3s1", 0x2222, 1001, 65536), "msdosfs") && atomic_load(&g_reads) == 6);
  CHECK(!strcmp(ps5tm_fskind_resolve("exfatfs", "/mnt/usb1/folder/deeper", "/dev/da3s1", 0x2222, 1001, 65536), "msdosfs") && atomic_load(&g_reads) == 6);

  /* another slot keeps its own answer */
  sec_exfat(g_disk);
  CHECK(!strcmp(ps5tm_fskind_resolve("exfatfs", "/mnt/usb0", "/dev/da1s1", 0x3333, 500, 65536), "exfatfs") && atomic_load(&g_reads) == 7);
  CHECK(!strcmp(ps5tm_fskind_resolve("exfatfs", "/mnt/usb1", "/dev/da3s1", 0x2222, 1001, 65536), "msdosfs") && atomic_load(&g_reads) == 7);
  CHECK(!strcmp(ps5tm_fskind_resolve("exfatfs", "/mnt/usb0", "/dev/da1s1", 0x3333, 500, 65536), "exfatfs") && atomic_load(&g_reads) == 7);

  /* a sector that cannot be read: the name stays, one warning, asked again only after five minutes (or when the drive is another one) */
  sec_fat32(g_disk, 1);
  atomic_store(&g_read_fails, 1);
  atomic_store(&g_stamp, 79);
  CHECK(!strcmp(usb1(), "exfatfs") && atomic_load(&g_reads) == 8 && atomic_load(&g_logs_warn) == 1);
  CHECK(!strcmp(usb1(), "exfatfs") && atomic_load(&g_reads) == 8);
  atomic_store(&g_read_fails, 0);
  atomic_fetch_add(&g_now, 4 * 60 * 1000);
  CHECK(!strcmp(usb1(), "exfatfs") && atomic_load(&g_reads) == 8);
  atomic_fetch_add(&g_now, 61 * 1000);
  CHECK(!strcmp(usb1(), "msdosfs") && atomic_load(&g_reads) == 9 && atomic_load(&g_logs_warn) == 1);
  atomic_fetch_add(&g_now, 60 * 60 * 1000);
  CHECK(!strcmp(usb1(), "msdosfs") && atomic_load(&g_reads) == 9);     /* an answer does not run out */

  /* a short read is a failure, not "exFAT" */
  atomic_store(&g_stamp, 80);
  g_fskind_test_read = NULL;
  CHECK(!strcmp(usb1(), "exfatfs") && atomic_load(&g_logs_warn) == 2);
  g_fskind_test_read = test_read;

  /* two requests at once for a drive that is new: one read */
  atomic_store(&g_stamp, 81);
  atomic_store(&g_read_ms, 80);
  int before = atomic_load(&g_reads);
  pthread_t t[4];
  const char *got[4] = { 0 };
  for(int i = 0; i < 4; i++) pthread_create(&t[i], NULL, ask, &got[i]);
  for(int i = 0; i < 4; i++) pthread_join(t[i], NULL);
  CHECK(atomic_load(&g_reads) == before + 1);
  for(int i = 0; i < 4; i++) CHECK(got[i] && !strcmp(got[i], "msdosfs"));
  atomic_store(&g_read_ms, 0);

  /* an eject that begins while the sector is being read waits for the reader (the gate's own promise, here with this reader) */
  atomic_store(&g_stamp, 82);
  atomic_store(&g_read_ms, 150);
  const char *late = NULL;
  pthread_create(&t[0], NULL, ask, &late);
  usleep(50 * 1000);
  atomic_store(&g_settling_usb1, 1);
  CHECK(ps5tm_drive_wait_idle("/mnt/usb1", 20) == -1);          /* still reading */
  CHECK(ps5tm_drive_wait_idle("/mnt/usb1", 2000) == 0);         /* then idle */
  pthread_join(t[0], NULL);
  atomic_store(&g_settling_usb1, 0);
  atomic_store(&g_read_ms, 0);

  printf("fskind: %d checks, %d failed\n", g_n, g_fail);
  return g_fail ? 1 : 0;
}
