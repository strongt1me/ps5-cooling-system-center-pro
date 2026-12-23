/* Archives in the file manager (21.12.2026, wish of the user, taken over from BFpilot): what is in a ZIP or 7z, and unpacking it. The formats
 * are read by archive.c; here is where the bytes come from and go to: the nodes of fm_ntfs.inc, so an archive may lie on an NTFS stick and be
 * unpacked onto one. Unpacking is a job of the file manager like a copy (one at a time, with bar and "Abbrechen").
 *
 *   GET  /api/v1/files/archive?path=[&dest=][&limit=]              -> what it holds, where it would go, the room there
 *   POST /api/v1/files/unpack {path, dest, conflict?, delete_after?} -> starts; 409 "exists" with "conflicts" as files/copy
 *
 * An archive in parts: "x.7z.001" ... and "x.zip.001" ... are one file cut into pieces, "x.z01" ... "x.zip" a ZIP in parts. Any part may be
 * chosen, all lie in one folder. Included by filemgr.c. */

#define FMU_PARTS     999u
#define FMU_OPEN      8                           /* parts held open at the same time (BCJ2 reads at four places) */
#define FMU_SHOW      2000                        /* entries in an answer */
#define FMU_NAMES     100                         /* taken names in an answer */
#define FMU_SCAN_MS   20000u                      /* looking for taken names: what is not reached the job finds itself */

typedef struct { char *vp; uint64_t size, id; dev_t dev; int64_t mtime; } fmu_part_t;
typedef struct { int part; uint64_t used; fmn_node_t n; fmn_rf_t f; } fmu_slot_t;
typedef struct {
  fmu_part_t *p;
  uint64_t   *start, size, clock;
  unsigned    n;
  fmu_slot_t  s[FMU_OPEN];
} fmu_src_t;

static int start_job(fm_args_t *a, uint64_t bytes_total, uint64_t files_total, char *err, size_t n);

/* ------------------------------------------------------------------ the archive and its parts */

static void
fmu_shut(fmu_src_t *s, int i) {
  if(s->s[i].part < 0) return;
  fmn_rclose(&s->s[i].f);
  fmn_unmake(&s->s[i].n);
  s->s[i].part = -1;
}

static void
fmu_free(fmu_src_t *s) {
  if(!s) return;
  for(int i = 0; i < FMU_OPEN; i++) fmu_shut(s, i);
  for(unsigned i = 0; i < s->n; i++) free(s->p[i].vp);
  free(s->p);
  free(s->start);
  free(s);
}

/* One more part: 0, or an errno (ENOENT: there is none of this name). */
static int
fmu_add(fmu_src_t *s, const char *vp) {
  fmn_node_t n;
  fmn_st_t st;
  int rc = fmn_make(vp, &n);
  if(rc) return rc;
  rc = fmn_stat(&n, &st);
  fmn_unmake(&n);
  if(rc) return rc;
  if(st.type != 'f') return EISDIR;
  if(s->n >= FMU_PARTS) return E2BIG;
  fmu_part_t *np = realloc(s->p, (s->n + 1) * sizeof(*np));
  if(np) s->p = np;
  uint64_t *ns = realloc(s->start, (s->n + 1) * sizeof(*ns));
  if(ns) s->start = ns;
  char *d = np && ns ? strdup(vp) : NULL;
  if(!d) return ENOMEM;
  s->p[s->n] = (fmu_part_t){ d, st.size, st.id, st.dev, st.mtime };
  s->start[s->n++] = s->size;
  s->size += st.size;
  return 0;
}

static int
fmu_same(const fmu_part_t *p, fmn_node_t *n) {
  fmn_st_t st;
  return fmn_stat(n, &st) == 0 && st.type == 'f' && st.size == p->size && st.id == p->id && st.dev == p->dev && st.mtime == p->mtime;
}

static fmu_slot_t *
fmu_slot(fmu_src_t *s, unsigned part) {
  int free_i = 0;
  for(int i = 0; i < FMU_OPEN; i++) {
    if(s->s[i].part == (int)part) { s->s[i].used = ++s->clock; return &s->s[i]; }
    if(s->s[free_i].part >= 0 && (s->s[i].part < 0 || s->s[i].used < s->s[free_i].used)) free_i = i;
  }
  fmu_slot_t *k = &s->s[free_i];
  fmu_shut(s, free_i);
  if(fmn_make(s->p[part].vp, &k->n) != 0) return NULL;
  if(!fmu_same(&s->p[part], &k->n) || fmn_ropen(&k->n, &k->f) != 0) { fmn_unmake(&k->n); return NULL; }     /* another file by now */
  k->part = (int)part;
  k->used = ++s->clock;
  return k;
}

static int
fmu_pread(void *ctx, void *buf, size_t n, uint64_t off) {
  fmu_src_t *s = ctx;
  uint8_t *b = buf;
  unsigned lo = 0, hi = s->n;
  while(hi - lo > 1) {
    const unsigned m = (lo + hi) / 2;
    if(s->start[m] <= off) lo = m;
    else hi = m;
  }
  while(n) {
    while(lo < s->n && off >= s->start[lo] + s->p[lo].size) lo++;
    if(lo >= s->n) return -1;
    fmu_slot_t *k = fmu_slot(s, lo);
    if(!k) return -1;
    const uint64_t at = off - s->start[lo], left = s->p[lo].size - at;
    const ssize_t r = fmn_read(&k->f, b, left < n ? (size_t)left : n, at);
    if(r <= 0) return -1;
    b += r;
    n -= (size_t)r;
    off += (uint64_t)r;
  }
  return 0;
}

static fmu_src_t *
fmu_src_new(void) {
  fmu_src_t *s = calloc(1, sizeof(*s));
  for(int i = 0; s && i < FMU_OPEN; i++) s->s[i].part = -1;
  return s;
}

/* The digits a name ends with after `lead` (".001": lead ".", 3 digits); where the lead begins, or NULL. */
static char *
fmu_tail(char *vp, const char *lead, unsigned min, unsigned max) {
  size_t n = strlen(vp), d = 0;
  while(d < n && isdigit((unsigned char)vp[n - 1 - d])) d++;
  const size_t l = strlen(lead);
  if(d < min || d > max || n < d + l + 1 || strncasecmp(vp + n - d - l, lead, l)) return NULL;
  return vp + n - d - l;
}

/* Opens the archive vp belongs to. 200 with *src and *arc, else a status with the sentence in err. */
static int
fmu_open(const char *vp, fmu_src_t **src, arc_t **arc, char *err, size_t en) {
  char base[FM_PATH], one[FM_PATH + 16];
  *src = NULL;
  *arc = NULL;
  snprintf(base, sizeof(base), "%s", vp);
  char *cut = fmu_tail(base, ".", 3, 3), *z = cut ? NULL : fmu_tail(base, ".z", 2, 3);
  const int pieces = cut != NULL;
  if(cut) *cut = 0;
  if(z) snprintf(z, sizeof(base) - (size_t)(z - base), ".zip");      /* part of a ZIP: its last part has the list */
  for(int split = 0; ; split = 1) {
    fmu_src_t *s = fmu_src_new();
    int rc = s ? 0 : ENOMEM;
    if(pieces) {
      for(unsigned i = 1; !rc && i <= FMU_PARTS; i++) {
        snprintf(one, sizeof(one), "%s.%03u", base, i);
        rc = fmu_add(s, one);
        if(rc == ENOENT && i > 1) { rc = 0; break; }
      }
    } else {
      const size_t bl = strlen(base);
      for(unsigned i = 1; !rc && split && bl > 4 && i <= FMU_PARTS; i++) {
        snprintf(one, sizeof(one), "%.*s.z%02u", (int)(bl - 4), base, i);
        rc = fmu_add(s, one);
        if(rc == ENOENT) { rc = 0; break; }
      }
      if(!rc) rc = fmu_add(s, base);
    }
    if(rc) {
      snprintf(err, en, "%s", rc == ENOENT ? (pieces ? "Der erste Teil des Archivs (.001) fehlt." : z ? "Der letzte Teil des Archivs (.zip) fehlt." : "Die Datei gibt es nicht (mehr).")
                              : rc == EISDIR ? "Das ist keine gewöhnliche Datei." : ntfs_words(rc));
      fmu_free(s);
      return rc == ENOENT ? 404 : rc == EISDIR ? 400 : 500;
    }
    const arc_io_t io = { fmu_pread, s, s->size, s->start, s->n };
    rc = arc_open(&io, arc, err, en);
    if(rc == 0) { *src = s; return 200; }
    fmu_free(s);
    if(rc == ARC_SPLIT && !split && !pieces) continue;
    if(rc == ARC_SPLIT) snprintf(err, en, "Ein Teil des Archivs fehlt. Alle Teile müssen im selben Ordner liegen.");
    return rc == ARC_FAULT ? 500 : 400;
  }
}

/* ------------------------------------------------------------------ the target */

/* The deepest folder of dest that exists goes to have; the rest would be made. 0 with the free room, or a status with the sentence in err. */
static int
fmu_dest(const char *dest, char *have, size_t hn, uint64_t *room, char *err, size_t en) {
  fmn_node_t n;
  fmn_st_t st;
  int rc = 0;
  snprintf(have, hn, "%s", dest);
  if(ps5tm_smb_path(dest)) { snprintf(err, en, "%s", net_read_only(dest)); return 403; }
  for(;;) {
    rc = fmn_make(have, &n);
    if(rc) break;
    rc = fmn_stat(&n, &st);
    if(!rc) break;
    const int ntfs = n.ntfs;
    fmn_unmake(&n);
    char *sl = strrchr(have, '/'), safe[FM_NAME];
    if((rc != ENOENT && rc != ENOTDIR) || !sl || !sl[1]) break;
    if(!name_ok(sl + 1) || (ntfs && (fmn_safe_name(safe, sizeof(safe), sl + 1) != 0 || strcmp(safe, sl + 1)))) {
      snprintf(err, en, "Der Zielordner enthält einen Namen, der dort nicht geht: „%.200s“.", sl + 1);
      return 400;
    }
    if(sl == have) sl[1] = 0;
    else *sl = 0;
  }
  if(rc) { snprintf(err, en, "%s", rc == ENODEV ? ntfs_words(rc) : "Ungültiger Zielordner."); return rc == ENODEV ? 404 : 400; }
  int http = 0;
  if(st.type != 'd') { http = 409; snprintf(err, en, "„%.300s“ ist kein Ordner. Bitte ein anderes Ziel wählen.", have); }
  else if(n.ntfs) http = fmn_writable_or(&n, err, en);
  else if(!dir_writable(have)) { http = 403; snprintf(err, en, "In diesen Ordner darf nichts entpackt werden (geschützt sind nur „/“, /dev, /proc und Verknüpfungen)."); }
  *room = 0;
  if(!http && fmn_free_space(&n, room) != 0) { http = 500; snprintf(err, en, "Der freie Platz im Ziel ließ sich nicht lesen."); }
  fmn_unmake(&n);
  return http;
}

/* An entry's name as the target can hold it. 0, or ENAMETOOLONG. */
static int
fmu_rel(int ntfs, const char *name, size_t dest_len, char *out, size_t on) {
  size_t w = 0;
  while(*name) {
    const size_t l = strcspn(name, "/");
    char part[FM_NAME], safe[FM_NAME];
    if(l >= sizeof(part)) return ENAMETOOLONG;
    memcpy(part, name, l);
    part[l] = 0;
    if(ntfs && fmn_safe_name(safe, sizeof(safe), part) != 0) return ENAMETOOLONG;
    const int k = snprintf(out + w, on - w, "%s%s", w ? "/" : "", ntfs ? safe : part);
    if(k < 0 || (size_t)k >= on - w) return ENAMETOOLONG;
    w += (size_t)k;
    name += l;
    if(*name == '/') name++;
  }
  return dest_len + 1 + w >= FM_PATH - 64 ? ENAMETOOLONG : 0;      /* what path_plain takes, so that the pages can reach it */
}

/* Do all names fit, and which are taken? need: the room it takes. 0, or a status with the sentence in err. */
static int
fmu_names(const arc_t *arc, const char *dest, int exists, int conflict, cJSON *taken, uint64_t *need, char *err, size_t en) {
  fmn_node_t t;
  int rc = fmn_make(dest, &t), http = 0;
  char *rel = malloc(FM_PATH);
  if(rc || !rel) { free(rel); if(!rc) fmn_unmake(&t); snprintf(err, en, "%s", rc ? ntfs_words(rc) : "Kein Speicher."); return rc == ENODEV ? 404 : 500; }
  const size_t was = t.len, dl = strlen(dest);
  const uint64_t until = ps5tm_mono_ms() + FMU_SCAN_MS;
  *need = arc_info(arc)->bytes;
  for(uint32_t i = 0; !http && i < arc_count(arc); i++) {
    const arc_entry_t *e = arc_entry(arc, i);
    if(e->type == 'o') continue;
    if(fmu_rel(t.ntfs, e->name, dl, rel, FM_PATH) != 0) { http = 400; snprintf(err, en, "Ein Name im Archiv ist für dieses Ziel zu lang: „%.200s“. Bitte einen kürzeren Zielordner wählen.", e->name); break; }
    if(!exists || e->type != 'f' || e->twin || ((i & 63) == 0 && ps5tm_mono_ms() > until)) { if(exists && ps5tm_mono_ms() > until) exists = 0; continue; }
    fmn_st_t st;
    if(fmn_push(&t, rel) != 0) continue;
    const int there = fmn_stat(&t, &st) == 0;
    fmn_pop(&t, was);
    if(!there) continue;
    if(conflict == FM_C_NONE) { cJSON_AddItemToArray(taken, cJSON_CreateString(rel)); if(cJSON_GetArraySize(taken) >= FMU_NAMES) exists = 0; }
    else if(conflict == FM_C_SKIP) *need -= e->size;
    else if(conflict == FM_C_REPLACE && t.ntfs) {
      http = 409;
      snprintf(err, en, "Auf einem NTFS-Laufwerk ersetzt die App nichts („%.200s“ gibt es dort schon). Bitte „Beide behalten“ oder „Überspringen“ wählen.", rel);
    } else if(conflict == FM_C_REPLACE && st.type != 'f') {
      http = 409;
      snprintf(err, en, "„%.200s“ ist im Ziel %s und lässt sich nicht durch %s ersetzen. Wähle „Beide behalten“ oder „Überspringen“.", rel,
               st.type == 'd' ? "ein Ordner" : "eine Datei oder Verknüpfung", "eine Datei");
    }
  }
  fmn_unmake(&t);
  free(rel);
  return http;
}

/* ------------------------------------------------------------------ the job */

typedef struct {
  const arc_t *arc;
  int          conflict;
  fmn_node_t   t;                                /* the target folder */
  size_t       tl;
  fmn_wf_t     w;
  fmn_st_t     dst;
  char         rel[FM_PATH], done_dir[FM_PATH];    /* the last folder known to be there */
  int          rc;                               /* why it stopped: an errno */
  char         err[600];                         /* or a sentence */
  unsigned     left, twins, others;
} fmu_job_t;

/* the folders of rel below the target, made where they are missing */
static int
fmu_mkdirs(fmu_job_t *j, const char *rel) {
  if(!strcmp(rel, j->done_dir)) return 0;
  char part[FM_PATH];
  for(size_t i = 0; ; i++) {
    if(rel[i] && rel[i] != '/') continue;
    memcpy(part, rel, i);
    part[i] = 0;
    fmn_st_t st;
    int rc = i ? fmn_push(&j->t, part) : 0;
    if(rc) return rc;
    if(i) {
      rc = fmn_stat(&j->t, &st);
      if(rc == ENOENT) { rc = fmn_mkdir(&j->t, (int64_t)time(NULL)); st.type = 'd'; }
      fmn_pop(&j->t, j->tl);
      if(!rc && st.type != 'd') {                /* also a link: nothing is written through one */
        snprintf(j->err, sizeof(j->err), "„%.300s“ ist im Ziel kein Ordner, im Archiv aber schon.", part);
        return ENOTDIR;
      }
      if(rc) return rc;
    }
    if(!rel[i]) break;
  }
  snprintf(j->done_dir, sizeof(j->done_dir), "%s", rel);
  return 0;
}

static int
fmu_begin(void *ctx, uint32_t i) {
  fmu_job_t *j = ctx;
  const arc_entry_t *e = arc_entry(j->arc, i);
  if(cancelled()) { j->rc = ECANCELED; return -1; }
  if(e->type == 'o') { j->others++; return 0; }
  j->rc = fmu_rel(j->t.ntfs, e->name, 0, j->rel, sizeof(j->rel));
  if(j->rc) return -1;
  job_current(j->rel);
  if(e->type == 'd') return (j->rc = fmu_mkdirs(j, j->rel)) != 0 ? -1 : 0;
  char *sl = strrchr(j->rel, '/');
  if(sl) {
    *sl = 0;
    j->rc = fmu_mkdirs(j, j->rel);
    *sl = '/';
    if(j->rc) return -1;
  }
  fmn_st_t st;
  int replace = 0;
  if((j->rc = fmn_push(&j->t, j->rel)) != 0) return -1;
  const int there = fmn_stat(&j->t, &st) == 0;
  /* A folder of the archive has this file's name. Where the folder comes later it is not there yet, and the file took the name: the
     folder could not be made then, and the job ended there (review 22.12.2026). So the file gets its number now. */
  const int aside = !there && (e->twin & ARC_TWIN_DIR);
  if(there || aside) {
    if(there && !e->twin && j->conflict == FM_C_SKIP) {
      fmn_pop(&j->t, j->tl);
      j->left++;
      pthread_mutex_lock(&g_lock);
      g_job.files_total--;
      g_job.bytes_total -= e->size;
      pthread_mutex_unlock(&g_lock);
      return 0;
    }
    if(aside || e->twin || j->conflict == FM_C_KEEP) {
      char *base = strrchr(j->t.p, '/') + 1, name[FM_NAME], dir_name_[FM_NAME];
      snprintf(dir_name_, sizeof(dir_name_), "%s", base);
      fmn_pop(&j->t, base - 1 == j->t.p ? 1 : (size_t)(base - 1 - j->t.p));
      if(fmn_free_name(&j->t, dir_name_, 0, name, sizeof(name)) != 0 || fmn_push(&j->t, name) != 0) {
        snprintf(j->err, sizeof(j->err), "Für „%.200s“ ließ sich im Ziel kein freier Name finden.", dir_name_);
        fmn_pop(&j->t, j->tl);
        j->rc = EEXIST;
        return -1;
      }
      if(e->twin) j->twins++;
    } else if(j->conflict == FM_C_REPLACE && !j->t.ntfs && st.type == 'f') replace = 1;
    else {
      snprintf(j->err, sizeof(j->err), "Im Ziel gibt es inzwischen schon „%.200s“. Nichts wurde überschrieben.", j->rel);
      fmn_pop(&j->t, j->tl);
      j->rc = EEXIST;
      return -1;
    }
  }
  j->rc = fmn_wcreate(&j->t, e->size, (int64_t)time(NULL), replace, &j->w);
  if(j->rc) { fmn_pop(&j->t, j->tl); return -1; }
  return 1;
}

static int
fmu_data(void *ctx, const uint8_t *p, size_t n) {
  fmu_job_t *j = ctx;
  j->rc = cancelled() ? ECANCELED : fmn_write(&j->w, p, n);
  if(!j->rc) job_add(n, 0);
  return j->rc;
}

static int
fmu_end(void *ctx, uint32_t i, int good) {
  fmu_job_t *j = ctx;
  (void)i;
  const int rc = fmn_wclose(&j->t, &j->w, good);
  if(good && rc) j->rc = rc;
  if(good && !rc) job_add(0, 1);
  fmn_pop(&j->t, j->tl);
  return good ? rc : 0;
}

static int
fmu_tick(void *ctx) {
  fmu_job_t *j = ctx;
  if(cancelled()) j->rc = ECANCELED;
  return j->rc;
}

/* Everything below a folder this job made goes again. */
static void
fmu_undo(const char *made) {
  fmn_node_t n;
  fmn_st_t st;
  char *vp = malloc(PATH_MAX);
  if(vp && fmn_make(made, &n) == 0) {
    snprintf(vp, PATH_MAX, "%s", made);
    if(fmn_stat(&n, &st) == 0) (void)fmn_delete(&n, vp, strlen(vp), st.dev, 0, 0);
    if(n.ntfs) (void)ntfs_sync(nh(&n));
    fmn_unmake(&n);
  }
  free(vp);
}

/* "Archiv danach löschen": all its parts, each only while it is still the file that was unpacked. 0, or an errno. */
static int
fmu_delete(const fmu_src_t *s) {
  int rc = 0;
  for(unsigned i = 0; !rc && i < s->n; i++) {
    fmn_node_t n;
    char why[300];
    if((rc = fmn_make(s->p[i].vp, &n)) != 0) break;
    if(!fmu_same(&s->p[i], &n)) rc = EAGAIN;
    else if(n.ntfs ? fmn_writable_or(&n, why, sizeof(why)) != 0 : !writable(s->p[i].vp)) rc = EROFS;
    else if(n.ntfs && ps5tm_ntfs_delete_begin(n.vol)) rc = EBUSY;
    else {
      rc = fmn_remove(&n, 'f');
      if(n.ntfs) { ps5tm_ntfs_delete_end(n.vol); if(!rc && ntfs_sync(nh(&n)) != 0) rc = EIO; }
    }
    fmn_unmake(&n);
  }
  return rc;
}

static void
run_unpack(fm_args_t *a) {
  job_state(FM_COPYING);
  char err[800] = "", have[FM_PATH], made[FM_PATH] = "", note[800] = "";
  uint64_t room = 0;
  fmu_src_t *src = NULL;
  arc_t *arc = NULL;
  fmu_job_t *j = calloc(1, sizeof(*j));
  int up = 0, stop = 0;                             /* up: j->t is made */
  if(!j) snprintf(err, sizeof(err), "Kein Speicher.");
  else if(fmu_open(a->src[0], &src, &arc, err, sizeof(err)) != 200) { /* the reason is in err */ }
  else if(arc_info(arc)->why[0]) snprintf(err, sizeof(err), "%s", arc_info(arc)->why);
  else if(fmu_dest(a->dest, have, sizeof(have), &room, err, sizeof(err)) == 0) {
    /* what the request counted is of the archive as it was then; "skip" alone makes it less than all of it (review 22.12.2026) */
    const arc_info_t *in = arc_info(arc);
    const uint64_t need = a->conflict == FM_C_SKIP && a->need <= in->bytes ? a->need : in->bytes;
    if(room < FM_SPACE_SPARE || room - FM_SPACE_SPARE < need)
      snprintf(err, sizeof(err), "Im Ziel ist nicht genug Platz: gebraucht %llu MB, frei %llu MB.", (unsigned long long)(need >> 20), (unsigned long long)(room >> 20));
    else {
      pthread_mutex_lock(&g_lock);
      g_job.files_total = in->files;
      g_job.bytes_total = in->bytes;
      pthread_mutex_unlock(&g_lock);
      j->arc = arc;
      j->conflict = a->conflict;
      int rc = 0;
      /* the target folder, level by level; the first one made here goes again with everything in it when this does not end well */
      for(size_t l = strlen(have); !rc && strcmp(have, a->dest);) {
        size_t k = !strcmp(have, "/") ? 1 : l + 1;
        while(a->dest[k] && a->dest[k] != '/') k++;
        snprintf(have, sizeof(have), "%.*s", (int)k, a->dest);
        l = k;
        fmn_node_t n;
        if((rc = fmn_make(have, &n)) != 0) break;
        rc = fmn_mkdir(&n, (int64_t)time(NULL));
        fmn_unmake(&n);
        if(!rc && !made[0]) snprintf(made, sizeof(made), "%s", have);
      }
      if(!rc && (rc = fmn_make(a->dest, &j->t)) == 0) {
        up = 1;
        j->tl = j->t.len;
        const arc_sink_t s = { fmu_begin, fmu_data, fmu_end, fmu_tick, j };
        const int r = arc_extract(arc, &s, err, sizeof(err));
        if(r > 0) {
          rc = j->rc ? j->rc : EIO;
          if(j->err[0]) snprintf(err, sizeof(err), "%s", j->err);
        }
        if(j->t.ntfs) { const int y = ntfs_sync(nh(&j->t)); if(!rc && !err[0] && y) rc = EIO; }
      }
      if(rc == ECANCELED) stop = 1;
      else if(rc && !err[0]) snprintf(err, sizeof(err), "Bei „%.300s“: %s", j->rel[0] ? j->rel : a->dest, ntfs_words(rc));
    }
  }
  if(up) fmn_unmake(&j->t);
  if((stop || err[0]) && made[0]) {
    job_current(made);
    fmu_undo(made);
  }
  if(stop) snprintf(note, sizeof(note), made[0] ? "Abgebrochen. Der angefangene Ordner wurde wieder entfernt; das Archiv ist unverändert."
                                                : "Abgebrochen. Was bis dahin entpackt war, liegt im Zielordner; das Archiv ist unverändert.");
  else if(err[0] && made[0]) snprintf(note, sizeof(note), "Der angefangene Ordner wurde wieder entfernt; das Archiv ist unverändert.");
  else if(err[0] && up) snprintf(note, sizeof(note), "Was bis dahin entpackt war, liegt im Zielordner; das Archiv ist unverändert.");
  const unsigned others = j ? j->others : 0, left = j ? j->left : 0, twins = j ? j->twins : 0;
  free(j);
  arc_close(arc);
  for(int i = 0; src && i < FMU_OPEN; i++) fmu_shut(src, i);          /* before the archive is deleted */
  if(stop || err[0]) {
    fmu_free(src);
    if(stop) PS5TM_INFO("files_unpack_cancelled", "Dateien: Entpacken abgebrochen: %.150s", a->src[0]);
    else PS5TM_WARN("files_unpack_failed", "Dateien: Entpacken: %.170s", err);
    job_finish(stop ? FM_CANCELLED : FM_FAILED, stop ? NULL : err, note);
    return;
  }
  /* joined with " · ": both interfaces translate the parts one by one */
#define FMU_NOTE(...) do { const size_t nl = strlen(note); snprintf(note + nl, sizeof(note) - nl, "%s", nl ? " · " : ""); \
                           const size_t n2 = strlen(note); snprintf(note + n2, sizeof(note) - n2, __VA_ARGS__); } while(0)
  if(others == 1) FMU_NOTE("Eine Verknüpfung im Archiv wurde ausgelassen.");
  else if(others) FMU_NOTE("%u Verknüpfungen im Archiv wurden ausgelassen.", others);
  if(left == 1) FMU_NOTE("Einen Eintrag gab es im Ziel schon; er blieb unverändert.");
  else if(left) FMU_NOTE("%u Einträge gab es im Ziel schon; sie blieben unverändert.", left);
  if(twins == 1) FMU_NOTE("Eine Datei heißt im Archiv wie eine andere; sie hat eine Nummer im Namen.");
  else if(twins) FMU_NOTE("%u Dateien heißen im Archiv wie eine andere; sie haben eine Nummer im Namen.", twins);
  if(a->del_after) {
    int rc;
    if(others || left) FMU_NOTE("Das Archiv wurde nicht gelöscht, weil nicht alles daraus entpackt wurde.");
    else if((rc = fmu_delete(src)) != 0)
      FMU_NOTE("Das Archiv ließ sich nicht löschen: %s", rc == EAGAIN ? "Es wurde inzwischen geändert." : ntfs_words(rc));
    else FMU_NOTE("Das Archiv wurde gelöscht.");
  }
#undef FMU_NOTE
  fmu_free(src);
  pthread_mutex_lock(&g_lock);
  g_job.items_done = 1;
  const uint64_t files = g_job.files_done, bytes = g_job.bytes_done;
  pthread_mutex_unlock(&g_lock);
  PS5TM_INFO("files_unpack_done", "Dateien: %llu Dateien entpackt nach %.100s (%llu MB).", (unsigned long long)files, a->dest, (unsigned long long)(bytes >> 20));
  job_finish(FM_DONE, NULL, note);
}

/* ------------------------------------------------------------------ requests */

static const arc_t *g_fmu_sort;                    /* qsort has no argument of its own: under g_fmu_sort_lock */
static pthread_mutex_t g_fmu_sort_lock = PTHREAD_MUTEX_INITIALIZER;

static int
fmu_cmp(const void *x, const void *y) {
  const uint32_t i = *(const uint32_t *)x, k = *(const uint32_t *)y;
  const unsigned char *a = (const unsigned char *)arc_entry(g_fmu_sort, i)->name, *b = (const unsigned char *)arc_entry(g_fmu_sort, k)->name;
  while(*a && *a == *b) { a++; b++; }
  const int ca = *a == '/' ? 1 : *a, cb = *b == '/' ? 1 : *b;          /* what is in a folder follows it directly */
  return ca != cb ? ca - cb : i < k ? -1 : i > k;
}

/* the name of the folder to unpack into: the archive's name without its endings */
static void
fmu_stem(const char *vp, char *out, size_t n) {
  static const char *const ends[] = { ".zip", ".7z", ".rar" };
  snprintf(out, n, "%s", base_name(vp));
  char *c = fmu_tail(out, ".", 3, 3);
  if(!c) c = fmu_tail(out, ".z", 2, 3);
  if(c) *c = 0;
  for(size_t i = 0; i < sizeof(ends) / sizeof(ends[0]); i++) {
    const size_t l = strlen(out), k = strlen(ends[i]);
    if(l > k && !strcasecmp(out + l - k, ends[i])) { out[l - k] = 0; break; }
  }
  size_t l = strlen(out);
  while(l && (out[l - 1] == ' ' || out[l - 1] == '.')) out[--l] = 0;
  if(!l) snprintf(out, n, "Archiv");
}

/* the one folder everything lies in, or "" */
static void
fmu_root(const arc_t *arc, char *out, size_t n) {
  out[0] = 0;
  for(uint32_t i = 0; i < arc_count(arc); i++) {
    const arc_entry_t *e = arc_entry(arc, i);
    const size_t l = strcspn(e->name, "/");
    if((!e->name[l] && e->type != 'd') || l >= n) { out[0] = 0; return; }
    if(!i) snprintf(out, n, "%.*s", (int)l, e->name);
    else if(strncmp(out, e->name, l) || out[l]) { out[0] = 0; return; }
  }
}

static void
handle_archive(int fd, const ps5tm_request_t *req) {
  char p[FM_PATH], dest[FM_PATH], have[FM_PATH], dir[FM_PATH], stem[FM_NAME], lim[16], err[600] = "", why[600] = "";
  if(query_value(req->query, "path", p, sizeof(p)) != 0 || !path_plain(p) || !strcmp(p, "/")) { ps5tm_http_send_error(fd, 400, "bad_path", "Ungültiger Pfad."); return; }
  if(smb_refused(fd, p, net_copy_first(p))) return;
  const int asked = query_value(req->query, "dest", dest, sizeof(dest)) == 0 && dest[0];
  if(asked && !path_plain(dest)) { ps5tm_http_send_error(fd, 400, "bad_path", "Ungültiger Zielordner."); return; }
  long limit = query_value(req->query, "limit", lim, sizeof(lim)) == 0 ? strtol(lim, NULL, 10) : FMU_SHOW;
  if(limit < 0 || limit > FMU_SHOW) limit = FMU_SHOW;
  fmu_src_t *src;
  arc_t *arc;
  int http = fmu_open(p, &src, &arc, err, sizeof(err));
  if(http != 200) { ps5tm_http_send_error(fd, http, http == 404 ? "not_found" : http == 400 ? "not_an_archive" : "archive_failed", err); return; }
  uint64_t room = 0;
  if(!asked) {                                      /* beside the archive; where nothing can be written, on the console */
    dir_name(p, dir, sizeof(dir));
    fmu_stem(p, stem, sizeof(stem));
    if(join(dir, stem, dest, sizeof(dest)) != 0 || !path_plain(dest) || fmu_dest(dest, have, sizeof(have), &room, why, sizeof(why)) != 0) join("/data", stem, dest, sizeof(dest));
    why[0] = 0;
  }
  if(ps5tm_usbeject_settling(dest)) snprintf(why, sizeof(why), "Das Laufwerk wird gerade ausgeworfen. Danach geht es wieder.");
  const int bad = why[0] || fmu_dest(dest, have, sizeof(have), &room, why, sizeof(why)) != 0;
  const arc_info_t *in = arc_info(arc);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "path", p);
  cJSON_AddStringToObject(o, "format", in->format);
  cJSON_AddNumberToObject(o, "parts", src->n);
  cJSON_AddNumberToObject(o, "files", in->files);
  cJSON_AddNumberToObject(o, "folders", in->folders);
  cJSON_AddNumberToObject(o, "links", in->others);
  cJSON_AddNumberToObject(o, "bytes", (double)in->bytes);
  cJSON_AddNumberToObject(o, "packed", (double)src->size);
  cJSON_AddBoolToObject(o, "can_unpack", !in->why[0]);
  cJSON_AddStringToObject(o, "why", in->why);
  char root[FM_NAME];
  fmu_root(arc, root, sizeof(root));
  cJSON_AddStringToObject(o, "root", root);
  cJSON_AddStringToObject(o, "dest", dest);
  cJSON_AddBoolToObject(o, "dest_exists", !bad && !strcmp(have, dest));
  cJSON_AddStringToObject(o, "dest_error", bad ? why : "");
  cJSON_AddNumberToObject(o, "free_bytes", (double)room);
  cJSON *arr = cJSON_AddArrayToObject(o, "entries");
  const uint32_t n = arc_count(arc);
  uint32_t *ix = limit && n ? malloc(sizeof(*ix) * n) : NULL;
  if(ix) {
    for(uint32_t i = 0; i < n; i++) ix[i] = i;
    pthread_mutex_lock(&g_fmu_sort_lock);
    g_fmu_sort = arc;
    qsort(ix, n, sizeof(*ix), fmu_cmp);
    pthread_mutex_unlock(&g_fmu_sort_lock);
    for(uint32_t i = 0; i < n && i < (uint32_t)limit; i++) {
      const arc_entry_t *e = arc_entry(arc, ix[i]);
      cJSON *x = cJSON_CreateObject();
      cJSON_AddStringToObject(x, "name", e->name);
      cJSON_AddStringToObject(x, "type", e->type == 'd' ? "dir" : e->type == 'f' ? "file" : "link");
      if(e->type == 'f') cJSON_AddNumberToObject(x, "size", (double)e->size);
      cJSON_AddItemToArray(arr, x);
    }
    free(ix);
  }
  cJSON_AddNumberToObject(o, "total", n);
  arc_close(arc);
  fmu_free(src);
  send_obj(fd, 200, o);
}

static void
handle_unpack(int fd, const ps5tm_request_t *req) {
  cJSON *b = parse_body(req);
  fm_args_t *a = calloc(1, sizeof(*a));
  char err[800] = "", have[FM_PATH];
  const char *p = jstr(b, "path"), *dest = jstr(b, "dest"), *choice = jstr(b, "conflict");
  int http = 0;
  if(!a || !(a->src = calloc(1, FM_PATH))) { http = 500; snprintf(err, sizeof(err), "Kein Speicher."); }
  else if(!p || !path_plain(p) || !strcmp(p, "/")) { http = 400; snprintf(err, sizeof(err), "Ungültiger Pfad."); }
  else if(ps5tm_smb_path(p)) { http = 409; snprintf(err, sizeof(err), "%s", net_copy_first(p)); }
  else if(!dest || !path_plain(dest) || !strcmp(dest, "/")) { http = 400; snprintf(err, sizeof(err), "Ungültiger Zielordner."); }
  else {
    snprintf(a->src[0], FM_PATH, "%s", p);
    snprintf(a->dest, sizeof(a->dest), "%s", dest);
    a->n = 1;
    snprintf(a->kind, sizeof(a->kind), "unpack");
    a->del_after = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(b, "delete_after"));
    if(choice && *choice) a->conflict = !strcmp(choice, "replace") ? FM_C_REPLACE : !strcmp(choice, "keep") ? FM_C_KEEP : !strcmp(choice, "skip") ? FM_C_SKIP : -1;
    if(a->conflict < 0) { http = 400; snprintf(err, sizeof(err), "Unbekannte Wahl für vorhandene Namen."); }
  }
  cJSON_Delete(b);
  if(!http && paths_settling(a, a->dest, err, sizeof(err))) http = 409;
  if(!http && ps5tm_filemgr_busy()) { http = 409; snprintf(err, sizeof(err), "Der Dateimanager ist gerade schon beschäftigt."); }
  fmu_src_t *src = NULL;
  arc_t *arc = NULL;
  uint64_t room = 0, bytes = 0, files = 0;
  cJSON *taken = cJSON_CreateArray();
  if(!http) { http = fmu_open(a->src[0], &src, &arc, err, sizeof(err)); if(http == 200) http = 0; }
  if(!http && arc_info(arc)->why[0]) { http = 400; snprintf(err, sizeof(err), "%s", arc_info(arc)->why); }
  if(!http) http = fmu_dest(a->dest, have, sizeof(have), &room, err, sizeof(err));
  if(!http && !ps5tm_ntfs_path(have)) {
    const int big = fat32_too_big(have, arc_info(arc)->largest);
    if(big) { http = 409; snprintf(err, sizeof(err), "%s", big == 1 ? FM_FAT32_WORDS : PS5TM_FS_UNSURE_WORDS); }
  }
  if(!http) http = fmu_names(arc, a->dest, !strcmp(have, a->dest), a->conflict, taken, &a->need, err, sizeof(err));
  const int exists = !http && cJSON_GetArraySize(taken) > 0;
  if(exists) { http = 409; snprintf(err, sizeof(err), "Im Ziel gibt es schon Einträge mit diesen Namen; nichts wurde überschrieben."); }
  if(!http && (room < FM_SPACE_SPARE || room - FM_SPACE_SPARE < a->need)) {
    http = 409;
    snprintf(err, sizeof(err), "Im Ziel ist nicht genug Platz: gebraucht %llu MB, frei %llu MB.", (unsigned long long)(a->need >> 20), (unsigned long long)(room >> 20));
  }
  if(!http) { bytes = arc_info(arc)->bytes; files = arc_info(arc)->files; }
  arc_close(arc);
  fmu_free(src);
  if(!http) http = start_job(a, bytes, files, err, sizeof(err));        /* 200: the job owns a now */
  if(http == 200) { cJSON_Delete(taken); ps5tm_http_send_json(fd, 200, "{\"ok\":true}"); return; }
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 0);
  cJSON_AddStringToObject(o, "code", exists ? "exists" : "refused");
  cJSON_AddStringToObject(o, "message", err);
  cJSON_AddItemToObject(o, "conflicts", taken);
  if(a) free(a->src);
  free(a);
  send_obj(fd, http, o);
}
