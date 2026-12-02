/* Host test: the settings of the over-temperature shutdown in src/config.c (02.12.2026): off from the factory, the limits' defaults
   (95 C for 15 s, 85 C for 5 min), every value held inside its range, saved and read again, and a file without the keys (every file written
   before) keeps the defaults. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ps5tm.h"

/* what config.c needs from the rest of the app */
void ps5tm_log(const char *level, const char *code, const char *fmt, ...) { (void)level; (void)code; (void)fmt; }

uint64_t ps5tm_mono_ms(void) { return 0; }

static int fails;
#define CHECK(c) do { if(!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while(0)

static void
write_file(const char *text) {
  FILE *f = fopen(PS5TM_CONFIG_PATH, "w");
  if(!f) { printf("cannot write %s\n", PS5TM_CONFIG_PATH); exit(2); }
  fputs(text, f);
  fclose(f);
}

int
main(void) {
  ps5tm_config_t c;
  ps5tm_config_defaults(&c);
  CHECK(c.overheat_shutdown == 0);                          /* off from the factory: the app never switches the console off by itself */
  CHECK(c.overheat_fast_c == PS5TM_OVERHEAT_FAST_DEF_C && c.overheat_fast_c == 95);
  CHECK(c.overheat_fast_s == PS5TM_OVERHEAT_FAST_DEF_S && c.overheat_fast_s == 15);
  CHECK(c.overheat_slow_c == PS5TM_OVERHEAT_SLOW_DEF_C && c.overheat_slow_c == 85);
  CHECK(c.overheat_slow_min == PS5TM_OVERHEAT_SLOW_DEF_MIN && c.overheat_slow_min == 5);

  /* the ranges the person may choose from: fast 90..100 C and 10..60 s, slow 80..90 C and 1..30 min */
  CHECK(PS5TM_OVERHEAT_FAST_MIN_C == 90 && PS5TM_OVERHEAT_FAST_MAX_C == 100);
  CHECK(PS5TM_OVERHEAT_SLOW_MIN_C == 80 && PS5TM_OVERHEAT_SLOW_MAX_C == 90);

  c.overheat_shutdown = 7;
  c.overheat_fast_c = 1000; c.overheat_fast_s = 1000; c.overheat_slow_c = 1000; c.overheat_slow_min = 1000;
  ps5tm_config_clamp(&c);
  CHECK(c.overheat_shutdown == 1);                          /* any number is an on */
  CHECK(c.overheat_fast_c == 100 && c.overheat_fast_s == 60 && c.overheat_slow_c == 90 && c.overheat_slow_min == 30);
  c.overheat_fast_c = 0; c.overheat_fast_s = 0; c.overheat_slow_c = 0; c.overheat_slow_min = 0;
  ps5tm_config_clamp(&c);
  CHECK(c.overheat_fast_c == 90 && c.overheat_fast_s == 10 && c.overheat_slow_c == 80 && c.overheat_slow_min == 1);
  c.overheat_fast_c = 93; c.overheat_fast_s = 25; c.overheat_slow_c = 87; c.overheat_slow_min = 12;
  ps5tm_config_clamp(&c);
  CHECK(c.overheat_fast_c == 93 && c.overheat_fast_s == 25 && c.overheat_slow_c == 87 && c.overheat_slow_min == 12);   /* a value inside stays */

  /* a file without the keys (every file written before 02.12.2026): off, the defaults stay */
  write_file("{\"schema_version\": 1}\n");
  ps5tm_config_load();
  CHECK(g_config.overheat_shutdown == 0);
  CHECK(g_config.overheat_fast_c == 95 && g_config.overheat_fast_s == 15 && g_config.overheat_slow_c == 85 && g_config.overheat_slow_min == 5);

  /* a file with the keys */
  write_file("{\"schema_version\": 1, \"overheat_shutdown\": 1, \"overheat_fast_c\": 92, \"overheat_fast_s\": 30, "
             "\"overheat_slow_c\": 83, \"overheat_slow_min\": 10}\n");
  ps5tm_config_load();
  CHECK(g_config.overheat_shutdown == 1);
  CHECK(g_config.overheat_fast_c == 92 && g_config.overheat_fast_s == 30 && g_config.overheat_slow_c == 83 && g_config.overheat_slow_min == 10);

  /* values outside the ranges in the file are held inside them on load (a hand-edited file must not set a limit the app does not offer) */
  write_file("{\"schema_version\": 1, \"overheat_shutdown\": 1, \"overheat_fast_c\": 50, \"overheat_fast_s\": 1, "
             "\"overheat_slow_c\": 120, \"overheat_slow_min\": 999}\n");
  ps5tm_config_load();
  CHECK(g_config.overheat_fast_c == 90 && g_config.overheat_fast_s == 10 && g_config.overheat_slow_c == 90 && g_config.overheat_slow_min == 30);

  /* saved and read again */
  ps5tm_config_lock();
  g_config.overheat_shutdown = 1;
  g_config.overheat_fast_c = 98; g_config.overheat_fast_s = 45; g_config.overheat_slow_c = 81; g_config.overheat_slow_min = 20;
  ps5tm_config_unlock();
  CHECK(ps5tm_config_save() == 0);
  g_config.overheat_shutdown = 0;
  g_config.overheat_fast_c = 95; g_config.overheat_fast_s = 15; g_config.overheat_slow_c = 85; g_config.overheat_slow_min = 5;
  ps5tm_config_load();
  CHECK(g_config.overheat_shutdown == 1);
  CHECK(g_config.overheat_fast_c == 98 && g_config.overheat_fast_s == 45 && g_config.overheat_slow_c == 81 && g_config.overheat_slow_min == 20);

  ps5tm_config_lock();
  g_config.overheat_shutdown = 0;
  ps5tm_config_unlock();
  CHECK(ps5tm_config_save() == 0);
  g_config.overheat_shutdown = 1;
  ps5tm_config_load();
  CHECK(g_config.overheat_shutdown == 0);                   /* switched off again, and it stays off */
  CHECK(g_config.overheat_fast_c == 98);                    /* the limits are kept while it is off */

  printf(fails ? "overheat settings: %d FAILED\n" : "overheat settings: ok\n", fails);
  return fails ? 1 : 0;
}
