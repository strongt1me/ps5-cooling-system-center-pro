/* Host test of src/klog.c (30.11.2026): each read of kern.msgbuf continues the one before. The buffer is scripted here; what the page gets is
   checked line by line, above all the case of the audit: a read that ended inside a pattern that repeats must not lose the lines after it. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "klog.c"                                       /* the unit itself: ingest and the anchor are static */

static int fails, checks;
#define CHECK(c, ...) do { checks++; if(!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

/* ------------------------------------------------------------ stubs */
static char g_buf[1 << 20];
static uint64_t g_clock = 1000;
uint64_t ps5tm_mono_ms(void) { return g_clock; }
uint64_t ps5tm_now_ms(void) { return g_clock; }
char *
ps5tm_msgbuf_read(size_t *len_out) {
  size_t n = strlen(g_buf);
  char *c = malloc(n + 1);
  if(!c) return NULL;
  memcpy(c, g_buf, n + 1);
  *len_out = n;
  return c;
}

/* ------------------------------------------------------------ helpers */
static uint64_t cursor;
/* the buffer from lines (each "\n"-ended; the first is the ring's edge and is never taken) */
static void
set_buf(const char *const *lines, int n) {
  g_buf[0] = 0;
  strcat(g_buf, "edge\n");
  for(int i = 0; i < n; i++) { strcat(g_buf, lines[i]); strcat(g_buf, "\n"); }
}
/* what is new since the last call, joined with "|"; lost into *lost */
static void
take(char *out, size_t on, int *lost) {
  static ps5tm_klog_line_t got[64];
  uint64_t newest;
  int more;
  g_clock += 1000;
  unsigned n = ps5tm_klog_fetch(cursor, 64, got, &newest, &more, lost);
  out[0] = 0;
  for(unsigned i = 0; i < n; i++) {
    if(i) strncat(out, "|", on - strlen(out) - 1);
    strncat(out, got[i].marker ? "GAP" : got[i].text, on - strlen(out) - 1);
  }
  cursor = newest;
}

int
main(void) {
  char out[4096];
  int lost = 0;
  /* 1. the first read: everything (up to max) */
  const char *r1[] = { "a", "b", "c", "d", "e", "f", "g" };
  set_buf(r1, 7);
  take(out, sizeof out, &lost);
  CHECK(!strcmp(out, "a|b|c|d|e|f|g"), "first read, got %s", out);

  /* 2. new lines after it */
  const char *r2[] = { "a", "b", "c", "d", "e", "f", "g", "h", "i" };
  set_buf(r2, 9);
  take(out, sizeof out, &lost);
  CHECK(!strcmp(out, "h|i") && !lost, "two new lines, got %s", out);

  /* 3. the case of the audit: the last read ended inside a pattern that repeats (P Q R, as the app's own three lines every 5 s); then a
        unique line U, then the pattern again. The old anchor of six lines matched the newest repetition and U was lost. */
  const char *r3[] = { "a", "b", "c", "d", "e", "f", "g", "h", "i", "P", "Q", "R", "P", "Q", "R" };
  set_buf(r3, 15);
  take(out, sizeof out, &lost);
  CHECK(!strcmp(out, "P|Q|R|P|Q|R"), "pattern read, got %s", out);
  const char *r4[] = { "a", "b", "c", "d", "e", "f", "g", "h", "i", "P", "Q", "R", "P", "Q", "R", "U", "P", "Q", "R", "P", "Q", "R" };
  set_buf(r4, 22);
  take(out, sizeof out, &lost);
  CHECK(!strcmp(out, "U|P|Q|R|P|Q|R") && !lost, "the unique line after a repeating end is kept, got %s", out);

  /* 4. the ring turned over: its front is gone, the end of the last read is still there */
  const char *r5[] = { "P", "Q", "R", "P", "Q", "R", "U", "P", "Q", "R", "P", "Q", "R", "V", "W" };
  set_buf(r5, 15);
  take(out, sizeof out, &lost);
  CHECK(!strcmp(out, "V|W") && !lost, "front gone, end found, got %s", out);

  /* 5. the end of the last read is gone too: the marker, then all that is there */
  const char *r6[] = { "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8" };
  set_buf(r6, 8);
  take(out, sizeof out, &lost);
  CHECK(!strncmp(out, "GAP|x1|x2", 9), "nothing of the last read left: marker first, got %s", out);

  /* 6. nothing new */
  take(out, sizeof out, &lost);
  CHECK(out[0] == 0 && !lost, "nothing new, got %s", out);

  printf("klog: %d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
