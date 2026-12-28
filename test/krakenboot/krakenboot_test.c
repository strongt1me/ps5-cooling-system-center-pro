/* Host test of src/krakenboot.h: when the app starts Kraken Mount by itself, when the running one is not the version the next start takes (17.11.2026), and
   what a copy whose ports are closed for rest mode means for a start, a stop, the list of games and the watchers (0.6.4, 28.12.2026). */
#include "krakenboot.h"

#include <stdio.h>

static int g_fail;

#define CHECK(cond, ...) do { if(!(cond)) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while(0)

#define NO_ANSWER (-2)

int
main(void) {
  /* nothing there, not switched off: start */
  CHECK(ps5tm_krakenboot_should_start(0, -1, NO_ANSWER) == 1, "nothing listens");
  CHECK(ps5tm_krakenboot_should_start(0, 0, NO_ANSWER) == 1, "status 0");
  CHECK(ps5tm_krakenboot_should_start(0, 500, NO_ANSWER) == 1, "a 500 is not a Kraken Mount that works");
  CHECK(ps5tm_krakenboot_should_start(0, 404, NO_ANSWER) == 1, "a 404 on the port is something else");
  /* it answers, or listens and is busy: never a second copy */
  CHECK(ps5tm_krakenboot_should_start(0, 200, NO_ANSWER) == 0, "it answers");
  CHECK(ps5tm_krakenboot_should_start(0, NO_ANSWER, NO_ANSWER) == 0, "it is busy");
  /* switched off in the page: never */
  CHECK(ps5tm_krakenboot_should_start(1, -1, NO_ANSWER) == 0, "off and nothing there");
  CHECK(ps5tm_krakenboot_should_start(1, 200, NO_ANSWER) == 0, "off and it answers");
  CHECK(ps5tm_krakenboot_should_start(1, 500, NO_ANSWER) == 0, "off and a 500");

  /* the choice kept in kraken/zustand.txt (21.11.2026): only "an" is on; a missing, empty or unreadable file, or anything else, is off */
  CHECK(ps5tm_krakenboot_parse_state("an\n") == 1, "an with a newline");
  CHECK(ps5tm_krakenboot_parse_state("an") == 1, "an without a newline");
  CHECK(ps5tm_krakenboot_parse_state("an\r\n") == 1, "an with a carriage return");
  CHECK(ps5tm_krakenboot_parse_state("aus\n") == 0, "aus is off");
  CHECK(ps5tm_krakenboot_parse_state("") == 0, "an empty file is off");
  CHECK(ps5tm_krakenboot_parse_state(NULL) == 0, "no file is off");
  CHECK(ps5tm_krakenboot_parse_state("ausgeschaltet\n") == 0, "the old marker's words are off");
  CHECK(ps5tm_krakenboot_parse_state("ann\n") == 0, "a longer word that starts with an is off");
  CHECK(ps5tm_krakenboot_parse_state("a") == 0, "half a word is off");

  /* the version of the running one against the next start */
  CHECK(ps5tm_krakenboot_restart_needed("0.2.0", "0.2.1") == 1, "older running");
  CHECK(ps5tm_krakenboot_restart_needed("0.2.1", "0.2.1") == 0, "same version");
  CHECK(ps5tm_krakenboot_restart_needed("0.2.1", "0.3.0") == 1, "0.2.1 still runs after the app brought 0.3.0 (18.11.2026): the page says so");
  CHECK(ps5tm_krakenboot_restart_needed("0.3.0", "0.3.0") == 0, "0.3.0 runs, 0.3.0 is embedded");

  CHECK(ps5tm_krakenboot_restart_needed("v0.2.1", "0.2.1") == 0, "a v in front of the running one");
  CHECK(ps5tm_krakenboot_restart_needed("0.2.1", "v0.2.1") == 0, "a v in front of the next one");
  CHECK(ps5tm_krakenboot_restart_needed("0.2.2", "0.2.1") == 1, "a newer running one is also different");
  CHECK(ps5tm_krakenboot_restart_needed("0.0.1-beta", "0.2.1") == 1, "a beta");
  CHECK(ps5tm_krakenboot_restart_needed("", "0.2.1") == 0, "unknown running version");
  CHECK(ps5tm_krakenboot_restart_needed(NULL, "0.2.1") == 0, "no running version");
  CHECK(ps5tm_krakenboot_restart_needed("0.2.0", "") == 0, "unknown next version");
  CHECK(ps5tm_krakenboot_restart_needed("0.2.0", NULL) == 0, "no next version");
  CHECK(!strcmp(ps5tm_krakenboot_plain("v1.2"), "1.2") && !strcmp(ps5tm_krakenboot_plain("1.2"), "1.2") && ps5tm_krakenboot_plain(NULL) == NULL, "plain");

  /* the console went down between the marker and now (the uptime of the boot is smaller than the marker's) */
  CHECK(ps5tm_krakenboot_went_down(1, 65, 60, 0, 0) == 1, "a smaller uptime is another boot (the app starts a bit earlier in the next one)");
  CHECK(ps5tm_krakenboot_went_down(1, 65, 70, 0, 0) == 0, "a larger uptime is the same boot: the app was only replaced");
  CHECK(ps5tm_krakenboot_went_down(1, 65, 65, 0, 0) == 0, "the same second is the same boot");
  CHECK(ps5tm_krakenboot_went_down(1, 4000, 70, 0, 0) == 1, "a console that ran for an hour and started again");
  CHECK(ps5tm_krakenboot_went_down(0, 65, 10, 0, 0) == 0, "a marker that could not be read says nothing");
  /* the app starts later after the next boot (the jailbreak is run by hand): the uptime alone would miss it, the boot time does not */
  CHECK(ps5tm_krakenboot_went_down(1, 65, 300, 1000000, 1000900) == 1, "another boot, the app starts later this time");
  CHECK(ps5tm_krakenboot_went_down(1, 65, 300, 1000000, 1000010) == 0, "the same boot: the boot time moved by ten seconds (the clock was set)");
  CHECK(ps5tm_krakenboot_went_down(1, 65, 300, 1000000, 1000045) == 0, "the same boot: the boot time moved by 45 seconds");
  CHECK(ps5tm_krakenboot_went_down(1, 65, 300, 1000000, 1000100) == 1, "another boot: more than a minute later");
  CHECK(ps5tm_krakenboot_went_down(1, 65, 300, 0, 1000900) == 0, "a marker without a boot time: the uptime says");
  CHECK(ps5tm_krakenboot_went_down(1, 65, 300, 1000000, 0) == 0, "a boot time that cannot be read now: the uptime says");

  /* Kraken Mount 0.6.4: its ports are closed in rest mode, rest.pid names the copy */
  CHECK(ps5tm_krakenboot_rest_pid("93") == 93, "a pid as it writes it");
  CHECK(ps5tm_krakenboot_rest_pid("93\n") == 93, "a pid with a newline");
  CHECK(ps5tm_krakenboot_rest_pid(" 93 \r\n") == 93, "white space around it");
  CHECK(ps5tm_krakenboot_rest_pid("") == 0, "an empty file names nobody");
  CHECK(ps5tm_krakenboot_rest_pid(NULL) == 0, "no file names nobody");
  CHECK(ps5tm_krakenboot_rest_pid("\n") == 0, "only a newline");
  CHECK(ps5tm_krakenboot_rest_pid("0") == 0, "pid 0 is nobody");
  CHECK(ps5tm_krakenboot_rest_pid("-93") == 0, "a sign");
  CHECK(ps5tm_krakenboot_rest_pid("93x") == 0, "letters after the number");
  CHECK(ps5tm_krakenboot_rest_pid("9 3") == 0, "two numbers");
  CHECK(ps5tm_krakenboot_rest_pid("123456789") == 123456789, "nine digits");
  CHECK(ps5tm_krakenboot_rest_pid("1234567890") == 0, "ten digits would overflow");
  CHECK(ps5tm_krakenboot_alive(-1, 1, NO_ANSWER) == NO_ANSWER, "its ports are closed for rest mode: it is there");
  CHECK(ps5tm_krakenboot_alive(-1, 0, NO_ANSWER) == -1, "nothing listens and nobody rests: gone");
  CHECK(ps5tm_krakenboot_alive(200, 1, NO_ANSWER) == 200, "an answer stays an answer (the marker goes a moment after the port is bound)");
  CHECK(ps5tm_krakenboot_alive(200, 0, NO_ANSWER) == 200, "an answer");
  CHECK(ps5tm_krakenboot_alive(NO_ANSWER, 0, NO_ANSWER) == NO_ANSWER, "busy stays busy");
  CHECK(ps5tm_krakenboot_alive(500, 1, NO_ANSWER) == NO_ANSWER, "something else answers on the port while it rests: still there");
  CHECK(ps5tm_krakenboot_should_start(0, ps5tm_krakenboot_alive(-1, 1, NO_ANSWER), NO_ANSWER) == 0, "the app sends no second copy to one that rests");
  CHECK(ps5tm_krakenboot_should_start(0, ps5tm_krakenboot_alive(-1, 0, NO_ANSWER), NO_ANSWER) == 1, "switched on and gone: the app starts it");
  /* the values around those */
  CHECK(ps5tm_krakenboot_rest_pid("\t93") == 93, "a tab before it");
  CHECK(ps5tm_krakenboot_rest_pid("\r93\t") == 93, "a return before, a tab after it");
  CHECK(ps5tm_krakenboot_rest_pid("+93") == 0, "a plus sign");
  CHECK(ps5tm_krakenboot_rest_pid("0093") == 93, "zeros in front");
  CHECK(ps5tm_krakenboot_rest_pid("0000000093") == 0, "ten digits, zeros or not");
  CHECK(ps5tm_krakenboot_alive(500, 0, NO_ANSWER) == 500, "nobody rests: another status stays what it is");
  CHECK(ps5tm_krakenboot_alive(0, 0, NO_ANSWER) == 0, "nobody rests: status 0 stays");
  CHECK(ps5tm_krakenboot_alive(NO_ANSWER, 1, NO_ANSWER) == NO_ANSWER, "busy stays busy while a file says it rests");

  /* the 20 s after a rest in which the second port may not be bound yet */
  CHECK(ps5tm_krakenboot_lately(0, 5, 20000) == 0, "never rested");
  CHECK(ps5tm_krakenboot_lately(0, 0, 20000) == 0, "never rested, at time 0");
  CHECK(ps5tm_krakenboot_lately(1000, 1000, 20000) == 1, "seen resting just now");
  CHECK(ps5tm_krakenboot_lately(1000, 20999, 20000) == 1, "one ms before the 20 s are over");
  CHECK(ps5tm_krakenboot_lately(1000, 21000, 20000) == 0, "20 s later: over");
  CHECK(ps5tm_krakenboot_lately(1, 5, 20000) == 1, "seen at time 0 is kept as 1");
  CHECK(ps5tm_krakenboot_lately(50000, 69999, 20000) == 1, "a second rest counts anew");
  CHECK(ps5tm_krakenboot_lately(50000, 70001, 20000) == 0, "... and ends 20 s after it");
  CHECK(ps5tm_krakenboot_lately(1000, 999, 20000) == 1, "a time read a moment before the mark was set: just now");

  /* the list of games: kept while it is busy or rests, taken from an answer, emptied when it is gone */
  CHECK(ps5tm_krakenboot_keep_games(200, 0, NO_ANSWER) == 0, "an answer gives the new list");
  CHECK(ps5tm_krakenboot_keep_games(200, 1, NO_ANSWER) == 0, "an answer gives the new list, whatever a file says");
  CHECK(ps5tm_krakenboot_keep_games(-1, 0, NO_ANSWER) == 0, "gone: the list is emptied");
  CHECK(ps5tm_krakenboot_keep_games(-1, 1, NO_ANSWER) == 1, "it rests: what was known stays");
  CHECK(ps5tm_krakenboot_keep_games(NO_ANSWER, 0, NO_ANSWER) == 1, "busy: what was known stays");
  CHECK(ps5tm_krakenboot_keep_games(500, 0, NO_ANSWER) == 0, "another status and nobody rests: emptied");
  CHECK(ps5tm_krakenboot_keep_games(500, 1, NO_ANSWER) == 1, "another status while one rests: kept");

  /* "Einschalten": the order of the looks */
  CHECK(ps5tm_krakenboot_start_verdict(200, 0, 0, NO_ANSWER) == PS5TM_KRSTART_RUNS, "it answers: runs already");
  CHECK(ps5tm_krakenboot_start_verdict(200, 1, 0, NO_ANSWER) == PS5TM_KRSTART_RUNS, "it answers: runs, whatever a file says");
  CHECK(ps5tm_krakenboot_start_verdict(200, 0, 1, NO_ANSWER) == PS5TM_KRSTART_STOPPING, "it answers after a quit: on its way out");
  CHECK(ps5tm_krakenboot_start_verdict(NO_ANSWER, 0, 0, NO_ANSWER) == PS5TM_KRSTART_BUSY, "busy: no second copy");
  CHECK(ps5tm_krakenboot_start_verdict(NO_ANSWER, 1, 1, NO_ANSWER) == PS5TM_KRSTART_BUSY, "busy comes before the rest");
  CHECK(ps5tm_krakenboot_start_verdict(-1, 1, 0, NO_ANSWER) == PS5TM_KRSTART_RESTS, "its ports are closed for rest mode: no second copy");
  CHECK(ps5tm_krakenboot_start_verdict(-1, 1, 1, NO_ANSWER) == PS5TM_KRSTART_RESTS, "it rests, a quit from before changes nothing");
  CHECK(ps5tm_krakenboot_start_verdict(500, 1, 0, NO_ANSWER) == PS5TM_KRSTART_RESTS, "another status while one rests: no second copy");
  CHECK(ps5tm_krakenboot_start_verdict(-1, 0, 0, NO_ANSWER) == PS5TM_KRSTART_GO, "gone: start");
  CHECK(ps5tm_krakenboot_start_verdict(-1, 0, 1, NO_ANSWER) == PS5TM_KRSTART_GO, "gone after its quit: start");
  CHECK(ps5tm_krakenboot_start_verdict(500, 0, 0, NO_ANSWER) == PS5TM_KRSTART_GO, "another status and nobody rests: start, as the start with the app does");
  CHECK(PS5TM_KRSTART_GO == 0, "GO is 0: every other verdict refuses");

  /* "Ausschalten": only OFF writes the choice for a copy that is not there */
  CHECK(ps5tm_krakenboot_stop_verdict(204, 0, NO_ANSWER) == PS5TM_KRSTOP_QUIT, "it took the quit");
  CHECK(ps5tm_krakenboot_stop_verdict(200, 1, NO_ANSWER) == PS5TM_KRSTOP_QUIT, "it took the quit with a 200");
  CHECK(ps5tm_krakenboot_stop_verdict(409, 0, NO_ANSWER) == PS5TM_KRSTOP_REFUSED, "a game runs: refused");
  CHECK(ps5tm_krakenboot_stop_verdict(NO_ANSWER, 0, NO_ANSWER) == PS5TM_KRSTOP_BUSY, "busy");
  CHECK(ps5tm_krakenboot_stop_verdict(NO_ANSWER, 1, NO_ANSWER) == PS5TM_KRSTOP_BUSY, "busy comes before the rest");
  CHECK(ps5tm_krakenboot_stop_verdict(-1, 1, NO_ANSWER) == PS5TM_KRSTOP_RESTS, "its ports are closed for rest mode: it runs, the choice stays");
  CHECK(ps5tm_krakenboot_stop_verdict(-1, 0, NO_ANSWER) == PS5TM_KRSTOP_OFF, "nothing there: off");
  CHECK(ps5tm_krakenboot_stop_verdict(500, 0, NO_ANSWER) == PS5TM_KRSTOP_ERROR, "another status: it refused the quit");
  CHECK(ps5tm_krakenboot_stop_verdict(500, 1, NO_ANSWER) == PS5TM_KRSTOP_ERROR, "another status is an answer: it does not rest");

  /* ... and what that says while a start is under way (boot_sending, boot_sent, flying, started, pending, now) */
  CHECK(ps5tm_krakenboot_off_verdict(0, 0, 0, 0, 0, 90000) == PS5TM_KROFF_NOT_RUNNING, "nothing under way: it does not run");
  CHECK(ps5tm_krakenboot_off_verdict(0, 0, 0, 0, 1, 90000) == PS5TM_KROFF_PENDING, "the app waited to start it: called off");
  CHECK(ps5tm_krakenboot_off_verdict(0, 0, 1, 90000, 1, 90000) == PS5TM_KROFF_PENDING, "the start with the app still prepares: called off, it looks once more before it sends");
  CHECK(ps5tm_krakenboot_off_verdict(1, 0, 1, 90000, 1, 90000) == PS5TM_KROFF_SENDING, "it is at the loader");
  CHECK(ps5tm_krakenboot_off_verdict(0, 80000, 0, 80000, 0, 90000) == PS5TM_KROFF_SENDING, "sent with the app ten seconds ago");
  CHECK(ps5tm_krakenboot_off_verdict(0, 80000, 0, 80000, 0, 100000) == PS5TM_KROFF_NOT_RUNNING, "sent with the app 20 s ago and nothing there: it did not come up");
  CHECK(ps5tm_krakenboot_off_verdict(0, 0, 2, 90000, 0, 90000) == PS5TM_KROFF_BY_HAND, "a start by hand prepares");
  CHECK(ps5tm_krakenboot_off_verdict(0, 0, 2, 10000, 0, 90000) == PS5TM_KROFF_BY_HAND, "... however long that takes");
  CHECK(ps5tm_krakenboot_off_verdict(0, 0, 0, 80000, 0, 90000) == PS5TM_KROFF_BY_HAND, "sent by hand ten seconds ago");
  CHECK(ps5tm_krakenboot_off_verdict(0, 0, 0, 80000, 0, 100000) == PS5TM_KROFF_NOT_RUNNING, "sent by hand 20 s ago and nothing there");
  CHECK(ps5tm_krakenboot_off_verdict(0, 0, 2, 90000, 1, 90000) == PS5TM_KROFF_BY_HAND, "a start by hand comes before the app's own waiting one");

  /* NTFS sticks and a copy sent by hand (port, app copy, ask, version known, with NTFS, rests) */
  CHECK(ps5tm_krakenboot_foreign_ntfs(1, 0, 1, 0, 0, 0) == 0, "nothing listens: no copy sent by hand");
  CHECK(ps5tm_krakenboot_foreign_ntfs(1, 0, 1, 1, 1, 0) == 0, "nothing listens: whatever was known before");
  CHECK(ps5tm_krakenboot_foreign_ntfs(2, 1, 1, 0, 0, 0) == 0, "the app's own copy");
  CHECK(ps5tm_krakenboot_foreign_ntfs(0, 0, 1, 1, 1, 0) == -1, "8097 did not answer in time: nothing changes");
  CHECK(ps5tm_krakenboot_foreign_ntfs(2, -1, 1, 1, 1, 0) == -1, "whose copy it is cannot be said: nothing changes");
  CHECK(ps5tm_krakenboot_foreign_ntfs(2, 0, 1, 1, 1, 0) == 1, "sent by hand, 0.6.0 or later");
  CHECK(ps5tm_krakenboot_foreign_ntfs(2, 0, 1, 1, 0, 0) == 0, "sent by hand, before 0.6.0");
  CHECK(ps5tm_krakenboot_foreign_ntfs(2, 0, -2, 1, 1, 0) == 1, "busy now, its version is known from before");
  CHECK(ps5tm_krakenboot_foreign_ntfs(2, 0, -2, 0, 0, 0) == 1, "busy with its first scan, no version known: the safe side");
  CHECK(ps5tm_krakenboot_foreign_ntfs(2, 0, 0, 0, 0, 0) == -1, "gone between the looks: nothing changes");
  CHECK(ps5tm_krakenboot_foreign_ntfs(2, 0, -2, 0, 0, 1) == -1, "the app's own copy went to rest between the looks: not one sent by hand");
  CHECK(ps5tm_krakenboot_foreign_ntfs(2, 0, -2, 1, 1, 1) == -1, "one sent by hand went to rest between the looks: nothing changes");

  /* the scanning of a copy that rests: switched on again only when it can hear it */
  CHECK(ps5tm_krakenboot_scan_on(1, 0, 0) == PS5TM_KRSCAN_DONE, "it answered: the hold goes");
  CHECK(ps5tm_krakenboot_scan_on(1, 0, 1) == PS5TM_KRSCAN_DONE, "it answered, a rest.pid of a console that lost power says nothing");
  CHECK(ps5tm_krakenboot_scan_on(0, 1, 0) == PS5TM_KRSCAN_AGAIN && ps5tm_krakenboot_scan_on(0, 1, 1) == PS5TM_KRSCAN_AGAIN, "busy: tried again");
  CHECK(ps5tm_krakenboot_scan_on(0, 0, 0) == PS5TM_KRSCAN_DONE, "nothing listens, no copy rests: it does not run, a new start scans anyway");
  CHECK(ps5tm_krakenboot_scan_on(0, 0, 1) == PS5TM_KRSCAN_RESTS, "it rests: it would wake with its scanning off, so the hold and its marker stay");
  CHECK(ps5tm_krakenboot_hold_wait(1, 0, 0) == 0 && ps5tm_krakenboot_hold_wait(1, 1, 1) == 0, "it listens: the look stands");
  CHECK(ps5tm_krakenboot_hold_wait(0, 0, 0) == 0, "nothing listens, no copy rests: it does not run");
  CHECK(ps5tm_krakenboot_hold_wait(0, 1, 1) == 1 && ps5tm_krakenboot_hold_wait(0, 0, 1) == 1, "it rests, or went to rest in that moment: waited for");
  CHECK(ps5tm_krakenboot_hold_wait(0, 1, 0) == 1, "it bound its port in that moment (the file goes a moment later): looked at again");
  /* the second look of a hold, half a second after its switch (28.12.2026) */
  CHECK(ps5tm_krakenboot_hold_look_again(0, 0, 1, 0) == 1, "this hold switched the scanning off: a pass may just have begun, looked at again");
  CHECK(ps5tm_krakenboot_hold_look_again(1, 0, 1, 0) == 1 && ps5tm_krakenboot_hold_look_again(1, 1, 0, 0) == 1,
        "it waited for a copy at rest: looked at again, whatever the switch said");
  CHECK(ps5tm_krakenboot_hold_look_again(0, 1, 1, 0) == 0 && ps5tm_krakenboot_hold_look_again(0, 1, 0, 0) == 0,
        "the scanning was off before: no pass can begin, no second look");
  CHECK(ps5tm_krakenboot_hold_look_again(0, 0, 0, 0) == 0, "an older copy without the switch: only waited for, as before");
  CHECK(ps5tm_krakenboot_hold_look_again(0, 0, 1, 1) == 0 && ps5tm_krakenboot_hold_look_again(1, 0, 1, 1) == 0,
        "a pass runs already: it is waited for anyway");
  CHECK(ps5tm_krakenboot_hold_look_again(1, 0, 1, -1) == 0, "no answer: nothing to look at");

  if(g_fail) { printf("%d failed\n", g_fail); return 1; }
  printf("krakenboot: all checks passed\n");
  return 0;
}
