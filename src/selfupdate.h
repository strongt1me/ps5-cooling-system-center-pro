/* The app updates itself from its GitHub releases (selfupdate.c, 08.12.2026). */
#ifndef PS5TM_SELFUPDATE_H
#define PS5TM_SELFUPDATE_H

#include <stddef.h>
#include <stdint.h>

struct cJSON;

void          ps5tm_selfupdate_start(void);                                     /* loads the last check, starts the daily check and the tile waiter */
int           ps5tm_selfupdate_restarting(void);                                /* 1 while the new version is being started in place of this one */
struct cJSON *ps5tm_selfupdate_json(void);                                      /* GET /api/v1/update */
int           ps5tm_selfupdate_action(const struct cJSON *body, char *msg, size_t n);   /* POST /api/v1/update: the HTTP status */

/* who started a search (the log line names it; only the daily one may put up a console notice) */
enum { PS5TM_SU_DAILY = 0, PS5TM_SU_OPENED = 1, PS5TM_SU_BUTTON = 2 };

/* "What is new": the points under "## Highlights" of the release text (10.12.2026). Part 0 is the German one (after a
   <summary> naming "Deutsch"), part 1 the English one (before it). */
#define PS5TM_SU_HL_MAX 4
#define PS5TM_SU_HL_LEN 240
int ps5tm_selfupdate_highlights(const char *body, int german, char out[][PS5TM_SU_HL_LEN], int max);

/* for the host test */
int ps5tm_selfupdate_newer(const char *a, const char *b);
int ps5tm_selfupdate_tell(int newer, const char *latest, const char *told, int why);  /* 0 nothing, 1 count as told, 2 also a console notice */
int ps5tm_selfupdate_open_due(int enabled, int busy, int64_t now_s, int64_t tried_s);  /* 1: opening the app starts a search now */
int ps5tm_selfupdate_unzip(const char *zip, const char *tile, const char *stage, char *why, size_t wn);
int ps5tm_selfupdate_apply(const char *tile);

#endif
