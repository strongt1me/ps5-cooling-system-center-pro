/* "Größte Dateien" of the file manager (20.12.2026, wish of the user; the idea from BFpilot's storage overview, MIT, ItsBlurf, no code of it):
 * the 50 largest files and the 50 largest folders below a folder, on the console's drives and on NTFS sticks alike (the nodes of fm_ntfs.inc).
 * A folder counts everything below it, so a folder and its subfolders can both be in the list. One walk at a time, on a thread of its own; the page
 * asks for its state, and the result stays until the next walk or the end of the app.
 *
 *   POST /api/v1/files/largest        {path}: starts it (a running one is stopped first); 400 bad path ("/" is not walked), 409 drive being ejected
 *   GET  /api/v1/files/largest        {state (idle|running|done|cancelled|failed), path, scanned, files, folders, bytes, current, elapsed_s, done_at,
 *                                      truncated, error, files_top[{path, size, mtime}], dirs_top[{path, size, files}]}
 *   POST /api/v1/files/largest/cancel stops it
 *
 * The walk is the search's (fm_search.inc): links are not followed, another drive below is not entered, the device and process file systems are not
 * walked, at most FM_COUNT_MAX entries. While it runs it counts as a reader of the file manager (an eject waits for it, jobreg.c), and an eject that
 * starts stops it (ps5tm_filemgr_search_stop). Included by filemgr.c after fm_search.inc. */

#define FL_TOP 50

typedef struct {
  char    *path;                         /* the page path */
  uint64_t size;                         /* a folder: all files below it */
  int64_t  mtime;
  uint64_t files;                        /* a folder: its files, all levels */
} fl_item_t;

typedef struct {
  fl_item_t it[FL_TOP];
  unsigned  n;
} fl_top_t;

static struct {
  int       state;                       /* FS_IDLE ... FS_FAILED (fm_search.inc) */
  char      root[FM_PATH];
  uint64_t  scanned, files, folders, bytes;
  char      current[FM_PATH];
  fl_top_t *top_f, *top_d;               /* the result; NULL until a walk has ended */
  int       truncated;
  char      error[300];
  uint64_t  started_ms, finished_ms;
  int64_t   done_at;                     /* the wall clock at the end, for "Stand 14:10" */
  unsigned  gen;
} g_large;
static int g_large_cancel;               /* atomic: 1 "Abbrechen", 2 an eject (the last word says the drive goes) */

static void
fl_top_free(fl_top_t *t) {
  if(!t) return;
  for(unsigned i = 0; i < t->n; i++) free(t->it[i].path);
  free(t);
}

/* Into the list if it is among the largest; the path is copied only then. Sorted, largest first. */
static void
fl_top_put(fl_top_t *t, const char *dir, const char *name, uint64_t size, int64_t mtime, uint64_t files) {
  if(t->n == FL_TOP && size <= t->it[FL_TOP - 1].size) return;
  unsigned at = t->n < FL_TOP ? t->n : FL_TOP - 1;
  while(at > 0 && t->it[at - 1].size < size) at--;
  char *p;
  if(name) {
    const int root = dir[0] == '/' && !dir[1];
    size_t l = strlen(dir) + strlen(name) + 2;
    p = malloc(l);
    if(p) snprintf(p, l, "%s%s%s", dir, root ? "" : "/", name);
  } else p = strdup(dir);
  if(!p) return;
  if(t->n == FL_TOP) free(t->it[FL_TOP - 1].path);
  else t->n++;
  memmove(&t->it[at + 1], &t->it[at], sizeof(t->it[0]) * (t->n - 1 - at));
  t->it[at] = (fl_item_t){ p, size, mtime, files };
}

typedef struct {
  int       ntfs;
  dev_t     dev;                         /* console: the drive the walk stays on */
  char     *v;                           /* the page path of the folder walked (FM_PATH + FM_NAME) */
  size_t    vl;
  unsigned  gen;
  int       stop;                        /* ECANCELED, ENODEV (the drive goes), E2BIG, EIO (the folder walked could not be read) */
  unsigned  unread;
  fl_top_t *top_f, *top_d;
  uint64_t  files, folders, bytes;
} fl_walk_t;

static void
fl_note(fl_walk_t *w, uint64_t scanned_add) {
  pthread_mutex_lock(&g_lock);
  if(g_large.gen == w->gen) {
    g_large.scanned += scanned_add;
    g_large.files = w->files;
    g_large.folders = w->folders;
    g_large.bytes = w->bytes;
    snprintf(g_large.current, sizeof(g_large.current), "%s", w->v);
  }
  pthread_mutex_unlock(&g_lock);
}

/* The folder at n (page path w->v): its files' bytes and count go to *bytes and *files, all levels. */
static void
fl_walk(fmn_node_t *n, fl_walk_t *w, int depth, uint64_t *bytes, uint64_t *files) {
  *bytes = *files = 0;
  if(w->stop) return;
  {
    const int c = __atomic_load_n(&g_large_cancel, __ATOMIC_ACQUIRE);
    if(c) { w->stop = c == 2 ? ENODEV : ECANCELED; return; }
  }
  if(ps5tm_usbeject_settling(w->v) || (!w->ntfs && ps5tm_usbeject_settling(n->p))) { w->stop = ENODEV; return; }
  if(depth > FM_DEPTH) { w->unread++; return; }                              /* not looked into: counted as such, the sizes above are too small by it */
  fmn_dir_t d;
  memset(&d, 0, sizeof(d));
  int rc = fmn_list(n, &d);
  w->folders++;
  fl_note(w, d.total);
  if(rc) {
    fmn_dir_free(&d);
    if(rc == ENODEV || rc == ENXIO) w->stop = ENODEV;
    else if(rc == PS5TM_SMB_E_LOST) w->stop = rc;
    else if(depth == 0) w->stop = EIO;
    else w->unread++;
    return;
  }
  pthread_mutex_lock(&g_lock);
  int too_many = g_large.scanned > FM_COUNT_MAX;
  pthread_mutex_unlock(&g_lock);
  if(too_many) { fmn_dir_free(&d); w->stop = E2BIG; return; }
  for(size_t i = 0; i < d.n; i++) {
    const fmn_st_t *st = &d.e[i].st;
    if(st->type != 'f') continue;
    *bytes += st->size;
    (*files)++;
    w->bytes += st->size;
    w->files++;
    fl_top_put(w->top_f, w->v, d.e[i].name, st->size, st->mtime, 0);
  }
  size_t was = n->len, vwas = w->vl;
  for(size_t i = 0; i < d.n && !w->stop; i++) {
    const fmn_st_t *st = &d.e[i].st;
    if(st->type != 'd') continue;                                           /* links and reparse points are not followed */
    if(!w->ntfs && st->dev != w->dev) continue;                              /* another drive hangs here */
    if(n->ntfs && (st->attrs & NTFS_FA_SYSTEM) && !strcmp(d.e[i].name, "$Extend")) continue;
    size_t nl = strlen(d.e[i].name);
    int vroot = w->vl == 1 && w->v[0] == '/';
    if(w->vl + 1 + nl >= FM_PATH || fmn_push(n, d.e[i].name) != 0) { w->unread++; continue; }   /* too deep a path: passed by, and counted as not read */
    if(!vroot) w->v[w->vl++] = '/';
    memcpy(w->v + w->vl, d.e[i].name, nl + 1);
    w->vl += nl;
    uint64_t sb = 0, sf = 0;
    fl_walk(n, w, depth + 1, &sb, &sf);
    if(!w->stop) fl_top_put(w->top_d, w->v, NULL, sb, st->mtime, sf);
    *bytes += sb;
    *files += sf;
    fmn_pop(n, was);
    w->vl = vwas;
    w->v[vwas] = 0;
  }
  fmn_dir_free(&d);
}

typedef struct { char root[FM_PATH]; unsigned gen; } fl_args_t;

/* The end of a walk: its lists become the result (or are dropped when a newer walk began meanwhile). */
static void
fl_finish(unsigned gen, int state, const char *error, fl_top_t *top_f, fl_top_t *top_d, const fl_walk_t *w) {
  pthread_mutex_lock(&g_lock);
  if(g_large.gen == gen) {
    g_large.state = state;
    snprintf(g_large.error, sizeof(g_large.error), "%s", error ? error : "");
    g_large.current[0] = 0;
    g_large.finished_ms = ps5tm_mono_ms();
    g_large.done_at = (int64_t)time(NULL);
    if(w) { g_large.files = w->files; g_large.folders = w->folders; g_large.bytes = w->bytes; }
    fl_top_free(g_large.top_f);
    fl_top_free(g_large.top_d);
    g_large.top_f = top_f;
    g_large.top_d = top_d;
    top_f = top_d = NULL;
  }
  g_reads--;                                                                 /* entered in fl_start */
  pthread_mutex_unlock(&g_lock);
  fl_top_free(top_f);
  fl_top_free(top_d);
}

static void *
fl_thread(void *arg) {
  fl_args_t *a = arg;
  const unsigned gen = a->gen;
  if(ps5tm_usbeject_settling(a->root)) {
    fl_finish(gen, FS_CANCELLED, "Das Laufwerk wird ausgeworfen oder ist nicht mehr da; das Durchsuchen wurde beendet.", NULL, NULL, NULL);
    free(a);
    return NULL;
  }
  fmn_node_t n;
  int rc = fmn_make(a->root, &n);
  fmn_st_t st;
  if(!rc && (rc = fmn_stat(&n, &st)) != 0) fmn_unmake(&n);
  if(!rc && st.type != 'd') { fmn_unmake(&n); rc = ENOTDIR; }
  if(rc) {
    /* "is not there (any more)" only where that is the reason: a console without memory or a drive that does not answer said the same
       before (review 22.12.2026) */
    fl_finish(gen, FS_FAILED, ps5tm_smb_is_error(rc) ? ps5tm_smb_words(rc) : rc == ENODEV ? "Das NTFS-Laufwerk ist nicht (mehr) da."
                              : rc == ENOENT || rc == ENOTDIR ? "Den Ordner gibt es nicht (mehr)." : ntfs_words(rc), NULL, NULL, NULL);
    free(a);
    return NULL;
  }
  char *v = malloc(FM_PATH + FM_NAME + 2);
  fl_top_t *tf = calloc(1, sizeof(*tf)), *td = calloc(1, sizeof(*td));
  if(!v || !tf || !td) {
    free(v);
    free(tf);
    free(td);
    fmn_unmake(&n);
    fl_finish(gen, FS_FAILED, "Kein Speicher.", NULL, NULL, NULL);
    free(a);
    return NULL;
  }
  snprintf(v, FM_PATH, "%s", a->root);
  fl_walk_t w = { fmn_away(&n), st.dev, v, strlen(v), gen, 0, 0, tf, td, 0, 0, 0 };
  uint64_t tb = 0, tfi = 0;
  fl_walk(&n, &w, 0, &tb, &tfi);
  fmn_unmake(&n);
  free(v);
  if(w.stop == ECANCELED) fl_finish(gen, FS_CANCELLED, NULL, NULL, NULL, &w);
  else if(w.stop == ENODEV) fl_finish(gen, FS_CANCELLED, "Das Laufwerk wird ausgeworfen oder ist nicht mehr da; das Durchsuchen wurde beendet.", NULL, NULL, &w);
  else if(w.stop == PS5TM_SMB_E_LOST) fl_finish(gen, FS_FAILED, ps5tm_smb_words(w.stop), NULL, NULL, &w);
  else if(w.stop == EIO) fl_finish(gen, FS_FAILED, "Der Ordner ließ sich nicht lesen.", NULL, NULL, &w);
  else if(w.stop == E2BIG) {
    pthread_mutex_lock(&g_lock);
    if(g_large.gen == gen) g_large.truncated = 1;
    pthread_mutex_unlock(&g_lock);
    fl_finish(gen, FS_DONE, "Nach einer Million Einträgen beendet; die Liste gilt nur für den Teil davor. Bitte einen Unterordner wählen.", tf, td, &w);
    tf = td = NULL;
  } else if(w.unread) {
    char note[96];
    snprintf(note, sizeof(note), "Nicht lesbare Ordner: %u. Sie fehlen in der Liste.", w.unread);
    fl_finish(gen, FS_DONE, note, tf, td, &w);
    tf = td = NULL;
  } else {
    fl_finish(gen, FS_DONE, NULL, tf, td, &w);
    tf = td = NULL;
  }
  fl_top_free(tf);                                                           /* not handed over: a walk that did not end well leaves no list */
  fl_top_free(td);
  free(a);
  return NULL;
}

static int
fl_wait_idle(unsigned ms) {
  for(unsigned waited = 0;; waited += 20) {
    pthread_mutex_lock(&g_lock);
    int running = g_large.state == FS_RUNNING;
    pthread_mutex_unlock(&g_lock);
    if(!running) return 1;
    if(waited >= ms) return 0;
    usleep(20 * 1000);
  }
}

/* A walk on the drive of `mount` (NULL: any) is stopped and waited for a little: an eject, the end of the app (from ps5tm_filemgr_search_stop). */
static void
fl_stop(const char *mount) {
  pthread_mutex_lock(&g_lock);
  int hit = g_large.state == FS_RUNNING;
  if(hit && mount) {
    size_t ml = strlen(mount);
    char real[FM_PATH + 64];
    hit = (!strncmp(g_large.root, mount, ml) && (g_large.root[ml] == '/' || !g_large.root[ml])) ||
          (real_path(g_large.root, real, sizeof(real)) == 0 && !strncmp(real, mount, ml) && (real[ml] == '/' || !real[ml]));
  }
  if(hit) __atomic_store_n(&g_large_cancel, mount ? 2 : 1, __ATOMIC_RELEASE);
  pthread_mutex_unlock(&g_lock);
  if(hit) fl_wait_idle(3000);
}

static void fl_start_entered(int fd, const char *root);

static void
fl_start(int fd, const ps5tm_request_t *req) {
  cJSON *b = parse_body(req);
  const char *p = jstr(b, "path");
  char root[FM_PATH];
  const int whole = p && !strcmp(p, "/");
  const int bad = !p || !path_plain(p) || strlen(p) >= sizeof(root) || whole;
  if(!bad) snprintf(root, sizeof(root), "%s", p);
  cJSON_Delete(b);
  if(bad) {
    ps5tm_http_send_error(fd, 400, "bad_path", whole ? "Das ganze System wird nicht durchsucht. Bitte ein Laufwerk oder einen Ordner wählen."
                                                     : "Ungültiger Ordner.");
    return;
  }
  /* entered as a read first, asked about an eject afterwards (as fs_start) */
  pthread_mutex_lock(&g_lock);
  g_reads++;
  pthread_mutex_unlock(&g_lock);
  fl_start_entered(fd, root);
  pthread_mutex_lock(&g_lock);
  g_reads--;
  pthread_mutex_unlock(&g_lock);
}

static void
fl_start_entered(int fd, const char *root) {
  char real[FM_PATH + 64];
  const int ntfs = fmn_away_path(root);
  if(ps5tm_usbeject_settling(root)) {
    ps5tm_http_send_error(fd, 409, "drive_ejecting", "Das Laufwerk wird gerade ausgeworfen. Danach geht es wieder.");
    return;
  }
  if(!ntfs && real_path(root, real, sizeof(real)) != 0) {
    ps5tm_http_send_error(fd, 400, "bad_path", "Dieser Ordner wird nicht durchsucht.");
    return;
  }
  if(!ntfs && ps5tm_usbeject_settling(real)) {
    ps5tm_http_send_error(fd, 409, "drive_ejecting", "Das Laufwerk wird gerade ausgeworfen. Danach geht es wieder.");
    return;
  }
  if(!ntfs && special_fs(root)) {
    ps5tm_http_send_error(fd, 400, "bad_path", "Dieser Ordner wird nicht durchsucht.");
    return;
  }
  pthread_mutex_lock(&g_lock);
  if(g_large.state == FS_RUNNING) { int none = 0; __atomic_compare_exchange_n(&g_large_cancel, &none, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE); }
  pthread_mutex_unlock(&g_lock);
  if(!fl_wait_idle(3000)) { ps5tm_http_send_error(fd, 409, "busy", "Das vorige Durchsuchen endet gerade noch. Bitte gleich noch einmal."); return; }
  fl_args_t *a = malloc(sizeof(*a));
  if(!a) { ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
  pthread_mutex_lock(&g_lock);
  if(g_large.state == FS_RUNNING) {
    pthread_mutex_unlock(&g_lock);
    free(a);
    ps5tm_http_send_error(fd, 409, "busy", "Es wird gerade schon durchsucht.");
    return;
  }
  g_large.state = FS_RUNNING;
  g_large.gen++;
  snprintf(g_large.root, sizeof(g_large.root), "%s", root);
  g_large.scanned = g_large.files = g_large.folders = g_large.bytes = 0;
  g_large.truncated = 0;
  g_large.current[0] = g_large.error[0] = 0;
  g_large.started_ms = ps5tm_mono_ms();
  g_large.finished_ms = 0;
  g_large.done_at = 0;
  fl_top_free(g_large.top_f);                                                /* the old list goes: it belongs to another walk */
  fl_top_free(g_large.top_d);
  g_large.top_f = g_large.top_d = NULL;
  g_reads++;                                                                 /* a reader until fl_finish */
  __atomic_store_n(&g_large_cancel, 0, __ATOMIC_RELEASE);
  snprintf(a->root, sizeof(a->root), "%s", root);
  a->gen = g_large.gen;
  pthread_mutex_unlock(&g_lock);
  pthread_t th;
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
  pthread_attr_setstacksize(&at, 1024 * 1024);                               /* fl_walk recurses (up to 64 levels): never the 64 KiB default */
  int rc = pthread_create(&th, &at, fl_thread, a);
  pthread_attr_destroy(&at);
  if(rc != 0) {
    unsigned gen = a->gen;
    free(a);
    fl_finish(gen, FS_FAILED, "Das Durchsuchen ließ sich nicht starten.", NULL, NULL, NULL);
    ps5tm_http_send_error(fd, 500, "start_failed", "Das Durchsuchen ließ sich nicht starten.");
    return;
  }
  ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
}

static cJSON *
fl_json(void) {
  static const char *const names[] = { "idle", "running", "done", "cancelled", "failed" };
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  pthread_mutex_lock(&g_lock);
  cJSON_AddStringToObject(o, "state", names[g_large.state]);
  char pj[FM_PATH * 2];
  name_for_json(pj, sizeof(pj), g_large.root);
  cJSON_AddStringToObject(o, "path", pj);
  cJSON_AddNumberToObject(o, "scanned", (double)g_large.scanned);
  cJSON_AddNumberToObject(o, "files", (double)g_large.files);
  cJSON_AddNumberToObject(o, "folders", (double)g_large.folders);
  cJSON_AddNumberToObject(o, "bytes", (double)g_large.bytes);
  name_for_json(pj, sizeof(pj), g_large.current);
  cJSON_AddStringToObject(o, "current", pj);
  cJSON_AddBoolToObject(o, "truncated", g_large.truncated);
  cJSON_AddStringToObject(o, "error", g_large.error);
  uint64_t now = ps5tm_mono_ms();
  cJSON_AddNumberToObject(o, "elapsed_s", g_large.started_ms ? (double)(((g_large.finished_ms ? g_large.finished_ms : now) - g_large.started_ms) / 1000) : 0);
  cJSON_AddNumberToObject(o, "done_at", (double)g_large.done_at);
  const fl_top_t *tops[2] = { g_large.top_f, g_large.top_d };
  for(int k = 0; k < 2; k++) {
    cJSON *arr = cJSON_AddArrayToObject(o, k ? "dirs_top" : "files_top");
    for(unsigned i = 0; tops[k] && i < tops[k]->n; i++) {
      const fl_item_t *it = &tops[k]->it[i];
      cJSON *e = cJSON_CreateObject();
      name_for_json(pj, sizeof(pj), it->path);
      cJSON_AddStringToObject(e, "path", pj);
      cJSON_AddNumberToObject(e, "size", (double)it->size);
      if(k) cJSON_AddNumberToObject(e, "files", (double)it->files);
      else cJSON_AddNumberToObject(e, "mtime", (double)it->mtime);
      cJSON_AddItemToArray(arr, e);
    }
  }
  pthread_mutex_unlock(&g_lock);
  return o;
}

static void
fl_cancel(int fd) {
  pthread_mutex_lock(&g_lock);
  int running = g_large.state == FS_RUNNING;
  if(running) { int none = 0; __atomic_compare_exchange_n(&g_large_cancel, &none, 1, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE); }
  pthread_mutex_unlock(&g_lock);
  if(!running) { ps5tm_http_send_error(fd, 409, "not_running", "Es wird gerade nicht durchsucht."); return; }
  ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
}
