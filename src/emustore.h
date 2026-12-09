/* PS5 Cooling & System Center - Pro: the "Emulatoren" area (emustore.h, 09.12.2026): the catalog, the downloads, what lies on the drives.
 *
 * An emulator of the catalog (emucat.h) is loaded and unpacked (emuzip.h) into a folder ShadowMountPlus searches (<drive>/homebrew/<title id>):
 * ShadowMountPlus puts the tile on the home screen. It is started from this area or from the tile, and deleted from this area. The routes are
 * GET and POST /api/v1/emu and GET /api/v1/emu/icon (api.c). */
#ifndef PS5TM_EMUSTORE_H
#define PS5TM_EMUSTORE_H

#include <stddef.h>

struct cJSON;

/* What GET /api/v1/emu answers. refresh: 0 what is known, 1 a catalog older than three hours is read again, 2 it is read now. */
struct cJSON *ps5tm_emustore_json(int refresh);

/* POST /api/v1/emu with any action but "start". The HTTP status; msg says what happened or why not. */
int  ps5tm_emustore_action(const struct cJSON *body, char *msg, size_t n);

/* 1 while a download or an unpacking runs (src/jobreg.c). */
int  ps5tm_emustore_busy(void);

/* POST /api/v1/emu "start": 200 with the title id and name of the installed emulator (the page then starts it like a game), else why not. */
int  ps5tm_emustore_start(const char *id, char *title_id, size_t tn, char *name, size_t nn, char *msg, size_t n);

/* After a title was deleted (gamedelete.c, wherever from): what this area kept of it goes too. Does nothing for other titles. */
void ps5tm_emustore_forget(const char *title_id);

/* The cached picture of a catalog entry: 0 with the file and its type, -1 not there (yet). */
int  ps5tm_emustore_icon(const char *id, char *path, size_t pn, const char **ctype);

/* At the start of the app: unfinished downloads are cleared away. */
void ps5tm_emustore_init(void);
/* At the end of the app: a running download is asked to stop. */
void ps5tm_emustore_shutdown(void);

#endif
