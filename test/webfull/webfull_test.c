/* Host test of src/webfull.c: the browser app over the whole TV. The menu of the console is played: a stretch of memory with scripts in it, built
   here from scratch. With a folder of scripts read from a console as the argument (*.hbc) the same is tried on those, and the changed ones are
   written to <folder>/out. */
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "ps5tm.h"
#include "webfull.h"

static int g_bad;
#define CHECK(x) do { if(!(x)) { printf("FEHLER Zeile %d: %s\n", __LINE__, #x); g_bad++; } } while(0)

void ps5tm_log(const char *l, const char *c, const char *f, ...) { (void)l; (void)c; (void)f; }
uint64_t ps5tm_mono_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000; }

int ps5tm_thread_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *x) { return (pthread_create)(t, a, f, x); }   /* in brackets: ps5tm.h turns the plain name into this function */


/* ---- the console */

#define BASE   0x880000000ull
#define STEP   0x100000u
#define STEPS  80u
static uint8_t *g_mem, *g_before;
static int g_pid = 61, g_pid_fails, g_change_rc, g_link_rc, g_changes, g_reads, g_links;
enum { OWN, READER, DEBUGGER };                /* as in webfull.c */
static int g_who, g_locked, g_lock_rc, g_switches;
/* the menu under a debugger: 0 runs freely, 1 runs and will stop, 2 stands still and the debugger has seen it */
static int g_held, g_first[4], g_firsts, g_stop_after, g_detach_fails, g_continue_fails, g_write_fails, g_holds;
static char g_uri[2048];
static unsigned g_link_w, g_link_h;
static uint8_t *g_w, *g_h;                     /* the two sizes in the played memory */

int webfull_menu_pid(void) { if(g_pid_fails > 0) { g_pid_fails--; return -2; } return g_pid; }   /* -2: the process table could not be read */
int webfull_menu_heap(int pid, uint64_t *s, uint64_t *e) { (void)pid; CHECK(g_locked == 1 && g_who == OWN); *s = BASE + 0x3000; *e = BASE + STEP * STEPS; return 0; }

int
webfull_menu_read(int pid, uint64_t at, void *out, size_t len) {
  g_reads++;
  CHECK(g_locked == 1 && g_who == READER);
  if(pid != g_pid || at < BASE || at + len > BASE + (uint64_t)STEP * STEPS) return -EFAULT;
  memcpy(out, g_mem + (at - BASE), len);
  return 0;
}

static int g_lock_hold;                        /* another part of the app has the lock */
int webfull_lock(int wait_ms) { (void)wait_ms; while(__atomic_load_n(&g_lock_hold, __ATOMIC_ACQUIRE)) usleep(500); if(g_lock_rc) return g_lock_rc; CHECK(!g_locked); g_locked = 1; return 0; }
void webfull_unlock(void) { CHECK(g_locked == 1 && g_who == OWN); g_locked = 0; }
int webfull_identity(int who) { CHECK(g_locked == 1); g_switches += g_who != who; g_who = who; return 0; }

int
webfull_trace_attach(int pid) {
  CHECK(g_who == DEBUGGER && g_held == 0);
  if(pid != g_pid) return -ESRCH;
  if(g_change_rc) return g_change_rc;
  g_held = 1;
  g_holds++;
  return 0;
}

int
webfull_trace_wait(int pid, int *sig) {
  CHECK(g_who == DEBUGGER && pid == g_pid && g_held == 1);      /* a menu that stands still says so once */
  if(g_stop_after < 0) return g_stop_after;
  if(g_stop_after > 0) { g_stop_after--; return 0; }
  g_held = 2;
  *sig = g_firsts ? g_first[--g_firsts] : 17;
  return 1;
}

int
webfull_trace_continue(int pid, int sig) {
  CHECK(g_who == DEBUGGER && pid == g_pid && g_held == 2 && sig != 17 && sig != 0);
  if(g_continue_fails) { g_continue_fails--; return -EBUSY; }
  g_held = 1;
  return 0;
}

int
webfull_trace_detach(int pid) {
  CHECK(g_who == DEBUGGER && pid == g_pid);
  if(g_held != 2) return -EBUSY;
  if(g_detach_fails) { g_detach_fails--; return -EIO; }
  g_held = 0;
  return 0;
}

int
webfull_trace_copy(int write, int pid, uint64_t at, void *data, size_t len) {
  CHECK(g_who == DEBUGGER && pid == g_pid && g_held == 2 && !g_firsts);
  if(write && g_write_fails && --g_write_fails == 0) return -EIO;
  if(write) memcpy(g_mem + (at - BASE), data, len);
  else memcpy(data, g_mem + (at - BASE), len);
  static int last;
  if(write && last != g_holds) { last = g_holds; g_changes++; }                  /* one change = one stop in which something was written */
  return 0;
}

/* nothing left behind: the menu runs, the app has its own identity, the lock is free */
#define CLEAN() CHECK(g_held == 0 && g_who == OWN && g_locked == 0)

int
webfull_open_link(const char *uri) {
  CLEAN();
  snprintf(g_uri, sizeof(g_uri), "%s", uri);
  g_links++;
  if(g_w) { g_link_w = g_w[0] | (unsigned)g_w[1] << 8; g_link_h = g_h[0] | (unsigned)g_h[1] << 8; }
  return g_link_rc;
}

/* the console's own way: the usual card, nothing in the menu changed */
static int g_plains, g_plain_rc;
int
webfull_open_plain(const char *url) {
  CLEAN();
  CHECK(strstr(url, "http://127.0.0.1:8086/?") == url);
  g_plains++;
  return g_plain_rc;
}

/* the token of the last link: the page the menu opens asks for itself with it */
static unsigned long long
token_of(const char *uri) {
  const char *p = strstr(uri, "t%3D");
  return p ? strtoull(p + 4, NULL, 10) : 0;
}


/* ---- the played scripts */

static uint8_t *
put(uint8_t *p, int n, ...) {
  va_list a;
  va_start(a, n);
  for(int i = 0; i < n; i++) *p++ = (uint8_t)va_arg(a, int);
  va_end(a);
  return p;
}

static void wr32(uint8_t *p, uint32_t v) { for(int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }

/* The two limits, as functions of the card part that both scripts contain. */
static uint8_t *
limits(uint8_t *p) {
  p = put(p, 28, 0x6a, 8, 1, 0x6a, 1, 2, 0x6d, 2, 0x72, 1, 0, 0, 0xa6, 0x43, 8, 1, 8, 0, 8, 0x98, 0x3a, 0, 2, 0x30, 3, 0x5a, 0, 0);
  return put(p, 28, 0x6a, 8, 1, 0x6a, 2, 3, 0x6d, 1, 0xd8, 6, 0, 0, 0xa6, 0x43, 8, 1, 8, 0, 8, 0x98, 0x3a, 0, 2, 0x30, 3, 0x5a, 0, 0);
}

/* one script into step s: code at code_at, strings and constants behind it */
enum { W_ID = 7, H_ID = 9, M_ID = 300, R_ID = 301, D_ID = 302, P_ID = 303, SAY_ID = 304, BIG_ID = 305, CARD_ID = 306, HIDE_ID = 307,
       STATE_ID = 40, DEF_ID = 41, SET_ID = 42, STRINGS = 308 };
static uint8_t *
script(unsigned s, uint32_t size) {
  uint8_t *b = g_mem + s * STEP + 0x4000;
  memset(b, 0, STEP - 0x4000);
  memcpy(b, "RNPSHEDR", 8);
  wr32(b + 28, 0x80);
  wr32(b + 36, size);
  b += 0x80;
  static const uint8_t magic[12] = {0xc6, 0x1f, 0xbc, 0x03, 0xc1, 0x03, 0x19, 0x1f, 89, 0, 0, 0};
  memcpy(b, magic, 12);
  wr32(b + 32, size);
  wr32(b + 40, 2);                             /* functions */
  wr32(b + 44, 1); wr32(b + 48, 3); wr32(b + 52, STRINGS); wr32(b + 56, 1);
  static const struct { int id; const char *t; } word[] = {{W_ID, "width"}, {H_ID, "height"}, {M_ID, "sizeM"}, {R_ID, "resize"},
                                                            {D_ID, "DEFAULT"}, {P_ID, "preset"}, {SAY_ID, "msgid_resize_small"}, {BIG_ID, "msgid_resize_medium"},
                                                            {CARD_ID, "cardSize"}, {HIDE_ID, "hideHeader"}, {STATE_ID, "state"}, {DEF_ID, "default"},
                                                            {SET_ID, "setState"}};
  uint8_t *str = b + 128 + 32 + 4 + 12, *text = str + 4 * STRINGS + 8;
  uint32_t n = 1;
  for(unsigned i = 0; i < sizeof(word) / sizeof(word[0]); i++) {
    const uint32_t len = (uint32_t)strlen(word[i].t);
    wr32(str + 4 * word[i].id, n << 1 | len << 24);
    memcpy(text + n, word[i].t, len);
    n += len;
  }
  wr32(b + 60, n);
  uint8_t *keys = text + ((n + 3) & ~3u);
  wr32(b + 84, 13);
  put(keys, 13, 0x51, 1, 1, 0x63, W_ID, H_ID, 3, 0x62, H_ID, W_ID, 0x61, 1, 0);          /* the first hit is at 3, with a count of 3 */
  wr32(b + 88, 5 + 9 + 1);
  put(keys + 16, 15, 0x71, 1, 0, 0, 0, 0x72, 0x80, 7, 0, 0, 0x38, 4, 0, 0, 0);          /* at 5 */
  return b;
}

#define LINK_SIZE    0x60000u
#define BROWSER_SIZE 0xa0000u
static uint8_t *g_both, *g_toggle;
static int g_no_both, g_no_words;

static void
link_script(unsigned s, uint32_t at) {
  uint8_t *b = script(s, LINK_SIZE), *p = limits(b + at);
  uint8_t *f = p;
  p = put(p, 19, 0x84, 0x6a, 3, 1, 0x6d, 1, 0xd0, 1, 0, 0, 0x6d, 7, 4, 6, 0, 0, 0x85, 0, 4);
  g_w = f + 12;
  p = put(p, 6, 0x8f, 0xf5, 0, 0, 0, 4);
  g_both = p + 4;
  p = put(p, 30, 0x90, 9, 10, 0x8f, g_no_both ? 0x9e : 0x9d, 0, 0, 0, 4, 3, 9, 0x71, 5, 0x84, 0x24, 0x3d, 9, 5, 0xee, 3, 8, 0x3e, 8, 5, 4, 0x9d, 3, 5, 0x3d, 5);
  g_h = p + 6;
  put(p, 30, 0x3d, 1, 3, 0xfe, 0x6d, 3, 0x2a, 3, 0, 0, 0x3d, 1, 3, 0x91, 3, 3, 0x3e, 3, 1, 0x5e, 0x3f, 3, 1, 0x3d, 1, 4, 0x6c, 0x3e, 1, 3);
}

static void
browser_script(unsigned s, uint32_t at) {
  uint8_t *b = script(s, BROWSER_SIZE), *p = limits(b + 0x9000);
  (void)p;
  p = g_toggle = b + at;
  p = put(p, 18, 0x29, 0, 0, 0x2e, 1, 0, 0, 0x34, 1, 1, 1, STATE_ID, 0x35, 1, 1, 2, CARD_ID & 255, CARD_ID >> 8);
  p = put(p, 18, 0x29, 2, 2, 0x2e, 2, 2, 19, 0x34, 2, 2, 3, DEF_ID, 0x35, 4, 2, 4, M_ID & 255, M_ID >> 8);
  p = put(p, 14, 0x34, 3, 1, 5, W_ID, 0x34, 2, 4, 5, W_ID, 0xbc, 18, 3, 2);
  p = put(p, 14, 0x34, 2, 1, 6, H_ID, 0x34, 1, 4, 6, H_ID, 0xba, 26, 2, 1);
  p = put(p, 22, 0x2e, 3, 0, 0, 0x35, 2, 3, 7, R_ID & 255, R_ID >> 8, 0x71, 1, BIG_ID & 255, BIG_ID >> 8, 0x52, 1, 2, 3, 4, 1, 0x8c, 33);
  p = put(p, 10, 0x2e, 3, 0, 0, 0x35, 2, 3, 7, R_ID & 255, R_ID >> 8);
  p = put(p, 15, 3, 1, 0x71, 0, D_ID & 255, D_ID >> 8, 0x3e, 1, 0, P_ID & 255, P_ID >> 8, 0x71, 0, SAY_ID & 255, SAY_ID >> 8);
  p = put(p, 10, 0x52, 0, 2, 3, 1, 0, 0x74, 0, 0x5a, 0);
  CHECK(p == g_toggle + 121);
  /* other functions of the card: the words that the new function needs are read there */
  p = put(p + 700, 10, 0x35, 2, 1, 7, CARD_ID & 255, CARD_ID >> 8, 0x34, 2, 4, 4);
  if(!(g_no_words & 1)) p = put(p, 1, SET_ID);
  if(!(g_no_words & 2)) put(p + 6000, 6, 0x35, 1, 1, 5, HIDE_ID & 255, HIDE_ID >> 8);
}

static void
menu_fresh(void) {
  webfull_test_reset();
  memset(g_mem, 0, (size_t)STEP * STEPS);
  g_no_both = g_no_words = 0;
  script(2, 0x8000);
  link_script(5, 0x3000);
  script(6, 0x9000);
  limits(g_mem + 6 * STEP + 0x4080 + 0x3000);                 /* a third script with the same limits: never touched */
  browser_script(9, 0x4000);
  memcpy(g_before, g_mem, (size_t)STEP * STEPS);
  g_change_rc = g_link_rc = g_changes = g_reads = g_links = g_lock_rc = g_switches = g_plains = g_plain_rc = 0;
  g_held = g_firsts = g_stop_after = g_detach_fails = g_continue_fails = g_write_fails = 0;
  g_uri[0] = 0;
  g_link_w = g_link_h = 0;
}

static int width(void)  { return g_w[0] | g_w[1] << 8; }
static int height(void) { return g_h[0] | g_h[1] << 8; }
static size_t changed(void) { size_t n = 0; for(size_t i = 0; i < (size_t)STEP * STEPS; i++) n += g_mem[i] != g_before[i]; return n; }

/* ---- the function of the square button, run as the menu would: only the instructions that it uses */

enum { UNDEF, NUMBER, BOOL, WORD, OBJECT, RESIZE, SET_STATE };
typedef struct object object_t;
typedef struct { int kind, n; object_t *o; char word[32]; } value_t;
struct object { int cls, count; struct { char name[32]; value_t v; } p[8]; };  /* cls: objects of the same build */

static object_t g_size, g_normal, g_default, g_module, g_state, g_this, g_new[4];
static int g_news, g_resizes, g_states;
static char g_said[32];
static struct { int cls; char name[32]; } g_cache[8][8];                       /* how the menu remembers where it found a word */

static const uint8_t *rd(const uint8_t *p, int n, uint32_t *v) { *v = 0; for(int i = 0; i < n; i++) *v |= (uint32_t)p[i] << (8 * i); return p + n; }

static const uint8_t *
part(const uint8_t *b, int which) {
  static const uint8_t at[9] = {40, 44, 48, 52, 56, 60, 80, 84, 88}, each[9] = {16, 4, 4, 4, 8, 1, 1, 1, 1};
  const uint8_t *p = b + 128;
  for(int i = 0; i < which; i++) { uint32_t n; rd(b + at[i], 4, &n); p = b + (((size_t)(p - b) + n * each[i] + 3) & ~(size_t)3); }
  return p;
}

static void
word(const uint8_t *b, uint32_t id, char *out) {
  uint32_t e;
  rd(part(b, 3) + 4 * id, 4, &e);
  snprintf(out, 32, "%.*s", (int)(e >> 24), (const char *)part(b, 5) + ((e >> 1) & 0x7fffff));
}

static value_t *
member(object_t *o, const char *name) {
  for(int i = 0; i < o->count; i++) if(!strcmp(o->p[i].name, name)) return &o->p[i].v;
  return NULL;
}

static void
set(object_t *o, const char *name, value_t v) {
  value_t *m = member(o, name);
  if(m) { *m = v; return; }
  CHECK(o->count < 8);
  snprintf(o->p[o->count].name, 32, "%s", name);
  o->p[o->count++].v = v;
}

static value_t num(int n) { return (value_t){.kind = NUMBER, .n = n}; }
static value_t obj(object_t *o) { return (value_t){.kind = OBJECT, .o = o}; }

static void
call(const value_t *f, const value_t *self, const value_t *a, const value_t *b) {
  CHECK(self->kind == OBJECT && self->o == &g_this && a->kind == OBJECT);
  if(a->kind != OBJECT) return;
  if(f->kind == SET_STATE) {
    g_states++;
    for(int i = 0; i < a->o->count; i++) set(&g_state, a->o->p[i].name, a->o->p[i].v);
  } else {                                     /* resize(size, what is read out): the card takes the size and keeps it as its state */
    CHECK(f->kind == RESIZE);
    g_resizes++;
    g_size = *a->o;
    set(&g_state, "cardSize", obj(&g_size));
    snprintf(g_said, sizeof(g_said), "%s", b && b->kind == WORD ? b->word : "");
  }
}

/* One press of the button. */
static void
press(const uint8_t *b, const uint8_t *code) {
  value_t v[5];
  int env[5];
  memset(v, 0, sizeof(v));
  for(int i = 0; i < 5; i++) env[i] = -1;
  g_news = 0;
  g_said[0] = 0;
  const uint8_t *p = code;
  for(int steps = 0;; steps++) {
    uint32_t w;
    char name[32];
    CHECK(p >= code && p < code + 121 && steps < 60);
    if(p < code || p >= code + 121 || steps >= 60) return;
    if(p[0] != 0x8c && p[0] != 0x8e && p[0] != 0xbc && p[0] != 0xba) CHECK(p[1] < 5);   /* registers; the jumps have their way there */
    switch(p[0]) {
      case 0x29: env[p[1]] = p[2]; p += 3; break;
      case 0x2e:
        CHECK(p[2] < 5 && (env[p[2]] == 0 || env[p[2]] == 2));
        if(env[p[2]] == 0) { CHECK(p[3] == 0); v[p[1]] = obj(&g_this); } else v[p[1]] = obj(&g_module);
        p += 4;
        break;
      case 0x34: case 0x35: {
        const int n = p[0] == 0x34 ? 1 : 2;
        rd(p + 4, n, &w);
        word(b, w, name);
        CHECK(v[p[2]].kind == OBJECT && p[3] > 0 && p[3] < 8);                 /* 7 is the highest place the function has */
        if(v[p[2]].kind != OBJECT) return;
        object_t *o = v[p[2]].o;
        for(int i = 0; i < 8; i++) {
          if(g_cache[p[3]][i].cls == 0) { g_cache[p[3]][i].cls = o->cls; snprintf(g_cache[p[3]][i].name, 32, "%s", name); }
          if(g_cache[p[3]][i].cls == o->cls) { CHECK(!strcmp(g_cache[p[3]][i].name, name)); break; }
        }
        const value_t *m = member(o, name);
        v[p[1]] = m ? *m : (value_t){0};
        p += 4 + n;
        break;
      }
      case 0x0f: {
        const value_t *x = &v[p[2]], *y = &v[p[3]];
        v[p[1]] = (value_t){.kind = BOOL, .n = x->kind == y->kind && x->n == y->n};
        p += 4;
        break;
      }
      case 0x03: CHECK(g_news < 4); g_new[g_news] = (object_t){.cls = 90}; v[p[1]] = obj(&g_new[g_news++]); p += 2; break;
      case 0x01: {                             /* keys and values from the constants of the script */
        uint32_t count, k, at;
        rd(p + 4, 2, &count); rd(p + 6, 2, &k); rd(p + 8, 2, &at);
        const uint8_t *key = part(b, 7) + k, *val = part(b, 8) + at;
        CHECK((key[0] >> 4) == 6 && (key[0] & 15u) >= count && (val[0] >> 4) == 7 && (val[0] & 15u) >= count);
        g_new[g_news] = (object_t){.cls = g_normal.cls};
        for(uint32_t i = 0; i < count; i++) { word(b, key[1 + i], name); rd(val + 1 + 4 * i, 4, &w); set(&g_new[g_news], name, num((int)w)); }
        v[p[1]] = obj(&g_new[g_news++]);
        p += 10;
        break;
      }
      case 0x3e: rd(p + 3, 2, &w); word(b, w, name); CHECK(v[p[1]].kind == OBJECT && !member(v[p[1]].o, name)); set(v[p[1]].o, name, v[p[2]]); p += 5; break;
      case 0x71: rd(p + 2, 2, &w); v[p[1]] = (value_t){.kind = WORD}; word(b, w, v[p[1]].word); p += 4; break;
      case 0x74: v[p[1]] = (value_t){0}; p += 2; break;
      case 0x51: call(&v[p[2]], &v[p[3]], &v[p[4]], NULL); v[p[1]] = (value_t){0}; p += 5; break;
      case 0x52: call(&v[p[2]], &v[p[3]], &v[p[4]], &v[p[5]]); v[p[1]] = (value_t){0}; p += 6; break;
      case 0x8c: p += (int8_t)p[1]; break;
      case 0x8e: CHECK(v[p[2]].kind == BOOL); p += v[p[2]].n ? (int8_t)p[1] : 3; break;
      case 0xbc: case 0xba: {                  /* jumps when the two are not the same (0xbc), or are (0xba) */
        const value_t *x = &v[p[2]], *y = &v[p[3]];
        const int same = x->kind == y->kind && x->n == y->n;
        p += same == (p[0] == 0xba) ? (int8_t)p[1] : 4;
        break;
      }
      case 0x5a: CHECK(v[p[1]].kind == UNDEF); return;
      default: printf("FEHLER: Befehl 0x%02x an Stelle %d\n", p[0], (int)(p - code)); g_bad++; return;
    }
  }
}

/* The card as a link opened it. */
static void
card(int w, int h, int bare) {
  g_normal = (object_t){.cls = 1}; set(&g_normal, "width", num(1540)); set(&g_normal, "height", num(810));
  g_size = (object_t){.cls = 1}; set(&g_size, "width", num(w)); set(&g_size, "height", num(h));
  g_default = (object_t){.cls = 2}; set(&g_default, "sizeM", obj(&g_normal));
  g_module = (object_t){.cls = 3}; set(&g_module, "default", obj(&g_default));
  g_state = (object_t){.cls = 4}; set(&g_state, "cardSize", obj(&g_size)); set(&g_state, "hideHeader", (value_t){.kind = BOOL, .n = bare});
  g_this = (object_t){.cls = 5}; set(&g_this, "state", obj(&g_state)); set(&g_this, "resize", (value_t){.kind = RESIZE});
  set(&g_this, "setState", (value_t){.kind = SET_STATE});
  g_resizes = g_states = 0;
}

static int size_is(int w, int h) { const value_t *a = member(&g_size, "width"), *b = member(&g_size, "height"); return a && b && a->n == w && b->n == h; }
static int bare(void) { const value_t *v = member(&g_state, "hideHeader"); return v && v->kind == BOOL && v->n; }

/* The window has the title bar, the whole TV has not, however often the button is pressed and however the page was opened. */
static void
square(const uint8_t *b, const uint8_t *was, const uint8_t *now) {
  memset(g_cache, 0, sizeof(g_cache));
  card(1540, 810, 0);                          /* as the console brings it: normal, small, normal. It also fills what the menu remembers */
  press(b, was);
  CHECK(member(&g_size, "preset") && !strcmp(member(&g_size, "preset")->word, "DEFAULT") && !strcmp(g_said, "msgid_resize_small"));
  press(b, was);
  CHECK(size_is(1540, 810) && !strcmp(g_said, "msgid_resize_medium") && g_resizes == 2 && g_states == 0);
  for(int full = 0; full < 2; full++) {
    card(full ? 1920 : 1540, full ? 1080 : 810, full);
    for(int i = 0; i < 5; i++) {
      press(b, now);
      const int tv = (i + full) % 2 == 0;
      CHECK(size_is(tv ? 1920 : 1540, tv ? 1080 : 810) && bare() == tv && g_resizes == i + 1 && g_states == i + 1);
      CHECK(!strcmp(g_said, tv ? "" : "msgid_resize_medium"));
    }
  }
  g_size = (object_t){.cls = 6};               /* the menu made the card small itself */
  set(&g_size, "preset", (value_t){.kind = WORD, .word = "DEFAULT"});
  press(b, now);
  CHECK(size_is(1540, 810) && !bare());
}

/* the function as the app writes it */
static const uint8_t g_want[104] = {
  0x29, 0, 0, 0x2e, 3, 0, 0, 0x34, 1, 3, 1, STATE_ID, 0x35, 1, 1, 2, CARD_ID & 255, CARD_ID >> 8, 0x29, 2, 2, 0x2e, 2, 2, 19,
  0x34, 2, 2, 3, DEF_ID, 0x35, 4, 2, 4, M_ID & 255, M_ID >> 8, 0x34, 1, 1, 5, W_ID, 0x34, 2, 4, 5, W_ID, 0x0f, 2, 1, 2, 3, 1,
  0x3e, 1, 2, HIDE_ID & 255, HIDE_ID >> 8, 0x34, 0, 3, 6, SET_ID, 0x51, 1, 0, 3, 1, 0x35, 0, 3, 7, R_ID & 255, R_ID >> 8, 0x8e, 9, 2,
  0x71, 1, BIG_ID & 255, BIG_ID >> 8, 0x8c, 14, 1, 4, 2, 0, 2, 0, 3, 0, 5, 0, 0x74, 1, 0x52, 0, 0, 3, 4, 1, 0x74, 0, 0x5a, 0};
static int toggle_done(void) { return !memcmp(g_toggle, g_want, sizeof(g_want)) && !memcmp(g_toggle + 104, g_before + (g_toggle - g_mem) + 104, 17); }

static size_t
toggle_changed(void) {
  const uint8_t *was = g_before + (g_toggle - g_mem);
  size_t n = 0;
  for(size_t i = 0; i < sizeof(g_want); i++) n += was[i] != g_want[i];
  return n;
}

static void *slow_open(void *x) { (void)x; (void)ps5tm_webfull_open("http://127.0.0.1:8086/?t=46", 46, 1); return NULL; }

int
main(int argc, char **argv) {
  g_mem = calloc(STEPS, STEP);
  g_before = malloc((size_t)STEP * STEPS);

  /* the window: square button on, the size a link opens with stays */
  menu_fresh();
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=12", 12, 0) == 0);
  CHECK(width() == 1540 && height() == 810 && g_link_w == 1540 && g_link_h == 810);
  CHECK(toggle_done());
  square(g_mem + 9 * STEP + 0x4080, g_before + (g_toggle - g_mem), g_toggle);
  CHECK(*g_both == 6);
  CHECK(changed() == 1 + toggle_changed() + 2 * 3);
  CHECK(strstr(g_uri, "pscontrolcenter:main?target=action-card&type=ActionCardWebBrowser&mode=selected&anchor=%7B%22vertical%22") == g_uri);
  CHECK(strstr(g_uri, "&param=%7B%22url%22%3A%22http%3A%2F%2F127.0.0.1%3A8086%2F%3Ft%3D12%22%2C%22size%22%3A%22m%22%2C%22enableSplitScreen%22%3Atrue%2C%22hideHeader%22%3Afalse%7D"));
  CHECK(g_changes == 1 && g_links == 1);
  CHECK(g_switches < 8);                                        /* the app's identity changes a few times, not with every read */
  CLEAN();

  /* the whole TV: large while the link is taken, back when the page is there; what is changed already is not written again */
  const int reads = g_reads;
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=13", 13, 1) == 0);
  CHECK(g_link_w == 1920 && g_link_h == 1080 && width() == 1920 && height() == 1080);
  CHECK(strstr(g_uri, "enableSplitScreen%22%3Atrue%2C%22hideHeader%22%3Atrue%7D"));
  CHECK(g_reads - reads < 40);                                  /* no search again */
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=14", 14, 1) == -EBUSY);
  ps5tm_webfull_page_seen("t=1");
  ps5tm_webfull_page_seen("t=130");
  ps5tm_webfull_page_seen("at=13");
  usleep(120 * 1000);
  CHECK(width() == 1920);                                       /* another page: not the one */
  ps5tm_webfull_page_seen("vollbild=1&t=13&seite=games");
  webfull_test_wait();
  CHECK(width() == 1540 && height() == 810 && g_changes == 3);
  CHECK(changed() == 1 + toggle_changed() + 2 * 3);

  /* the page never comes: the sizes go back all the same */
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=15", 15, 1) == 0);
  webfull_test_wait();
  CHECK(width() == 1540 && height() == 810);

  /* the process table cannot be read for a moment while the sizes go back: that is not "another menu", they go back at the next look */
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=33", 33, 1) == 0 && width() == 1920 && height() == 1080);
  g_pid_fails = 3;
  ps5tm_webfull_page_seen("t=33");
  webfull_test_wait();
  CHECK(g_pid_fails == 0 && width() == 1540 && height() == 810);

  /* the app ends past its orderly way (main.c on_stop_alarm, fan.c): nothing takes the menu any more */
  {
    const int changes = g_changes;
    ps5tm_webfull_forbid();
    CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=34", 34, 1) == -ECANCELED && g_changes == changes && !ps5tm_webfull_held());
    webfull_test_wait();
    CHECK(width() == 1540 && height() == 810);
    CLEAN();
  }

  /* a new run of the app finds its own change of the square button */
  webfull_test_reset();
  g_changes = 0;
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=16", 16, 0) == 0 && g_changes == 0 && strstr(g_uri, "enableSplitScreen%22%3Atrue"));

  /* the menu was started again: another process, everything as delivered */
  memcpy(g_mem, g_before, (size_t)STEP * STEPS);
  g_pid = 77;
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=17", 17, 0) == 0 && g_changes == 1 && *g_both == 6);

  /* the same process, its scripts somewhere else */
  memset(g_mem, 0, (size_t)STEP * STEPS);
  link_script(12, 0x3333);
  browser_script(14, 0x4001);
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=18", 18, 0) == 0 && g_changes == 2 && !memcmp(g_toggle, g_want, sizeof(g_want)));

  /* what BFpilot or an earlier run left: the size of a link still large, its limits changed */
  menu_fresh();
  put(g_w, 2, 0x80, 7); put(g_h, 2, 0x38, 4);
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=19", 19, 0) == 0 && width() == 1540 && height() == 810);

  /* a place twice: nothing is written, nothing opened */
  menu_fresh();
  memcpy(g_mem + 5 * STEP + 0x4080 + 0x8000, g_w - 12, 19);
  memcpy(g_before, g_mem, (size_t)STEP * STEPS);
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=20", 20, 1) == -ENOTSUP && changed() == 0 && g_links == 0 && g_changes == 0);

  /* a firmware whose square button looks different: the whole TV without it, the window the old way */
  for(int kind = 0; kind < 9; kind++) {
    menu_fresh();
    const int holds = g_holds;
    if(kind == 0) g_toggle[12] = 0x36;                                  /* the function */
    if(kind == 1) { g_no_both = 1; link_script(5, 0x3000); }            /* the refusal */
    if(kind == 2) g_toggle[96 + 2] = 0x72;                              /* its second size */
    if(kind == 3) memset(g_mem + 9 * STEP + 0x4080 + 8, 90, 1);         /* another version of the script format */
    if(kind == 4) g_toggle[40] = g_toggle[45] = H_ID;                   /* a word that is not the one expected */
    if(kind == 5 || kind == 6) {                                        /* a word that the rest of the card does not use */
      memset(g_mem + 9 * STEP, 0, STEP);
      g_no_words = kind - 4;
      browser_script(9, 0x4000);
    }
    if(kind == 7) g_toggle[2 + 18] = 1;                                 /* a place that is not the one expected */
    if(kind == 8) {                                                     /* changed already, but not to what this app writes */
      memcpy(g_toggle, g_want, sizeof(g_want));
      g_toggle[55] = D_ID & 255;
    }
    memcpy(g_before, g_mem, (size_t)STEP * STEPS);
    /* the window the console's way; looked for again once the page is there, still not found: nothing opened anew */
    CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=21", 21, 0) == 0 && g_plains == 1 && g_links == 0 && changed() == 0 && g_holds == holds);
    ps5tm_webfull_page_seen("t=21");
    webfull_test_wait();
    CHECK(g_plains == 1 && g_links == 0 && changed() == 0 && g_holds == holds);
    CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=22", 22, 1) == 0 && strstr(g_uri, "enableSplitScreen%22%3Afalse%2C%22hideHeader%22%3Atrue"));
    CHECK(g_link_w == 1920 && !memcmp(g_toggle, g_before + (g_toggle - g_mem), 121));
    ps5tm_webfull_page_seen("t=22");
    webfull_test_wait();
    CHECK(width() == 1540 && height() == 810 && g_links == 1 && g_plains == 1);
    CHECK(!memcmp(g_toggle, g_before + (g_toggle - g_mem), 121));
  }

  /* after the rest mode (Slim, 18.12.2026): the browser card's script is not there yet. The window opens the console's way; once the page is
     there, a browser card is open and its script loaded: the button is found, and the page opened anew with it */
  menu_fresh();
  memset(g_mem + 9 * STEP, 0, STEP);
  memcpy(g_before, g_mem, (size_t)STEP * STEPS);
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=50", 50, 0) == 0 && g_plains == 1 && g_links == 0 && changed() == 0);
  browser_script(9, 0x4000);
  memcpy(g_before, g_mem, (size_t)STEP * STEPS);
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=56", 56, 0) == -EBUSY);   /* a second tap meanwhile */
  ps5tm_webfull_page_seen("t=50");
  webfull_test_wait();
  CHECK(g_links == 1 && g_plains == 1 && toggle_done() && *g_both == 6 && width() == 1540 && height() == 810);
  CHECK(strstr(g_uri, "enableSplitScreen%22%3Atrue%2C%22hideHeader%22%3Afalse") && token_of(g_uri) > 50);
  square(g_mem + 9 * STEP + 0x4080, g_before + (g_toggle - g_mem), g_toggle);
  CLEAN();

  /* the same over the whole TV (the setting, or the button of the page): large for the first page, back, large again for the new one */
  menu_fresh();
  memset(g_mem + 9 * STEP, 0, STEP);
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?vollbild=1&t=51&seite=games", 51, 1) == 0 && g_links == 1 && g_plains == 0);
  CHECK(g_link_w == 1920 && strstr(g_uri, "enableSplitScreen%22%3Afalse%2C%22hideHeader%22%3Atrue"));
  browser_script(9, 0x4000);
  memcpy(g_before + 9 * STEP, g_mem + 9 * STEP, STEP);
  ps5tm_webfull_page_seen("vollbild=1&t=51&seite=games");
  for(int i = 0; i < 2000 && __atomic_load_n(&g_links, __ATOMIC_ACQUIRE) < 2; i++) usleep(1000);
  CHECK(g_links == 2 && g_link_w == 1920 && g_link_h == 1080 && width() == 1920 && toggle_done() && *g_both == 6);
  CHECK(strstr(g_uri, "enableSplitScreen%22%3Atrue%2C%22hideHeader%22%3Atrue") && strstr(g_uri, "vollbild%3D1%26t%3D") && strstr(g_uri, "%26seite%3Dgames%22"));
  {
    char seen[48];
    snprintf(seen, sizeof(seen), "vollbild=1&t=51&seite=games");
    ps5tm_webfull_page_seen(seen);                              /* the old page once more: not the one */
    usleep(120 * 1000);
    CHECK(width() == 1920);
    snprintf(seen, sizeof(seen), "vollbild=1&t=%llu&seite=games", token_of(g_uri));
    ps5tm_webfull_page_seen(seen);
  }
  webfull_test_wait();
  CHECK(width() == 1540 && height() == 810 && g_links == 2);
  CLEAN();

  /* the button does not come with the page either: nothing opened anew. The next opening looks again (a result without it is not kept) */
  menu_fresh();
  memset(g_mem + 9 * STEP, 0, STEP);
  memcpy(g_before, g_mem, (size_t)STEP * STEPS);
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=52", 52, 0) == 0 && g_plains == 1);
  ps5tm_webfull_page_seen("t=52");
  webfull_test_wait();
  CHECK(g_links == 0 && changed() == 0);
  browser_script(9, 0x4000);
  memcpy(g_before, g_mem, (size_t)STEP * STEPS);
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=53", 53, 1) == 0 && g_links == 1 && toggle_done() && g_plains == 1);
  CHECK(strstr(g_uri, "enableSplitScreen%22%3Atrue%2C%22hideHeader%22%3Atrue"));
  ps5tm_webfull_page_seen("t=53");
  webfull_test_wait();
  CHECK(g_links == 1 && width() == 1540 && height() == 810);
  CLEAN();

  /* the page of the console's way never comes, or that way is refused: nothing is looked for or opened anew */
  menu_fresh();
  memset(g_mem + 9 * STEP, 0, STEP);
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=54", 54, 0) == 0);
  browser_script(9, 0x4000);
  webfull_test_wait();
  CHECK(g_links == 0 && g_plains == 1);
  memset(g_mem + 9 * STEP, 0, STEP);
  g_plain_rc = -1;
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=55", 55, 0) == -ECONNREFUSED && g_links == 0 && g_plains == 2);
  g_plain_rc = 0;
  CLEAN();

  /* the console refuses the change, or the link */
  menu_fresh();
  g_change_rc = -EPERM;
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=23", 23, 1) == -EPERM && g_links == 0 && changed() == 0);
  g_change_rc = 0;
  g_link_rc = -1;
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=24", 24, 1) == -ECONNREFUSED);
  webfull_test_wait();
  CHECK(width() == 1540 && height() == 810);
  g_link_rc = 0;
  g_pid = -1;
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=25", 25, 1) == -ESRCH);
  g_pid = 61;

  /* another task of the app holds the lock: nothing is touched, and the answer comes at once */
  menu_fresh();
  g_lock_rc = -EAGAIN;
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=40", 40, 1) == -EAGAIN && changed() == 0 && g_links == 0 && g_reads == 0);
  g_lock_rc = 0;

  /* the menu gets other signals first, and does not take the first of them at once; letting go takes a few tries */
  menu_fresh();
  g_firsts = 2; g_first[0] = 30; g_first[1] = 14; g_continue_fails = 3; g_detach_fails = 4; g_stop_after = 5;
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=41", 41, 0) == 0 && g_changes == 1 && toggle_done());
  CLEAN();

  /* it stands still only after the time for it: nothing is changed, and it is let go all the same */
  menu_fresh();
  g_stop_after = 400;                                           /* STOP_WAIT_MS is 100 here */
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=42", 42, 0) == -ETIMEDOUT && g_stop_after == 0 && changed() == 0 && g_links == 0);
  CLEAN();

  /* it ends while it is being stopped */
  menu_fresh();
  g_stop_after = -ESRCH;
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=43", 43, 0) == -ESRCH && g_links == 0);
  g_held = 0;
  CLEAN();

  /* the sizes cannot be put back at first: the app is busy with something else, the menu refuses */
  menu_fresh();
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=44", 44, 1) == 0 && width() == 1920);
  g_lock_rc = -EAGAIN;
  ps5tm_webfull_page_seen("t=44");
  usleep(150 * 1000);
  CHECK(width() == 1920);
  g_change_rc = -EPERM;
  g_lock_rc = 0;
  usleep(60 * 1000);
  CHECK(width() == 1920);
  g_change_rc = 0;
  webfull_test_wait();
  CHECK(width() == 1540 && height() == 810);
  CLEAN();

  /* one write in the middle fails: nothing opens, and what is large goes back */
  menu_fresh();
  g_write_fails = 2;
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=45", 45, 1) == -EIO && g_links == 0);
  webfull_test_wait();
  CHECK(width() == 1540 && height() == 810);
  CLEAN();

  /* a pattern that lies across two reads */
  menu_fresh();
  memset(g_mem + 5 * STEP, 0, STEP);
  link_script(5, 256 * 1024 - 60);
  memset(g_mem + 9 * STEP, 0, STEP);
  browser_script(9, 2 * (256 * 1024 - 128) - 50);
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=26", 26, 0) == 0 && !memcmp(g_toggle, g_want, sizeof(g_want)) && *g_both == 6);

  /* an address that does not belong in a link */
  menu_fresh();
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=27\"", 27, 0) == -EINVAL && g_links == 0);

  /* the app ends while the page is being opened: back at once, and nothing starts any more */
  menu_fresh();
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=28", 28, 1) == 0 && width() == 1920);
  ps5tm_webfull_shutdown();
  CHECK(width() == 1540 && height() == 810);
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=29", 29, 0) < 0 && g_links == 1);
  CLEAN();

  /* the app ends while the menu is held and slow to stop: the end waits for it */
  menu_fresh();
  g_stop_after = 400;                                           /* longer than SHUTDOWN_WAIT_MS */
  pthread_t th;
  CHECK((pthread_create)(&th, NULL, slow_open, NULL) == 0);
  while(!__atomic_load_n(&g_held, __ATOMIC_ACQUIRE)) usleep(500);
  ps5tm_webfull_shutdown();
  CHECK(__atomic_load_n(&g_held, __ATOMIC_ACQUIRE) == 0);
  pthread_join(th, NULL);
  webfull_test_wait();
  CHECK(width() == 1540 && height() == 810);
  CLEAN();

  /* the app ends while another part of it has the lock: the sizes come too late, and the menu is not taken any more (review 17.12.2026) */
  menu_fresh();
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=30", 30, 1) == 0 && width() == 1920);
  const int holds = g_holds;
  __atomic_store_n(&g_lock_hold, 1, __ATOMIC_RELEASE);
  ps5tm_webfull_shutdown();
  __atomic_store_n(&g_lock_hold, 0, __ATOMIC_RELEASE);
  webfull_test_wait();
  CHECK(g_holds == holds && !ps5tm_webfull_held());
  CLEAN();

  /* the page is there, but its sizes cannot go back yet: a second tap is told apart from one while the page comes up */
  menu_fresh();
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=31", 31, 1) == 0);
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=32", 32, 1) == -EBUSY);
  __atomic_store_n(&g_lock_hold, 1, __ATOMIC_RELEASE);
  ps5tm_webfull_page_seen("t=31");
  CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=33", 33, 1) == -EALREADY);
  __atomic_store_n(&g_lock_hold, 0, __ATOMIC_RELEASE);
  webfull_test_wait();
  CHECK(width() == 1540 && height() == 810);
  CLEAN();

  if(argc > 1) {                                                /* scripts read from a console */
    webfull_test_reset();
    memset(g_mem, 0, (size_t)STEP * STEPS);
    g_w = g_h = NULL;
    struct { char name[64]; uint8_t *at; long size; } f[16];
    int n = 0;
    unsigned s = 1;
    for(int i = 0; i < 16; i++) {
      char path[512];
      snprintf(f[n].name, sizeof(f[n].name), "%02d.hbc", i);
      snprintf(path, sizeof(path), "%s/%s", argv[1], f[n].name);
      FILE *h = fopen(path, "rb");
      if(!h) continue;
      fseek(h, 0, SEEK_END);
      f[n].size = ftell(h);
      rewind(h);
      uint8_t *b = g_mem + s * STEP + 0x4000;
      memcpy(b, "RNPSHEDR", 8);
      wr32(b + 28, 0x1000);
      wr32(b + 36, (uint32_t)f[n].size);
      f[n].at = b + 0x1000;
      CHECK(fread(f[n].at, 1, (size_t)f[n].size, h) == (size_t)f[n].size);
      fclose(h);
      s += (unsigned)(f[n].size / STEP) + 2;
      n++;
    }
    CHECK(s <= STEPS);
    memcpy(g_before, g_mem, (size_t)STEP * STEPS);
    const uint64_t t0 = ps5tm_mono_ms();
    const int rc = ps5tm_webfull_open("http://127.0.0.1:8086/?t=30", 30, 0);
    printf("%d Skripte: Fenster mit Quadrat-Taste %d, %zu Bytes geändert, %llu ms\n", n, rc, changed(), (unsigned long long)(ps5tm_mono_ms() - t0));
    CHECK(rc == 0);
    char out[300];
    for(int i = 0; i < n; i++)                                  /* and the button works with the real words and constants */
      for(long k = 0; k + 121 < f[i].size; k++)
        if(f[i].at[k] == 0x29 && !memcmp(f[i].at + k + 46, (const uint8_t[]){0x0f, 2, 1, 2, 3, 1, 0x3e, 1, 2}, 9)) {
          square(f[i].at, g_before + (f[i].at + k - g_mem), f[i].at + k);
          printf("Quadrat-Taste in %s durchgespielt\n", f[i].name);
        }
    snprintf(out, sizeof(out), "%s/out", argv[1]);
    mkdir(out, 0777);
    for(int i = 0; i < n; i++) {
      if(!memcmp(f[i].at, g_before + (f[i].at - g_mem), (size_t)f[i].size)) continue;
      char path[512];
      snprintf(path, sizeof(path), "%s/%s", out, f[i].name);
      FILE *h = fopen(path, "wb");
      if(h) { fwrite(f[i].at, 1, (size_t)f[i].size, h); fclose(h); printf("geändert: %s\n", f[i].name); }
    }
    memcpy(g_before, g_mem, (size_t)STEP * STEPS);
    CHECK(ps5tm_webfull_open("http://127.0.0.1:8086/?t=31", 31, 1) == 0);
    printf("Vollbild: dafür noch %zu Bytes", changed());
    ps5tm_webfull_page_seen("t=31");
    webfull_test_wait();
    printf(", danach %zu\n", changed());
    CHECK(changed() == 0);
  }
  printf(g_bad ? "webfull: %d Fehler\n" : "webfull: ok\n", g_bad);
  free(g_mem);
  free(g_before);
  return g_bad ? 1 : 0;
}
