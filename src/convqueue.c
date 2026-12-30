/* PS5 Cooling & System Center - Pro - the queue of conversions (13.11.2026).
 *
 * Several games one after the other: each entry holds what the window of converting asked for (game, format, drive, mode, the way of
 * checking, the name template); a thread of its own starts them through ps5tm_gameconvert_start() one at a time and waits for each to end.
 * What is new beside the single start is only the waiting: an entry whose start is refused because another job runs (a copy, a move, the
 * file manager) waits and tries again; every other refusal marks that entry as failed and the queue goes on with the next.
 *
 * Cancelling the running conversion (its own button) marks that entry as cancelled and the queue goes on; "stop" only keeps the queue
 * from starting more, the running one ends as it would. The queue is in memory: it is gone when the app ends (a conversion takes hours;
 * what it ended with stays in the history, jobhist.c). The list holds 24 entries.
 *
 * Nothing here deletes anything: removing an entry takes it off the list, and a result stays where it was written. */

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "ps5tm.h"
#include "cvops.h"
#include "dfhints.h"
#include "third_party/cJSON.h"

#define CQ_MAX 24

enum { CQ_WAIT, CQ_RUN, CQ_DONE, CQ_FAIL, CQ_CANCEL };
static const char *const k_state[] = { "waiting", "running", "done", "failed", "cancelled" };

typedef struct {
  int      qid;
  int      state;
  char     id[12], name[128], op[12], mount[40], mode[12], name_tpl[200], target[400];
  int      ampr, quick;
  int      whole;             /* "Das ist das ganze Spiel": a PS4 source marked as an update is packed as the game (gameconvert.c) */
  ps5tm_cvpack_t pack;        /* the game is packed into LZ4 / zstd packs while the image is written (Dump Forge), kind 0 = not */
  ps5tm_cvdlc_t  dlc;         /* format FPKG: the DLC that get a package of their own after the game's, n 0 = none (30.11.2026) */
  int      starting;          /* ps5tm_gameconvert_start is being called for it: it cannot be removed in that moment */
  int      orig_mode;         /* what to do with the original afterwards (PS5TM_ORIG_*, origafter.c) */
  char     orig_dest[300];    /* move: where it goes */
  char     orig_path[320];    /* the original the person confirmed when the entry was added: the entry starts only when the title still lies there (audit 18.11.2026, F-301) */
  ps5tm_dfhints_t hints;      /* what Dump Forge said about its job that the person should hear (dfhints.h, 28.12.2026): the next job takes the job card */
  char     msg[640];          /* as long as the job's own text (gameconvert.c): a sentence that ends with a path keeps the path (third review 22.12.2026) */
  uint64_t out_bytes, started_ms, finished_ms;
  int      df_tries;          /* how often it was tried again because Dump Forge did not answer (runner); 0 again when the person says "retry" */
  int      counted;           /* it counts in the runner's "tried" already: one that is started a second time counts once */
  int      again;             /* its job ended on a silent Dump Forge: 0 not decided yet, 1 it is started again, 2 it is not (again_locked, per start) */
} cq_item_t;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static cq_item_t       g_it[CQ_MAX];
static int             g_n;
static int             g_next_qid = 1;
static int             g_run;              /* the queue starts entries */
static int             g_thread;           /* the runner thread exists */
static int             g_running_qid;      /* the entry that is started or running, else 0 */

static void
set_msg(cq_item_t *it, const char *m) {
  snprintf(it->msg, sizeof(it->msg), "%s", m ? m : "");
}

static cq_item_t *
find_locked(int qid) {
  for(int i = 0; i < g_n; i++) if(g_it[i].qid == qid) return &g_it[i];
  return NULL;
}

static void
remove_at_locked(int i) {
  memmove(&g_it[i], &g_it[i + 1], (size_t)(g_n - i - 1) * sizeof(g_it[0]));
  g_n--;
}

/* A job of this entry failed. Whether the queue starts the entry again by itself: its job ended on a Dump Forge that did not answer before anything was
   sent to it (cvops.h), the queue runs, and the tries are not used up. Asked twice, by the job at its end (ps5tm_convqueue_again: it leaves the history
   and "Original danach" alone then) and by the runner; whoever asks first decides, the other gets the same answer. The caller holds g_lock. */
static int
again_locked(cq_item_t *it, const char *error) {
  if(!it->again) it->again = g_run && cvops_df_silent_again(error, it->df_tries) ? 1 : 2;
  return it->again == 1;
}

int
ps5tm_convqueue_again(int qid, const char *error) {
  pthread_mutex_lock(&g_lock);
  cq_item_t *it = find_locked(qid);
  const int again = it ? again_locked(it, error) : 0;
  pthread_mutex_unlock(&g_lock);
  return again;
}

/* Waits until the job this entry started has ended and notes how. The result is the one gameconvert.c keeps for this entry, so that a job
   which another start followed within the second between two looks is still found. */
static void
wait_for_job(int qid) {
  for(;;) {
    sleep(1);
    char s[16] = "", err[640] = "";
    uint64_t ob = 0;
    int have = ps5tm_gameconvert_queue_result(qid, s, sizeof(s), err, sizeof(err), &ob);
    if(!have) {
      if(ps5tm_gameconvert_busy()) continue;
      /* it ended between the two looks: its result is there now, and it is not "no longer to be seen" (core audit 01.12.2026) */
      have = ps5tm_gameconvert_queue_result(qid, s, sizeof(s), err, sizeof(err), &ob);
    }
    /* The result is known before the job has ended: it may still be ending a Dump Forge it started (up to about 36 s), and only then does it ask whether the
       queue repeats it and settle "Original danach". Going on before that let the next start of the same entry meet the old choice for the original (refused:
       "läuft oder wartet schon ein Vorgang"), and let the old job's late question be taken for the new start's (review 28.12.2026). Waited for at most a
       minute; a job that hangs longer is left behind as before. */
    for(int w = 0; w < 60 && ps5tm_gameconvert_queue_ending(qid); w++) sleep(1);
    static ps5tm_dfhints_t said;                           /* only the one runner thread comes here: not on its stack */
    (void)ps5tm_gameconvert_queue_hints(have ? qid : 0, &said);
    pthread_mutex_lock(&g_lock);
    cq_item_t *it = find_locked(qid);
    if(it) {
      it->hints = said;
      if(have && !strcmp(s, "done")) {
        it->state = CQ_DONE;
        it->out_bytes = ob;
        if(err[0]) set_msg(it, err);                       /* done, with a note: the DLC packages did not all get built */
      }
      else if(have && !strcmp(s, "cancelled")) { it->state = CQ_CANCEL; set_msg(it, "Abgebrochen."); }
      else if(have) { it->state = CQ_FAIL; set_msg(it, err[0] ? err : "Das Konvertieren ist gescheitert."); }
      else { it->state = CQ_FAIL; set_msg(it, "Der Auftrag ist nicht mehr zu sehen."); }
      it->finished_ms = ps5tm_mono_ms();
    }
    pthread_mutex_unlock(&g_lock);
    return;
  }
}

/* The start of an entry, marked while it is being asked for (a removal in that moment would leave a job that is on no list). */
static int
start_marked(const cq_item_t *it, char *err, size_t err_len) {
  pthread_mutex_lock(&g_lock);
  cq_item_t *me = find_locked(it->qid);
  if(me) me->starting = 1;
  pthread_mutex_unlock(&g_lock);
  if(!me) {                                           /* removed in the meantime: no job for an entry that is on no list (audit 15.11.2026) */
    snprintf(err, err_len, "Der Eintrag wurde entfernt.");
    return 410;
  }
  /* the person's choice for the original (origafter.c): looked at afresh now, when the entry really starts */
  ps5tm_orig_req_t orq;
  memset(&orq, 0, sizeof(orq));
  int rc = 200;
  if(it->orig_mode != PS5TM_ORIG_KEEP) {
    const int ps = ps5tm_orig_prepare_for("convert", it->id, it->orig_mode == PS5TM_ORIG_MOVE ? "move" : "delete", it->orig_dest, it->orig_path, &orq, err, err_len);
    if(ps != 0) rc = ps;
    else {
      const int arm = ps5tm_orig_arm(&orq, "convert");
      if(arm != 0) {
        rc = 409;
        snprintf(err, err_len, arm == -2 ? "Für dieses Spiel läuft oder wartet schon ein Vorgang mit einer Wahl für das Original." : "Zu viele offene Auswahlen für das Original.");
      }
    }
  }
  if(rc == 200) {
    rc = ps5tm_gameconvert_start(it->id, it->op, it->ampr, it->mount, it->mode, it->quick, it->whole, it->name_tpl, &it->pack, it->dlc.n ? &it->dlc : NULL,
                                 it->qid, err, err_len);
    if(it->orig_mode != PS5TM_ORIG_KEEP) ps5tm_orig_commit(&orq, "convert", rc == 200);
  }
  if(rc != 200) {
    pthread_mutex_lock(&g_lock);
    me = find_locked(it->qid);
    if(me) me->starting = 0;
    pthread_mutex_unlock(&g_lock);
  }
  return rc;
}

/* The line of an entry that waits: why, or "" (then it says "waiting" alone); tries: its count of tries for a silent Dump Forge, -1 leaves it. */
static void
wait_note(int qid, const char *why, int tries) {
  pthread_mutex_lock(&g_lock);
  cq_item_t *w = find_locked(qid);
  if(w) {
    set_msg(w, why);
    if(tries >= 0) w->df_tries = tries;               /* kept with the entry: another entry may run in between */
  }
  pthread_mutex_unlock(&g_lock);
}

static void *
runner(void *arg) {
  (void)arg;
  int done_n = 0, tried = 0;
  pthread_mutex_lock(&g_lock);                        /* "tried" begins at 0 with this thread: so do every entry's mark for it and its tries */
  for(int i = 0; i < g_n; i++) g_it[i].counted = g_it[i].df_tries = 0;
  pthread_mutex_unlock(&g_lock);
  ps5tm_powerguard_hold();                            /* the console stays awake from entry to entry too, not only inside a job (audit F-45) */
  for(;;) {
    /* an original of an earlier entry that is still to be deleted or moved goes first (origafter.c): the next conversion would keep it from running */
    ps5tm_orig_gate(900);
    cq_item_t it;
    int idx = -1;
    pthread_mutex_lock(&g_lock);
    if(g_run) for(int i = 0; i < g_n; i++) if(g_it[i].state == CQ_WAIT) { idx = i; break; }
    if(idx < 0) {                                     /* nothing to start: the thread ends (decided under the lock the adders look at) */
      g_thread = 0;
      g_running_qid = 0;
      pthread_mutex_unlock(&g_lock);
      break;
    }
    g_it[idx].msg[0] = 0;                             /* the entry stays "waiting" until its job has really started */
    memset(&g_it[idx].hints, 0, sizeof(g_it[idx].hints));
    g_it[idx].starting = 1;                           /* marked under the same lock as the choice: no removal between choosing and starting */
    g_it[idx].again = 0;                              /* a new start: what its job's end means is decided anew (again_locked) */
    it = g_it[idx];
    pthread_mutex_unlock(&g_lock);

    char err[640] = "";
    int rc, stopped = 0, df_silent = it.df_tries;
    for(;;) {
      rc = start_marked(&it, err, sizeof(err));
      /* A Dump Forge that runs and did not answer in time (busy with a job of its own page): the sentence asks for another try, and nobody sits here to
         make it. Tried again every 30 s, ten times at most; then the entry ends with that sentence. Meanwhile the entry says why it waits, and only
         then: the note goes when the next try starts the job or waits for something else (28.12.2026). */
      const int silent = rc == 409 && cvops_df_silent_again(err, df_silent);
      if(silent) df_silent++;
      if(df_silent) wait_note(it.qid, silent ? err : "", df_silent);
      if(rc == 200) break;
      /* Refused because another job runs (the sentences of gameconvert.c: other_job_active and the claim of the one place): wait. The words
         are read from the refusal itself. */
      int busy = rc == 409 && (strstr(err, "laufen nicht gleichzeitig") || strstr(err, "Es läuft schon eine Konvertierung"));
      if(silent) {
        busy = 1;
        if(df_silent == 1) PS5TM_INFO("convq_df_silent", "Konvertier-Warteschlange: %s (%s) wartet: %s", it.name, it.id, err);
      }
      if(!busy) break;
      /* Another job runs. While one of the app's own jobs is the reason, that is looked at here (no start, so nobody is asked over the port of
         ShadowMountPlus); when none is, ShadowMountPlus is the reason and the start is tried again only after 30 seconds. The wait ends
         when the queue is stopped or the entry removed. */
      int local_wait = 0, slept = 0;
      for(;;) {
        pthread_mutex_lock(&g_lock);
        int keep = g_run && find_locked(it.qid);
        pthread_mutex_unlock(&g_lock);
        if(!keep) { stopped = 1; break; }
        char w[160];
        if(ps5tm_gameconvert_busy() || ps5tm_jobs_busy_except(PS5TM_JOB_GAMECONVERT, PS5TM_JOBS_NO_SMP, w, sizeof(w))) { local_wait = 1; sleep(10); continue; }
        if(!local_wait && !slept) {
          slept = 1;
          ps5tm_powerguard_release();                 /* waiting for ShadowMountPlus is not the app's own work: the console may rest meanwhile */
          sleep(30);
          ps5tm_powerguard_hold();
          continue;
        }
        break;
      }
      if(stopped) break;
    }
    if(stopped) {                                     /* stopped or removed while waiting: the entry (if still there) stays "waiting" */
      if(df_silent) wait_note(it.qid, "", -1);
      continue;
    }
    if(rc != 200) {
      pthread_mutex_lock(&g_lock);
      cq_item_t *me = find_locked(it.qid);
      if(me) { me->state = CQ_FAIL; set_msg(me, err[0] ? err : "Der Start ist gescheitert."); me->finished_ms = ps5tm_mono_ms(); }
      pthread_mutex_unlock(&g_lock);
      PS5TM_WARN("convq_item_failed", "Konvertier-Warteschlange: %s (%s) nicht gestartet: %s", it.name, it.id, err);
      continue;
    }
    PS5TM_INFO("convq_item_started", "Konvertier-Warteschlange: %s (%s) gestartet.", it.name, it.id);
    if(!it.counted) tried++;
    pthread_mutex_lock(&g_lock);
    {
      cq_item_t *run = find_locked(it.qid);
      if(run) { run->state = CQ_RUN; run->started_ms = ps5tm_mono_ms(); run->starting = 0; run->counted = 1; }
      g_running_qid = it.qid;
    }
    pthread_mutex_unlock(&g_lock);
    wait_for_job(it.qid);
    /* The job ended on a Dump Forge that did not answer, before anything was sent to it (it went silent between the look of the start and the job's own:
       the same sentence, cvops.h). Like the refused start above: the entry waits again, says why, and is started once more after 30 s; the tries of both
       are counted together. The wait ends when the queue is stopped or the entry removed (28.12.2026). The job asks the same question at its end
       (ps5tm_convqueue_again) and then writes no line into the history and leaves "Original danach" without a note: one answer for both. */
    int again = 0;
    pthread_mutex_lock(&g_lock);
    cq_item_t *me = find_locked(it.qid);
    if(me && me->state == CQ_DONE) done_n++;
    else if(me && me->state == CQ_FAIL && again_locked(me, me->msg)) {
      again = 1;
      me->state = CQ_WAIT;
      me->started_ms = me->finished_ms = 0;
      me->df_tries = df_silent + 1;
      g_running_qid = 0;
      snprintf(err, sizeof(err), "%s", me->msg);
    }
    pthread_mutex_unlock(&g_lock);
    if(again) {
      if(!df_silent) PS5TM_INFO("convq_df_silent", "Konvertier-Warteschlange: %s (%s) wartet: %s", it.name, it.id, err);
      int keep = 1;
      ps5tm_powerguard_release();                     /* as the wait above: Dump Forge works for somebody else, the console may rest meanwhile */
      for(int s = 0; s < 30 && keep; s++) {
        sleep(1);
        pthread_mutex_lock(&g_lock);
        keep = g_run && find_locked(it.qid);
        pthread_mutex_unlock(&g_lock);
      }
      ps5tm_powerguard_hold();
      if(!keep) wait_note(it.qid, "", -1);            /* stopped: the entry (if still there) stays "waiting", without the old reason */
    }
  }
  ps5tm_powerguard_release();
  if(tried) {
    ps5tm_notify("Konvertier-Warteschlange zu Ende: %d von %d fertig.", done_n, tried);
    PS5TM_INFO("convq_end", "Konvertier-Warteschlange zu Ende: %d von %d fertig.", done_n, tried);
  }
  return NULL;
}

/* 1 while the queue runs and an entry is under way or waits for its turn: between two entries no conversion runs, and an update of the app that looked in
   that moment restarted the app with the rest of the queue lost (review 30.12.2026). */
int
ps5tm_convqueue_pending(void) {
  int r = 0;
  pthread_mutex_lock(&g_lock);
  if(g_run && g_thread) for(int i = 0; i < g_n && !r; i++) r = g_it[i].state == CQ_WAIT || g_it[i].state == CQ_RUN;
  pthread_mutex_unlock(&g_lock);
  return r;
}

/* Starts the runner when the queue is to run and it is not already there. The caller holds g_lock. */
static void
ensure_runner_locked(void) {
  if(!g_run || g_thread) return;
  int any = 0;
  for(int i = 0; i < g_n; i++) if(g_it[i].state == CQ_WAIT) any = 1;
  if(!any) return;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
  pthread_attr_setstacksize(&at, 512 * 1024);
  pthread_t th;
  if(pthread_create(&th, &at, runner, NULL) == 0) g_thread = 1;
  pthread_attr_destroy(&at);
}

cJSON *
ps5tm_convqueue_status(void) {
  pthread_mutex_lock(&g_lock);
  cJSON *root = cJSON_CreateObject();
  cJSON_AddBoolToObject(root, "ok", 1);
  cJSON_AddBoolToObject(root, "running", g_run);
  cJSON_AddNumberToObject(root, "running_id", g_running_qid);
  cJSON *arr = cJSON_AddArrayToObject(root, "items");
  int w = 0, d = 0, f = 0;
  uint64_t now = ps5tm_mono_ms();
  for(int i = 0; i < g_n; i++) {
    const cq_item_t *it = &g_it[i];
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "qid", it->qid);
    cJSON_AddStringToObject(o, "id", it->id);
    cJSON_AddStringToObject(o, "name", it->name);
    cJSON_AddStringToObject(o, "op", it->op);
    cJSON_AddStringToObject(o, "mode", it->mode);
    cJSON_AddStringToObject(o, "mount", it->mount);
    cJSON_AddStringToObject(o, "target", it->target);
    cJSON_AddStringToObject(o, "state", k_state[it->state]);
    if(it->pack.kind) {                                          /* the entry packs the game while it writes the image */
      cJSON_AddStringToObject(o, "pack", it->pack.kind == 2 ? "zstd" : "lz4");
      cJSON_AddNumberToObject(o, "pack_level", it->pack.level);
      if(it->pack.kind == 1) cJSON_AddStringToObject(o, "pack_runtime", it->pack.runtime == 1 ? "ampr_emu" : "ng");
    }
    if(it->dlc.n) cJSON_AddNumberToObject(o, "dlc", it->dlc.n);  /* how many DLC packages follow the game's */
    if(it->whole) cJSON_AddBoolToObject(o, "whole_game", 1);     /* "Das ist das ganze Spiel" was switched on for it */
    if(it->orig_mode != PS5TM_ORIG_KEEP) {
      cJSON_AddStringToObject(o, "orig_after", it->orig_mode == PS5TM_ORIG_MOVE ? "move" : "delete");
      if(it->orig_mode == PS5TM_ORIG_MOVE) cJSON_AddStringToObject(o, "orig_dest", it->orig_dest);
      if(it->orig_path[0]) cJSON_AddStringToObject(o, "orig_path", it->orig_path);
    }
    if(it->msg[0]) cJSON_AddStringToObject(o, "message", it->msg);
    cJSON *said = ps5tm_dfhints_json(&it->hints);            /* what Dump Forge said about the job (dfhints.h) */
    if(said) cJSON_AddItemToObject(o, "hints", said);
    if(it->out_bytes) cJSON_AddNumberToObject(o, "output_bytes", (double)it->out_bytes);
    if(it->started_ms) {
      uint64_t end = it->finished_ms ? it->finished_ms : now;
      cJSON_AddNumberToObject(o, "elapsed_s", (double)((end - it->started_ms) / 1000));
    }
    cJSON_AddItemToArray(arr, o);
    if(it->state == CQ_WAIT || it->state == CQ_RUN) w++;
    else if(it->state == CQ_DONE) d++;
    else f++;
  }
  cJSON_AddNumberToObject(root, "open", w);
  cJSON_AddNumberToObject(root, "done", d);
  cJSON_AddNumberToObject(root, "failed", f);
  pthread_mutex_unlock(&g_lock);
  return root;
}

static const char *
str_of(const cJSON *b, const char *k) {
  const cJSON *j = b ? cJSON_GetObjectItem(b, k) : NULL;
  return cJSON_IsString(j) ? j->valuestring : "";
}

/* action: "add" (id, op, target, mode, verify, ampr_index, name, pack, pack_level, pack_runtime), "remove" (qid), "retry" (qid), "start", "stop", "clear" (takes the
   finished entries off the list). Returns an HTTP status; the reason in err when it is not 200. */
int
ps5tm_convqueue_action(const cJSON *body, char *err, size_t err_len) {
  const char *act = str_of(body, "action");
  const cJSON *jq = body ? cJSON_GetObjectItem(body, "qid") : NULL;
  int qid = cJSON_IsNumber(jq) ? ps5tm_num_i32(jq->valuedouble) : 0;

  if(!strcmp(act, "add")) {
    const char *id = str_of(body, "id"), *op = str_of(body, "op"), *mount = str_of(body, "target"), *mode = str_of(body, "mode");
    const char *tpl = str_of(body, "name");
    if(strlen(tpl) >= sizeof(((cq_item_t *)0)->name_tpl)) {
      snprintf(err, err_len, "Die Vorlage für den Namen ist zu lang (höchstens 199 Bytes).");
      return 400;
    }
    int quick = !strcmp(str_of(body, "verify"), "quick");
    ps5tm_orig_req_t orq;                                       /* "orig_after": "keep" | "delete" | "move" (+ "orig_dest"), as for a single conversion */
    int os = ps5tm_orig_prepare_body("convert", id, body, &orq, err, err_len);
    if(os != 0) return os;
    int ampr = cJSON_IsTrue(cJSON_GetObjectItem(body, "ampr_index"));
    const int whole = cJSON_IsTrue(cJSON_GetObjectItem(body, "whole_game"));   /* a PS4 source marked as an update is the whole game (op "ps4pkg") */
    ps5tm_cvpack_t pack;
    const int ps = ps5tm_cvpack_parse(body, &pack, err, err_len);
    if(ps != 0) return ps;
    ps5tm_cvdlc_t dlc;                                          /* "dlc": the DLC packages after the game's (format FPKG) */
    const int ds = ps5tm_cvdlc_parse(body, &dlc, err, err_len);
    if(ds != 0) return ds;
    cJSON *chk = ps5tm_gameconvert_check(id, op, mount, mode, tpl, whole, pack.kind ? &pack : NULL, dlc.n ? &dlc : NULL, err, err_len);
    if(!chk) return 409;
    const cJSON *cq = cJSON_GetObjectItem(chk, "can_queue");
    const cJSON *tg = cJSON_GetObjectItem(chk, "target");
    if(!cJSON_IsTrue(cq) || !cJSON_IsString(tg) || !tg->valuestring[0]) {
      const cJSON *cs = cJSON_GetObjectItem(chk, "checks");
      const cJSON *c;
      snprintf(err, err_len, "Das lässt sich so nicht einreihen.");
      cJSON_ArrayForEach(c, cs) {
        const cJSON *lv = cJSON_GetObjectItem(c, "level"), *tx = cJSON_GetObjectItem(c, "text");
        if(cJSON_IsString(lv) && !strcmp(lv->valuestring, "error") && cJSON_IsString(tx)) { snprintf(err, err_len, "%s", tx->valuestring); break; }
      }
      cJSON_Delete(chk);
      return 409;
    }
    char name[128], source[256];
    if(ps5tm_library_copy_info(id, name, sizeof(name), source, sizeof(source)) != 0) {
      cJSON_Delete(chk);
      snprintf(err, err_len, "Dieses Spiel lässt sich nicht konvertieren.");
      return 404;
    }
    int rc = 200;
    pthread_mutex_lock(&g_lock);
    int dup = 0;
    for(int i = 0; i < g_n; i++) {
      if((g_it[i].state == CQ_WAIT || g_it[i].state == CQ_RUN) && !strcmp(g_it[i].target, tg->valuestring)) dup = 1;
    }
    if(dup) { snprintf(err, err_len, "Dieses Abbild steht schon in der Warteschlange."); rc = 409; }
    else if(g_n >= CQ_MAX) {                                    /* make room: the finished ones go first */
      for(int i = 0; i < g_n;) { if(g_it[i].state >= CQ_DONE) remove_at_locked(i); else i++; }
      if(g_n >= CQ_MAX) { snprintf(err, err_len, "Die Warteschlange ist voll (%d Einträge).", CQ_MAX); rc = 409; }
    }
    if(rc == 200) {
      cq_item_t *it = &g_it[g_n++];
      memset(it, 0, sizeof(*it));
      it->qid = g_next_qid++;
      it->state = CQ_WAIT;
      snprintf(it->id, sizeof(it->id), "%s", id);
      snprintf(it->name, sizeof(it->name), "%s", name);
      snprintf(it->op, sizeof(it->op), "%s", op);
      snprintf(it->mount, sizeof(it->mount), "%s", mount);
      snprintf(it->mode, sizeof(it->mode), "%s", mode);
      snprintf(it->name_tpl, sizeof(it->name_tpl), "%s", tpl);
      snprintf(it->target, sizeof(it->target), "%s", tg->valuestring);
      it->ampr = ampr && !pack.kind;
      it->quick = quick;
      it->whole = whole && cvops_is_ps4pkg(op);            /* the word counts for the PS4 package alone: the list says nothing else */
      it->pack = pack;
      it->dlc = dlc;
      it->orig_mode = orq.mode;
      snprintf(it->orig_dest, sizeof(it->orig_dest), "%s", orq.mode == PS5TM_ORIG_MOVE ? orq.dest : "");
      snprintf(it->orig_path, sizeof(it->orig_path), "%s", orq.mode != PS5TM_ORIG_KEEP ? orq.path : "");
      g_run = 1;                                                /* adding starts the queue */
      ensure_runner_locked();
      PS5TM_INFO("convq_add", "Konvertier-Warteschlange: %s (%s) nach %s eingereiht.", name, id, tg->valuestring);
    }
    pthread_mutex_unlock(&g_lock);
    cJSON_Delete(chk);
    return rc;
  }

  int rc = 200;
  pthread_mutex_lock(&g_lock);
  if(!strcmp(act, "start")) {
    g_run = 1;
    ensure_runner_locked();
  } else if(!strcmp(act, "stop")) {
    g_run = 0;
  } else if(!strcmp(act, "clear")) {
    for(int i = 0; i < g_n;) { if(g_it[i].state >= CQ_DONE) remove_at_locked(i); else i++; }
  } else if(!strcmp(act, "remove") || !strcmp(act, "retry")) {
    cq_item_t *it = find_locked(qid);
    if(!it) { snprintf(err, err_len, "Diesen Eintrag gibt es nicht mehr."); rc = 404; }
    else if(it->state == CQ_RUN) { snprintf(err, err_len, "Dieser Auftrag läuft gerade. Brich ihn ab, dann geht es weiter."); rc = 409; }
    else if(it->starting && !strcmp(act, "remove")) { snprintf(err, err_len, "Dieser Eintrag wird gerade gestartet. Versuche es gleich noch einmal."); rc = 409; }
    else if(!strcmp(act, "remove")) remove_at_locked((int)(it - g_it));
    else if(it->state == CQ_WAIT) { /* already waiting */ }
    else {
      it->state = CQ_WAIT;
      it->msg[0] = 0;
      memset(&it->hints, 0, sizeof(it->hints));
      it->out_bytes = 0;
      it->started_ms = it->finished_ms = 0;
      it->df_tries = it->counted = it->again = 0;
      g_run = 1;
      ensure_runner_locked();
    }
  } else {
    snprintf(err, err_len, "Unbekannte Aktion.");
    rc = 400;
  }
  pthread_mutex_unlock(&g_lock);
  return rc;
}
