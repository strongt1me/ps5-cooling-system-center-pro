/* Host test of the rules in src/procmgr.c that say which process is a payload (23.12.2026). The tables are the ones read on a console with
   FW 12.00: names, parents and application ids as the kernel gave them. */
#include <stdarg.h>
#include <stdio.h>

#include "../../src/procmgr.c"

#undef pthread_create
int ps5tm_thread_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *x) { return pthread_create(t, a, f, x); }
uint64_t ps5tm_mono_ms(void) { return 1000; }
void ps5tm_log(const char *level, const char *code, const char *fmt, ...) { (void)level; (void)code; (void)fmt; }

static int g_checks, g_bad;
#define CHECK(c) do { g_checks++; if(!(c)) { g_bad++; printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while(0)

typedef struct { int pid, ppid; uint32_t app; const char *title, *name; long long start; int want; } row_t;

/* started with the console, then the autoload's payloads (their loader is gone: parent 1), then the loader and its children */
static const row_t table[] = {
  {   0,  0, 0x00, "",          "kernel",              0, 0 },
  {   1,  0, 0x00, "NPXS45095", "mini-syscore.elf",    1, 0 },
  {  11,  0, 0x00, "",          "idle",                1, 0 },
  {  83,  0, 0x00, "",          "SceAIO",            900, 0 },
  {  53,  1, 0x01, "NPXS40095", "SceSysAvControl.elf", 5, 0 },
  {  57,  1, 0x02, "NPXS45091", "SceSysCore.elf",     10, 0 },
  {  58, 57, 0x03, "NPXS40096", "orbis_audiod.elf",   11, 0 },
  {  59, 57, 0x04, "NPXS40135", "AgcCompositor.elf",  11, 0 },
  {  61, 57, 0x07, "NPXS40087", "SceShellUI",         12, 0 },
  {  72, 57, 0x12, "NPXS40028", "SceRedisServer",     13, 0 },
  {  73, 57, 0x0c, "NPXS40109", "webrtc_daemon.self", 13, 0 },
  {  88,  1, 0x00, "",          "pldmgr.elf",        100, 1 },
  {  92,  1, 0x00, "",          "shadowmountplus.elf",104, 1 },
  {  95,  1, 0x00, "",          "payload.elf",       106, 1 },
  {  96,  1, 0x00, "",          "RenamedAutoload",   107, 1 },   /* loaded by the autoload, named itself */
  {  97, 72, 0x00, "",          "elfldr.elf",        108, 1 },
  {  99, 97, 0x00, "",          "shsrv.elf",         110, 1 },
  { 105, 97, 0x00, "",          "HomeScreenManager", 200, 1 },   /* the finding */
  { 106, 97, 0x00, "",          "a-very-long-paylo", 201, 1 },   /* the kernel cut the ending off */
  { 107, 88, 0x00, "",          "FromTheManager",    202, 1 },
  { 108, 97, 0x00, "",          "SceSpZeroConf",     203, 0 },   /* the loader's child before it takes the payload in */
  { 118, 99, 0x00, "",          "sh",                210, 0 },   /* a command in the shell payload is not one of its own */
  { 119,118, 0x00, "",          "ps",                211, 0 },
  { 130, 57, 0x20, "PPSA99998", "eboot.bin",         300, 0 },
  { 131, 97, 0x21, "FAKE00001", "homebrew",          301, 0 },   /* a title, whoever started it */
};
#define N ((int)(sizeof(table) / sizeof(table[0])))

static int
shown(const row_t *r, const proc_ctx_t *c) {
  return is_payload(r->name, r->app, r->pid) || is_renamed_payload(r->name, r->app, r->title, r->ppid, r->start, c);
}

int
main(void) {
  proc_ctx_t c;
  memset(&c, 0, sizeof(c));
  for(int i = 0; i < N; i++) proc_ctx_add(&c, table[i].name, table[i].pid, table[i].app, table[i].start);
  CHECK(c.ids_work == 1);
  CHECK(c.nloader == 2 && c.loader[0] == 88 && c.loader[1] == 97);
  CHECK(c.core_start_us == 10);
  for(int i = 0; i < N; i++) {
    g_checks++;
    if(shown(&table[i], &c) != table[i].want) { g_bad++; printf("FEHLER: %s (%d): %d\n", table[i].name, table[i].pid, !table[i].want); }
  }

  /* the kernel names no application id at all (the call is missing): nobody is taken by who started it */
  proc_ctx_t blind;
  memset(&blind, 0, sizeof(blind));
  for(int i = 0; i < N; i++) proc_ctx_add(&blind, table[i].name, table[i].pid, 0, table[i].start);
  CHECK(blind.ids_work == 0);
  for(int i = 0; i < N; i++) CHECK(is_renamed_payload(table[i].name, 0, "", table[i].ppid, table[i].start, &blind) == 0);

  /* no SceSysCore.elf found: a child of process 1 cannot be told from the system's; the loader's children still can */
  proc_ctx_t nocore = c;
  nocore.core_start_us = 0;
  CHECK(is_renamed_payload("RenamedAutoload", 0, "", 1, 107, &nocore) == 0);
  CHECK(is_renamed_payload("HomeScreenManager", 0, "", 97, 200, &nocore) == 1);
  /* a child of process 1 from before, or at, the system's own start */
  CHECK(is_renamed_payload("early", 0, "", 1, 9, &c) == 0);
  CHECK(is_renamed_payload("early", 0, "", 1, 10, &c) == 0);
  CHECK(is_renamed_payload("late", 0, "", 1, 11, &c) == 1);
  /* a title or an id, an empty name, a stranger as parent, a parent of 0 while no loader runs */
  CHECK(is_renamed_payload("x", 0, "NPXS40000", 97, 200, &c) == 0);
  CHECK(is_renamed_payload("x", 5, "", 97, 200, &c) == 0);
  CHECK(is_renamed_payload("", 0, "", 97, 200, &c) == 0);
  CHECK(is_renamed_payload(NULL, 0, "", 97, 200, &c) == 0);
  CHECK(is_renamed_payload("x", 0, NULL, 97, 200, &c) == 1);
  CHECK(is_renamed_payload("x", 0, "", 57, 200, &c) == 0);
  CHECK(is_renamed_payload("mini-syscore.elf", 0, "", 1, 200, &c) == 0);
  proc_ctx_t none = c;
  none.nloader = 0;
  CHECK(is_renamed_payload("x", 0, "", 0, 200, &none) == 0);
  CHECK(is_renamed_payload("x", 0, "", 97, 200, &none) == 0);

  /* more loaders than there is room for: the first ones count, nothing is written past the end */
  proc_ctx_t many;
  memset(&many, 0, sizeof(many));
  for(int i = 0; i < 40; i++) proc_ctx_add(&many, "elfldr.elf", 1000 + i, 0, 50);
  proc_ctx_add(&many, "SceShellUI", 61, 7, 12);
  CHECK(many.nloader == LOADERS_MAX && many.ids_work == 1);
  CHECK(is_renamed_payload("x", 0, "", 1007, 200, &many) == 1);
  CHECK(is_renamed_payload("x", 0, "", 1008, 200, &many) == 0);
  /* a program of the system that is merely called like the loader is none */
  proc_ctx_t fake;
  memset(&fake, 0, sizeof(fake));
  proc_ctx_add(&fake, "elfldr.elf", 77, 0x16, 50);
  CHECK(fake.nloader == 0);

  /* the strict rule is as it was */
  CHECK(is_payload("ps5tm.elf", 0, 100000) == 1 && is_payload("TOOL.ELF", 0, 100000) == 1);
  CHECK(is_payload("HomeScreenManager", 0, 100000) == 0 && is_payload("SceSysCore.elf", 2, 57) == 0);
  CHECK(is_payload("eboot.bin", 0, getpid()) == 1);

  printf("%d checks, %d failed\n", g_checks, g_bad);
  return g_bad != 0;
}
