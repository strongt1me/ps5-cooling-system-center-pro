/* PS5 Cooling & System Center - Pro: Kraken Mount starts with the app only when the person switched it on (krakenboot.h). The decisions are here, without
 * any I/O, so a host test can try them (test/krakenboot).
 *
 * Kraken Mount is a program of its own that keeps running when the app is replaced or restarted. The app starts it ~5 s after its own start when the person
 * switched it on in the page. The choice is kept in the file kraken/zustand.txt, "an" or "aus" - written by "Einschalten" and by "Ausschalten" alike (as
 * PS4Mount keeps its enabled= in config.txt). From 17.11.2026 (wish of the user) it was on unless the marker kraken/aus.txt existed; since 21.11.2026 (wish
 * of the user) it is off unless the file says "an": a console without the file - a new installation, or one whose person never chose - has it off. */
#ifndef PS5TM_KRAKENBOOT_H
#define PS5TM_KRAKENBOOT_H

#include <stdint.h>
#include <string.h>

/* The content of kraken/zustand.txt: 1 for "an", else 0 (a missing, empty or unreadable file, anything else: off - a choice that cannot be read does not
   switch Kraken Mount on). */
static inline int
ps5tm_krakenboot_parse_state(const char *text) {
  if(!text) return 0;
  return text[0] == 'a' && text[1] == 'n' && (text[2] == 0 || text[2] == '\n' || text[2] == '\r');
}

/* 1 when the boot thread has to send Kraken Mount now. off: it is not switched on (no file, or the file says "aus"). alive: the HTTP status of Kraken Mount's
   /api/state (200 it answers, no_answer_code it listens but is busy - a scan, a drive that hangs - anything else nothing is there). A program that
   is there, however busy, is never started a second time: the second copy would only send the first one away. */
static inline int
ps5tm_krakenboot_should_start(int off, int alive, int no_answer_code) {
  if(off) return 0;
  if(alive == 200 || alive == no_answer_code) return 0;
  return 1;
}

/* The console went down between the marker of a start with the app and now (audit 17.11.2026): the uptime only grows within a boot, so a smaller one is
   another boot. The app starts at about the same time after every boot and writes the marker five seconds after that, so a start-up that crashed the console
   finds a smaller uptime than the marker holds; a replaced app in the same boot finds a larger one. 0 for a marker that could not be read. */
static inline int
ps5tm_krakenboot_went_down(int marker_ok, unsigned long long written_uptime_s, unsigned long long now_uptime_s,
                           long long written_boot_s, long long now_boot_s) {
  if(!marker_ok) return 0;
  if(now_uptime_s < written_uptime_s) return 1;                    /* the uptime fell: another boot */
  /* The boot time of the system (seconds, 0 = not known) moves only a little within one boot (the clock being set: a jump of more than a minute while the marker
   exists, at most a minute after a send, is unlikely); another boot is more than a minute later. Needed
     because the app does not start at the same time after every boot (the jailbreak is run by hand), so the uptime alone is no safe sign. */
  if(written_boot_s > 0 && now_boot_s > 0) {
    long long d = now_boot_s - written_boot_s;
    if(d < 0) d = -d;
    if(d > 60) return 1;                                           /* the console that went down was up for a minute at least and was off for a while: the next boot is more than that later */
  }
  return 0;
}

/* A version without a leading "v". */
static inline const char *
ps5tm_krakenboot_plain(const char *v) {
  return v && (v[0] == 'v' || v[0] == 'V') ? v + 1 : v;
}

/* 1 when the running Kraken Mount is not the version the next start would take: the person has to switch it off and on again for the new one (the
   app never stops it by itself: a game may run from it). Unknown versions say nothing. */
static inline int
ps5tm_krakenboot_restart_needed(const char *running, const char *next) {
  if(!running || !running[0] || !next || !next[0]) return 0;
  return strcmp(ps5tm_krakenboot_plain(running), ps5tm_krakenboot_plain(next)) != 0;
}

/* Kraken Mount 0.6.4 and later close their ports (8097 and the one for ShadowMountPlus's API) when the console goes to rest mode and bind them again about
   ten seconds after it woke. From the closing until 8097 is bound again, /data/krakenmount/rest.pid holds the process number of that copy (its src/web.rs,
   REST_PID). The number in that text: digits, white space around them allowed; 0 for anything else (no text, a sign, letters, more than nine digits). */
static inline int
ps5tm_krakenboot_rest_pid(const char *text) {
  if(!text) return 0;
  const char *p = text;
  while(*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
  int pid = 0, digits = 0;
  for(; *p >= '0' && *p <= '9'; p++) {
    if(++digits > 9) return 0;
    pid = pid * 10 + (*p - '0');
  }
  for(; *p; p++)
    if(*p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') return 0;
  return digits ? pid : 0;
}

/* What an ask of Kraken Mount's /api/state stands for while a copy rests (resting: rest.pid names a live process called kraken-mount.elf): it is there and
   answers again in a moment, as one that is busy (no_answer_code) - never "nothing is there", which would send a second copy, rename folders under it or
   write its settings file. A 200 and a busy stay what they are; every other value becomes "busy" while a copy rests. */
static inline int
ps5tm_krakenboot_alive(int alive, int resting, int no_answer_code) {
  if(alive == 200 || alive == no_answer_code) return alive;
  return resting ? no_answer_code : alive;
}

/* Something was seen at seen_ms (0: never) and it is now_ms: 1 for quiet_ms after that, also when the time was read a moment before the mark was set.
   For a copy seen resting: the port for ShadowMountPlus's API is bound a moment after 8097, so for that long "8097 answers, the other one refuses" is no
   sign yet that the copy was sent by hand (28.12.2026). */
static inline int
ps5tm_krakenboot_lately(uint64_t seen_ms, uint64_t now_ms, uint64_t quiet_ms) {
  return seen_ms != 0 && (now_ms < seen_ms || now_ms - seen_ms < quiet_ms);
}

/* The scanning of a copy that rests (0.6.4 and later). The app switches Kraken Mount's scanning off before an eject or a hand-over and on again after it
   (kraken.c). A copy at rest takes no request, as its ports are closed, keeps "off" in its memory and makes no pass - until 8097 is bound again, about ten
   seconds after the console woke (its shutdown.rs: stopping() covers that time); the first pass comes right after. So "no connection" stands for "it
   does not run" only when no copy rests (28.12.2026).

   A try to switch the scanning on again: answered (its server said something), no_answer (it took the connection and said nothing in time, or more than
   could be read), rests (no connection, and rest.pid named a live copy before or after the try). */
#define PS5TM_KRSCAN_DONE  0 /* it answered, or it does not run and a new start scans anyway: the hold and its marker go */
#define PS5TM_KRSCAN_AGAIN 1 /* busy: tried again, a few times */
#define PS5TM_KRSCAN_RESTS 2 /* it wakes with its scanning still off: the hold and its marker stay, and it is waited for */

static inline int
ps5tm_krakenboot_scan_on(int answered, int no_answer, int rests) {
  if(answered) return PS5TM_KRSCAN_DONE;
  if(no_answer) return PS5TM_KRSCAN_AGAIN;
  return rests ? PS5TM_KRSCAN_RESTS : PS5TM_KRSCAN_DONE;
}

/* The look before the scanning is switched off: listens (it took the connection, busy or idle), rest_before / rest_after (rest.pid named a live copy
   before / after that look). 1: nothing listens and a copy rests or has just woken (it binds 8097 a moment before it removes the file) - looked at again,
   as its first pass comes right after the port. 0: the look stands (it listens, or nothing does and no copy rests: it does not run). */
static inline int
ps5tm_krakenboot_hold_wait(int listens, int rest_before, int rest_after) {
  return !listens && (rest_before || rest_after);
}

/* The second look of a hold, half a second after its switch. Kraken Mount's loop reads "scanning off" only at its top and says "busy" a moment later
   (it loads its settings in between): the first look may have fallen just before a pass said "busy". woke: the hold waited for a copy at rest (its first
   pass comes within a second of its port); was_off: the scanning was off before this hold (no pass can begin); switched: this hold's "off" was taken;
   state: the first look (0 idle, above 0 busy, below 0 no answer). 1: looked at again - a pass that began before the switch says "busy" by then and is
   waited for. 0: a pass that runs is waited for anyway, scanning that was off has none to begin, and an older copy without the switch (the "off" not
   taken) is only waited for as before (28.12.2026). */
static inline int
ps5tm_krakenboot_hold_look_again(int woke, int was_off, int switched, int state) {
  if(state != 0) return 0;
  return woke || (switched && !was_off);
}

/* Kraken Mount's list of games after an ask of its /api/state: 1 when what was known stays (it listens and is busy, or no connection came about while a
   copy rests), 0 when the answer decides (a 200 gives the new list, anything else empties it: switched off). */
static inline int
ps5tm_krakenboot_keep_games(int st, int resting, int no_answer_code) {
  if(st == 200) return 0;
  return st == no_answer_code || resting;
}

/* What "Einschalten" (and the start with the app) does after its ask of /api/state. The order is the point: one that answers is never started again, one
   that is busy or rests neither - a second copy would send the first one away, and its folders and settings file would be changed under it. */
enum { PS5TM_KRSTART_GO = 0, PS5TM_KRSTART_RUNS, PS5TM_KRSTART_STOPPING, PS5TM_KRSTART_BUSY, PS5TM_KRSTART_RESTS };

static inline int
ps5tm_krakenboot_start_verdict(int alive, int resting, int stopping, int no_answer_code) {
  if(alive == 200) return stopping ? PS5TM_KRSTART_STOPPING : PS5TM_KRSTART_RUNS;
  if(alive == no_answer_code) return PS5TM_KRSTART_BUSY;
  if(resting) return PS5TM_KRSTART_RESTS;
  return PS5TM_KRSTART_GO;
}

/* What "Ausschalten" does after its POST /api/quit (st: 204 or 200 it quits, 409 it refuses, no_answer_code it is busy, below 0 no connection). Only OFF
   writes the choice "aus" for a copy that is not there; RESTS leaves the choice alone, the copy runs and cannot be asked yet. */
enum { PS5TM_KRSTOP_QUIT = 0, PS5TM_KRSTOP_REFUSED, PS5TM_KRSTOP_BUSY, PS5TM_KRSTOP_RESTS, PS5TM_KRSTOP_OFF, PS5TM_KRSTOP_ERROR };

static inline int
ps5tm_krakenboot_stop_verdict(int st, int resting, int no_answer_code) {
  if(st == 204 || st == 200) return PS5TM_KRSTOP_QUIT;
  if(st == 409) return PS5TM_KRSTOP_REFUSED;
  if(st == no_answer_code) return PS5TM_KRSTOP_BUSY;
  if(st < 0) return resting ? PS5TM_KRSTOP_RESTS : PS5TM_KRSTOP_OFF;
  return PS5TM_KRSTOP_ERROR;
}

/* "Ausschalten" while nothing is there (PS5TM_KRSTOP_OFF): what the person is told. The start with the app is at the loader or was sent less than 20 s ago:
   SENDING; a start by "Einschalten" prepares or was sent less than 20 s ago (flying 2, or none in flight and started_ms): BY_HAND - both listen in a
   moment and then have to be ended by a second press. The app still waited for its own start (flying 1 prepares it and looks at the choice once more
   before it sends): PENDING, that start is called off. Else it does not run (28.12.2026). */
enum { PS5TM_KROFF_NOT_RUNNING = 0, PS5TM_KROFF_PENDING, PS5TM_KROFF_BY_HAND, PS5TM_KROFF_SENDING };
static inline int
ps5tm_krakenboot_off_verdict(int boot_sending, uint64_t boot_sent_ms, int flying, uint64_t started_ms, int pending, uint64_t now_ms) {
  if(boot_sending || ps5tm_krakenboot_lately(boot_sent_ms, now_ms, 20000)) return PS5TM_KROFF_SENDING;
  if(flying == 2 || (!flying && ps5tm_krakenboot_lately(started_ms, now_ms, 20000))) return PS5TM_KROFF_BY_HAND;
  return pending ? PS5TM_KROFF_PENDING : PS5TM_KROFF_NOT_RUNNING;
}

/* Does a Kraken Mount sent by hand mount NTFS sticks (0.6.0 and later)? 1 yes, 0 none such, -1 not known, and only what is known changes anything.
   port: 8097 as port_state says it (1 refused, 2 something listens, else not known); app_copy: 1 it is the app's own copy, 0 not, -1 not known;
   ask: the answer to the question for its version (1 it answered or was not asked, -2 busy, else none); known: a version is known, now or from before;
   ntfs: that version mounts NTFS; rests: it went to rest between the looks (its ports closed one after the other, and the app's own copy looked like one
   sent by hand). With a version known from before, that one still counts; busy with its first scan and none known: taken as one with NTFS, the safe side. */
static inline int
ps5tm_krakenboot_foreign_ntfs(int port, int app_copy, int ask, int known, int ntfs, int rests) {
  if(port == 1 || (port == 2 && app_copy == 1)) return 0;
  if(port != 2 || app_copy < 0 || rests) return -1;
  if(known) return ntfs ? 1 : 0;
  return ask == -2 ? 1 : -1;
}

#endif
