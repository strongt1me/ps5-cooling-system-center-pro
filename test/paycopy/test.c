/* Host test of ps5tm_payload_copy in src/payloads.c (05.12.2026): a payload on a USB drive goes into the internal folder; a file
   of that name there stays unless the request says "replace", and then the new one takes its place in one step (written beside
   it, renamed over it). What is not a regular file is never replaced, and what is not a payload replaces nothing.
   run.sh names the folder "usb0" beside the test as the only USB drive (PS5TM_TEST_USB) and an empty data folder. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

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
static int copied_logged, replaced_logged, gate_open = 1;
void
ps5tm_log(const char *level, const char *code, const char *fmt, ...) {
  (void)level;
  (void)fmt;
  if(!strcmp(code, "payload_copied")) copied_logged++;
  if(!strcmp(code, "payload_replaced")) replaced_logged++;
}
int ps5tm_drive_enter(const char *path) { (void)path; return gate_open ? -1 : 0; }
void ps5tm_drive_leave(int gate) { (void)gate; }
int ps5tm_usbeject_settling(const char *path) { (void)path; return 0; }
void ps5tm_sysinfo_get(ps5tm_sysinfo_t *out) { memset(out, 0, sizeof(*out)); }
int ps4m_running(void) { return 0; }
int ps4m_standalone_active(char *why, size_t n) { (void)why; (void)n; return 0; }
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

  /* 10. The list shows the replaced file with its new size. */
  char *txt = ps5tm_payload_list();
  CHECK(txt && strstr(txt, "\"name\":\"tool.elf\"") && strstr(txt, "\"size\":9000"), "the list names tool.elf with 9000 bytes");
  free(txt);

  printf("paycopy: %d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
