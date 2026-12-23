/* Several entries of the file manager downloaded as one TAR file (20.12.2026, wish of the user; the idea from BFpilot's download of a selection,
 * MIT, ItsBlurf, no code of it). The file is not stored anywhere: the console makes it while it sends it.
 *
 *   POST /api/v1/files/download/prepare {paths}   counts the selection (up to FT_COUNT_MS) and keeps it under an id for FT_KEEP_MS:
 *                                                 {ok, id, name, size (the TAR file's exact length), bytes (its files' bytes), files, folders, skipped}
 *   GET  /api/v1/files/download?id=               the TAR file, with its length (Content-Length), as an attachment named `name`
 *   GET  /api/v1/files/download/state?id=         {ok, state (ready|running|done|failed|cancelled), name, size, sent, files, files_done, current,
 *                                                  rate_bps, error, note}
 *   POST /api/v1/files/download/cancel {id}       stops the sending; the browser keeps an unfinished file
 *
 * The format is ustar (POSIX.1-1988) with pax records (POSIX.1-2001) for names longer than 100 bytes or not plain ASCII and for files of 8 GiB and more
 * (their size field also in base-256, as GNU tar writes it): Windows 11 (tar, Explorer), macOS and 7-Zip read it. Folders come with their own entry, so
 * empty ones are there too. Links, device files and another drive below are left out (counted in `skipped`), as the copy does.
 *
 * Its length is known before the first byte: the walk runs twice, to count and to send, in the same order (names sorted). What changed in between: a file
 * that is shorter now is filled up with zero bytes, a smaller selection with empty blocks after the end (both said in `note`); one that grew past the
 * counted length ends the sending (failed, the browser shows the download as broken). While it is sent it counts as a reader of the file manager, as the
 * download of one file does (an eject is held back until it ends, jobreg.c). Included by filemgr.c after fm_largest.inc. */

#define FT_SLOTS     4
#define FT_KEEP_MS   (10u * 60u * 1000u)          /* a prepared download is kept this long after it was last asked for */
#define FT_COUNT_MS  15000u                       /* the counting of a selection */
#define FT_CHUNK     (256 * 1024)
#define FT_BIG       8589934592ull                /* 8 GiB: no longer fits the 11 octal digits of the size field */

enum { FT_FREE, FT_READY, FT_RUNNING, FT_DONE, FT_FAILED, FT_CANCELLED };

typedef struct {
  int        state;
  char       id[17];
  char       name[FM_NAME];                       /* the name of the TAR file */
  unsigned   n;
  char     (*src)[FM_PATH];                       /* the selected page paths */
  char     (*top)[FM_NAME];                       /* their names in the TAR file, made unique */
  uint64_t   size, bytes, files, folders, skipped;
  uint64_t   sent, files_done;
  char       current[FM_PATH];
  char       error[300], note[300];
  double     rate_bps;
  uint64_t   rate_ms, rate_sent;
  uint64_t   touched_ms;
  int        cancel;                              /* atomic */
} ft_slot_t;

static ft_slot_t g_tar[FT_SLOTS];

/* ------------------------------------------------------------------ the format */

static uint64_t ft_pad(uint64_t n) { return (n + 511) & ~(uint64_t)511; }

static int
ft_plain_name(const char *name) {
  for(const unsigned char *c = (const unsigned char *)name; *c; c++)
    if(*c < 0x20 || *c >= 0x7f) return 0;
  return 1;
}

static int ft_needs_pax(const char *name, uint64_t size) { return strlen(name) > 100 || !ft_plain_name(name) || size >= FT_BIG; }

/* One pax record "<len> key=value\n"; its length counts its own digits. Appended to out (at most cap bytes); returns its length. */
static size_t
ft_pax_record(char *out, size_t cap, const char *key, const char *value) {
  const size_t body = strlen(key) + strlen(value) + 3;  /* " ", "=", "\n" */
  size_t len = body + 1;
  for(;;) {
    size_t digits = 0;
    for(size_t v = len; v; v /= 10) digits++;
    if(body + digits == len) break;
    len = body + digits;
  }
  if(out && len < cap) snprintf(out, cap, "%zu %s=%s\n", len, key, value);   /* the "\n" is the last byte: snprintf's NUL stays outside len */
  return len;
}

/* The pax records of an entry (path and size, as needed) into out; their length. out may be NULL to count. */
static size_t
ft_pax(char *out, size_t cap, const char *name, uint64_t size) {
  size_t n = 0;
  if(strlen(name) > 100 || !ft_plain_name(name)) n += ft_pax_record(out ? out + n : NULL, cap - n, "path", name);
  if(size >= FT_BIG) {
    char v[24];
    snprintf(v, sizeof(v), "%llu", (unsigned long long)size);
    n += ft_pax_record(out ? out + n : NULL, cap - n, "size", v);
  }
  return n;
}

/* What an entry takes in the TAR file: its header(s) and its data, padded to blocks. */
static uint64_t
ft_entry_len(const char *name, char type, uint64_t size) {
  uint64_t n = 512 + (type == '0' ? ft_pad(size) : 0);
  if(ft_needs_pax(name, size)) n += 512 + ft_pad(ft_pax(NULL, 0, name, type == '0' ? size : 0));
  return n;
}

static void
ft_octal(char *dst, size_t width, uint64_t v) {
  dst[width - 1] = 0;
  for(size_t i = width - 1; i-- > 0;) { dst[i] = (char)('0' + (v & 7)); v >>= 3; }
}

/* A ustar header. A name that does not fit is cut and made plain (the pax record before it carries the real one). */
static void
ft_header(unsigned char h[512], const char *name, char type, uint64_t size, int64_t mtime) {
  memset(h, 0, 512);
  size_t o = 0;
  for(const unsigned char *c = (const unsigned char *)name; *c && o < 100; c++)
    h[o++] = (*c >= 0x20 && *c < 0x7f) ? *c : '_';
  if(type == '5' && o == 100 && h[99] != '/') h[99] = '/';                  /* a folder's name ends with "/" even when cut */
  ft_octal((char *)h + 100, 8, type == '5' ? 0755 : 0644);
  ft_octal((char *)h + 108, 8, 0);
  ft_octal((char *)h + 116, 8, 0);
  if(size < FT_BIG) ft_octal((char *)h + 124, 12, size);
  else {                                                                     /* base-256 (GNU), beside the pax record */
    h[124] = 0x80;
    for(int i = 0; i < 8; i++) h[135 - i] = (unsigned char)(size >> (8 * i));
  }
  ft_octal((char *)h + 136, 12, mtime > 0 ? (uint64_t)mtime : 0);
  h[156] = (unsigned char)type;
  memcpy(h + 257, "ustar", 6);
  memcpy(h + 263, "00", 2);
  memset(h + 148, ' ', 8);
  unsigned sum = 0;
  for(int i = 0; i < 512; i++) sum += h[i];
  snprintf((char *)h + 148, 8, "%06o", sum);                                 /* six digits, NUL, and the space that stays */
  h[155] = ' ';
}

/* ------------------------------------------------------------------ the walk */

typedef struct {
  int        send;                               /* 0 count, 1 send */
  int        fd;
  ft_slot_t *slot;
  uint64_t   total;                              /* the TAR file so far */
  uint64_t   limit;                              /* send: its counted length; it may not grow past it */
  uint64_t   bytes, files, folders, skipped, seen;
  uint64_t   deadline_ms;
  int        ntfs;
  dev_t      dev;
  int        err;                                /* ETIMEDOUT, E2BIG (count); EFBIG, EPIPE, ECANCELED, ENODEV (send); EIO */
  int        short_files;                        /* send: files that were shorter than counted */
  int        bad_files;                          /* send: files that could not be read, or not to their end */
  char      *buf;
  char       why[FM_PATH];                       /* the page path of the entry that ended it */
  const char *vroot;                             /* the page path of the selected entry being walked, and its length in tname */
  size_t      tl0;
  char       *vbuf;                              /* FM_PATH: a page path for the moment (not on the stack: ft_walk recurses on a request's thread) */
} ft_walk_t;

static int
ft_write(ft_walk_t *w, const void *p, size_t n) {
  if(ps5tm_http_write_all(w->fd, p, n) != 0) { w->err = EPIPE; return -1; }
  return 0;
}

/* The page path of the entry named tname in the TAR file (for messages and the bar). */
static void
ft_vpath(const ft_walk_t *w, const char *tname, char *out, size_t n) {
  const char *rest = tname + w->tl0;
  size_t rl = strlen(rest);
  if(rl && rest[rl - 1] == '/') rl--;
  snprintf(out, n, "%s%.*s", w->vroot, (int)rl, rest);
}

static void
ft_progress(ft_walk_t *w, const char *tname, int file_done) {
  pthread_mutex_lock(&g_lock);
  ft_slot_t *s = w->slot;
  s->sent = w->total;
  if(file_done) s->files_done++;
  if(tname) ft_vpath(w, tname, s->current, sizeof(s->current));
  uint64_t now = ps5tm_mono_ms();
  if(!s->rate_ms) { s->rate_ms = now; s->rate_sent = s->sent; }
  else if(now - s->rate_ms >= 1000) {
    double r = (double)(s->sent - s->rate_sent) * 1000.0 / (double)(now - s->rate_ms);
    s->rate_bps = s->rate_bps > 0 ? s->rate_bps * 0.6 + r * 0.4 : r;
    s->rate_ms = now;
    s->rate_sent = s->sent;
  }
  s->touched_ms = now;
  pthread_mutex_unlock(&g_lock);
}

/* Is the walk to stop? (count: time and number; send: cancel and an eject) */
static int
ft_stop(ft_walk_t *w, const char *page_path) {
  if(w->err) return 1;
  if(++w->seen > FM_COUNT_MAX) { w->err = E2BIG; return 1; }
  if(!w->send) {
    if(w->deadline_ms && ((w->seen & 63) == 0 || w->ntfs) && ps5tm_mono_ms() > w->deadline_ms) { w->err = ETIMEDOUT; return 1; }
    return 0;
  }
  if(__atomic_load_n(&w->slot->cancel, __ATOMIC_ACQUIRE)) { w->err = ECANCELED; return 1; }
  if(page_path && ps5tm_usbeject_settling(page_path)) { w->err = ENODEV; return 1; }
  return 0;
}

/* One entry. send: its header(s), and for a file its bytes from n. */
static void
ft_entry(ft_walk_t *w, fmn_node_t *n, const char *tname, char type, uint64_t size, int64_t mtime) {
  const uint64_t len = ft_entry_len(tname, type, size);
  if(type == '0') { w->files++; w->bytes += size; }
  else w->folders++;
  if(!w->send) { w->total += len; return; }
  if(w->total + len + 1024 > w->limit) { w->err = EFBIG; return; }           /* grew since it was counted */
  unsigned char *h = (unsigned char *)w->buf;
  size_t hl = 0;
  if(ft_needs_pax(tname, size)) {
    char pname[100];
    const char *base = strrchr(tname, '/');
    base = base && base[1] ? base + 1 : tname;
    snprintf(pname, sizeof(pname), "PaxHeader/%.80s", base);
    const size_t pl = ft_pax(NULL, 0, tname, type == '0' ? size : 0);
    ft_header(h, pname, 'x', pl, mtime);
    memset(h + 512, 0, ft_pad(pl));
    ft_pax((char *)h + 512, FT_CHUNK - 512, tname, type == '0' ? size : 0);
    h[512 + pl] = 0;                                                         /* snprintf's NUL after the last record: a zero byte of the padding */
    hl = 512 + ft_pad(pl);
  }
  ft_header(h + hl, tname, type, type == '0' ? size : 0, mtime);
  hl += 512;
  if(ft_write(w, h, hl) != 0) return;
  w->total += hl;
  if(type != '0') { ft_progress(w, tname, 0); return; }
  fmn_rf_t f;
  int rc = fmn_ropen(n, &f);
  int unread = rc != 0;                           /* not "shorter now": it would not open, or a read failed */
  uint64_t off = 0;
  if(rc == PS5TM_SMB_E_LOST) { w->err = rc; return; }
  if(!rc) {
    while(off < size) {
      if(__atomic_load_n(&w->slot->cancel, __ATOMIC_ACQUIRE)) { w->err = ECANCELED; break; }
      size_t want = size - off < FT_CHUNK ? (size_t)(size - off) : FT_CHUNK;
      ssize_t r = fmn_read(&f, w->buf, want, off);
      if(r == -PS5TM_SMB_E_LOST) { w->err = PS5TM_SMB_E_LOST; break; }        /* no file after this one could be read either: the download ends */
      if(r < 0) unread = 1;
      if(r <= 0) break;                                                      /* shorter now, or not readable any more: filled up below */
      if(ft_write(w, w->buf, (size_t)r) != 0) break;
      off += (uint64_t)r;
      w->total += (uint64_t)r;
      ft_progress(w, tname, 0);
    }
    fmn_rclose(&f);
  }
  if(w->err) return;
  if(off < size) { if(unread) w->bad_files++; else w->short_files++; }
  uint64_t rest = ft_pad(size) - off;                                       /* what is missing of the file, and the padding of its last block */
  memset(w->buf, 0, FT_CHUNK);
  while(rest > 0) {
    size_t k = rest < FT_CHUNK ? (size_t)rest : FT_CHUNK;
    if(ft_write(w, w->buf, k) != 0) return;
    rest -= k;
    w->total += k;
  }
  ft_progress(w, tname, 1);
}

static int
ft_cmp(const void *a, const void *b) {
  return strcmp(((const fmn_ent_t *)a)->name, ((const fmn_ent_t *)b)->name);
}

/* The folder at n, named tname (ending in "/", tl long) in the TAR file: its entry, then everything below it. */
static void
ft_walk(fmn_node_t *n, ft_walk_t *w, char *tname, size_t tl, int64_t mtime, int depth) {
  ft_vpath(w, tname, w->vbuf, FM_PATH);
  if(ft_stop(w, w->vbuf)) return;
  if(depth > FM_DEPTH) { w->skipped++; return; }
  ft_entry(w, n, tname, '5', 0, mtime);
  if(w->err) return;
  fmn_dir_t d;
  memset(&d, 0, sizeof(d));
  int rc = fmn_list(n, &d);
  if(rc) {
    fmn_dir_free(&d);
    if(rc == ENODEV || rc == ENXIO) w->err = ENODEV;
    else if(rc == PS5TM_SMB_E_LOST) w->err = rc;
    else w->skipped++;                                                       /* not readable: the folder is there, empty */
    return;
  }
  w->skipped += d.total - (unsigned)d.n;                                     /* names too long to be taken */
  if(d.n > 1) qsort(d.e, d.n, sizeof(d.e[0]), ft_cmp);
  const size_t was = n->len;
  for(size_t i = 0; i < d.n && !w->err; i++) {
    const fmn_st_t *st = &d.e[i].st;
    const char *nm = d.e[i].name;
    if(n->ntfs && (st->attrs & NTFS_FA_SYSTEM) && (!strcmp(nm, "$Extend") || nm[0] == '$')) continue;   /* the drive's own files */
    const int dir = st->type == 'd' && (w->ntfs || st->dev == w->dev);
    if(!(st->type == 'f' || dir)) { w->skipped++; continue; }                 /* a link, a device, another drive */
    const size_t nl = strlen(nm);
    if(tl + nl + 2 >= FM_PATH + FM_NAME || fmn_push(n, nm) != 0) { w->skipped++; continue; }
    memcpy(tname + tl, nm, nl);
    if(dir) {
      tname[tl + nl] = '/';
      tname[tl + nl + 1] = 0;
      ft_walk(n, w, tname, tl + nl + 1, st->mtime, depth + 1);
    } else {
      tname[tl + nl] = 0;
      ft_vpath(w, tname, w->vbuf, FM_PATH);
      if(!ft_stop(w, w->vbuf)) ft_entry(w, n, tname, '0', st->size, st->mtime);
    }
    fmn_pop(n, was);
    tname[tl] = 0;
  }
  fmn_dir_free(&d);
}

/* The whole selection of a slot, counted or sent. 0, or the errno that ended it (w->err). */
static int
ft_run(ft_walk_t *w, const ft_slot_t *s) {
  char *tname = malloc(FM_PATH + FM_NAME + 2);
  w->vbuf = malloc(FM_PATH);
  if(!tname || !w->vbuf) { free(tname); free(w->vbuf); w->vbuf = NULL; return w->err = ENOMEM; }
  for(unsigned i = 0; i < s->n && !w->err; i++) {
    fmn_node_t n;
    fmn_st_t st;
    int rc = fmn_make(s->src[i], &n);
    if(!rc && (rc = fmn_stat(&n, &st)) != 0) { fmn_unmake(&n); if(!ps5tm_smb_is_error(rc)) rc = ENOENT; }
    if(ps5tm_smb_is_error(rc)) { w->err = rc; break; }
    if(rc) {
      if(w->send) { w->skipped++; continue; }                                /* gone since it was counted: the end is filled up */
      w->err = rc == ENODEV ? ENODEV : ENOENT;
      snprintf(w->why, sizeof(w->why), "%s", s->src[i]);
      break;
    }
    w->ntfs = fmn_away(&n);
    w->dev = st.dev;
    w->vroot = s->src[i];
    const size_t tl = strlen(s->top[i]);
    memcpy(tname, s->top[i], tl + 1);
    w->tl0 = tl;
    if(st.type == 'd') {
      tname[tl] = '/';
      tname[tl + 1] = 0;
      ft_walk(&n, w, tname, tl + 1, st.mtime, 0);
    } else if(st.type == 'f') {
      if(!ft_stop(w, s->src[i])) ft_entry(w, &n, tname, '0', st.size, st.mtime);
    } else w->skipped++;
    fmn_unmake(&n);
  }
  free(tname);
  free(w->vbuf);
  w->vbuf = NULL;
  return w->err;
}

/* ------------------------------------------------------------------ the slots */

/* A slot to use (under g_lock): a free one, an old one, or NULL when all are sending. */
static ft_slot_t *
ft_slot_take_locked(void) {
  const uint64_t now = ps5tm_mono_ms();
  ft_slot_t *best = NULL;
  for(int i = 0; i < FT_SLOTS; i++) {
    ft_slot_t *s = &g_tar[i];
    if(s->state == FT_RUNNING) continue;
    if(s->state == FT_FREE || now - s->touched_ms > FT_KEEP_MS) return s;
    if(!best || s->touched_ms < best->touched_ms) best = s;
  }
  return best;
}

static void
ft_slot_clear_locked(ft_slot_t *s) {
  free(s->src);
  free(s->top);
  memset(s, 0, sizeof(*s));
}

static ft_slot_t *
ft_slot_find_locked(const char *id) {
  const uint64_t now = ps5tm_mono_ms();
  for(int i = 0; i < FT_SLOTS; i++) {
    ft_slot_t *s = &g_tar[i];
    if(s->state == FT_FREE || strcmp(s->id, id)) continue;
    if(s->state != FT_RUNNING && now - s->touched_ms > FT_KEEP_MS) return NULL;
    return s;
  }
  return NULL;
}

/* The name of an entry in the TAR file: its own, or with " (2)" before its extension when another selected entry has that name already. */
static void
ft_unique(char (*top)[FM_NAME], unsigned i, const char *base, int is_dir) {
  snprintf(top[i], FM_NAME, "%s", base);
  for(unsigned k = 2; k < 1000; k++) {
    int taken = 0;
    for(unsigned j = 0; j < i && !taken; j++) taken = !strcmp(top[j], top[i]);
    if(!taken) return;
    const char *dot = is_dir ? NULL : strrchr(base, '.');
    if(dot == base) dot = NULL;
    int stem = dot ? (int)(dot - base) : (int)strlen(base);
    snprintf(top[i], FM_NAME, "%.*s (%u)%s", stem > FM_NAME - 16 ? FM_NAME - 16 : stem, base, k, dot ? dot : "");
  }
}

/* ------------------------------------------------------------------ the requests */

static void ft_prepare_entered(int fd, cJSON *b);

static void
ft_prepare(int fd, const ps5tm_request_t *req) {
  cJSON *b = parse_body(req);
  if(!b) { ps5tm_http_send_error(fd, 400, "bad_request", "Ungültige Anfrage."); return; }
  /* a reader for the whole count, entered before the eject is asked (as with_read) */
  pthread_mutex_lock(&g_lock);
  g_reads++;
  pthread_mutex_unlock(&g_lock);
  if(body_paths_settling(req))
    ps5tm_http_send_error(fd, 409, "drive_ejecting", "Das Laufwerk wird gerade ausgeworfen. Der Dateimanager liest in dieser Zeit nichts davon; danach geht es wieder.");
  else ft_prepare_entered(fd, b);
  pthread_mutex_lock(&g_lock);
  g_reads--;
  pthread_mutex_unlock(&g_lock);
  cJSON_Delete(b);
}

static void
ft_prepare_entered(int fd, cJSON *b) {
  const cJSON *arr = cJSON_GetObjectItem(b, "paths");
  const int cnt = cJSON_IsArray(arr) ? cJSON_GetArraySize(arr) : 0;
  if(cnt <= 0) { ps5tm_http_send_error(fd, 400, "nothing_selected", "Es ist nichts ausgewählt."); return; }
  if(cnt > FM_SEL_MAX) { ps5tm_http_send_error(fd, 400, "too_many", "Höchstens 100 Einträge auf einmal."); return; }
  ft_slot_t s;
  memset(&s, 0, sizeof(s));
  s.src = calloc((size_t)cnt, sizeof(*s.src));
  s.top = calloc((size_t)cnt, sizeof(*s.top));
  if(!s.src || !s.top) { free(s.src); free(s.top); ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
  const cJSON *it;
  cJSON_ArrayForEach(it, arr) {
    const char *p = cJSON_IsString(it) ? it->valuestring : NULL;
    char real[FM_PATH + 64];
    int bad = !p || !path_plain(p) || !strcmp(p, "/") || strlen(p) >= FM_PATH;
    if(!bad && !fmn_away_path(p)) bad = real_path(p, real, sizeof(real)) != 0 || special_fs(p);
    for(unsigned j = 0; !bad && j < s.n; j++) bad = !strcmp(s.src[j], p);
    if(bad) {
      free(s.src);
      free(s.top);
      ps5tm_http_send_error(fd, 400, "bad_path", "Ungültiger Eintrag in der Auswahl (oder einer doppelt).");
      return;
    }
    snprintf(s.src[s.n], FM_PATH, "%s", p);
    s.n++;
  }
  for(unsigned i = 0; i < s.n; i++) {
    fmn_node_t n;
    fmn_st_t st;
    int is_dir = fmn_make(s.src[i], &n) == 0 && (fmn_stat(&n, &st) == 0 ? st.type == 'd' : 0);
    if(n.p) fmn_unmake(&n);
    ft_unique(s.top, i, base_name(s.src[i]), is_dir);
  }
  /* the file's name: the one folder, or the folder they all lie in */
  {
    char parent[FM_PATH] = "";
    int same = 1;
    for(unsigned i = 0; i < s.n && same; i++) {
      char pp[FM_PATH];
      snprintf(pp, sizeof(pp), "%s", s.src[i]);
      char *sl = strrchr(pp, '/');
      if(sl) *sl = 0;
      if(!i) snprintf(parent, sizeof(parent), "%s", pp);
      else same = !strcmp(parent, pp);
    }
    const char *nm = s.n == 1 ? s.top[0] : same && parent[0] ? base_name(parent) : "";
    snprintf(s.name, sizeof(s.name), "%.240s.tar", nm[0] ? nm : "Auswahl");
  }
  ft_walk_t w;
  memset(&w, 0, sizeof(w));
  w.deadline_ms = ps5tm_mono_ms() + FT_COUNT_MS;
  ft_run(&w, &s);
  if(w.err) {
    free(s.src);
    free(s.top);
    char msg[FM_PATH + 200];
    int st = 409;
    const char *code = "count_failed";
    if(w.err == ETIMEDOUT) snprintf(msg, sizeof(msg), "Die Auswahl ist zu groß: In 15 s war sie nicht gezählt. Bitte weniger auf einmal herunterladen.");
    else if(w.err == E2BIG) snprintf(msg, sizeof(msg), "Die Auswahl hat mehr als eine Million Einträge. Bitte weniger auf einmal herunterladen.");
    else if(w.err == ENODEV) snprintf(msg, sizeof(msg), "Das Laufwerk ist nicht (mehr) da.");
    else if(ps5tm_smb_is_error(w.err)) { st = 502; code = fmn_code(w.err, code); snprintf(msg, sizeof(msg), "%s", ps5tm_smb_words(w.err)); }
    else if(w.err == ENOENT) { st = 404; code = "not_found"; snprintf(msg, sizeof(msg), "Den Eintrag gibt es nicht (mehr): %.900s", w.why); }
    else { st = 500; snprintf(msg, sizeof(msg), "Die Auswahl ließ sich nicht zählen."); }
    ps5tm_http_send_error(fd, st, code, msg);
    return;
  }
  if(!w.files && !w.folders) {
    free(s.src);
    free(s.top);
    ps5tm_http_send_error(fd, 400, "nothing_to_send", "Darin ist nichts, das sich herunterladen lässt (nur Verknüpfungen oder Gerätedateien).");
    return;
  }
  s.size = w.total + 1024;                                                   /* and the two empty blocks at the end */
  s.bytes = w.bytes;
  s.files = w.files;
  s.folders = w.folders;
  s.skipped = w.skipped;
  s.state = FT_READY;
  s.touched_ms = ps5tm_mono_ms();
  char tok[33];
  make_token(tok);
  snprintf(s.id, sizeof(s.id), "%.16s", tok);
  pthread_mutex_lock(&g_lock);
  ft_slot_t *slot = ft_slot_take_locked();
  if(slot) { ft_slot_clear_locked(slot); *slot = s; }
  pthread_mutex_unlock(&g_lock);
  if(!slot) {
    free(s.src);
    free(s.top);
    ps5tm_http_send_error(fd, 409, "busy", "Es laufen schon vier Downloads. Bitte warten, bis einer fertig ist.");
    return;
  }
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "id", s.id);
  char nj[FM_NAME * 2];
  name_for_json(nj, sizeof(nj), s.name);
  cJSON_AddStringToObject(o, "name", nj);
  cJSON_AddNumberToObject(o, "size", (double)s.size);
  cJSON_AddNumberToObject(o, "bytes", (double)s.bytes);
  cJSON_AddNumberToObject(o, "files", (double)s.files);
  cJSON_AddNumberToObject(o, "folders", (double)s.folders);
  cJSON_AddNumberToObject(o, "skipped", (double)s.skipped);
  send_obj(fd, 200, o);
}

static void
ft_finish(ft_slot_t *s, int state, const char *error, const char *note) {
  pthread_mutex_lock(&g_lock);
  s->state = state;
  snprintf(s->error, sizeof(s->error), "%s", error ? error : "");
  snprintf(s->note, sizeof(s->note), "%s", note ? note : "");
  s->current[0] = 0;
  s->touched_ms = ps5tm_mono_ms();
  g_reads--;                                                                 /* entered in ft_send */
  pthread_mutex_unlock(&g_lock);
}

/* GET download?id=: the TAR file. */
static void
ft_send(int fd, const char *id) {
  pthread_mutex_lock(&g_lock);
  ft_slot_t *s = ft_slot_find_locked(id);
  int running = s && s->state == FT_RUNNING;
  if(s && !running) {
    s->state = FT_RUNNING;
    s->sent = s->files_done = 0;
    s->rate_bps = 0;
    s->rate_ms = s->rate_sent = 0;
    s->error[0] = s->note[0] = s->current[0] = 0;
    s->touched_ms = ps5tm_mono_ms();
    __atomic_store_n(&s->cancel, 0, __ATOMIC_RELEASE);
    g_reads++;                                                               /* a reader until ft_finish, entered before the eject is asked */
  }
  pthread_mutex_unlock(&g_lock);
  if(!s) { ps5tm_http_send_error(fd, 404, "expired", "Dieser Download ist abgelaufen. Bitte noch einmal „Herunterladen …“ wählen."); return; }
  if(running) { ps5tm_http_send_error(fd, 409, "running", "Dieser Download läuft schon."); return; }
  for(unsigned i = 0; i < s->n; i++) {
    char real[FM_PATH + 64];
    if(ps5tm_usbeject_settling(s->src[i]) || (!fmn_away_path(s->src[i]) && real_path(s->src[i], real, sizeof(real)) == 0 && ps5tm_usbeject_settling(real))) {
      ps5tm_http_send_error(fd, 409, "drive_ejecting", "Das Laufwerk wird gerade ausgeworfen. Der Dateimanager liest in dieser Zeit nichts davon; danach geht es wieder.");
      ft_finish(s, FT_READY, NULL, NULL);
      return;
    }
  }
  ft_walk_t w;
  memset(&w, 0, sizeof(w));
  w.send = 1;
  w.fd = fd;
  w.slot = s;
  w.limit = s->size;
  w.buf = malloc(FT_CHUNK);
  if(!w.buf) {
    ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher.");
    ft_finish(s, FT_FAILED, "Kein Speicher.", NULL);
    return;
  }
  if(download_head(fd, s->name, (long long)s->size) != 0) {
    free(w.buf);
    ft_finish(s, FT_FAILED, "Die Verbindung zum Browser brach ab.", NULL);
    return;
  }
  struct timeval tv = { 60, 0 };                                             /* the browser may read slowly */
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
  PS5TM_INFO("files_tar_start", "Dateien: TAR-Download %.100s beginnt (%llu MB, %llu Dateien).", s->name, (unsigned long long)(s->size >> 20),
             (unsigned long long)s->files);
  ft_run(&w, s);
  if(!w.err) {
    /* the end: two empty blocks, and empty blocks up to the counted length when the selection is smaller now */
    memset(w.buf, 0, FT_CHUNK);
    uint64_t rest = w.limit - w.total;
    while(rest > 0 && !w.err) {
      size_t k = rest < FT_CHUNK ? (size_t)rest : FT_CHUNK;
      if(ft_write(&w, w.buf, k) == 0) { rest -= k; w.total += k; }
    }
    if(!w.err) ft_progress(&w, NULL, 0);
  }
  free(w.buf);
  char err[FM_PATH + 200] = "", note[300] = "";
  int state = FT_DONE;
  if(w.err == ECANCELED) { state = FT_CANCELLED; snprintf(err, sizeof(err), "Abgebrochen."); }
  else if(w.err == EPIPE) { state = FT_FAILED; snprintf(err, sizeof(err), "Die Verbindung zum Browser brach ab (oder er hat abgebrochen)."); }
  else if(w.err == ENODEV) { state = FT_FAILED; snprintf(err, sizeof(err), "Das Laufwerk wird ausgeworfen oder ist nicht mehr da."); }
  else if(w.err == EFBIG) {
    state = FT_FAILED;                                                       /* which entry grew is not known: only where the length ran out */
    snprintf(err, sizeof(err), "Seit dem Zählen ist in der Auswahl etwas dazugekommen oder größer geworden. Bitte noch einmal herunterladen.");
  } else if(ps5tm_smb_is_error(w.err)) { state = FT_FAILED; snprintf(err, sizeof(err), "%s", ps5tm_smb_words(w.err)); }
  else if(w.err) { state = FT_FAILED; snprintf(err, sizeof(err), "Der Download ließ sich nicht fertig machen."); }
  else {
    /* A file that could not be read is not one that "got shorter": its place in the TAR is zeros, and that is a warning, said first
       (review 22.12.2026). The parts are joined with " · ": both interfaces translate them one by one. */
#define FT_NOTE(...) do { size_t nl = strlen(note); if(nl) snprintf(note + nl, sizeof(note) - nl, " · "); \
                          nl = strlen(note); snprintf(note + nl, sizeof(note) - nl, __VA_ARGS__); } while(0)
    if(w.bad_files) FT_NOTE("Achtung: %d Dateien ließen sich nicht lesen; in der TAR-Datei stehen an ihrer Stelle Nullen.", w.bad_files);
    if(w.short_files) FT_NOTE("%d Dateien waren beim Laden kürzer als beim Zählen; der Rest ist mit Nullen gefüllt.", w.short_files);
    if(w.total > 0 && (w.files < s->files || w.folders < s->folders)) FT_NOTE("Seit dem Zählen fehlen Einträge; sie sind nicht in der Datei.");
#undef FT_NOTE
  }
  cut_utf8(err);
  PS5TM_INFO("files_tar_end", "Dateien: TAR-Download %.100s %s (%llu von %llu Bytes)%s%.150s", s->name,
             state == FT_DONE ? "fertig" : state == FT_CANCELLED ? "abgebrochen" : "gescheitert", (unsigned long long)w.total,
             (unsigned long long)s->size, err[0] ? ": " : "", err);
  ft_finish(s, state, err, note);
}

static void
ft_state(int fd, const char *id) {
  static const char *const names[] = { "free", "ready", "running", "done", "failed", "cancelled" };
  pthread_mutex_lock(&g_lock);
  ft_slot_t *s = ft_slot_find_locked(id);
  if(!s) {
    pthread_mutex_unlock(&g_lock);
    ps5tm_http_send_error(fd, 404, "expired", "Diesen Download gibt es nicht (mehr).");
    return;
  }
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "state", names[s->state]);
  char nj[FM_PATH * 2];
  name_for_json(nj, sizeof(nj), s->name);
  cJSON_AddStringToObject(o, "name", nj);
  cJSON_AddNumberToObject(o, "size", (double)s->size);
  cJSON_AddNumberToObject(o, "sent", (double)s->sent);
  cJSON_AddNumberToObject(o, "files", (double)s->files);
  cJSON_AddNumberToObject(o, "files_done", (double)s->files_done);
  name_for_json(nj, sizeof(nj), s->current);
  cJSON_AddStringToObject(o, "current", nj);
  cJSON_AddNumberToObject(o, "rate_bps", s->state == FT_RUNNING ? s->rate_bps : 0);
  cJSON_AddStringToObject(o, "error", s->error);
  cJSON_AddStringToObject(o, "note", s->note);
  pthread_mutex_unlock(&g_lock);
  send_obj(fd, 200, o);
}

static void
ft_cancel(int fd, const ps5tm_request_t *req) {
  cJSON *b = parse_body(req);
  const char *id = jstr(b, "id");
  pthread_mutex_lock(&g_lock);
  ft_slot_t *s = id ? ft_slot_find_locked(id) : NULL;
  int running = s && s->state == FT_RUNNING;
  if(running) __atomic_store_n(&s->cancel, 1, __ATOMIC_RELEASE);
  pthread_mutex_unlock(&g_lock);
  cJSON_Delete(b);
  if(!running) { ps5tm_http_send_error(fd, 409, "not_running", "Dieser Download läuft gerade nicht."); return; }
  ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
}

/* The app ends: every TAR file being sent stops. */
static void
ft_stop_all(void) {
  pthread_mutex_lock(&g_lock);
  for(int i = 0; i < FT_SLOTS; i++)
    if(g_tar[i].state == FT_RUNNING) __atomic_store_n(&g_tar[i].cancel, 1, __ATOMIC_RELEASE);
  pthread_mutex_unlock(&g_lock);
}
