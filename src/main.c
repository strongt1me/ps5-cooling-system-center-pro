/* PS5 Cooling & System Center - Pro — payload entry point. */

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <unistd.h>

#include "instlock.h"
#include "ntfsvol.h"
#include "dump_self.h"
#include "emustore.h"
#include "ps5tm.h"
#include "sandboxrest.h"
#include "webfull.h"
#include "selfupdate.h"
#include "sha256.h"
#include "smphold.h"
#include "third_party/cJSON.h"

void ps5tm_api_tile_refresh(void);

/* The version of this very ELF as a mark the two tiles read from the copy they carry (starter/browser/title/starter.c, tvapp
 * http_source.cpp): a tile that finds an OLDER app running replaces it with its own (07.11.2026). The text after the colon is
 * PS5TM_VERSION; main() refers to the array so that the linker keeps it. */
__attribute__((used)) static const char ps5tm_version_mark[] = "PS5CC-VERSION:" PS5TM_VERSION ":";


/* The data directory lost its spaces in 1.3. Move the whole thing rather than
   migrating file by file, so the temperature history and any staged package
   come along with the settings. rename() is atomic and both paths sit on the
   same filesystem, so this either happens completely or not at all. */
static void
migrate_data_dir(void) {
  struct stat st;

  if(stat(PS5TM_DATA_DIR, &st) == 0) return;          /* already moved */
  if(stat(PS5TM_LEGACY_DATA_DIR, &st) != 0) return;   /* nothing to move */
  if(!S_ISDIR(st.st_mode)) return;

  if(rename(PS5TM_LEGACY_DATA_DIR, PS5TM_DATA_DIR) == 0)
    PS5TM_INFO("data_dir_migrated",
               "Datenordner umgezogen: \"%s\" → \"%s\" (Einstellungen und "
               "Verlauf bleiben erhalten).",
               PS5TM_LEGACY_DATA_DIR, PS5TM_DATA_DIR);
  else
    PS5TM_WARN("data_dir_migrate_failed",
               "Datenordner konnte nicht von \"%s\" nach \"%s\" umgezogen "
               "werden – die Einstellungen werden einzeln übernommen.",
               PS5TM_LEGACY_DATA_DIR, PS5TM_DATA_DIR);
}


/* Payloads cannot be unloaded on the PS5 — every ELF sent to elfldr keeps
   running until the console reboots. Two instances therefore each drive the
   fan from their own control loop and fight each other, which looks exactly
   like a broken controller.

   Returns 1 when the program answering on `port` is this app. On a match
   *pid_out receives its process id, or 0 when the instance predates the pid
   being reported and can therefore not be targeted. */
static int
sibling_on_port(unsigned port, int *pid_out) {
  if(pid_out) *pid_out = 0;

  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if(fd < 0) return 0;

  struct timeval tv = { 1, 0 };
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family      = AF_INET;
  addr.sin_port        = htons((uint16_t)port);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

  int found = 0;
  if(connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0) {
    const char *req = "GET /api/v1/status HTTP/1.0\r\n\r\n";
    if(write(fd, req, strlen(req)) > 0) {
      /* Read until the peer closes (HTTP/1.0, so it will). A single read()
         used to stand in for the whole response, which worked by luck: a
         socket may hand over any fraction of a document at a time, and the
         status body runs to several kilobytes. Now that a positive answer
         leads to kill(), the evidence has to be gathered properly. */
      /* 16 KiB: the status runs to about 2.6 KB plus headers today (measured 11.10.2026), with "pid" and
         "adapters" near its end; 4 KiB left too little room for more readings in a game. Static: only the
         start-up thread asks. */
      static char buf[16384];
      size_t  len = 0;
      ssize_t n;
      while(len < sizeof(buf) - 1 &&
            (n = read(fd, buf + len, sizeof(buf) - 1 - len)) > 0)
        len += (size_t)n;
      buf[len] = '\0';

      /* Only our own API answers with this set of keys. Several of them, not
         two: a positive answer ends in kill(), so a stranger on the port that
         merely echoes "ok" must not be enough. */
      if(strstr(buf, "\"ok\":true") && strstr(buf, "\"adapters\"") &&
         strstr(buf, "\"warnings\"") && strstr(buf, "\"messages\"") &&
         strstr(buf, "\"tile\"")) {
        found = 1;
        const char *p = strstr(buf, "\"pid\":");
        if(p && pid_out) {
          char *end = NULL;
          long v = strtol(p + 6, &end, 10);
          *pid_out = (end != p + 6 && v > 1 && v < 1000000) ? (int)v : 0;
          /* The pid is the word of whatever answers on that port (audit4: any local program on 8080-8095 can name any process, the shell
             included, and the next start would signal it). Only a payload's pid is taken; else 0 = "cannot be targeted", the warning stands. */
          if(*pid_out && ps5tm_procmgr_pid_is_payload(*pid_out) != 1) *pid_out = 0;
        }
      }
    }
  }
  close(fd);
  return found;
}

/* A killed process does not vanish instantly; its listening socket lingers
   for a moment. Without this wait the bind below fails once and reports the
   port as taken by a stranger, which is both wrong and alarming. */
static void
wait_for_release(unsigned port) {
  for(int i = 0; i < 20; i++) {          /* at most two seconds */
    int probe = 0;
    if(!sibling_on_port(port, &probe)) return;
    usleep(100 * 1000);
  }
}

/* Ends the older instance `pid` that holds `port`: SIGTERM first, so that it can hand the fan back to the console (fan.c),
   and only when the port is still held after about six seconds SIGKILL, which cannot be caught (audit 11.11.2026, F-02).
   Returns 0 when the signal could not be sent. */
static int
stop_sibling(int pid, unsigned port) {
  if(kill(pid, SIGTERM) != 0) return kill(pid, SIGKILL) == 0 ? 0 : -1;
  for(int i = 0; i < 60; i++) {                  /* a copy with a job under way first cancels it (stopper_thread), up to ~2.5 s */
    int probe = 0;
    if(!sibling_on_port(port, &probe)) return 0;
    usleep(100 * 1000);
  }
  return kill(pid, SIGKILL);
}


/* Stops an older instance of this app that is holding `port`, so a freshly
   sent payload can take over. Returns 1 when something was actually stopped.

   Payloads cannot be unloaded on the PS5, so a second send used to be a dead
   end: the older instance kept the port and the newer one had no way past it,
   leaving "restart the console" as the only advice. It can be done better —
   the instance holding the port reports its own pid over the very API we use
   to recognise it, so the newcomer stops exactly that process.

   Deliberately *not* done by matching process names, the way
   ps5-payload-dev/klogsrv clears its own predecessor. Name matching does work
   on this platform — SYS_thr_set_name sets ki_comm (offset 447), which is the
   field klogsrv compares, even though its local variable calls it ki_tdname;
   both offsets were checked against the SDK headers with _Static_assert.
   But it rests on assumptions that have already proven brittle here: which
   thread named the process last, and whether the name survives at all.
   Asking the process itself needs none of them. */
static int
takeover_port(unsigned port) {
  int pid = 0;
  if(!sibling_on_port(port, &pid)) return 0;   /* not ours — hands off */
  if(pid <= 1 || pid == (int)getpid())  return 0;

  if(stop_sibling(pid, port) != 0) {
    PS5TM_WARN("takeover_failed",
               "Die ältere Ausführung dieser App auf Port %u (Prozess %d) "
               "ließ sich nicht beenden.", port, pid);
    return 0;
  }

  PS5TM_INFO("takeover",
             "Ältere Ausführung dieser App auf Port %u beendet (Prozess %d) "
             "— die neue übernimmt.", port, pid);
  wait_for_release(port);
  return 1;
}


/* Scans the current default range plus the old 8080-8089 one, so an instance
   left over from a pre-1.3 build is still recognised as a sibling.

   This used to only warn. But a warning does not stop the other instance from
   driving the fan, and two control loops fighting over the same hardware is
   the actual harm — the person was left to reboot the console by hand. Where
   the leftover can be identified it is now stopped; where it cannot (an old
   build that does not report its pid), the warning is all that remains. */
static void
retire_siblings(unsigned own_port) {
  for(unsigned i = 0; i < 21; i++) {
    /* The configured port first. A leftover instance is most likely sitting
       on exactly the port we are about to ask for, and that one case used to
       be skipped — so the person saw "Port belegt" with no explanation. */
    unsigned p = (i == 0)  ? own_port
               : (i <= 10) ? PS5TM_DEFAULT_HTTP_PORT + (i - 1)
                           : 8080 + (i - 11);
    if(i > 0 && p == own_port) continue;          /* already looked at */

    int pid = 0;
    if(!sibling_on_port(p, &pid)) continue;

    if(pid > 1 && pid != (int)getpid() && stop_sibling(pid, p) == 0) {
      PS5TM_INFO("sibling_retired",
                 "Ältere Ausführung dieser App auf Port %u beendet "
                 "(Prozess %d). Sonst hätten zwei gleichzeitig am Lüfter "
                 "gedreht und sich gegenseitig gestört.", p, pid);
      wait_for_release(p);
      continue;
    }

    PS5TM_WARN("duplicate_instance",
               "Auf Port %u läuft diese App bereits, ließ sich aber nicht "
               "beenden. Zwei gleichzeitig laufende drehen beide am Lüfter "
               "und stören sich gegenseitig — PS5 neu starten und die App "
               "nur einmal an die Konsole schicken.", p);
  }
}


/* SIGTERM and SIGINT: ask the fan thread to hand the fan back to the console and end the process (fan.c). Only flags are set
 * here (nothing in a signal handler may take a lock). If the thread cannot get to it (it waits in a system call, or never started),
 * SIGALRM ends the process. SIGKILL, which the app's own take-over and the process manager use, cannot be caught, so for those
 * the old behaviour stays: the last threshold remains until the console's next change of state resets it.
 *
 * Jobs under way (audit F-30): once stopper_thread runs, the signal does not stop the fan thread at once but first lets that thread
 * ask the running jobs to cancel (each removes what it wrote) and wait up to ~2.5 s for them. Not covered: jobs without a cancel of
 * their own (game delete, ShadowMountPlus move): they end with the process as before.
 * The newcomer's SIGKILL comes after 6 s (instlock_acquire below), so the whole delay fits in. */
static volatile sig_atomic_t g_stop_pending;       /* SIGTERM/SIGINT seen, stopper_thread does the rest */
static volatile sig_atomic_t g_stopper_ready;      /* stopper_thread runs: the handler leaves the fan to it */

/* Backstop when stopper_thread is stuck (a lock held by a stuck job): hand the fan back anyway, and end the process 3 s later. Not while the console's
   menu is held (webfull.c: for a few ms, 62 s at the very most): it would end with this process. */
static void
on_stop_alarm(int sig) {
  static volatile sig_atomic_t waits;
  (void)sig;
  ps5tm_webfull_forbid();                           /* first this, then the question: nothing may take the menu between the question and the end */
  if(ps5tm_webfull_held() && waits < 21) {
    waits++;
    alarm(3);
    return;
  }
  ps5tm_fan_request_stop();
  signal(SIGALRM, SIG_DFL);                         /* the next SIGALRM ends the process */
  alarm(3);
}

static void
on_stop_signal(int sig) {
  (void)sig;
  if(g_stopper_ready) {
    g_stop_pending = 1;
    alarm(5);
  } else {
    ps5tm_webfull_forbid();                         /* no stopper_thread: the fan thread ends the process, and waits for a held menu (fan.c) */
    ps5tm_fan_request_stop();
    alarm(5);
  }
}

/* 1 while a job other than the packages scan and the ShadowMountPlus move runs (the latter is not asked: no HTTP call at shutdown). */
static int
jobs_running(char *why, size_t n) {
  return ps5tm_jobs_busy_except(-1, PS5TM_JOBS_NO_SMP, why, n);
}

/* Waits for the stop signal; then cancels the running jobs that can be cancelled, waits briefly for them to end and only then hands over
   to the fan thread (which hands the fan back and ends the process). Without a job nothing is waited for. */
static void *
stopper_thread(void *arg) {
  (void)arg;
  while(!g_stop_pending) usleep(100 * 1000);
  ps5tm_webfull_shutdown();                          /* the console's menu must not be held by a program that ends (webfull.c) */
  ps5tm_ntfs_shutdown_begin();                       /* an upload onto an NTFS stick stops (audit 23.11.2026) */
  char why[200] = "", err[200];
  if(jobs_running(why, sizeof(why))) {
    PS5TM_INFO("stop_jobs", "Beenden angefordert, aber es läuft noch etwas (%.120s): die Aufträge werden abgebrochen.", why);
    cJSON *b = cJSON_CreateObject();                /* the queues first, so that the next entry does not start */
    if(b) {
      cJSON_AddStringToObject(b, "action", "stop");
      (void)ps5tm_convqueue_action(b, err, sizeof(err));
      cJSON_Delete(b);
    }
    (void)ps5tm_gameconvert_cancel(-1);
    (void)ps5tm_gamecopy_cancel();
    ps5tm_saves_cancel();
    ps5tm_pkgsplit_cancel();
    (void)ps5tm_imgjob_cancel();
    ps5tm_dumpq_shutdown();                          /* the queue keeps its mark (the next start tells that the run was interrupted) */
    ps5tm_filemgr_shutdown();
    ps5tm_usbeject_shutdown();                       /* a planned end is no crash of an eject: its marker goes (usbeject.c) */
    {
      cJSON *c = cJSON_CreateObject();               /* the disc image: the same as the button "Abbrechen" */
      if(c) {
        cJSON_AddStringToObject(c, "action", "cancel");
        char dmsg[200];
        (void)ps5tm_disc_action(c, dmsg, sizeof(dmsg));
        cJSON_Delete(c);
      }
    }
    (void)ps5tm_pkgqueue_cancel();                   /* the package that runs and the queue behind it */
    ps5tm_emustore_shutdown();                       /* a running download stops; its part stays for the next try */
    /* NTFS sticks once now, after every cancel went out: the end of the process may come before the waiting below is through
       (audit 23.11.2026) */
    ps5tm_ntfs_sync_idle();
    for(int i = 0; i < 25 && jobs_running(why, sizeof(why)); i++) usleep(100 * 1000);
  }
  /* NTFS sticks, after the jobs had their time to stop (audit 23.11.2026: before, the flush ran while a cancelled copy still tidied up),
     and also when nothing ran: what was written goes out to them (ntfsvol.c) */
  ps5tm_ntfs_shutdown();
  ps5tm_dump_self_shutdown();                        /* last: a decryption that could not be cancelled in time must not leave its pointer behind */
  ps5tm_fan_request_stop();
  return NULL;
}


int
main(int argc, char **argv) {
  (void)argc; (void)argv;
  __asm__ volatile("" : : "r"(ps5tm_version_mark));

  /* Before the first character of output, and that ordering is the whole
   * point.
   *
   * A payload's stdout is the socket it was sent over. Some senders keep that
   * connection open and show what the payload prints; others transfer the ELF
   * and hang up immediately. Against the second kind, a write to stdout
   * raises SIGPIPE — whose default action is to kill the process. The banner
   * used to be printed above this line, so with such a sender the app died on
   * its very first puts(): no banner, no port, no log entry, nothing to go on.
   * It looked exactly like an ELF that refuses to load, and cost an evening.
   *
   * Ignoring it first costs nothing and makes the payload independent of how
   * it was delivered. Writes to a dead stdout then fail quietly with EPIPE,
   * and the log file keeps everything anyway. */
  signal(SIGPIPE, SIG_IGN);
  {
    /* And blocked, here before the first thread exists, so every thread inherits the block: the save-data mount needs the signal's default action for the
       length of its calls (savemnt.c), and the action is one for the whole process. With the block, a write of another thread to a closed connection in that
       moment returns EPIPE as always instead of ending the app (audit 26.11.2026). */
    sigset_t pipe_only;
    sigemptyset(&pipe_only);
    sigaddset(&pipe_only, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipe_only, NULL);
  }
  signal(SIGCHLD, SIG_IGN);

  /* SIGHUP too: when the sending connection goes away the loader hangs up on
     whatever it started. A background service has no terminal to lose. */
  signal(SIGHUP, SIG_IGN);
  signal(SIGTERM, on_stop_signal);
  signal(SIGINT,  on_stop_signal);

  /* NOTHING here may touch the process structure. Learned the hard way.
   *
   * On 01.08.2026 this spot briefly held fork() + setsid(), an attempt to
   * outlive the sending connection. It caused a **kernel panic** on the
   * console. A payload does not run as an ordinary process: it borrows a
   * jailbroken context with a rewritten ucred, and duplicating or re-parenting
   * that is not something the kernel is prepared for.
   *
   * Three things had already failed to keep the app alive past the socket
   * closing — ignoring SIGPIPE, ignoring SIGHUP, and setsid() on its own — so
   * the lifetime is the loader's business, not ours. It is a property of how
   * the payload is delivered, and the fix belongs on that side: send with a
   * tool that keeps the connection open.
   *
   * Do not try fork(), vfork(), setsid(), daemon() or setpgid() here again. */

  setvbuf(stdout, NULL, _IOLBF, 0);

  puts("");
  puts("  " PS5TM_APP_NAME " " PS5TM_VERSION);
  puts("  " PS5TM_APP_TAGLINE);
  puts("");
#ifdef SYS_thr_set_name
  /* Despite the name, this sets the *process* name on the PS5 (ki_comm), not
   * the thread's — see the comment in fan_worker(). It is therefore set once,
   * here, and nowhere else.
   *
   * The ".elf" matters. Every payload manager on this platform, ours included,
   * decides what may be listed and stopped by that suffix. Named plainly
   * "ps5tm" the app was invisible in its own list and in every other tool on
   * the console — which is not privacy, just a process nobody can account
   * for. FreeBSD-only; the syscall is absent on host builds. */
  syscall(SYS_thr_set_name, -1, "ps5tm.elf");
#endif

  ps5tm_log_init();
  PS5TM_INFO("boot", PS5TM_APP_NAME " %s wird gestartet.", PS5TM_VERSION);

  /* Without this, /dev/icc_fan cannot be opened and the fan stays on the
     firmware's own schedule. */
  if(ps5tm_platform_escalate() != 0) {
    PS5TM_WARN("jb_escalation_partial",
               "Rechteausweitung unvollständig – die Lüftersteuerung "
               "funktioniert möglicherweise nicht.");
  } else {
    PS5TM_INFO("jb_escalation_ok", "Rechteausweitung erfolgreich (pid:%d).",
               (int)getpid());
  }

  /* After the thread has been named above, so the name logged is the final
     one. Cheap, and it answers questions that cannot be answered from
     outside — see the comment on the function. */
  ps5tm_procmgr_log_identity();
  ps5tm_platform_log_sensor_symbols();

  uint32_t fw = ps5tm_platform_firmware();
  PS5TM_INFO("firmware", "Firmware 0x%08X erkannt (Gruppe %s).",
             (unsigned)fw, ps5tm_platform_firmware_group(fw));

  /* The checksums of a conversion hash every byte of the result: whether the CPU's SHA extensions do it (sha256.c) is worth a line */
  if(ps5tm_sha256_hw())
    PS5TM_INFO("sha256_path", "SHA-256 der Prüfsummen: SHA-Befehle der CPU (Selbsttest bestanden).");
  else
    PS5TM_INFO("sha256_path", "SHA-256 der Prüfsummen: reines C (keine SHA-Befehle oder Selbsttest nicht bestanden).");

  migrate_data_dir();
  mkdir(PS5TM_DATA_DIR, 0755);
  mkdir(PS5TM_DATA_DIR "/Profilbilder", 0777);   /* own pictures for the Profil page (31.10.2026); 0777 as an FTP copy */
  ps5tm_dumpforge_prepare();                     /* the folder for the program Dump Forge (a file put there by hand is found at once) */
  ps5tm_log_file_start();                        /* app.log: the log survives a restart of the console (03.11.2026) */
  ps5tm_usbeject_init();                         /* did the last eject of a USB drive not come back (a crash)? Then ejecting stays off until it is allowed again */
  {                                              /* ampr-emu-ng files of earlier app versions that are no longer carried (v1.86.2) */
    unsigned gone = ps5tm_amprlib_ng_prune();
    if(gone) PS5TM_INFO("ampr_ng_prune", "AMPR_EMU: %u ältere ampr-emu-ng-Datei(en) entfernt, die frühere Fassungen der App mitgeliefert hatten.", gone);
  }
  ps5tm_config_load();
  ps5tm_payloads_init();                 /* the folder for own payloads, only if missing */

  ps5tm_config_lock();
  unsigned own_port = g_config.http_port;
  ps5tm_config_unlock();

  /* One copy of the app, found without HTTP (audit 11.11.2026, F-12): an older copy that holds the lock is asked to end (SIGTERM, so
     that it hands the fan back), and only then does this one go on to the fan and the port. The check through the web server below
     stays for copies from before the lock existed and for a lock that cannot be taken. */
  int stopped_pid = 0;
  int lock = ps5tm_instlock_acquire(PS5TM_DATA_DIR "/app.lock", 6000, 2000, &stopped_pid);
  if(lock == 1 && stopped_pid > 0) {
    PS5TM_INFO("instance_stopped",
               "Eine ältere Ausführung dieser App (Prozess %d) wurde über die Sperrdatei beendet; sie war nicht mehr ansprechbar "
               "oder lief noch.", stopped_pid);
    wait_for_release(own_port);
  } else if(lock == 0) {
    PS5TM_WARN("instance_lock_busy",
               "Eine ältere Ausführung dieser App hält die Sperrdatei und ließ sich nicht beenden. Zwei gleichzeitig laufende "
               "drehen beide am Lüfter: PS5 neu starten und die App nur einmal schicken.");
  } else if(lock < 0) {
    PS5TM_INFO("instance_lock_unavailable", "Die Sperrdatei der App ließ sich nicht anlegen; ältere Ausführungen werden über den Port gesucht.");
  }
  retire_siblings(own_port);

  if(own_port != PS5TM_TILE_DEEPLINK_PORT)
    PS5TM_WARN("tile_port_mismatch",
               "Die Startmenü-Kachel ruft fest Port %u auf, die App läuft "
               "aber auf %u — über die Kachel ist sie so nicht erreichbar. "
               "Entweder den Port auf %u zurückstellen oder die Kachel über "
               "den Browser der Konsole umgehen.",
               PS5TM_TILE_DEEPLINK_PORT, own_port, PS5TM_TILE_DEEPLINK_PORT);

  ps5tm_history_load();
  ps5tm_thermal_load();
  ps5tm_pad_load();

  /* A choice about an original ("Original danach") that this app was carrying out or waiting for when it ended last: said once, then forgotten. Before the web
     interface answers: a choice made by a request cannot be taken for a leftover (audit 18.11.2026, round 3). Not while an older copy that could not be ended
     holds the lock (it owns the note and watches the games); where locks do not work at all (-1), the older copies were retired through the port above and this
     copy is the one (else the automatic backup would stay off without a word; audit 08.12.2026). */
  if(lock != 0) {
    ps5tm_orig_recover();
    ps5tm_saves_recover();
    ps5tm_saves_auto_init();             /* the automatic backup after a game: only one copy of the app watches */
  }

  ps5tm_api_tile_refresh();
  /* The log already says why when the regulating thread cannot be started
     (the console is short of memory, say); what it does not do is reach a
     person who is not reading it, and an app that looks fine while it is not
     regulating anything is the worst way to fail. Tried once more after a
     moment; a failed start leaves nothing marked as started, so that is safe. */
  if(ps5tm_fan_init() != 0) {
    sleep(2);
    if(ps5tm_fan_init() != 0)
      ps5tm_notify("Lüftersteuerung nicht gestartet, die letzte Schwelle bleibt.");   /* one line: the console's list shows no second one */
  }
  ps5tm_fanguard_start();

  /* Jobs under way are cancelled before the fan is handed back on SIGTERM (audit F-30, see on_stop_signal). Without the thread the
     handler works as before. */
  {
    pthread_attr_t sattr;
    pthread_attr_init(&sattr);
    pthread_attr_setdetachstate(&sattr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&sattr, 256 * 1024);
    pthread_t sth;
    if(pthread_create(&sth, &sattr, stopper_thread, NULL) == 0) {
      signal(SIGALRM, on_stop_alarm);
      g_stopper_ready = 1;
    }
    pthread_attr_destroy(&sattr);
  }

  /* The probe thread deliberately does NOT start here — see below. */

  /* ps5tm_http_run() returns 0 when the configured port changed, so the
     settings page can move the UI without a restart. A changed bind address
     comes back here too where the system cannot hold the old and the new
     listener on one port at once (http.c, audit 03.12.2026 H-1).
     If the preferred port is taken — another payload, or a previous instance
     of this one — walk up to the next free port rather than looping on the
     error. The winning port is written back to the config so it stays put
     across restarts, and so ps5tm_http_run() does not mistake it for a
     settings change and rebind immediately. */
  unsigned announced_port = 0;

  /* Complained about once per spell of being blocked, not every five
     seconds — a log that repeats itself is a log nobody reads. */
  int busy_reported = 0;

  for(;;) {
    ps5tm_config_lock();
    unsigned port = g_config.http_port;
    ps5tm_config_unlock();

    int srv = ps5tm_http_bind(port);

    /* Busy. There used to be a fallback here: walk up to the next free port,
     * write it into the config and carry on. It was a mistake, and the
     * console showed why — the home-screen tile carries a fixed address, so
     * an app that quietly moves to 8087 is an app the tile can no longer
     * reach. Worse, the new port was saved, so one collision moved it for
     * good and the tile stayed broken.
     *
     * A port nobody can guess is not availability. Staying put and saying
     * plainly what is in the way is more use than a silent detour. */
    if(srv == -2) {
      /* Second line of defence. retire_siblings() already cleared the field
         before the first bind, but an instance can still appear here — a
         payload sent twice in quick succession, or one that was starting up
         and not yet answering when we looked. */
      if(takeover_port(port)) {
        busy_reported = 0;
        continue;
      }

      if(!busy_reported) {
        busy_reported = 1;

        int other = 0;
        if(sibling_on_port(port, &other)) {
          PS5TM_ERROR("http_port_taken_by_self",
                      "Port %u wird von einer älteren Ausführung dieser App "
                      "belegt, die sich nicht beenden ließ — sie ist zu alt, "
                      "um ihre Prozessnummer zu nennen. Konsole neu starten "
                      "und die App nur einmal schicken. Die Lüftersteuerung "
                      "läuft hier weiter, nur die Weboberfläche bleibt aus.",
                      port);
          ps5tm_notify("Port %u von älterer App-Ausführung belegt. PS5 neu starten.", port);
        } else {
          PS5TM_ERROR("http_port_taken",
                      "Port %u ist von einem anderen Programm belegt. Die "
                      "Lüftersteuerung läuft weiter; für die Oberfläche "
                      "entweder das andere Programm beenden oder den Port in "
                      "den Einstellungen ändern — dann zeigt allerdings die "
                      "Startmenü-Kachel ins Leere.", port);
          ps5tm_notify("Port %u ist belegt — Web-UI nicht erreichbar.", port);
        }
      }
      sleep(5);
      continue;                            /* same port, again, patiently */
    }

    if(srv < 0) {
      PS5TM_ERROR("http_bind_failed",
                  "Port %u konnte nicht geöffnet werden.", port);
      sleep(5);
      continue;
    }

    busy_reported = 0;

    /* Logged once the socket is actually listening, so the address is one that
       works. Repeated on a port change. */
    char ip[INET_ADDRSTRLEN] = "127.0.0.1";
    int have_ip = (ps5tm_local_ip(ip, sizeof(ip)) == 0);

    if(announced_port != port) {
      announced_port = port;

      /* The plain notification (top left), on ONE line (14.10.2026): with a line break in it the console played its
         notification sound; on one line it is silent, as the payload loaders' messages are (checked on the console). */
      if(have_ip)
        ps5tm_notify_plain(PS5TM_APP_NAME " %s gestartet · http://%s:%u", PS5TM_VERSION, ip, port);
      else
        ps5tm_notify_plain(PS5TM_APP_NAME " %s gestartet · Port %u", PS5TM_VERSION, port);
      PS5TM_INFO("ready", "Web-UI erreichbar unter http://%s:%u", ip, port);

      /* Without kstuff the fan cannot be driven at all — worth saying on the
         screen rather than burying it in the log. */
      if(!ps5tm_platform_fan_available()) {
        ps5tm_notify("Lüftersteuerung nicht verfügbar. Ist kstuff geladen?");
      }
    }

    /* Only now, with the socket listening and the address announced.
     *
     * The probe thread is the one place that calls into Sony's services, and
     * such a call can block while holding a lock the whole process shares —
     * the runtime linker's, or the log's. Started before the bind loop, it
     * took the main thread down with it: on FW 12.00 the last line ever
     * logged was "Port 8086 ist belegt", and nothing after it ran. Everything
     * above this point is sysctl and socket work that cannot block that way,
     * so the web UI and the fan controller are up before the risk is taken.
     *
     * Starting once is enough; the call is a no-op afterwards. */
    ps5tm_probe_start();

    /* The play-time recorder only reads what the probe and the fan thread have
       cached and writes its own two files, so it waits for nothing; it goes
       here only because there is no reason for it to run earlier. */
    ps5tm_playtime_start();
    ps5tm_library_probe_start();
    ps5tm_smphold_start();             /* a game the app mounted and nobody started is unmounted again (smphold.c) */
    ps5tm_fpkgdup_start();             /* a game that lies at Kraken Mount and ShadowMountPlus: unmounted at the latter after it ended (fpkgdup.c) */
    ps5tm_imgsearch_start();           /* images a change left half written are put back, so that a start from the home screen finds them whole (imgsearch.c) */
    ps5tm_sandboxrest_start();         /* what a finished title leaves behind in /mnt/sandbox is cleared away (sandboxrest.c) */
    ps5tm_tile_release_stale();        /* the empty file an earlier run left at the tile of Kraken Mount and Dump Forge: started on their own they make it */
    ps5tm_kraken_boot();               /* Kraken Mount is started with the app unless it was switched off in its page (kraken.c, 17.11.2026) */
    ps5tm_payprof_start();
    ps5tm_selfupdate_start();          /* the daily look for a newer release, and a tile that waits to be replaced (selfupdate.c) */
    ps5tm_disc_boot();                 /* the optical drive: only when the person turned it on */

    ps5tm_http_run(srv, port);
  }

  return 0;
}
