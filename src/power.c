/* Powering the console down, restarting it, and the one dialog loud enough
 * that nobody can miss it.
 *
 * These are the only calls in the program that do something irreversible to
 * the machine, so each one is logged before it is made — if the console goes
 * dark, the log says who asked for it.
 */

/* No module is ever loaded at run time.
 *
 * sceKernelLoadStartModule() takes the runtime linker's lock, and on FW 12.00
 * it does not always come back. That lock is process-wide, so a single stuck
 * call froze every other thread the moment it needed a symbol resolved — the
 * web server answered exactly one request and then went silent. Moving the
 * call to a background thread did not help, because the lock is shared.
 *
 * Only libraries the ELF is linked against are used, and only through dlsym.
 * A symbol that is not there leaves a null pointer and the feature reports
 * nothing, which is a far better failure than a dead dashboard. */

#include <dlfcn.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "ps5tm.h"

#ifndef PS5TM_HOST_TEST


/* The way the console's own power menu goes (FW 12.00, read from libSceSystemService and the system UI on 03.12.2026).
 *
 * sceShellCoreUtilRequestShutdown(type) hands the wish to the shell core, which passes it on to the system UI
 * (RequestShutdownAppMsgListener). The system UI then runs the sequence of its power menu: the screen "the PS5 is
 * entering rest mode / restarting / turning off", logging out the users, closing its plugins, and only at the end the
 * call to the system state manager. sceSystemServiceRequestPowerOff is nothing but this call with type 26,
 * sceSystemServiceRequestReboot the one with type 27; both throw the result away.
 *
 * sceSystemStateMgrEnterStandby and ...TurnOff are that last step. Called directly they skip the screen and the
 * clean-up: the kernel log of the Pro shows "Enter Standby Mode Request from ShellUI" and no ShutdownScene, while the
 * menu loads the ShutdownScene first (user report 03.12.2026: the message only appeared from the menu). */
/* Which type the system UI turns into which state, tried on the Pro (FW 12.00, 03.12.2026, rest mode switched on;
   its kernel log names state and type in "PowerManager.RequestStateChange state:... reason:..."):
     26 SYSTEM_SERVICE_POWER_OFF     Suspend (rest mode; follows the setting, report 20.10.2026)
      4 POWER_BUTTON_SHORT_PRESS     Suspend
      5 POWER_BUTTON_LONG_PRESS      Shutdown, also with rest mode switched on
     27 SYSTEM_SERVICE_REBOOT        Reboot
   Every one of them loaded the ShutdownScene, the message of the power menu, and the user saw it on the TV for 26,
   5 and 27. */
#define SHUTDOWN_TYPE_POWER_BUTTON_LONG_PRESS  5
#define SHUTDOWN_TYPE_SYSTEM_SERVICE_POWER_OFF 26
#define SHUTDOWN_TYPE_SYSTEM_SERVICE_REBOOT    27

enum { NOT_DONE_OFF = 0, NOT_DONE_REBOOT, NOT_DONE_SAFEMODE };
static void watch_not_done(int what);

typedef int (*fn_void_t)(void);
typedef int (*fn_int_t)(int);
typedef int (*fn_dialog_t)(int, const char *);

static fn_void_t   p_power_off  = NULL;
static fn_int_t    p_turn_off   = NULL;
static fn_void_t   p_reboot     = NULL;
static fn_void_t   p_standby    = NULL;
static fn_void_t   p_standby_ok = NULL;
static fn_int_t    p_shutdown_req = NULL;
static fn_int_t    p_safemode   = NULL;
static fn_dialog_t p_dialog     = NULL;
static int         g_resolved   = 0;

static void
resolve(void) {
  if(g_resolved) return;
  g_resolved = 1;


  /* In libSceSystemService like the two calls below it, which the app has always used: no module to load. */
  p_shutdown_req = (fn_int_t)dlsym(RTLD_DEFAULT, "sceShellCoreUtilRequestShutdown");
  p_power_off = (fn_void_t)dlsym(RTLD_DEFAULT,
                                 "sceSystemServiceRequestPowerOff");
  /* The direct power-off of the system state manager: the way out of "Ausschalten" when the system UI refuses, and the
     first try of the over-temperature shutdown. RequestPowerOff follows the rest-mode setting (report 20.10.2026). */
  p_turn_off  = (fn_int_t)dlsym(RTLD_DEFAULT, "sceSystemStateMgrTurnOff");
  p_reboot    = (fn_void_t)dlsym(RTLD_DEFAULT,
                                 "sceSystemServiceRequestReboot");
  p_standby   = (fn_void_t)dlsym(RTLD_DEFAULT,
                                 "sceSystemStateMgrEnterStandby");
  p_standby_ok = (fn_void_t)dlsym(RTLD_DEFAULT,
                                  "sceSystemStateMgrIsStandbyModeEnabled");
  p_safemode  = (fn_int_t) dlsym(RTLD_DEFAULT, "sceKernelSetSafemode");
  p_dialog    = (fn_dialog_t)dlsym(RTLD_DEFAULT,
                                   "sceSystemServiceShowErrorDialog");
}


int
ps5tm_power_off(void) {
  ps5tm_sony_api_lock();
  resolve();
  if(!p_shutdown_req && !p_turn_off && !p_power_off) {
    ps5tm_sony_api_unlock();
    PS5TM_WARN("power_off_unavailable",
               "Ausschalten wird von dieser Firmware nicht angeboten.");
    return -1;
  }

  PS5TM_WARN("power_off_requested", "Ausschalten der Konsole angefordert.");
  ps5tm_log_file_end("Konsole wird ausgeschaltet");   /* before the call: the process may not see it return */
  /* Through the system UI like a long press of the power button: the message of the power menu, and off even with rest
     mode switched on. Type 26 would follow the rest-mode setting (report 20.10.2026). */
  int rc = -1, shell = 0;
  if(p_shutdown_req) {
    rc = p_shutdown_req(SHUTDOWN_TYPE_POWER_BUTTON_LONG_PRESS);
    shell = (rc == 0);
    if(rc != 0 && (p_turn_off || p_power_off))
      PS5TM_WARN("power_off_shell_refused",
                 "Die Systemoberfläche nahm das Ausschalten nicht an (0x%08X), es wird direkt eingeleitet.", (unsigned)rc);
  }
  /* Called with an int argument 0: if the symbol takes none the register is ignored, otherwise 0 is a normal shutdown. */
  if(rc != 0 && p_turn_off) rc = p_turn_off(0);
  if(rc != 0 && !p_turn_off && p_power_off) rc = p_power_off();
  ps5tm_sony_api_unlock();
  if(rc != 0) {
    ps5tm_log_file_resume();
    PS5TM_ERROR("power_off_failed",
                "Ausschalten abgelehnt (0x%08X).", (unsigned)rc);
  } else if(shell) {
    watch_not_done(NOT_DONE_OFF);
  }
  return rc;
}


/* Resolves the power calls ahead of time. The over-temperature shutdown (fanguard.c) must not have to look anything up on the way: the
   lookup takes the runtime linker's lock, and the one moment this app must not depend on a lock is a console that is too hot. */
void
ps5tm_power_prepare(void) {
  resolve();
}


/* The shutdown of the over-temperature protection (fanguard.c): the one power call that must go out even when the shell is busy.
 *
 * The other power calls wait for the Sony lock without a limit. Here that would mean: a service call that hangs (the notes in probe.c
 * and tile.c record several) keeps a console that is too hot from being switched off. So: the lock is asked for up to three seconds, and
 * if it stays taken the call goes out without it. A call that is flaky under cross-thread overlap is a lesser risk than none.
 *
 * Not through the system UI like "Ausschalten": that one first shows its screen and logs the users out, and it may wait or refuse.
 * Order of the attempts: the direct power-off of the system state manager (the way out of "Ausschalten"), the power-button flow,
 * and if the firmware offers neither, rest mode, which at least takes the load off. Returns 0 when a call was accepted; *rest (may be
 * NULL) is 1 when the accepted call was the rest mode, in which the process lives on and the log file keeps taking lines (audit
 * 03.12.2026: the file was ended before the fallback and stayed silent for the rest of the run, without the line saying why). */
int
ps5tm_power_off_emergency(int *rest) {
  int locked = 0, standby = 0;
  if(rest) *rest = 0;
  for(int i = 0; i < 30 && !locked; i++) {
    locked = ps5tm_sony_api_trylock();
    if(!locked) usleep(100 * 1000);
  }
  resolve();                                    /* a no-op after ps5tm_power_prepare() */

  PS5TM_WARN("overheat_power_off", "Übertemperaturschutz: Ausschalten der Konsole wird angefordert%s.",
             locked ? "" : " (ohne die Sperre der Systemdienste, sie war belegt)");
  ps5tm_log_file_end("Konsole wird wegen Übertemperatur ausgeschaltet");   /* before the call: the process may not see it return */

  int rc = -1;
  if(p_turn_off) rc = p_turn_off(0);
  if(rc != 0 && p_power_off) rc = p_power_off();
  if(rc != 0 && p_standby) {
    /* Rest mode keeps the process alive: the file takes lines again, and this one reaches it before the console sleeps. */
    standby = 1;
    ps5tm_log_file_resume();
    PS5TM_WARN("overheat_standby", "Übertemperaturschutz: Ausschalten abgelehnt (0x%08X), die Konsole geht in den Ruhemodus.", (unsigned)rc);
    ps5tm_log_file_flush();
    rc = p_standby();
  }
  if(locked) ps5tm_sony_api_unlock();
  if(rc != 0) {
    if(!standby) ps5tm_log_file_resume();
    PS5TM_ERROR("overheat_power_off_failed", "Übertemperaturschutz: Die Konsole ließ sich nicht ausschalten (0x%08X).", (unsigned)rc);
  } else if(rest) {
    *rest = standby;
  }
  return rc;
}


/* The system UI carries a request out a few seconds after the call returned, or not at all: it waits while a system
   update or a data transfer is being prepared (kernel log 03.12.2026) and does not go on while an app on its suspend
   block list runs. When the process still runs two minutes after an accepted switch-off or restart, the console stayed
   on: the log file, ended before the call, takes lines again and says so. Not for rest mode: there the process sleeps
   with the console and wakes with it, and the wait would end after the waking as if nothing had happened.
   Whole sentences, not a word filled in: the interfaces translate a log line by its text, and a filled-in German word
   would stay German. */
static unsigned g_safemode_asks;            /* counts the requests for safe mode: a watcher takes the flag back only for its own */

static void *
not_done_thread(void *arg) {
  const int what = (int)((intptr_t)arg & 0xff);
  const unsigned mine = (unsigned)((intptr_t)arg >> 8);
  sleep(120);
  ps5tm_log_file_resume();
  if(what == NOT_DONE_SAFEMODE) {
    /* Asked for again meanwhile: that request set the flag anew and has its own watcher. This one would take the flag away under it, and the restart
       that follows a moment later would be an ordinary one (review 19.12.2026). */
    if(mine != (__atomic_load_n(&g_safemode_asks, __ATOMIC_ACQUIRE) & 0xffffffu)) return NULL;
    /* the flag is still set: the next ordinary restart would land in safe mode without anyone asking (review 16.12.2026) */
    ps5tm_sony_api_lock();
    const int rc = p_safemode ? p_safemode(0) : -1;
    ps5tm_sony_api_unlock();
    if(rc == 0)
      PS5TM_WARN("safemode_not_done", "Abgesicherter Modus: Der Neustart wurde angenommen, die Konsole lief aber zwei Minuten später noch. Das Kennzeichen ist zurückgenommen, der nächste Neustart ist ein normaler.");
    else
      PS5TM_WARN("safemode_not_done", "Abgesicherter Modus: Der Neustart wurde angenommen, die Konsole lief aber zwei Minuten später noch. Das Kennzeichen ließ sich nicht zurücknehmen: Der nächste Neustart führt in den abgesicherten Modus.");
  } else if(what)
    PS5TM_WARN("power_not_done", "Neustart: Die Systemoberfläche hat den Befehl angenommen, die Konsole lief aber zwei Minuten später noch.");
  else
    PS5TM_WARN("power_not_done", "Ausschalten: Die Systemoberfläche hat den Befehl angenommen, die Konsole lief aber zwei Minuten später noch.");
  return NULL;
}

/* mine: the number of the request for safe mode this watcher belongs to, as the request itself counted it. Read here from the counter
   instead, two requests in a row gave both watchers the newer number, and the older one took the newer request's flag back
   (second review of 19.12.2026). */
static void
watch_not_done_of(int what, unsigned mine) {
  pthread_t t;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
  const intptr_t arg = (intptr_t)what | ((intptr_t)(mine & 0xffffffu) << 8);
  if(pthread_create(&t, &at, not_done_thread, (void *)arg) != 0)
    PS5TM_WARN("power_watch_failed", "Kein Faden für die Nachkontrolle von Ausschalten oder Neustart frei.");
  pthread_attr_destroy(&at);
}

static void
watch_not_done(int what) {
  watch_not_done_of(what, 0);
}


int
ps5tm_power_reboot(void) {
  ps5tm_sony_api_lock();
  resolve();
  if(!p_shutdown_req && !p_reboot) {
    ps5tm_sony_api_unlock();
    PS5TM_WARN("reboot_unavailable",
               "Neustart wird von dieser Firmware nicht angeboten.");
    return -1;
  }

  PS5TM_WARN("reboot_requested", "Neustart der Konsole angefordert.");
  ps5tm_log_file_end("Konsole startet neu");
  /* The same request as sceSystemServiceRequestReboot, but with its answer: that one always returns 0. */
  int rc = p_shutdown_req ? p_shutdown_req(SHUTDOWN_TYPE_SYSTEM_SERVICE_REBOOT) : p_reboot();
  ps5tm_sony_api_unlock();
  if(rc != 0) {
    ps5tm_log_file_resume();
    PS5TM_ERROR("reboot_failed",
                "Neustart abgelehnt (0x%08X).", (unsigned)rc);
  } else {
    watch_not_done(NOT_DONE_REBOOT);
  }
  return rc;
}


int
ps5tm_power_standby(void) {
  ps5tm_sony_api_lock();
  resolve();
  if(!p_standby) {
    ps5tm_sony_api_unlock();
    PS5TM_WARN("standby_unavailable",
               "Ruhemodus wird von dieser Firmware nicht angeboten.");
    return -1;
  }

  /* Rest mode can be switched off in the console's own power settings. Asking
     first turns a silent no-op into an explanation. */
  const int standby_on = p_standby_ok ? p_standby_ok() : -1;   /* 1 on, 0 off, anything else: not known */
  if(standby_on == 0) {
    ps5tm_sony_api_unlock();
    PS5TM_WARN("standby_disabled",
               "Der Ruhemodus ist in den Energieeinstellungen der PS5 "
               "abgeschaltet — dort zuerst aktivieren.");
    return -2;
  }

  PS5TM_WARN("standby_requested", "Ruhemodus angefordert.");
  ps5tm_log_file_flush();                             /* the run goes on after waking, so no end line */
  int rc = -1;
  /* Through the system UI only when rest mode is known to be on: type 26 follows the setting and would switch the
     console off where rest mode is off. Without the answer to that question the direct call stays. */
  if(p_shutdown_req && standby_on == 1) {
    rc = p_shutdown_req(SHUTDOWN_TYPE_SYSTEM_SERVICE_POWER_OFF);
    if(rc != 0)
      PS5TM_WARN("standby_shell_refused",
                 "Die Systemoberfläche nahm den Ruhemodus nicht an (0x%08X), er wird direkt eingeleitet.", (unsigned)rc);
  }
  if(rc != 0) rc = p_standby();
  ps5tm_sony_api_unlock();
  if(rc != 0)
    PS5TM_ERROR("standby_failed",
                "Ruhemodus abgelehnt (0x%08X).", (unsigned)rc);
  return rc;
}


/* Arms the safe-mode flag and restarts.
 *
 * The flag alone changes nothing: the console reads it during the *next* boot,
 * which is why the reboot has to follow immediately. Nothing here is
 * destructive — safe mode is a menu, and one of its entries is "restart the
 * PS5 normally" — but it does interrupt whatever is running, so the caller is
 * expected to have asked first. */
int
ps5tm_power_safemode(void) {
  ps5tm_sony_api_lock();
  resolve();
  if(!p_safemode || !p_reboot) {
    ps5tm_sony_api_unlock();
    PS5TM_WARN("safemode_unavailable",
               "Abgesicherter Modus wird von dieser Firmware nicht "
               "angeboten.");
    return -1;
  }

  PS5TM_WARN("safemode_requested",
             "Neustart in den abgesicherten Modus angefordert.");

  int rc = p_safemode(1);
  if(rc != 0) {
    ps5tm_sony_api_unlock();
    PS5TM_ERROR("safemode_flag_failed",
                "Kennzeichen für den abgesicherten Modus ließ sich nicht "
                "setzen (0x%08X) — es wird nicht neu gestartet.", (unsigned)rc);
    return rc;
  }

  const unsigned mine = __atomic_add_fetch(&g_safemode_asks, 1, __ATOMIC_ACQ_REL);
  ps5tm_log_file_end("Konsole startet in den abgesicherten Modus neu");
  rc = p_reboot();
  ps5tm_sony_api_unlock();
  if(rc != 0) {
    /* The flag is armed but the console is staying up: undo it, otherwise the
       next ordinary restart would land in safe mode without anyone asking. */
    ps5tm_log_file_resume();
    PS5TM_ERROR("safemode_reboot_failed",
                "Neustart abgelehnt (0x%08X) — Kennzeichen wird "
                "zurückgenommen.", (unsigned)rc);
    p_safemode(0);
  } else {
    watch_not_done_of(NOT_DONE_SAFEMODE, mine);      /* this call always answers 0 (see ps5tm_power_reboot): whether it restarts is seen only afterwards */
  }
  return rc;
}


/* Takes the Sony lock and calls into the shell, which can take as long as it
   likes — so not from the fan thread. Temperature warnings reach it through
   the helper thread in fan.c (warn_post), and only that one; anything new that
   wants a dialog has to be as far from regulation as that. */
void
ps5tm_show_dialog(const char *text) {
  ps5tm_sony_api_lock();
  resolve();

  /* No dialog service is not an error worth shouting about — the toast still
     went out, and that is the path that always works. */
  if(!p_dialog) {
    ps5tm_sony_api_unlock();
    ps5tm_notify("%s", text);
    return;
  }

  int rc = p_dialog(0, text);
  ps5tm_sony_api_unlock();
  if(rc != 0) ps5tm_notify("%s", text);
}

#else  /* host test */

int  ps5tm_power_off(void)     { printf("[POWER] Ausschalten\n");  return 0; }
void ps5tm_power_prepare(void) {}
int  ps5tm_power_off_emergency(int *rest) { if(rest) *rest = 0; printf("[POWER] Ausschalten (Notfall)\n"); return 0; }
int  ps5tm_power_reboot(void)  { printf("[POWER] Neustart\n");     return 0; }
int  ps5tm_power_standby(void) { printf("[POWER] Ruhemodus\n");    return 0; }
int  ps5tm_power_safemode(void){ printf("[POWER] Abgesichert\n");  return 0; }
void ps5tm_show_dialog(const char *text) { printf("[DIALOG] %s\n", text); }

#endif
