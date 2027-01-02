/* dlc_installed() of src/pkginstall.c, cut out of the source: the removable drive is looked at only inside the drive gate, and not at all while it is
   being ejected (02.01.2027). The gate, the look at the folders and the console's list are the test's own. */
#include <stdio.h>
#include <string.h>

static int g_gate, g_in, g_left, g_listed, g_usb_looks, g_outside, g_on_fixed, g_on_usb;

static int ps5tm_drive_enter(const char *p) { if(!strncmp(p, "/mnt/ext0", 9) && g_gate > 0) g_in = 1; return g_gate; }
static void ps5tm_drive_leave(int t) { if(t > 0) { g_in = 0; g_left++; } }
static int ps5tm_library_content_listed(const char *c) { (void)c; return g_listed; }
static int
ps5tm_dlc_on_console(const char *const *roots, const char *t, const char *c) {
  (void)t; (void)c;
  int yes = 0;
  for(; *roots; roots++) {
    if(!strncmp(*roots, "/mnt/ext0", 9)) { g_usb_looks++; if(!g_in) g_outside++; yes |= g_on_usb; }
    else yes |= g_on_fixed;
  }
  return yes;
}

#include "dlc_installed.inc"

static int
run(int gate, int listed, int fixed, int usb) {
  g_gate = gate; g_listed = listed; g_on_fixed = fixed; g_on_usb = usb;
  g_in = g_left = g_usb_looks = g_outside = 0;
  return dlc_installed("PPSA01325", "EP9000-PPSA01325_00-AAAAAAAAAAAAAAA1");
}

int
main(void) {
  int fails = 0, checks = 0;
#define CHECK(c, w) do { checks++; if(!(c)) { fails++; printf("FAIL %s\n", w); } } while(0)
  CHECK(run(9, 0, 0, 1) == 1 && g_usb_looks == 1 && !g_outside && g_left == 1 && !g_in, "found on the removable drive, inside the gate, and the gate is left");
  CHECK(run(9, 0, 0, 0) == 0 && g_left == 1 && !g_outside, "nowhere and not listed: 0");
  CHECK(run(9, 1, 0, 0) == 1 && run(9, -1, 0, 0) == -1, "the console's list decides when no package is found");
  CHECK(run(0, 0, 0, 1) == -1 && g_usb_looks == 0, "while the drive is being ejected it is not touched, and the answer is \"cannot be told\"");
  CHECK(run(0, 1, 0, 0) == 1 && g_usb_looks == 0, "... unless the list has it");
  CHECK(run(0, 0, 1, 0) == 1 && g_usb_looks == 0, "... or it lies on a fixed drive");
  printf("dlclist gate: %d checks, %d failed\n", checks, fails);
  return fails != 0;
}
