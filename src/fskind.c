/* PS5 Cooling & System Center - Pro: FAT32 or exFAT? (05.12.2026)
 *
 * Why. The console mounts a FAT32 stick through its exFAT driver: statfs calls it "exfatfs" like an exFAT one, f_type and the other fields are alike, and
 * pathconf has no _PC_FILESIZEBITS there (measured on firmware 12.00, 04.12.2026). So every check of FAT32's 4-GiB file limit that asked for the name
 * "msdosfs" never fired on a console, and a copy, an upload, a conversion or a dump with a bigger file broke off at the limit instead of being refused
 * before it began. Only the file system's first sector tells the two apart ("EXFAT   " at byte 3, a FAT boot record otherwise).
 *
 * How. ps5tm_fskind_name() gives the name the checks expect: "msdosfs" for a USB drive (/mnt/usb0..7) that statfs calls "exfatfs" and whose first sector
 * is a FAT one, else the name statfs gave. The sector is read once per plugged-in drive and remembered (the device, the file system's id and size, and
 * the time the console made the device node: a drive that is taken out and put in again, or another one in its place, is read afresh).
 *
 * The read is a new access to the device, so it keeps the rules of the eject (the eject itself is not touched): it goes through the drive gate as a
 * reader of every drive (ps5tm_drive_enter_any: refused while any drive is being ejected or settles, and an eject that begins waits for it), and it does
 * not begin while ps5tm_usbeject_quiet() or ps5tm_usbeject_blocked() is 1. Nothing here runs on a timer: only a request that asks for a drive's kind
 * reads, and then one read of 4 KiB per drive.
 *
 * A drive that may not be asked right now (a drive is being ejected, or the quiet time after an eject runs: up to a minute) and is not remembered gets
 * the name PS5TM_FS_UNSURE ("exfatfs?") since 05.12.2026: every check of the limit refuses a file of 4 GiB or more for it with "try again in a
 * minute" (ps5tm_fs_unsure, PS5TM_FS_UNSURE_WORDS) instead of letting it begin. Before, such a drive kept the name "exfatfs", and a FAT32 stick put in
 * right after an eject took the start of a big file, which then broke off at the limit (seen on a console, 05.12.2026). A drive whose sector could not
 * be read, and any drive while the eject is blocked after a crash (that lasts until the user allows it again), keeps the name statfs gave: the job
 * begins as before, and the write stops at the limit. */
#include "ps5tm.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef PS5TM_HOST_TEST
#include <sys/mount.h>
#include <sys/param.h>
#endif

#define FK_SLOTS    8                      /* usb0..usb7 */
#define FK_BLOCK    4096                   /* raw devices are read in whole blocks from a block's start */
#define FK_RETRY_MS (5 * 60 * 1000)        /* a drive whose sector could not be read is asked again after this, not at once */

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

/* What the first sector of a file system says: PS5TM_FSKIND_EXFAT, _FAT (FAT32, FAT16 or FAT12: no file of 4 GiB or more) or _OTHER.
   exFAT is asked first: its boot sector has zeros where FAT keeps its parameter block, so the two cannot be mistaken for each other. */
int
ps5tm_fskind_boot(const uint8_t *b, size_t n) {
  if(!b || n < 512) return PS5TM_FSKIND_OTHER;
  if(!memcmp(b + 3, "EXFAT   ", 8)) return PS5TM_FSKIND_EXFAT;
  if(!memcmp(b + 3, "NTFS    ", 8)) return PS5TM_FSKIND_OTHER;
  if(b[510] != 0x55 || b[511] != 0xAA) return PS5TM_FSKIND_OTHER;
  /* the names every formatter writes */
  if(!memcmp(b + 0x52, "FAT32   ", 8) || !memcmp(b + 0x36, "FAT16   ", 8) || !memcmp(b + 0x36, "FAT12   ", 8)) return PS5TM_FSKIND_FAT;
  /* the names are only a hint by the specification; a parameter block that makes sense is FAT without them */
  const uint32_t bps = le16(b + 11), spc = b[13], rsvd = le16(b + 14), nfats = b[16];
  const uint32_t total = le16(b + 19) ? le16(b + 19) : le32(b + 32), fatsz = le16(b + 22) ? le16(b + 22) : le32(b + 36);
  const int jump = b[0] == 0xEB || b[0] == 0xE9;
  const int bps_ok = bps == 512 || bps == 1024 || bps == 2048 || bps == 4096;
  const int spc_ok = spc && !(spc & (spc - 1));
  if(jump && bps_ok && spc_ok && rsvd && (nfats == 1 || nfats == 2) && total && fatsz && b[21] >= 0xF0) return PS5TM_FSKIND_FAT;
  return PS5TM_FSKIND_OTHER;
}

typedef struct {
  char     from[64];                      /* the device the file system is mounted from ("/dev/da2s1") */
  uint64_t id, blocks, bsize;             /* the file system's id and size as statfs gives them */
  int64_t  stamp;                         /* when the console made the device node (a drive put in again gets a new one) */
  int      kind;                          /* PS5TM_FSKIND_*, or FK_FAILED */
  uint64_t at_ms;
  int      used;
} fk_mem_t;
#define FK_FAILED (-1)

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;   /* g_mem */
static pthread_mutex_t g_rd = PTHREAD_MUTEX_INITIALIZER;   /* one read at a time, and g_buf */
static fk_mem_t        g_mem[FK_SLOTS];
static uint8_t         g_buf[FK_BLOCK] __attribute__((aligned(FK_BLOCK)));

#ifdef PS5TM_HOST_TEST
int     (*g_fskind_test_read)(const char *from, uint8_t *buf, size_t n);   /* the host test's drive: bytes read, or -1 */
int64_t (*g_fskind_test_stamp)(const char *from);
#endif

/* When the device node was made, and which one it is: devfs answers this from what it keeps about the node, nothing is asked of the drive. 0 when not known. */
static int64_t
node_stamp(const char *from) {
#ifdef PS5TM_HOST_TEST
  return g_fskind_test_stamp ? g_fskind_test_stamp(from) : 0;
#else
  struct stat st;
  if(stat(from, &st) != 0) return 0;
  return (int64_t)st.st_ctime * 1000003 + (int64_t)st.st_ino;
#endif
}

/* The first block of the device into g_buf (g_rd is held). Bytes read, or -1. */
static int
read_boot(const char *from) {
#ifdef PS5TM_HOST_TEST
  return g_fskind_test_read ? g_fskind_test_read(from, g_buf, sizeof(g_buf)) : -1;
#else
  int fd = open(from, O_RDONLY | O_CLOEXEC);
  if(fd < 0) return -1;
  ssize_t n;
  do n = pread(fd, g_buf, sizeof(g_buf), 0); while(n < 0 && errno == EINTR);
  int e = errno;
  close(fd);
  errno = e;
  return n < 0 ? -1 : (int)n;
#endif
}

static int
recall(int slot, const char *from, uint64_t id, uint64_t blocks, uint64_t bsize, int64_t stamp, int *kind) {
  int hit = 0;
  pthread_mutex_lock(&g_mu);
  const fk_mem_t *m = &g_mem[slot];
  if(m->used && !strcmp(m->from, from) && m->id == id && m->blocks == blocks && m->bsize == bsize && m->stamp == stamp &&
     (m->kind != FK_FAILED || ps5tm_mono_ms() - m->at_ms < FK_RETRY_MS)) {
    *kind = m->kind;
    hit = 1;
  }
  pthread_mutex_unlock(&g_mu);
  return hit;
}

/* The name the checks of the 4-GiB limit expect for a file system that statfs calls `name`, mounted at `on` from `from`: "msdosfs" when it is a FAT
   one behind the console's exFAT driver, else `name` itself. */
const char *
ps5tm_fskind_resolve(const char *name, const char *on, const char *from, uint64_t id, uint64_t blocks, uint64_t bsize) {
  if(!name || !on || !from || strcmp(name, "exfatfs") != 0) return name;
  const int slot = ps5tm_drive_slot(on);
  if(slot < 0 || slot >= FK_SLOTS) return name;                     /* only USB drives: the M.2 drive and the console's own are never FAT */
  if(strncmp(from, "/dev/da", 7) != 0 || strlen(from) >= sizeof(g_mem[0].from)) return name;
  if(ps5tm_usbeject_settling(on)) return PS5TM_FS_UNSURE;           /* being ejected: not even the node is looked at */
  const int64_t stamp = node_stamp(from);
  int kind = PS5TM_FSKIND_OTHER;
  if(recall(slot, from, id, blocks, bsize, stamp, &kind)) return kind == PS5TM_FSKIND_FAT ? "msdosfs" : name;

  pthread_mutex_lock(&g_rd);
  if(recall(slot, from, id, blocks, bsize, stamp, &kind)) {         /* another request read it meanwhile */
    pthread_mutex_unlock(&g_rd);
    return kind == PS5TM_FSKIND_FAT ? "msdosfs" : name;
  }
  /* counted first, asked second (drivegate.c): an eject that begins now waits for this reader, or this reader sees the eject and does not read */
  const int gate = ps5tm_drive_enter_any();
  if(gate == 0) { pthread_mutex_unlock(&g_rd); return PS5TM_FS_UNSURE; }
  const int soon = ps5tm_usbeject_quiet() || ps5tm_usbeject_settling(on);
  if(soon || ps5tm_usbeject_blocked()) {
    ps5tm_drive_leave(gate);
    pthread_mutex_unlock(&g_rd);
    /* not remembered: asked again once the drives may be touched. Around an eject that is soon, and the caller is told to wait; a blocked eject
       stays blocked until the user allows it again, so there the name stays as statfs gave it */
    return soon ? PS5TM_FS_UNSURE : name;
  }
  const int n = read_boot(from);
  const int err = errno;
  ps5tm_drive_leave(gate);
  kind = n >= 512 ? ps5tm_fskind_boot(g_buf, (size_t)n) : FK_FAILED;

  pthread_mutex_lock(&g_mu);
  fk_mem_t *m = &g_mem[slot];
  memset(m, 0, sizeof(*m));
  snprintf(m->from, sizeof(m->from), "%s", from);
  m->id = id; m->blocks = blocks; m->bsize = bsize; m->stamp = stamp;
  m->kind = kind;
  m->at_ms = ps5tm_mono_ms();
  m->used = 1;
  pthread_mutex_unlock(&g_mu);
  pthread_mutex_unlock(&g_rd);

  if(kind == FK_FAILED)
    PS5TM_WARN("fs_kind_unread", "%s (%s): der Anfang des Laufwerks ließ sich nicht lesen (%d Bytes, Fehler %d); FAT32 wird dort nicht vorab erkannt.", on, from, n, n < 0 ? err : 0);
  else
    PS5TM_INFO("fs_kind", "%s (%s): %s", on, from, kind == PS5TM_FSKIND_FAT ? "FAT32 (keine Datei ab 4 GiB)" : kind == PS5TM_FSKIND_EXFAT ? "exFAT" : "weder FAT noch exFAT erkannt");
  return kind == PS5TM_FSKIND_FAT ? "msdosfs" : name;
}

#ifndef PS5TM_HOST_TEST
const char *
ps5tm_fskind_name(const struct statfs *sf) {
  return ps5tm_fskind_resolve(sf->f_fstypename, sf->f_mntonname, sf->f_mntfromname, ps5tm_usb_filesystem_id(sf), (uint64_t)sf->f_blocks, (uint64_t)sf->f_bsize);
}
#endif
