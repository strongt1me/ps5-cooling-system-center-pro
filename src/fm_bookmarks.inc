/* Bookmarks of the file manager (20.12.2026, wish of the user, taken over from BFpilot): folders of one's own beside the places, in both
 * pages. Only a name and a path each; the app never looks at the folder for them (no stat, no statvfs: a bookmark on a USB drive that is
 * being ejected must not touch it). Opening one is a folder list like every other, with its rules.
 *
 *   GET  /api/v1/files/places      ... bookmarks:[{label, path}] (in the order they were added)
 *   POST /api/v1/files/bookmark    {action: "add"|"rename"|"remove", path, label?} -> {ok, bookmarks:[...]}
 *
 * add: a plain absolute path (path_plain), label optional (the last part of the path, "/" for the root); a path already there keeps its
 * entry (no second one). rename: a new label for the path. remove: takes the path out (nothing to remove is no error: the list comes back).
 * At most FM_BM_MAX entries, a label of at most FM_BM_CHARS characters of UTF-8 without control characters, a path in UTF-8.
 * Kept in FM_BM_FILE, written whole through a temporary file (fsync, rename), and in memory under g_bm_lock. Included by filemgr.c. */

#ifndef FM_BM_FILE
#define FM_BM_FILE   FM_ROOT PS5TM_DATA_DIR "/files-bookmarks.json"
#endif
#define FM_BM_MAX    32
#define FM_BM_LABEL  128                  /* bytes with the end */
#define FM_BM_CHARS  40

typedef struct {
  unsigned n;
  struct { char label[FM_BM_LABEL]; char path[FM_PATH]; } e[FM_BM_MAX];
} fm_bm_set_t;                                     /* 37 KB: in g_bm and malloc'd copies, never on a thread's stack */

static pthread_mutex_t g_bm_lock = PTHREAD_MUTEX_INITIALIZER;
static fm_bm_set_t     g_bm;
static int             g_bm_loaded;

/* A text the pages get in JSON must be UTF-8 (name_for_json; the full-screen app's reader refuses anything else). */
static int
bm_utf8_ok(const char *s) {
  char clean[FM_PATH * 3 + 8];
  return strlen(s) < FM_PATH && !name_for_json(clean, sizeof(clean), s);
}

/* A label as the pages send it: not empty after trimming, at most FM_BM_CHARS characters, UTF-8, no control characters. The trimmed
   text goes to out. */
static int
bm_label_ok(const char *in, char *out, size_t n) {
  while(*in == ' ') in++;
  size_t l = strlen(in);
  while(l && in[l - 1] == ' ') l--;
  if(!l || l >= FM_BM_LABEL || l >= n) return 0;
  memcpy(out, in, l);
  out[l] = 0;
  unsigned chars = 0;
  for(const unsigned char *c = (const unsigned char *)out; *c; c++) {
    if(*c < 0x20 || *c == 0x7f) return 0;
    if((*c & 0xC0) != 0x80) chars++;
  }
  return chars <= FM_BM_CHARS && bm_utf8_ok(out);
}

/* The label a new bookmark gets when none is given: the folder's own name ("/" for the root), cut after FM_BM_CHARS characters; a name
   that is no label (only spaces, no UTF-8) gives "Lesezeichen". */
static void
bm_default_label(const char *path, char *out, size_t n) {
  const char *b = strcmp(path, "/") ? base_name(path) : "/";
  char cut[FM_BM_LABEL];
  size_t l = 0;
  unsigned chars = 0;
  for(; b[l] && l + 1 < sizeof(cut); l++) {
    if(((unsigned char)b[l] & 0xC0) != 0x80 && ++chars > FM_BM_CHARS) break;
    cut[l] = b[l];
  }
  while(l && ((unsigned char)b[l] & 0xC0) == 0x80) l--;   /* never half a character */
  cut[l] = 0;
  if(!bm_label_ok(cut, out, n)) snprintf(out, n, "%s", "Lesezeichen");
}

static int
bm_find(const fm_bm_set_t *s, const char *path) {
  for(unsigned i = 0; i < s->n; i++) if(!strcmp(s->e[i].path, path)) return (int)i;
  return -1;
}

static void
bm_parse(const char *txt, fm_bm_set_t *s) {
  memset(s, 0, sizeof(*s));
  cJSON *root = cJSON_Parse(txt);
  const cJSON *arr = cJSON_GetObjectItem(root, "bookmarks"), *e;
  cJSON_ArrayForEach(e, arr) {                     /* entries that do not pass the checks of today are left out, the rest stays */
    const char *p = jstr(e, "path"), *l = jstr(e, "label");
    char lab[FM_BM_LABEL];
    if(s->n >= FM_BM_MAX || !p || !path_plain(p) || !bm_utf8_ok(p) || bm_find(s, p) >= 0 || !l || !bm_label_ok(l, lab, sizeof(lab))) continue;
    snprintf(s->e[s->n].path, sizeof(s->e[0].path), "%s", p);
    snprintf(s->e[s->n].label, sizeof(s->e[0].label), "%s", lab);
    s->n++;
  }
  cJSON_Delete(root);
}

/* 0 when the list in memory is the file's (no file: an empty list), else an errno: the file is there and could not be read now. Then
   nothing is loaded and the next call reads again. Before, such a moment (no file handle free, no memory) counted as "no bookmarks" for
   the rest of the run, and the next bookmark that was added wrote a file with only that one over all the others (review 22.12.2026). */
static int
bm_load_locked(void) {
  if(g_bm_loaded) return 0;
  memset(&g_bm, 0, sizeof(g_bm));
  errno = 0;
  FILE *f = fopen(FM_BM_FILE, "rb");
  if(!f) {
    if(errno != ENOENT) return errno ? errno : EIO;
    g_bm_loaded = 1;
    return 0;
  }
  char *buf = malloc(128 * 1024);
  if(!buf) { fclose(f); return ENOMEM; }
  size_t n = fread(buf, 1, 128 * 1024 - 1, f);
  const int bad = ferror(f);
  fclose(f);
  if(bad) { free(buf); return EIO; }
  buf[n] = 0;
  bm_parse(buf, &g_bm);                             /* a file nobody can read as a list is an empty one: it will not get better */
  free(buf);
  g_bm_loaded = 1;
  return 0;
}

#ifdef PS5TM_HOST_TEST
/* the host test's restart of the app: the list in memory goes, the file stays */
void fm_test_bm_restart(void);
void
fm_test_bm_restart(void) {
  pthread_mutex_lock(&g_bm_lock);
  g_bm_loaded = 0;
  pthread_mutex_unlock(&g_bm_lock);
}
#endif

static cJSON *
bm_array(const fm_bm_set_t *s) {
  cJSON *arr = cJSON_CreateArray();
  for(unsigned i = 0; i < s->n; i++) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "label", s->e[i].label);
    cJSON_AddStringToObject(o, "path", s->e[i].path);
    cJSON_AddItemToArray(arr, o);
  }
  return arr;
}

/* The bookmarks into the answer of files/places (only from memory and the app's own file on /data). */
static void
bm_json(cJSON *o) {
  pthread_mutex_lock(&g_bm_lock);
  const int eno = bm_load_locked();
  cJSON_AddItemToObject(o, "bookmarks", bm_array(&g_bm));
  pthread_mutex_unlock(&g_bm_lock);
  if(eno) {                                         /* none shown, and why: read again with the next list of places */
    static int64_t said_s;
    const int64_t now = (int64_t)time(NULL);
    if(!__atomic_load_n(&said_s, __ATOMIC_RELAXED) || now - __atomic_load_n(&said_s, __ATOMIC_RELAXED) > 600) {
      __atomic_store_n(&said_s, now, __ATOMIC_RELAXED);
      PS5TM_WARN("files_bookmarks_read", "Dateien: Die Lesezeichen ließen sich nicht lesen: %s", io_words(eno));
    }
  }
}

static int
bm_write(const fm_bm_set_t *s) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "v", 1);
  cJSON_AddItemToObject(root, "bookmarks", bm_array(s));
  char *txt = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if(!txt) return ENOMEM;
  char tmp[sizeof(FM_BM_FILE) + 8];
  snprintf(tmp, sizeof(tmp), "%s.tmp", FM_BM_FILE);
  int eno = 0, fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if(fd < 0) { free(txt); return errno ? errno : EIO; }
  size_t len = strlen(txt), off = 0;
  while(off < len) {
    ssize_t k = write(fd, txt + off, len - off);
    if(k < 0 && errno == EINTR) continue;
    if(k <= 0) { eno = errno ? errno : EIO; break; }
    off += (size_t)k;
  }
  free(txt);
  if(!eno && fsync(fd) != 0) eno = errno ? errno : EIO;   /* on the disk before it replaces the old file */
  if(close(fd) != 0 && !eno) eno = errno ? errno : EIO;
  if(!eno && rename(tmp, FM_BM_FILE) != 0) eno = errno ? errno : EIO;
  if(eno) unlink(tmp);
  return eno;
}

static void
handle_bookmark(int fd, const ps5tm_request_t *req) {
  cJSON *b = parse_body(req);
  const char *act = jstr(b, "action"), *p = jstr(b, "path"), *l = jstr(b, "label");
  int add = act && !strcmp(act, "add"), ren = act && !strcmp(act, "rename"), rem = act && !strcmp(act, "remove");
  char label[FM_BM_LABEL] = "", path[FM_PATH] = "";
  if(!(add || ren || rem) || !p || !path_plain(p) || !bm_utf8_ok(p)) {
    cJSON_Delete(b);
    ps5tm_http_send_error(fd, 400, "bad_request", "Ungültige Anfrage.");
    return;
  }
  snprintf(path, sizeof(path), "%s", p);
  if(ren || (add && l && l[0])) {
    if(!l || !bm_label_ok(l, label, sizeof(label))) {
      cJSON_Delete(b);
      ps5tm_http_send_error(fd, 400, "bad_label", "Bitte einen Namen mit höchstens 40 Zeichen eingeben.");
      return;
    }
  } else if(add) bm_default_label(path, label, sizeof(label));
  cJSON_Delete(b);
  fm_bm_set_t *s = malloc(sizeof(*s));
  if(!s) { ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
  pthread_mutex_lock(&g_bm_lock);
  const int lno = bm_load_locked();
  if(lno) {                                         /* nothing is written over a list that could not be read */
    pthread_mutex_unlock(&g_bm_lock);
    free(s);
    char m[300];
    snprintf(m, sizeof(m), "Die Lesezeichen ließen sich nicht lesen: %s", io_words(lno));
    ps5tm_http_send_error(fd, 500, "bookmark_failed", m);
    return;
  }
  *s = g_bm;
  int at = bm_find(s, path), change = 1, status = 200;
  const char *code = NULL, *msg = NULL;
  if(add) {
    if(at >= 0) change = 0;                        /* already there: the list as it is */
    else if(s->n >= FM_BM_MAX) { status = 409; code = "bookmarks_full"; msg = "Es sind höchstens 32 Lesezeichen möglich. Bitte erst eines lösen."; }
    else {
      snprintf(s->e[s->n].path, sizeof(s->e[0].path), "%s", path);
      snprintf(s->e[s->n].label, sizeof(s->e[0].label), "%s", label);
      s->n++;
    }
  } else if(ren) {
    if(at < 0) { status = 404; code = "no_bookmark"; msg = "Dieses Lesezeichen gibt es nicht (mehr)."; }
    else if(!strcmp(s->e[at].label, label)) change = 0;
    else snprintf(s->e[at].label, sizeof(s->e[0].label), "%s", label);
  } else {
    if(at < 0) change = 0;
    else {
      memmove(&s->e[at], &s->e[at + 1], sizeof(s->e[0]) * (s->n - (unsigned)at - 1));
      s->n--;
    }
  }
  int eno = 0;
  if(status == 200 && change) {
    eno = bm_write(s);
    if(!eno) g_bm = *s;
  }
  cJSON *arr = status == 200 && !eno ? bm_array(&g_bm) : NULL;
  pthread_mutex_unlock(&g_bm_lock);
  free(s);
  if(status != 200) { ps5tm_http_send_error(fd, status, code, msg); return; }
  if(eno) {
    char m[300];
    snprintf(m, sizeof(m), "Die Lesezeichen ließen sich nicht speichern: %s", io_words(eno));
    ps5tm_http_send_error(fd, 500, "bookmark_failed", m);
    return;
  }
  if(change) PS5TM_INFO("files_bookmark", "Dateien: Lesezeichen %s: %.150s", add ? "angeheftet" : ren ? "umbenannt" : "gelöst", path);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddItemToObject(o, "bookmarks", arr);
  send_obj(fd, 200, o);
}
