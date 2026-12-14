/* Host test of the pure rules of src/ps4old.c (see run.sh). */
#include <stdio.h>
#include <string.h>

#include "ps4m.h"

static int g_checks, g_failed;
#define CHECK(c) do { g_checks++; if(!(c)) { g_failed++; printf("FAILED line %d: %s\n", __LINE__, #c); } } while(0)

static const char *g_taken[8];
static int taken(const char *p) {
  for(int i = 0; i < 8 && g_taken[i]; i++) if(!strcmp(g_taken[i], p)) return 1;
  return 0;
}

int main(void) {
  char d[32];
  /* drives: USB 0..7 and ext0, never the M.2 drive, the console's own storage or a path that steps up */
  CHECK(ps4old_drive_of("/mnt/usb0/CUSA00775 - Tetris - game.pkg", d, sizeof d) && !strcmp(d, "/mnt/usb0"));
  CHECK(ps4old_drive_of("/mnt/usb7/pkg/a/b.pkg", d, sizeof d) && !strcmp(d, "/mnt/usb7"));
  CHECK(ps4old_drive_of("/mnt/ext0/pkg/x.pkg", d, sizeof d) && !strcmp(d, "/mnt/ext0"));
  CHECK(!ps4old_drive_of("/mnt/usb8/x.pkg", d, sizeof d));
  CHECK(!ps4old_drive_of("/mnt/ext1/x.pkg", d, sizeof d));
  CHECK(!ps4old_drive_of("/data/x.pkg", d, sizeof d));
  CHECK(!ps4old_drive_of("/mnt/usb0", d, sizeof d));
  CHECK(!ps4old_drive_of("/mnt/usb0/", d, sizeof d));
  CHECK(!ps4old_drive_of("/mnt/usb0/../data/x.pkg", d, sizeof d));
  CHECK(!ps4old_drive_of("/mnt/usb0/a/./x.pkg", d, sizeof d));
  CHECK(!ps4old_drive_of("/mnt/usb0/a/..", d, sizeof d));
  CHECK(!ps4old_drive_of("/mnt/usb01/x.pkg", d, sizeof d));
  CHECK(!ps4old_drive_of(NULL, d, sizeof d));

  /* folder names */
  char f[200];
  ps4old_folder_name("Tetris® Ultimate", "CUSA00775", f, sizeof f);
  CHECK(!strcmp(f, "Tetris® Ultimate [CUSA00775]"));
  ps4old_folder_name("  A/B: C*D?  \"E\" <F>|G\\H  ", "CUSA00001", f, sizeof f);
  CHECK(!strcmp(f, "A B C D E F G H [CUSA00001]"));
  ps4old_folder_name("Name...", "CUSA00002", f, sizeof f);
  CHECK(!strcmp(f, "Name [CUSA00002]"));
  ps4old_folder_name(".hack//G.U. Last Recode", "CUSA00006", f, sizeof f);   /* no hidden dot folder (review 14.12.2026) */
  CHECK(!strcmp(f, "hack G.U. Last Recode [CUSA00006]"));
  ps4old_folder_name(" . .x", "CUSA00007", f, sizeof f);
  CHECK(!strcmp(f, "x [CUSA00007]"));
  ps4old_folder_name("", "CUSA00003", f, sizeof f);
  CHECK(!strcmp(f, "CUSA00003"));
  ps4old_folder_name(NULL, "CUSA00004", f, sizeof f);
  CHECK(!strcmp(f, "CUSA00004"));
  ps4old_folder_name("Tab\there\nnewline", "CUSA00005", f, sizeof f);
  CHECK(!strcmp(f, "Tab here newline [CUSA00005]"));
  /* long names: cut at 80 bytes, never inside a character */
  char lng[200];
  memset(lng, 'a', 79);
  strcpy(lng + 79, "ä rest");                    /* "ä" takes bytes 80 and 81: it goes whole */
  ps4old_folder_name(lng, "CUSA00006", f, sizeof f);
  CHECK(strlen(f) == 79 + strlen(" [CUSA00006]"));
  memset(lng, 'b', 78);
  strcpy(lng + 78, "ä rest");                    /* bytes 79 and 80: it stays */
  ps4old_folder_name(lng, "CUSA00007", f, sizeof f);
  CHECK(strlen(f) == 80 + strlen(" [CUSA00007]") && !memcmp(f + 78, "ä", 2));
  memset(lng, 'c', 77);
  strcpy(lng + 77, "€ rest");                    /* three bytes 78..80: whole */
  ps4old_folder_name(lng, "CUSA00008", f, sizeof f);
  CHECK(strlen(f) == 80 + strlen(" [CUSA00008]"));
  memset(lng, 'c', 78);
  strcpy(lng + 78, "€ rest");                    /* 79..81: goes */
  ps4old_folder_name(lng, "CUSA00009", f, sizeof f);
  CHECK(strlen(f) == 78 + strlen(" [CUSA00009]"));

  /* free names */
  char o[300];
  memset(g_taken, 0, sizeof g_taken);
  CHECK(ps4old_free_name("/mnt/usb0/Kraken-Games/T", "game.pkg", taken, o, sizeof o) == 0 && !strcmp(o, "/mnt/usb0/Kraken-Games/T/game.pkg"));
  g_taken[0] = "/mnt/usb0/Kraken-Games/T/game.pkg";
  g_taken[1] = "/mnt/usb0/Kraken-Games/T/game (1).pkg";
  CHECK(ps4old_free_name("/mnt/usb0/Kraken-Games/T", "game.pkg", taken, o, sizeof o) == 0 && !strcmp(o, "/mnt/usb0/Kraken-Games/T/game (2).pkg"));
  g_taken[2] = "/d/noext";
  CHECK(ps4old_free_name("/d", "noext", taken, o, sizeof o) == 0 && !strcmp(o, "/d/noext (1)"));
  g_taken[3] = "/d/.pkg";
  CHECK(ps4old_free_name("/d", ".pkg", taken, o, sizeof o) == 0 && !strcmp(o, "/d/.pkg (1)"));
  CHECK(ps4old_free_name("/d", "x.pkg", taken, o, 6) == -1);   /* does not fit */

  printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed != 0;
}
