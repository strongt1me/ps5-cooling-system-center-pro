/* PS5 Cooling & System Center - Pro: the temperature of a USB drive (02.12.2026).
 *
 * The first method is the one PS5Upload uses for its drive panel (ps5upload payload/src/drive_sensors.c, which in turn follows elf-arsenal's drive_sensors.c; both
 * are GPL-3.0-or-later, credited in THIRD_PARTY_NOTICES.md; this file is written anew, only the method and the command are theirs): the SCSI command LOG SENSE, page 0x0D (Temperature), goes to the drive through the
 * CAM pass-through (ioctl CAMIOCOMMAND). A drive or USB bridge that knows the page answers with one byte, the temperature in degrees. Many bridges do not know
 * it and answer ILLEGAL REQUEST; the two USB drives of the Slim (FW 12.00) did (02.12.2026). For those the second method is the one smartctl calls "-d sat": the
 * ATA command SMART READ DATA wrapped in an ATA PASS-THROUGH (16) command, which most USB-to-SATA bridges pass on; the temperature is attribute 194 (or 190, 231).
 * Both are reads that change nothing on the drive. A drive that answers neither "does not report one", which is a result and no error.
 *
 * Where PS5Upload sends the command to /dev/daN itself, this firmware answers ENOTTY there. The way that runs (and that disc.c takes for the optical drive):
 * /dev/xpt0 names the pass-through device of da<N> (pass<M>), and the command goes to that.
 *
 * What differs from PS5Upload is how carefully the drive is touched. A forced unmount of a USB drive (the eject) has brought a console down while a reader was
 * still on the drive (drivegate.c), so this reader
 *   - goes through the drive gate: it is counted while the commands are under way, an eject waits for it (the commands' own limits are shorter than the eject's
 *     wait), and a drive that is being ejected, or settles, is not asked at all;
 *   - asks on request only (the route /api/v1/drives, which the pages poll only while they are open and only while the drive telemetry is switched on),
 *     never from a thread of its own;
 *   - remembers the answer for a while (a reading for 20 s, "does not report one" for half an hour, a failure for one minute), so that two pages and a fast
 *     poll are one set of commands on the drive;
 *   - sends one command at a time (a second asker gets the remembered value or "under way").
 * The M.2 expansion is not a CAM device (its device is /dev/ssd1.user, the console's own storage driver), and the temperature PS5Upload shows for it is SoC
 * channel 2, which a load test (82.6 GB written, 27.09. and 02.12.2026) showed to follow the chip, not the drive (platform.c). The drive's own reading comes from
 * the control node of that driver instead: ioctl 0x40103207 on /dev/m2.ctl returns 16 bytes whose first 16-bit word is the temperature in Kelvin (found
 * 02.12.2026 on the Slim, FW 12.00; the sysctl kern.m2nvmesmart answers EPERM even under another identity). */
#include "ps5tm.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#ifndef PS5TM_HOST_TEST
#include <sys/ioctl.h>
#include <cam/cam.h>
#include <cam/cam_ccb.h>
#include <cam/scsi/scsi_all.h>
#include <cam/scsi/scsi_message.h>
#include <cam/scsi/scsi_pass.h>
#endif

#define LOG_PAGE_TEMP      0x0D
#define LOG_BUF_LEN        64
#define M2_BUF_LEN         16
#define M2_CTL_THERMAL     0x40103207u
#define SMART_BUF_LEN      512
#define CAM_TIMEOUT_MS     1800       /* each command; shorter than both of the eject's waits for readers (usbeject.c: 4000 and 2000 ms) */
#define CAM_BUDGET_MS      3000       /* all the commands of one read together: after it, or after a command ran into its limit, none is sent any more, and none
                                         once the drive is being ejected (audit 03.12.2026: three commands at 2.5 s each held the gate up to 7.5 s) */
#define TTL_OK_MS          20000u
#define TTL_UNSUPPORTED_MS 1800000u
#define TTL_FAILED_MS      60000u
#define TTL_M2_OK_MS       10000u
#define SLOTS              9          /* usb0..usb7, ext0 (drivegate.c) */
#define WHY_LEN            112
#define DT_AUTO            0          /* the methods: not known yet (LOG SENSE first, then SAT), */
#define DT_LOGSENSE        1          /* LOG SENSE page 0x0D answered last time, */
#define DT_SAT             2          /* ATA SMART through ATA PASS-THROUGH (16) answered last time */

/* The page LOG SENSE 0x0D returns: [0] page code, [2..3] length of what follows, then the parameter 0x0000: [4..5] code, [6] control, [7] length (2),
   [8] reserved, [9] the temperature in degrees Celsius, 0xFF when the drive has none. */
int
ps5tm_drivetemp_parse_page(const uint8_t *buf, size_t n) {
  if(!buf || n < 10) return -1;
  if((buf[0] & 0x3F) != LOG_PAGE_TEMP) return -1;
  unsigned plen = ((unsigned)buf[2] << 8) | buf[3];
  if(plen < 6 || plen + 4 > n) return -1;               /* the page must hold the whole first parameter, within what was returned */
  if(buf[4] != 0 || buf[5] != 0 || buf[7] < 2) return -1;
  if(buf[9] == 0xFF) return -2;                         /* the drive says it has no reading */
  if(buf[9] == 0 || buf[9] > 120) return -3;            /* a bridge that answers with filler: not a temperature */
  return buf[9];
}

/* SMART READ DATA (512 bytes): [0..1] revision, then 30 attributes of 12 bytes from byte 2 (id, flags (2), value, worst, raw (6), reserved), the last byte a
   checksum that makes the sum of all 512 bytes 0. The temperature is attribute 194, else 190, else 231: the low byte of the raw value, in degrees Celsius.
   Returns it; -1 not a SMART page (short, or the checksum does not hold); -2 no temperature attribute; -3 not plausible. */
int
ps5tm_drivetemp_parse_smart(const uint8_t *buf, size_t n) {
  if(!buf || n < SMART_BUF_LEN) return -1;
  unsigned sum = 0;
  for(size_t i = 0; i < SMART_BUF_LEN; i++) sum += buf[i];
  if((sum & 0xFF) != 0) return -1;
  static const uint8_t ids[3] = {194, 190, 231};
  int implausible = 0;
  for(unsigned k = 0; k < 3; k++) {
    for(unsigned a = 0; a < 30; a++) {
      const uint8_t *e = buf + 2 + a * 12;
      if(e[0] != ids[k]) continue;
      if(e[5] == 0 || e[5] > 120) { implausible = 1; continue; }
      return e[5];
    }
  }
  return implausible ? -3 : -2;
}

/* The sense key of the sense data a failed command returned, -1 when there is none. Fixed format (0x70, 0x71): the key is in byte 2; descriptor format
   (0x72, 0x73): in byte 1. */
int
ps5tm_drivetemp_sense_key(const uint8_t *sense, size_t n) {
  if(!sense || n < 3) return -1;
  uint8_t code = sense[0] & 0x7F;
  if(code == 0x70 || code == 0x71) return sense[2] & 0x0F;
  if(code == 0x72 || code == 0x73) return sense[1] & 0x0F;
  return -1;
}

/* The additional sense code and qualifier, as (asc << 8) | ascq; -1 when the sense data holds none. Fixed format: bytes 12 and 13, present when the additional
   length (byte 7) says so; descriptor format: bytes 2 and 3. */
int
ps5tm_drivetemp_sense_asc(const uint8_t *sense, size_t n) {
  if(!sense || n < 4) return -1;
  uint8_t code = sense[0] & 0x7F;
  if(code == 0x72 || code == 0x73) return (sense[2] << 8) | sense[3];
  if(code == 0x70 || code == 0x71) {
    if(n < 14 || sense[7] < 5) return -1;
    return (sense[12] << 8) | (sense[7] >= 6 ? sense[13] : 0);
  }
  return -1;
}

/* The 16 bytes the M.2 control node returns: the first 16-bit word (little endian) is the drive's temperature in Kelvin. Returns degrees Celsius (1..120);
   -1 too short; -2 the drive says 0 K (no reading); -3 not plausible. */
int
ps5tm_drivetemp_parse_m2(const uint8_t *buf, size_t n) {
  if(!buf || n < M2_BUF_LEN) return -1;
  unsigned k = (unsigned)buf[0] | ((unsigned)buf[1] << 8);
  if(k == 0) return -2;
  if(k < 274 || k > 393) return -3;
  return (int)k - 273;
}

/* Whether another command may go to the drive within the read that began at `start`: not once the drive is being ejected, not after a command ran into its
   limit, not after the budget. 0 and the reason in why when not; else the time (ms) the next command may take. */
static int
may_send(const char *mount, uint64_t start, int timed_out, char *why, size_t why_n, const char *what) {
  if(ps5tm_usbeject_settling(mount)) { snprintf(why, why_n, "stopped before %s: the drive is being ejected", what); return 0; }
  if(ps5tm_usbeject_quiet()) { snprintf(why, why_n, "stopped before %s: a USB drive is being ejected", what); return 0; }
  if(timed_out) { snprintf(why, why_n, "stopped before %s: a command ran into its time limit", what); return 0; }
  uint64_t spent = ps5tm_mono_ms() - start;
  if(spent + 200 >= CAM_BUDGET_MS) { snprintf(why, why_n, "stopped before %s: %u ms spent", what, (unsigned)spent); return 0; }
  uint64_t left = CAM_BUDGET_MS - spent;
  return (int)(left < CAM_TIMEOUT_MS ? left : CAM_TIMEOUT_MS);
}

#ifdef PS5TM_HOST_TEST
/* The host has no CAM: the test stands in for the commands (a hook) and covers the pages, the sense data, the memory and the refusals, not the ioctl. The ask
   before the first command is the real one (an eject that began after the gate let the reader in). */
int (*ps5tm_drivetemp_test_hook)(int da, int *temp);
int ps5tm_drivetemp_test_hung;                         /* the test says a command ran into its limit */
static int
cam_read(const char *mount, int da, int prefer, int *temp, int *used, int *hung, char *why, size_t why_n) {
  (void)prefer;
  *used = DT_LOGSENSE;
  *hung = 0;
  if(!may_send(mount, ps5tm_mono_ms(), 0, why, why_n, "LOG SENSE"))
    return ps5tm_usbeject_settling(mount) || ps5tm_usbeject_quiet() ? PS5TM_DT_EJECT : PS5TM_DT_FAILED;
  int rc = ps5tm_drivetemp_test_hook ? ps5tm_drivetemp_test_hook(da, temp) : PS5TM_DT_FAILED;
  *hung = ps5tm_drivetemp_test_hung;
  return rc;
}
/* The M.2 control node: the test stands in with a hook that fills the 16 bytes (0), or fails with an errno (-1). */
int (*ps5tm_drivetemp_m2_test_hook)(uint8_t *buf, int *err);
static int
m2_ctl_read(uint8_t *buf, int *err) {
  if(!ps5tm_drivetemp_m2_test_hook) { *err = ENOENT; return -1; }
  return ps5tm_drivetemp_m2_test_hook(buf, err);
}
#else
/* One read of the M.2 control node: 0 with the 16 bytes in buf; -1 with errno in *err. */
static int
m2_ctl_read(uint8_t *buf, int *err) {
  int fd = open("/dev/m2.ctl", O_RDONLY);
  if(fd < 0) { *err = errno; return -1; }
  int rc = ioctl(fd, M2_CTL_THERMAL, buf);
  *err = errno;
  close(fd);
  return rc < 0 ? -1 : 0;
}
/* The PS5's headers say CAM_VERSION 0x19 and a CCB of 0x4E0 bytes (the same checks as in disc.c). */
_Static_assert(sizeof(union ccb) == 0x4E0, "ccb size");
_Static_assert(CAMIOCOMMAND == 0xC4E01902u, "CAMIOCOMMAND");
_Static_assert(CAMGETPASSTHRU == 0xC4E01903u, "CAMGETPASSTHRU");

/* One CCB for all of them, under g_rd (one command at a time): the union is large, and a thread of the web server has a small stack. */
static union ccb g_ccb;

/* Asks /dev/xpt0 (name, unit) or a pass device (name NULL) for the pass-through device and the bus, target and lun of a device, as disc.c does for cd0.
   0 on success; -1 with errno or the list status set. */
static int
get_passthru(int fd, const char *name, uint32_t unit, char *out_name, size_t out_n, uint32_t *unit_out, uint32_t *path, uint32_t *target, uint32_t *lun,
             int *errno_out, int *status_out) {
  memset(&g_ccb, 0, sizeof(g_ccb));
  g_ccb.cgdl.ccb_h.func_code = XPT_GDEVLIST;
  if(name) {
    unsigned i;
    for(i = 0; name[i] && i < sizeof(g_ccb.cgdl.periph_name) - 1; i++) g_ccb.cgdl.periph_name[i] = name[i];
    g_ccb.cgdl.periph_name[i] = 0;
    g_ccb.cgdl.unit_number = unit;
  }
  int rc = ioctl(fd, CAMGETPASSTHRU, &g_ccb);
  *errno_out = errno;
  *status_out = (int)g_ccb.cgdl.status;
  if(rc < 0 || g_ccb.cgdl.status == CAM_GDEVLIST_ERROR) return -1;
  if(out_name && out_n) snprintf(out_name, out_n, "%s", g_ccb.cgdl.periph_name);
  if(unit_out) *unit_out = g_ccb.cgdl.unit_number;
  if(path) *path = g_ccb.cgdl.ccb_h.path_id;
  if(target) *target = g_ccb.cgdl.ccb_h.target_id;
  if(lun) *lun = g_ccb.cgdl.ccb_h.target_lun;
  return 0;
}

/* The time limit of the next command (set by cam_read from may_send) and whether the last one ran into its limit; under g_rd like g_ccb. */
static int g_cmd_ms = CAM_TIMEOUT_MS;
static int g_cmd_timed_out;

/* One command to the drive that the pass device `fd` stands for. Returns 0 when it completed; 1 when the drive answered with an error (*sense is then
   (key << 16) | (asc << 8) | ascq, key -1 when there was no sense data); -1 when the ioctl itself failed (*sense is errno). */
static int
scsi_cmd(int fd, uint32_t path, uint32_t target, uint32_t lun, const uint8_t *cdb, uint8_t cdb_len, uint8_t *buf, uint32_t buf_len, int *sense) {
  memset(&g_ccb, 0, sizeof(g_ccb));
  g_ccb.csio.ccb_h.retry_count = 1;
  g_ccb.csio.ccb_h.func_code   = XPT_SCSI_IO;
  g_ccb.csio.ccb_h.path_id     = path;
  g_ccb.csio.ccb_h.target_id   = target;
  g_ccb.csio.ccb_h.target_lun  = lun;
  g_ccb.csio.ccb_h.flags       = CAM_DIR_IN;
  /* retry_count 1 lets the system repeat a command that failed, a timed-out one too (a drive that was just attached answers the first one with a
     unit attention): each of the two tries gets half the limit, so that the command as a whole stays within g_cmd_ms, the time the eject
     is willing to wait for a reader (audit round 2, 03.12.2026). */
  g_ccb.csio.ccb_h.timeout     = (uint32_t)(g_cmd_ms / 2 > 400 ? g_cmd_ms / 2 : 400);
  g_ccb.csio.data_ptr          = buf;
  g_ccb.csio.dxfer_len         = buf_len;
  g_ccb.csio.sense_len         = SSD_FULL_SIZE;
  g_ccb.csio.cdb_len           = cdb_len;
  g_ccb.csio.tag_action        = MSG_SIMPLE_Q_TAG;
  memcpy(g_ccb.csio.cdb_io.cdb_bytes, cdb, cdb_len);
  int rc = ioctl(fd, CAMIOCOMMAND, &g_ccb);
  if(rc < 0) { *sense = errno; return -1; }
  if((g_ccb.ccb_h.status & CAM_STATUS_MASK) == CAM_REQ_CMP) return 0;
  if((g_ccb.ccb_h.status & CAM_STATUS_MASK) == CAM_CMD_TIMEOUT) g_cmd_timed_out = 1;
  int key = -1, asc = 0;
  if((g_ccb.ccb_h.status & CAM_STATUS_MASK) == CAM_SCSI_STATUS_ERROR && (g_ccb.ccb_h.status & CAM_AUTOSNS_VALID)) {
    const uint8_t *sd = (const uint8_t *)&g_ccb.csio.sense_data;
    key = ps5tm_drivetemp_sense_key(sd, sizeof(g_ccb.csio.sense_data));
    asc = ps5tm_drivetemp_sense_asc(sd, sizeof(g_ccb.csio.sense_data));
    if(asc < 0) asc = 0;
  }
  *sense = key < 0 ? -1 : ((key << 16) | asc);
  return 1;
}

/* "key/asc/ascq" of a sense value from scsi_cmd, "-" when there was none. */
static const char *
sense_text(int sense, char *out, size_t n) {
  if(sense < 0) snprintf(out, n, "-");
  else snprintf(out, n, "%X/%02X/%02X", (sense >> 16) & 0x0F, (sense >> 8) & 0xFF, sense & 0xFF);
  return out;
}

/* LOG SENSE page 0x0D, as PS5Upload does. 1: the temperature is in *temp; 0: the drive answered, but not with one (info says how); -1: the ioctl failed
   (*err is errno). */
static int
try_log_sense(int fd, uint32_t path, uint32_t target, uint32_t lun, int *temp, char *info, size_t info_n, int *err) {
  uint8_t buf[LOG_BUF_LEN];
  uint8_t cdb[10];
  int sense = 0;
  memset(buf, 0, sizeof(buf));
  memset(cdb, 0, sizeof(cdb));
  cdb[0] = LOG_SENSE;                                   /* 0x4D */
  cdb[2] = SLS_PAGE_CTRL_CUMULATIVE | LOG_PAGE_TEMP;    /* page 0x0D, cumulative values */
  cdb[8] = LOG_BUF_LEN;                                 /* allocation length (low byte); the high byte, the parameter pointer and the control byte stay 0 */
  int rc = scsi_cmd(fd, path, target, lun, cdb, sizeof(cdb), buf, LOG_BUF_LEN, &sense);
  if(rc < 0) { *err = sense; return -1; }
  if(rc == 0) {
    int t = ps5tm_drivetemp_parse_page(buf, LOG_BUF_LEN);
    if(t > 0) { *temp = t; return 1; }
    snprintf(info, info_n, "page %d", t);
  } else {
    sense_text(sense, info, info_n);
  }
  return 0;
}

/* ATA SMART READ DATA through ATA PASS-THROUGH (16), what smartctl -d sat does: protocol PIO data-in, one sector from the device. Results as above. */
static int
try_sat(int fd, uint32_t path, uint32_t target, uint32_t lun, int *temp, char *info, size_t info_n, int *err) {
  uint8_t buf[SMART_BUF_LEN];
  uint8_t cdb[16];
  int sense = 0;
  memset(buf, 0, sizeof(buf));
  memset(cdb, 0, sizeof(cdb));
  cdb[0]  = 0x85;                                       /* ATA PASS-THROUGH (16) */
  cdb[1]  = 4 << 1;                                     /* protocol: PIO data-in */
  cdb[2]  = 0x0E;                                       /* t_dir = from device, byte_block = blocks, t_length = in the sector count */
  cdb[4]  = 0xD0;                                       /* features: SMART READ DATA */
  cdb[6]  = 1;                                          /* sector count */
  cdb[10] = 0x4F;                                       /* LBA mid and high: the SMART signature */
  cdb[12] = 0xC2;
  cdb[14] = 0xB0;                                       /* command: SMART */
  int rc = scsi_cmd(fd, path, target, lun, cdb, sizeof(cdb), buf, SMART_BUF_LEN, &sense);
  if(rc < 0) { *err = sense; return -1; }
  if(rc == 0) {
    int t = ps5tm_drivetemp_parse_smart(buf, SMART_BUF_LEN);
    if(t > 0) { *temp = t; return 1; }
    snprintf(info, info_n, "smart %d", t);
  } else {
    sense_text(sense, info, info_n);
  }
  return 0;
}

/* The methods on the pass device that belongs to da<N>, the one that answered last time first (`prefer`: DT_*), so that a drive that does not know LOG SENSE is
   not sent it again and again (the console writes five lines of kernel log for every refused command). *used is the method that gave the temperature. `why`:
   the method's name for PS5TM_DT_OK, else where it stopped. */
static int cam_read_cmds(const char *mount, int da, int prefer, int *temp, int *used, char *why, size_t why_n);

/* cam_read_cmds below, and *hung set when a command ran into its time limit: the bridge then did not answer, may be resetting itself, and is not asked
   again for a long while (see ps5tm_drivetemp_read). */
static int
cam_read(const char *mount, int da, int prefer, int *temp, int *used, int *hung, char *why, size_t why_n) {
  g_cmd_timed_out = 0;
  int rc = cam_read_cmds(mount, da, prefer, temp, used, why, why_n);
  *hung = g_cmd_timed_out;
  return rc;
}

static int
cam_read_cmds(const char *mount, int da, int prefer, int *temp, int *used, char *why, size_t why_n) {
  const uint64_t start = ps5tm_mono_ms();
  int xpt = open("/dev/xpt0", O_RDWR);
  if(xpt < 0) {
    snprintf(why, why_n, "open /dev/xpt0: errno %d", errno);
    return PS5TM_DT_FAILED;
  }
  char pass_name[16];
  uint32_t unit = 0, path = 0, target = 0, lun = 0;
  int e = 0, gs = 0;
  int rc = get_passthru(xpt, "da", (uint32_t)da, pass_name, sizeof(pass_name), &unit, NULL, NULL, NULL, &e, &gs);
  close(xpt);
  if(rc != 0) {
    snprintf(why, why_n, "no pass device for da%d: errno %d, list status %d", da, e, gs);
    return PS5TM_DT_FAILED;
  }
  char dev[40];
  snprintf(dev, sizeof(dev), "/dev/%s%u", pass_name, unit);
  int fd = open(dev, O_RDWR);
  if(fd < 0) {
    snprintf(why, why_n, "open %s: errno %d", dev, errno);
    return PS5TM_DT_FAILED;
  }
  if(get_passthru(fd, NULL, 0, NULL, 0, NULL, &path, &target, &lun, &e, &gs) != 0) {
    close(fd);
    snprintf(why, why_n, "address of %s: errno %d, list status %d", dev, e, gs);
    return PS5TM_DT_FAILED;
  }

  static const char *const names[3] = {"", "LOG SENSE", "SAT"};
  int order[2] = {prefer == DT_SAT ? DT_SAT : DT_LOGSENSE, prefer == DT_SAT ? DT_LOGSENSE : DT_SAT};
  char note[2][16] = {"", ""};
  for(int i = 0; i < 2; i++) {
    int m = order[i], t = 0, err = 0;
    if(!(g_cmd_ms = may_send(mount, start, g_cmd_timed_out, why, why_n, names[m]))) {
      close(fd);
      if(g_cmd_timed_out && i > 0) *used = m;           /* the method not sent goes first next time, or a drive whose first one hangs never gets to it */
      return ps5tm_usbeject_settling(mount) || ps5tm_usbeject_quiet() ? PS5TM_DT_EJECT : PS5TM_DT_FAILED;
    }
    int r = m == DT_SAT ? try_sat(fd, path, target, lun, &t, note[i], sizeof(note[i]), &err)
                        : try_log_sense(fd, path, target, lun, &t, note[i], sizeof(note[i]), &err);
    if(r < 0) {
      close(fd);
      snprintf(why, why_n, "ioctl CAMIOCOMMAND on %s: errno %d", dev, err);
      return PS5TM_DT_FAILED;
    }
    if(r > 0) {
      close(fd);
      *temp = t;
      *used = m;
      snprintf(why, why_n, "%s", m == DT_SAT ? "ata_smart" : "scsi_log_sense");
      return PS5TM_DT_OK;
    }
  }

  /* Neither: ask who the drive is (INQUIRY, 36 bytes), so that a report names the bridge. */
  uint8_t buf[36], cdb[6];
  int sense = 0;
  memset(buf, 0, sizeof(buf));
  memset(cdb, 0, sizeof(cdb));
  cdb[0] = 0x12;
  cdb[4] = sizeof(buf);
  char id[28] = "";
  char skip[WHY_LEN];
  if((g_cmd_ms = may_send(mount, start, g_cmd_timed_out, skip, sizeof(skip), "INQUIRY")) &&   /* only for the name in a report: left out when the time is up */
     scsi_cmd(fd, path, target, lun, cdb, sizeof(cdb), buf, sizeof(buf), &sense) == 0) {
    char v[9], p[17];
    memcpy(v, buf + 8, 8);  v[8] = 0;
    memcpy(p, buf + 16, 16); p[16] = 0;
    for(char *c = v; *c; c++) if((unsigned char)*c < 0x20 || (unsigned char)*c > 0x7E) *c = '?';
    for(char *c = p; *c; c++) if((unsigned char)*c < 0x20 || (unsigned char)*c > 0x7E) *c = '?';
    for(int i = 7; i >= 0 && v[i] == ' '; i--) v[i] = 0;
    for(int i = 15; i >= 0 && p[i] == ' '; i--) p[i] = 0;
    snprintf(id, sizeof(id), "%s %s", v, p);
  }
  close(fd);
  snprintf(why, why_n, "%s: %s %s, %s %s", id[0] ? id : "?", names[order[0]], note[0], names[order[1]], note[1]);
  return PS5TM_DT_UNSUPPORTED;
}
#endif

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;   /* the memory below */
static pthread_mutex_t g_rd = PTHREAD_MUTEX_INITIALIZER;   /* one command at a time */
static struct {
  int      da;          /* the device the answer is for; -1 nothing yet */
  int      state;       /* PS5TM_DT_OK, _UNSUPPORTED or _FAILED */
  int      temp_c;
  uint64_t at_ms;       /* ps5tm_mono_ms() of the answer */
  int      method;      /* DT_*: the method that gave a temperature for this device last, kept when the answer expires */
  char     why[WHY_LEN];/* the method that gave the temperature, or for a failure or "does not report" the step and the codes (shown next to the note, so a report says where it stopped) */
  uint64_t size;        /* the size of the drive's file system: with da the key, as another drive can get the same mount and da (audit 03.12.2026) */
  int      hung;        /* a command ran into its time limit: the answer (a failure) is kept as long as "does not report one" */
} g_mem[SLOTS] = {
  {-1, 0, 0, 0, 0, "", 0, 0}, {-1, 0, 0, 0, 0, "", 0, 0}, {-1, 0, 0, 0, 0, "", 0, 0}, {-1, 0, 0, 0, 0, "", 0, 0}, {-1, 0, 0, 0, 0, "", 0, 0},
  {-1, 0, 0, 0, 0, "", 0, 0}, {-1, 0, 0, 0, 0, "", 0, 0}, {-1, 0, 0, 0, 0, "", 0, 0}, {-1, 0, 0, 0, 0, "", 0, 0},
};

/* Commands under way (one at most, g_rd) and the end of the last one, under g_mu: an eject waits until the drives have been left alone for a while
   (ps5tm_drivetemp_wait_quiet). */
static int      g_busy;
static uint64_t g_last_end_ms;
static int      g_last_hung;
static unsigned g_reads;                 /* reads that sent commands to a drive since the app started (for the eject's state line) */

static unsigned
ttl_of(int state) {
  return state == PS5TM_DT_OK ? TTL_OK_MS : state == PS5TM_DT_UNSUPPORTED ? TTL_UNSUPPORTED_MS : TTL_FAILED_MS;
}

/* What the memory holds for this drive and device, when it is still good: 1 and the answer in state and temp, else 0. */
static int
recall(int slot, int da, uint64_t size, int *state, int *temp, char *why, size_t why_n) {
  int hit = 0;
  pthread_mutex_lock(&g_mu);
  const unsigned ttl = g_mem[slot].hung ? TTL_UNSUPPORTED_MS : ttl_of(g_mem[slot].state);
  if(g_mem[slot].da == da && g_mem[slot].size == size && g_mem[slot].at_ms && ps5tm_mono_ms() - g_mem[slot].at_ms < ttl) {
    *state = g_mem[slot].state;
    *temp  = g_mem[slot].temp_c;
    if(why && why_n) snprintf(why, why_n, "%s", g_mem[slot].why);
    hit = 1;
  }
  pthread_mutex_unlock(&g_mu);
  return hit;
}

/* The temperature of the drive mounted at `mount` (/mnt/usbN, /mnt/ext0) whose device is /dev/da<da> and whose file system has `size` bytes. Returns PS5TM_DT_OK
   (*temp_c set), _EJECT (an eject is under way or has just been: the drive was not touched), _BLOCKED (the last eject did not come back, so the eject is blocked:
   no drive is touched until it is allowed again), _UNSUPPORTED (it does not report one), _FAILED, or _PENDING (a command for another drive is under way and
   nothing is remembered yet). `why` (may be NULL) gets the method for _OK ("scsi_log_sense" or "ata_smart"), else the step and the codes of a failure or of
   "does not report". */
int
ps5tm_drivetemp_read(const char *mount, int da, uint64_t size, int *temp_c, char *why, size_t why_n) {
  if(why && why_n) why[0] = 0;
  int slot = ps5tm_drive_slot(mount);
  if(slot < 0 || da < 0 || da > 15) return PS5TM_DT_FAILED;
  int st = 0, t = 0;
  const int settling = ps5tm_usbeject_settling(mount);
  if(settling || ps5tm_usbeject_blocked()) {
    pthread_mutex_lock(&g_mu);
    g_mem[slot].da = -1;                                 /* what was remembered belongs to a drive that is going: the next one is asked afresh */
    g_mem[slot].method = DT_AUTO;
    pthread_mutex_unlock(&g_mu);
    return settling ? PS5TM_DT_EJECT : PS5TM_DT_BLOCKED;
  }
  if(recall(slot, da, size, &st, &t, why, why_n)) { if(temp_c) *temp_c = t; return st; }
  /* While any USB drive is being ejected, and for a while after it, no drive gets a command (the others share the bus and the console's USB stack with it;
     a drive re-announced after the eject is at its most fragile): what is remembered is shown, nothing is asked (03.12.2026). */
  if(ps5tm_usbeject_quiet()) return PS5TM_DT_EJECT;

  if(pthread_mutex_trylock(&g_rd) != 0) return PS5TM_DT_PENDING;
  pthread_mutex_lock(&g_mu);
  g_busy = 1;                                            /* marked first, asked second: an eject that claims after this sees it (wait_quiet), or this sees the eject */
  pthread_mutex_unlock(&g_mu);
  int gate = ps5tm_usbeject_quiet() ? 0 : ps5tm_drive_enter(mount);   /* counted first, asked second: an eject sees this reader, or this reader sees the eject */
  if(gate == 0) {
    pthread_mutex_lock(&g_mu);
    g_busy = 0;
    pthread_mutex_unlock(&g_mu);
    pthread_mutex_unlock(&g_rd);
    return PS5TM_DT_EJECT;
  }
  pthread_mutex_lock(&g_mu);
  int prefer = g_mem[slot].da == da && g_mem[slot].size == size ? g_mem[slot].method : DT_AUTO;   /* the method of this drive, not of one that sat here before */
  pthread_mutex_unlock(&g_mu);
  char w[WHY_LEN] = "";
  int used = DT_AUTO, hung = 0;
  int rc = cam_read(mount, da, prefer, &t, &used, &hung, w, sizeof(w));
  ps5tm_drive_leave(gate);

  pthread_mutex_lock(&g_mu);
  g_busy = 0;
  g_last_end_ms = ps5tm_mono_ms();
  g_last_hung = hung;
  g_reads++;
  if(rc == PS5TM_DT_EJECT && (!hung || ps5tm_usbeject_settling(mount))) {   /* stopped because a drive is being ejected: nothing to remember (see above) */
    if(ps5tm_usbeject_settling(mount)) {
      g_mem[slot].da = -1;
      g_mem[slot].method = DT_AUTO;
    }
    pthread_mutex_unlock(&g_mu);
    pthread_mutex_unlock(&g_rd);
    return rc;
  }
  /* a command that ran into its time limit before another drive's eject stopped the rest: this drive is remembered as not answering, as without
     the eject (audit 08.12.2026: else it was asked again at once) */
  const int ret = rc;
  if(rc == PS5TM_DT_EJECT) rc = PS5TM_DT_FAILED;
  const int was_hung = g_mem[slot].hung && g_mem[slot].da == da && g_mem[slot].size == size;
  if(g_mem[slot].da != da || g_mem[slot].size != size) g_mem[slot].method = DT_AUTO;
  if(rc == PS5TM_DT_OK || (rc == PS5TM_DT_FAILED && used != DT_AUTO)) g_mem[slot].method = used;
  g_mem[slot].size   = size;
  g_mem[slot].da     = da;
  g_mem[slot].state  = rc;
  g_mem[slot].temp_c = rc == PS5TM_DT_OK ? t : 0;
  g_mem[slot].at_ms  = ps5tm_mono_ms();
  g_mem[slot].hung   = rc != PS5TM_DT_OK && hung;
  snprintf(g_mem[slot].why, sizeof(g_mem[slot].why), "%s", w);
  pthread_mutex_unlock(&g_mu);
  pthread_mutex_unlock(&g_rd);
  /* once per drive that stops answering: a bridge that lets a command run out is not asked again for half an hour (it may reset itself, and an eject in that
     time is the one thing to keep away from it) */
  if(rc != PS5TM_DT_OK && hung && !was_hung)
    PS5TM_WARN("drive_temp_timeout", "%s antwortete nicht rechtzeitig auf die Abfrage der Temperatur; die App fragt das Laufwerk 30 Minuten lang nicht mehr.", mount);
  if(rc == PS5TM_DT_OK && temp_c) *temp_c = t;
  if(why && why_n) snprintf(why, why_n, "%s", w);
  return ret;
}

/* Waits until no command to a drive is under way and the last one ended at least gap_ms ago (twice that when it ran into its time limit), at most max_ms.
   Returns the time waited (0: nothing to wait for), -1 when max_ms was not enough. *ago_s (may be NULL): how many seconds ago the last command ended, when
   that was within the last minute, else -1. The caller has claimed the eject before (ps5tm_usbeject_quiet() is true): no new command begins meanwhile. */
int
ps5tm_drivetemp_wait_quiet(unsigned gap_ms, unsigned max_ms, int *ago_s) {
  const uint64_t start = ps5tm_mono_ms();
  if(ago_s) *ago_s = -1;
  for(;;) {
    pthread_mutex_lock(&g_mu);
    const int busy = g_busy;
    const uint64_t end = g_last_end_ms;
    const unsigned gap = g_last_hung ? gap_ms * 2 : gap_ms;
    pthread_mutex_unlock(&g_mu);
    const uint64_t now = ps5tm_mono_ms();
    if(ago_s && !busy && end && now - end < 60000) *ago_s = (int)((now - end) / 1000);
    if(!busy && (!end || now - end >= gap)) return (int)(now - start);
    if(now - start >= max_ms) return -1;
    usleep(100 * 1000);
  }
}

/* For the line the eject writes to the log before a drive is cut off: how many reads sent commands to a USB drive since the app started, and how many
   seconds ago the last one ended (-1: none). After a crash that line says whether the drives were asked at all (04.12.2026). */
void
ps5tm_drivetemp_stats(unsigned *reads, int *ago_s) {
  pthread_mutex_lock(&g_mu);
  if(reads) *reads = g_reads;
  if(ago_s) *ago_s = g_last_end_ms ? (int)((ps5tm_mono_ms() - g_last_end_ms) / 1000) : -1;
  pthread_mutex_unlock(&g_mu);
}

static pthread_mutex_t g_m2_mu = PTHREAD_MUTEX_INITIALIZER;   /* the M.2 memory below */
static pthread_mutex_t g_m2_rd = PTHREAD_MUTEX_INITIALIZER;   /* one read of the control node at a time */
static struct {
  int      state;       /* PS5TM_DT_*; only meaningful when at_ms != 0 */
  int      temp_c;
  uint64_t at_ms;
  char     why[WHY_LEN];
} g_m2;

/* The temperature of the M.2 expansion, from the control node of the console's storage driver (see the head of this file). On request only, remembered
   (10 s for a reading, 30 min when the node is not there or refuses us, one minute for any other failure), one read at a time. Returns PS5TM_DT_OK (*temp_c
   set, `why` "m2_ctl"), _UNSUPPORTED (no node, or it refuses: another firmware), _FAILED, or _PENDING (a read is under way and nothing is remembered). `why`
   (may be NULL) gets the step and the code of a failure. */
int
ps5tm_drivetemp_read_m2(int *temp_c, char *why, size_t why_n) {
  if(why && why_n) why[0] = 0;
  int hit = 0, st = 0, t = 0;
  char w[WHY_LEN] = "";
  pthread_mutex_lock(&g_m2_mu);
  if(g_m2.at_ms) {
    unsigned ttl = g_m2.state == PS5TM_DT_OK ? TTL_M2_OK_MS : ttl_of(g_m2.state);
    if(ps5tm_mono_ms() - g_m2.at_ms < ttl) {
      hit = 1;
      st = g_m2.state;
      t = g_m2.temp_c;
      snprintf(w, sizeof(w), "%s", g_m2.why);
    }
  }
  pthread_mutex_unlock(&g_m2_mu);
  if(!hit) {
    if(pthread_mutex_trylock(&g_m2_rd) != 0) return PS5TM_DT_PENDING;
    uint8_t buf[M2_BUF_LEN];
    int err = 0;
    memset(buf, 0, sizeof(buf));
    if(m2_ctl_read(buf, &err) != 0) {
      st = (err == ENOENT || err == ENOTTY || err == EPERM || err == EACCES || err == ENODEV) ? PS5TM_DT_UNSUPPORTED : PS5TM_DT_FAILED;
      snprintf(w, sizeof(w), "/dev/m2.ctl 0x%X: errno %d", (unsigned)M2_CTL_THERMAL, err);
    } else {
      int r = ps5tm_drivetemp_parse_m2(buf, sizeof(buf));
      if(r > 0) {
        st = PS5TM_DT_OK;
        t = r;
        snprintf(w, sizeof(w), "m2_ctl");
      } else {
        st = PS5TM_DT_FAILED;
        snprintf(w, sizeof(w), "/dev/m2.ctl: not a temperature (%d): %02X %02X %02X %02X", r, buf[0], buf[1], buf[2], buf[3]);
      }
    }
    pthread_mutex_lock(&g_m2_mu);
    g_m2.state  = st;
    g_m2.temp_c = st == PS5TM_DT_OK ? t : 0;
    g_m2.at_ms  = ps5tm_mono_ms();
    snprintf(g_m2.why, sizeof(g_m2.why), "%s", w);
    pthread_mutex_unlock(&g_m2_mu);
    pthread_mutex_unlock(&g_m2_rd);
  }
  if(st == PS5TM_DT_OK && temp_c) *temp_c = t;
  if(why && why_n) snprintf(why, why_n, "%s", w);
  return st;
}
