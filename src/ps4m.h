/* What is left of PS4Mount in the app (src/ps4old.c, 13.12.2026). PS4Mount (gasb07, GPL-3.0-or-later) was built into the app until v2.13.x;
   Kraken Mount 0.5.0 plays PS4 packages itself now, and the module is gone. A person who updates may still have games PS4Mount registered:
   their tiles do not start after a restart of the console (nothing mounts PS4Mount's hold folder any more), and Kraken Mount leaves a title
   alone that another tool registered. The app finds those games, takes the old registration out and moves the game, its updates and its
   add-ons on their drive into Kraken-Games, where Kraken Mount takes them in. The names below are the ones the rest of the app has always
   called (usbeject.c, gamedelete.c, library.c, mounters.c), so that what they do is unchanged. */
#ifndef PS5TM_PS4M_H
#define PS5TM_PS4M_H

#include <stddef.h>

struct cJSON;

/* 1 when tid is a game PS4Mount registered and nobody took over yet: PS4Mount's hold folder links its package, the app database lists it,
   and it is not installed on the console or on extended storage. The normal game-update path (updates.c) must not run against it. */
int   ps4m_title_managed(const char *tid);
/* 1 when this old PS4Mount game is played right now and its package is on the drive `mount` ("/mnt/usb0"), 0 when not, -1 when that cannot
   be known. For the eject of a drive (usbeject.c): the mount table names PS4Mount's hold folder, never the drive. */
int   ps4m_game_running_from(const char *tid, const char *mount);
/* The eject of `mount` has been claimed: waits until no hand-over works on that drive. 0 then, -1 when it still does after ms. */
int   ps4m_wait_drive_free(const char *mount, int ms);
/* For the app's game delete (gamedelete.c): takes the old registration out (unmount, then the system uninstalls the title, then PS4Mount's
   hold folder and records of it go); the packages on the drive are not touched. *pkg_left: the game's package is still there.
   0 = removed; -1 with a sentence in msg; -2 when a hand-over runs; -3 when the system uninstall is still running (asking again hands over
   its result). */
int   ps4m_remove_title(const char *tid, int wait_ms, int *pkg_left, char *msg, size_t n);

/* GET /api/v1/ps4handover: {ok, kraken_running, titles:[{title_id, name, pkg, drive, size, files, updates, dlc, patch, running, ready, why,
   target}], job:{running, total, done, current, results:[{title_id, ok, message}]}}. The caller frees it. */
struct cJSON *ps5tm_ps4old_json(void);
/* POST /api/v1/ps4handover: {"ids":[…]} or {"all":true}. 202 when the job started, else 409/400 with msg. */
int   ps5tm_ps4old_start(const struct cJSON *body, char *msg, size_t n);
/* 1 while a hand-over runs (jobreg.c). */
int   ps5tm_ps4old_busy(void);

#ifdef PS5TM_PS4OLD_TEST
/* The pure rules, for the host test (test/ps4old): the drive a path is on ("/mnt/usb0", "/mnt/ext0"; 0 when it is on none the hand-over
   moves on), the folder name of a game in Kraken-Games ("<name> [<TID>]", characters a file system may refuse replaced), and a free name
   for `file` in `dir` (" (1)", " (2)" before the extension when taken; exists() says what is taken). */
int   ps4old_drive_of(const char *path, char *out, size_t n);
void  ps4old_folder_name(const char *name, const char *tid, char *out, size_t n);
int   ps4old_free_name(const char *dir, const char *file, int (*exists)(const char *), char *out, size_t n);
#endif

#endif
