/* Host test of ps5tm_payload_copy in src/payloads.c (05.12.2026): a payload on a USB drive goes into the internal folder; a file
   of that name there stays unless the request says "replace", and then the new one takes its place in one step (written beside
   it, renamed over it). What is not a regular file is never replaced, and what is not a payload replaces nothing. A copy that
   breaks off in the middle (the stick goes away while it is read, the stick gives fewer bytes than the file has, the write fails)
   leaves the old file whole and nothing beside it.
   run.sh names the folder "usb0" beside the test as the only USB drive (PS5TM_TEST_USB) and an empty data folder. */
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* The stick that goes away in the middle of a copy: once g_read_break_at is set, a read at or past that place of a file fails as the
   console's does then ("Device not configured"), or ends as if the file were over (g_read_break_eof). Sockets have no place and pass. */
static long g_read_break_at = -1;
static int  g_read_break_eof, g_read_broke;
static ssize_t
test_read(int fd, void *buf, size_t n) {
  if(g_read_break_at >= 0 && lseek(fd, 0, SEEK_CUR) >= g_read_break_at) {
    g_read_broke++;
    if(g_read_break_eof) return 0;
    errno = ENXIO;
    return -1;
  }
  return read(fd, buf, n);
}
#define read test_read

#include "payloads.c"                                   /* the unit itself */

static int fails, checks;
#define CHECK(c, ...) do { checks++; if(!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

/* ------------------------------------------------------------ stubs */
uint64_t
ps5tm_mono_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}
static int copied_logged, replaced_logged, fail_reason, gate_open = 1;
void
ps5tm_log(const char *level, const char *code, const char *fmt, ...) {
  (void)level;
  if(!strcmp(code, "payload_copied")) copied_logged++;
  if(!strcmp(code, "payload_replaced")) replaced_logged++;
  if(!strcmp(code, "payload_copy_failed")) {            /* its arguments: the name, then the reason (1 read, 2 write, 3 short, 4 too slow) */
    va_list ap;
    va_start(ap, fmt);
    (void)va_arg(ap, const char *);
    fail_reason = va_arg(ap, int);
    va_end(ap);
  }
}
int ps5tm_drive_enter(const char *path) { (void)path; return gate_open ? -1 : 0; }
void ps5tm_drive_leave(int gate) { (void)gate; }
int ps5tm_usbeject_settling(const char *path) { (void)path; return 0; }
void ps5tm_sysinfo_get(ps5tm_sysinfo_t *out) { memset(out, 0, sizeof(*out)); }
#undef pthread_create                                   /* ps5tm.h routes it through ps5tm_thread_create (crash handler per thread) */
int
ps5tm_thread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*start)(void *), void *arg) {
  return pthread_create(thread, attr, start, arg);
}

/* ------------------------------------------------------------ files */
/* A file that passes check_header (64-bit, little endian, x86-64, executable), `size` bytes, filled with `fill`. */
static void
put_elf(const char *path, size_t size, unsigned char fill) {
  unsigned char *b = malloc(size);
  memset(b, fill, size);
  memcpy(b, "\x7f" "ELF", 4);
  b[4] = 2; b[5] = 1;
  b[16] = 2; b[17] = 0;
  b[18] = 62; b[19] = 0;
  FILE *f = fopen(path, "wb");
  fwrite(b, 1, size, f);
  fclose(f);
  free(b);
}
static void
put_text(const char *path, const char *text) {
  FILE *f = fopen(path, "wb");
  fwrite(text, 1, strlen(text), f);
  fclose(f);
}
/* Size of the file and its last byte (the fill), -1 when it is not a regular file. */
static long
look(const char *path, int *fill) {
  struct stat st;
  if(lstat(path, &st) != 0 || !S_ISREG(st.st_mode)) return -1;
  FILE *f = fopen(path, "rb");
  if(!f) return -1;
  fseek(f, -1, SEEK_END);
  *fill = fgetc(f);
  fclose(f);
  return (long)st.st_size;
}
static int
there(const char *path) {
  struct stat st;
  return lstat(path, &st) == 0;
}

#define IN(name) PS5TM_DATA_DIR "/payloads/" name

int
main(void) {
  ps5tm_payload_result_t r;
  int fill = 0;

  /* 1. A new name: copied, nothing replaced. */
  put_elf("usb0/tool.elf", 6000, 0x11);
  int st = ps5tm_payload_copy("usb0", "", "tool.elf", 0, &r);
  CHECK(st == 200 && r.bytes == 6000 && !r.replaced, "new name: 200, 6000 bytes, not replaced (st %d, %llu, %d, %s)", st, (unsigned long long)r.bytes, r.replaced, r.code);
  CHECK(look(IN("tool.elf"), &fill) == 6000 && fill == 0x11, "new name: the file is there with its content");
  CHECK(copied_logged == 1 && replaced_logged == 0, "new name: logged as copied (%d, %d)", copied_logged, replaced_logged);

  /* 2. A newer version on the stick, asked without "replace": refused, the old one stays as it was. */
  put_elf("usb0/tool.elf", 9000, 0x22);
  st = ps5tm_payload_copy("usb0", "", "tool.elf", 0, &r);
  CHECK(st == 409 && !strcmp(r.code, "exists"), "same name without replace: 409 exists (st %d, %s)", st, r.code);
  CHECK(look(IN("tool.elf"), &fill) == 6000 && fill == 0x11, "same name without replace: the old file is untouched");
  CHECK(!strstr(r.msg, "löschen"), "the refusal no longer sends the user to delete first: %s", r.msg);

  /* 3. With "replace": the new one takes its place, nothing is left beside it. */
  st = ps5tm_payload_copy("usb0", "", "tool.elf", 1, &r);
  CHECK(st == 200 && r.bytes == 9000 && r.replaced, "replace: 200, 9000 bytes, replaced (st %d, %llu, %d, %s)", st, (unsigned long long)r.bytes, r.replaced, r.code);
  CHECK(look(IN("tool.elf"), &fill) == 9000 && fill == 0x22, "replace: the new content is there (%ld, %02x)", look(IN("tool.elf"), &fill), fill);
  CHECK(!there(IN(".tool.elf.part")), "replace: no part file left");
  CHECK(copied_logged == 1 && replaced_logged == 1, "replace: logged as replaced (%d, %d)", copied_logged, replaced_logged);

  /* 4. "replace" for a name that is not there yet is a plain copy. */
  put_elf("usb0/payloads/other.elf", 5000, 0x33);
  st = ps5tm_payload_copy("usb0", "payloads", "other.elf", 1, &r);
  CHECK(st == 200 && !r.replaced, "replace without a file there: 200, not replaced (st %d, %d)", st, r.replaced);
  CHECK(look(IN("other.elf"), &fill) == 5000 && fill == 0x33, "replace without a file there: copied");

  /* 5. What is on the stick is not a payload: it replaces nothing. */
  put_text("usb0/tool.elf", "this is not a program, however long the text may be; it only has to pass the size check of the "
                            "module, which wants a little more than a header before it looks at the beginning of the file ..");
  st = ps5tm_payload_copy("usb0", "", "tool.elf", 1, &r);
  CHECK(st == 400 && (!strcmp(r.code, "not_a_payload")), "broken source: 400 not_a_payload (st %d, %s)", st, r.code);
  CHECK(look(IN("tool.elf"), &fill) == 9000 && fill == 0x22, "broken source: the internal file is untouched");

  /* 6. A folder of that name in the internal folder is never replaced. */
  put_elf("usb0/dir.elf", 6000, 0x44);
  mkdir(IN("dir.elf"), 0755);
  st = ps5tm_payload_copy("usb0", "", "dir.elf", 1, &r);
  struct stat sb;
  CHECK(st == 400 && !strcmp(r.code, "not_a_file"), "folder of that name: 400 not_a_file (st %d, %s)", st, r.code);
  CHECK(lstat(IN("dir.elf"), &sb) == 0 && S_ISDIR(sb.st_mode), "folder of that name: still a folder");
  st = ps5tm_payload_copy("usb0", "", "dir.elf", 0, &r);
  CHECK(st == 409 && !strcmp(r.code, "exists"), "folder of that name without replace: 409 exists (st %d, %s)", st, r.code);

  /* 7. Nor a link: neither the link nor what it points to changes. */
  put_elf("usb0/link.elf", 6000, 0x55);
  put_elf(PS5TM_DATA_DIR "/elsewhere.elf", 7000, 0x66);
  CHECK(symlink(PS5TM_DATA_DIR "/elsewhere.elf", IN("link.elf")) == 0, "symlink made");
  st = ps5tm_payload_copy("usb0", "", "link.elf", 1, &r);
  CHECK(st == 400 && !strcmp(r.code, "not_a_file"), "link of that name: 400 not_a_file (st %d, %s)", st, r.code);
  CHECK(lstat(IN("link.elf"), &sb) == 0 && S_ISLNK(sb.st_mode), "link of that name: still a link");
  CHECK(look(PS5TM_DATA_DIR "/elsewhere.elf", &fill) == 7000 && fill == 0x66, "link of that name: its target is untouched");

  /* 8. The drive is being ejected (the gate refuses): nothing is read, the internal file stays. */
  put_elf("usb0/tool.elf", 8000, 0x77);
  gate_open = 0;
  st = ps5tm_payload_copy("usb0", "", "tool.elf", 1, &r);
  gate_open = 1;
  CHECK(st == 409 && !strcmp(r.code, "drive_ejecting"), "drive being ejected: 409 drive_ejecting (st %d, %s)", st, r.code);
  CHECK(look(IN("tool.elf"), &fill) == 9000 && fill == 0x22, "drive being ejected: the internal file is untouched");

  /* 9. A drive that is not there, a path in the name. */
  st = ps5tm_payload_copy("usb7", "", "tool.elf", 1, &r);
  CHECK(st == 404 && !strcmp(r.code, "usb_not_found"), "unknown drive: 404 (st %d, %s)", st, r.code);
  st = ps5tm_payload_copy("usb0", "", "../tool.elf", 1, &r);
  CHECK(st == 400 && !strcmp(r.code, "invalid_name"), "a path as the name: 400 (st %d, %s)", st, r.code);

  /* 10. A copy that breaks off in the middle of replacing: the old file stays whole, nothing is left beside it, and the next try works. */
  put_elf("usb0/big.elf", 200000, 0x91);
  st = ps5tm_payload_copy("usb0", "", "big.elf", 0, &r);
  CHECK(st == 200 && r.bytes == 200000, "big.elf: first version copied (st %d, %s)", st, r.code);
  put_elf("usb0/big.elf", 300000, 0x92);
  const int replaced_before = replaced_logged;

  g_read_break_at = 2 * 64 * 1024;                      /* two blocks arrive, then the stick is gone */
  g_read_break_eof = 0;
  g_read_broke = 0;
  st = ps5tm_payload_copy("usb0", "", "big.elf", 1, &r);
  g_read_break_at = -1;
  CHECK(st == 503 && !strcmp(r.code, "copy_failed") && g_read_broke == 1 && fail_reason == 1, "stick gone while reading: 503 copy_failed, reason 1 (st %d, %s, %d, %d)", st, r.code, g_read_broke, fail_reason);
  CHECK(look(IN("big.elf"), &fill) == 200000 && fill == 0x91, "stick gone while reading: the old file is whole (%ld, %02x)", look(IN("big.elf"), &fill), fill);
  CHECK(!there(IN(".big.elf.part")), "stick gone while reading: no part file left");

  g_read_break_at = 2 * 64 * 1024;                      /* the stick gives fewer bytes than the file has */
  g_read_break_eof = 1;
  g_read_broke = 0;
  st = ps5tm_payload_copy("usb0", "", "big.elf", 1, &r);
  g_read_break_at = -1;
  g_read_break_eof = 0;
  CHECK(st == 503 && !strcmp(r.code, "copy_failed") && g_read_broke == 1 && fail_reason == 3, "file ends early: 503 copy_failed, reason 3 (st %d, %s, %d, %d)", st, r.code, g_read_broke, fail_reason);
  CHECK(look(IN("big.elf"), &fill) == 200000 && fill == 0x91, "file ends early: the old file is whole");
  CHECK(!there(IN(".big.elf.part")), "file ends early: no part file left");

  struct rlimit was, low;                               /* the write fails after 100000 bytes (EFBIG, as a full or failing target would) */
  getrlimit(RLIMIT_FSIZE, &was);
  low = was;
  low.rlim_cur = 100000;
  signal(SIGXFSZ, SIG_IGN);
  setrlimit(RLIMIT_FSIZE, &low);
  st = ps5tm_payload_copy("usb0", "", "big.elf", 1, &r);
  setrlimit(RLIMIT_FSIZE, &was);
  CHECK(st == 503 && !strcmp(r.code, "copy_failed") && fail_reason == 2, "write fails in the middle: 503 copy_failed, reason 2 (st %d, %s, %d)", st, r.code, fail_reason);
  CHECK(look(IN("big.elf"), &fill) == 200000 && fill == 0x91, "write fails in the middle: the old file is whole");
  CHECK(!there(IN(".big.elf.part")), "write fails in the middle: no part file left");
  CHECK(replaced_logged == replaced_before, "none of the broken copies is logged as replaced (%d, %d)", replaced_logged, replaced_before);

  st = ps5tm_payload_copy("usb0", "", "big.elf", 1, &r);
  CHECK(st == 200 && r.bytes == 300000 && r.replaced, "the next try replaces (st %d, %llu, %d, %s)", st, (unsigned long long)r.bytes, r.replaced, r.code);
  CHECK(look(IN("big.elf"), &fill) == 300000 && fill == 0x92, "the next try: the new content is there");
  CHECK(!there(IN(".big.elf.part")), "the next try: no part file left");

  /* 12. "Zu Payloads hinzufügen" of the file manager (21.12.2026): a file of any folder, with the same rules; the page's own route cannot name one. */
  mkdir("woanders", 0755);
  put_elf("woanders/neu.elf", 7000, 0x41);
  st = ps5tm_payload_copy_file("/kein-ordner", "neu.elf", 0, &r);
  CHECK(st == 404, "a folder that is not there: 404 (st %d, %s)", st, r.code);
  char wo[600], cw[500];
  CHECK(getcwd(cw, sizeof(cw)) != NULL, "getcwd");
  snprintf(wo, sizeof(wo), "%s/woanders", cw);
  st = ps5tm_payload_copy_file(wo, "neu.elf", 0, &r);
  CHECK(st == 200 && r.bytes == 7000 && look(IN("neu.elf"), &fill) == 7000 && fill == 0x41, "a file of another folder is added (st %d, %s)", st, r.code);
  put_elf("woanders/neu.elf", 7100, 0x42);
  st = ps5tm_payload_copy_file(wo, "neu.elf", 0, &r);
  CHECK(st == 409 && !strcmp(r.code, "exists") && look(IN("neu.elf"), &fill) == 7000, "the name is taken: 409, the old one stays (st %d, %s)", st, r.code);
  st = ps5tm_payload_copy_file(wo, "neu.elf", 1, &r);
  CHECK(st == 200 && r.replaced && look(IN("neu.elf"), &fill) == 7100 && fill == 0x42, "replace takes its place (st %d, %s)", st, r.code);
  st = ps5tm_payload_copy_file(wo, "neu.txt", 0, &r);
  CHECK(st == 400 && !strcmp(r.code, "invalid_name"), "not an .elf: 400 (st %d, %s)", st, r.code);
  st = ps5tm_payload_copy_file(PL_DIR, "neu.elf", 1, &r);
  CHECK(st == 409 && !strcmp(r.code, "already_there") && look(IN("neu.elf"), &fill) == 7100, "a file that is a payload already: 409, untouched (st %d, %s)", st, r.code);
  st = ps5tm_payload_start("file", wo, "", "neu.elf", &r);
  CHECK(st == 400 && !strcmp(r.code, "invalid_source"), "the page's own start route names no folder (st %d, %s)", st, r.code);
  FILE *tf = fopen("woanders/text.elf", "wb"); if(tf) { for(int i = 0; i < 300; i++) fputs("kein ELF ", tf); fclose(tf); }
  st = ps5tm_payload_start_file(wo, "text.elf", &r);
  CHECK(st == 400 && !strcmp(r.code, "not_a_payload"), "a text named .elf is not started (st %d, %s)", st, r.code);

  /* 11. The list shows the replaced file with its new size. */
  char *txt = ps5tm_payload_list();
  CHECK(txt && strstr(txt, "\"name\":\"tool.elf\"") && strstr(txt, "\"size\":9000"), "the list names tool.elf with 9000 bytes");
  free(txt);

  printf("paycopy: %d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
