/* Host test of unjail() in src/platform.c: a small model of the kernel counts the references to the folders a process names in its file table (fdinit takes
 * one for each field, fdescfree gives one back for each field that is not empty), and the console's root folder must come out even. */
#include "ps5tm.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/types.h>

static int fails, checks;
#define CHECK(c) do { checks++; if(!(c)) { fails++; printf("FEHLER Zeile %d: %s\n", __LINE__, #c); } } while(0)

enum { NONE = 0, ROOT = 0x2000, BOX = 0x3000 };
static int      refs_root, refs_box;
static intptr_t f_root, f_jail;
static int      no_root;

/* every call of the SDK's kernel functions has to lie under the lock (ps5tm.h) */
static int locked, unlocked_calls;
void ps5tm_kernel_lock(void)   { locked++; }
void ps5tm_kernel_unlock(void) { locked--; }
#define K() do { if(locked <= 0) unlocked_calls++; } while(0)

static int *cnt(intptr_t v) { static int none; return v == ROOT ? &refs_root : v == BOX ? &refs_box : &none; }
static void start(intptr_t root, intptr_t jail) { f_root = root; f_jail = jail; ++*cnt(root); ++*cnt(jail); }
static void end(void) { --*cnt(f_root); --*cnt(f_jail); }

intptr_t kernel_get_proc(pid_t p)                      { K(); (void)p; return 0x1000; }
intptr_t kernel_get_root_vnode(void)                   { K(); return no_root ? 0 : ROOT; }
intptr_t kernel_get_proc_rootdir(pid_t p)              { K(); (void)p; return f_root; }
int32_t  kernel_set_proc_rootdir(pid_t p, intptr_t v)  { K(); (void)p; f_root = v; return 0; }
int32_t  kernel_set_proc_jaildir(pid_t p, intptr_t v)  { K(); (void)p; f_jail = v; return 0; }
int32_t  kernel_set_ucred_uid(pid_t p, uid_t u)        { K(); (void)p; (void)u; return 0; }
int32_t  kernel_set_ucred_ruid(pid_t p, uid_t u)       { K(); (void)p; (void)u; return 0; }
int32_t  kernel_set_ucred_svuid(pid_t p, uid_t u)      { K(); (void)p; (void)u; return 0; }
int32_t  kernel_set_ucred_rgid(pid_t p, gid_t g)       { K(); (void)p; (void)g; return 0; }
int32_t  kernel_set_ucred_svgid(pid_t p, gid_t g)      { K(); (void)p; (void)g; return 0; }
int32_t  kernel_set_ucred_authid(pid_t p, uint64_t a)  { K(); (void)p; (void)a; return 0; }
int32_t  kernel_set_ucred_caps(pid_t p, const uint8_t c[16])  { K(); (void)p; (void)c; return 0; }
int32_t  kernel_set_ucred_attrs(pid_t p, const uint8_t a[32]) { K(); (void)p; (void)a; return 0; }
void     ps5tm_log(const char *l, const char *c, const char *f, ...) { (void)l; (void)c; (void)f; }

int
main(void) {
  /* the loader of the consoles (elfldr): the console's root, no jail. A hundred starts, each raising its rights again now and then, the end by a signal that
     cannot be caught included (no ps5tm_platform_root_back) */
  refs_root = 40;
  for(int i = 0; i < 100; i++) {
    start(ROOT, NONE);
    for(int k = 0; k <= i % 4; k++) CHECK(ps5tm_platform_escalate() == 0);
    CHECK(f_root == ROOT && f_jail == NONE);
    if(i & 1) ps5tm_platform_root_back();
    end();
  }
  CHECK(refs_root == 40);
  /* a loader that started it with the console's root as its jail: never below what it was */
  start(ROOT, ROOT);
  ps5tm_platform_escalate();
  end();
  CHECK(refs_root >= 40);
  /* the root cannot be read: nothing is written */
  no_root = 1;
  start(BOX, BOX);
  const int root_was = refs_root;
  ps5tm_platform_escalate();
  CHECK(f_root == BOX && f_jail == BOX);
  ps5tm_platform_root_back();
  end();
  CHECK(refs_root == root_was && refs_box == 0);
  no_root = 0;
  /* a loader that leaves the process in its sandbox: out of it while the app runs, the folder back before the end (last: the app remembers it once) */
  start(BOX, BOX);
  ps5tm_platform_escalate();
  ps5tm_platform_escalate_as(1);
  CHECK(f_root == ROOT && f_jail == NONE);
  ps5tm_platform_root_back();
  CHECK(f_root == BOX);
  /* a thread raises its rights once more after that (the fan is handed back while the app ends): the root stays the one given back, or the process
     would end with the console's root and no reference of its own (19.12.2026) */
  CHECK(ps5tm_platform_escalate() == 0 && f_root == BOX);
  ps5tm_platform_escalate_as(1);
  CHECK(f_root == BOX);
  end();
  CHECK(refs_root == root_was && refs_box >= 0);

  CHECK(unlocked_calls == 0 && locked == 0);

  printf("%d Prüfungen, %d Fehler\n", checks, fails);
  return fails != 0;
}
