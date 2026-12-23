/* What a file of the file manager is for (21.12.2026, wish of the user, taken over from BFpilot): start a payload or keep it with the others,
 * look at a package and hand it to the installer, open an image of an NTFS drive. The work is done where it is done for the other pages
 * (payloads.c, pkgscan.c and pkginstall.c, ntfsvol.c); here only the path is checked.
 *
 *   POST /api/v1/files/payload  {path, action: "start"|"add", replace?}  -> {ok, bytes, output?, replaced?}
 *   POST /api/v1/files/package  {path}                                   -> {ok, id, has_icon}: the id for /api/v1/packages/...
 *   POST /api/v1/files/image    {path, action: "open"|"close"}           -> {ok, path}: open: the image's place ("/ntfs7")
 *
 * All three are entered as reads (with_count), so an eject waits for them and they are refused beside one. A file on an NTFS stick (or in an
 * image) is no file of the console: the loader and the installer cannot read it there. Included by filemgr.c. */

/* The path of the request with its links resolved, split into folder and name. 0, or the answer has been sent. */
static int
open_file_path(int fd, const cJSON *b, char *real, size_t rn, char *dir, size_t dn, const char **name, const char *ntfs_msg) {
  const char *p = jstr(b, "path");
  if(!p || !path_plain(p) || !strcmp(p, "/")) { ps5tm_http_send_error(fd, 400, "bad_path", "Ungültiger Pfad."); return -1; }
  if(smb_refused(fd, p, net_copy_first(p))) return -1;
  if(ps5tm_ntfs_path(p)) { ps5tm_http_send_error(fd, 409, "ntfs_copy_first", ntfs_msg); return -1; }
  struct stat st;
  if(real_path(p, real, rn) != 0) { ps5tm_http_send_error(fd, 400, "bad_path", "Der Pfad ist zu lang."); return -1; }
  if(lstat(real, &st) != 0) {
    /* "is not there (any more)" only where that is the reason: a drive that does not answer said the same before (review 22.12.2026) */
    const int e = errno;
    if(e == ENOENT || e == ENOTDIR || e == ENAMETOOLONG || e == ELOOP) { ps5tm_http_send_error(fd, 404, "not_found", "Die Datei gibt es nicht (mehr)."); return -1; }
    char m[64 + PS5TM_IO_TEXT_MAX];                /* the longest sentence for a drive that dropped off fits */
    snprintf(m, sizeof(m), "Die Datei lässt sich nicht lesen: %s", io_words(e));
    ps5tm_http_send_error(fd, 500, "read_failed", m);
    return -1;
  }
  if(!S_ISREG(st.st_mode)) { ps5tm_http_send_error(fd, 400, "not_a_file", "Das ist keine gewöhnliche Datei."); return -1; }
  char *slash = strrchr(real, '/');
  if(dir) snprintf(dir, dn, "%.*s", slash == real ? 1 : (int)(slash - real), real);
  if(name) *name = slash + 1;
  return 0;
}

static void
handle_payload(int fd, const ps5tm_request_t *req) {
  cJSON *b = parse_body(req);
  const char *act = jstr(b, "action"), *name = NULL;
  const int start = act && !strcmp(act, "start"), replace = b && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(b, "replace"));
  char real[FM_PATH + 64], dir[FM_PATH + 64];
  int bad = 0;
  if(!act || (!start && strcmp(act, "add"))) { ps5tm_http_send_error(fd, 400, "bad_action", "Starten oder hinzufügen?"); bad = 1; }
  else bad = open_file_path(fd, b, real, sizeof(real), dir, sizeof(dir), &name,
                            "Von einem NTFS-Laufwerk oder aus einem Abbild geht das nicht direkt. Bitte die Datei zuerst auf die Konsole kopieren.");
  cJSON_Delete(b);
  if(bad) return;
  ps5tm_payload_result_t r;
  int st = start ? ps5tm_payload_start_file(dir, name, &r) : ps5tm_payload_copy_file(dir, name, replace, &r);
  if(st != 200) { ps5tm_http_send_error(fd, st, r.code, r.msg); return; }
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddNumberToObject(o, "bytes", (double)r.bytes);
  if(start && r.reply[0]) cJSON_AddStringToObject(o, "output", r.reply);
  if(!start) cJSON_AddBoolToObject(o, "replaced", r.replaced != 0);
  send_obj(fd, 200, o);
}

static void
handle_package(int fd, const ps5tm_request_t *req) {
  cJSON *b = parse_body(req);
  char real[FM_PATH + 64], id[17], err[64 + PS5TM_IO_TEXT_MAX] = "";
  int bad = open_file_path(fd, b, real, sizeof(real), NULL, 0, NULL,
                           "Von einem NTFS-Laufwerk oder aus einem Abbild geht das nicht direkt. Bitte die Datei zuerst auf die Konsole kopieren.");
  cJSON_Delete(b);
  if(bad) return;
  int http = ps5tm_pkgscan_add(real, id, err, sizeof(err));
  if(http) { ps5tm_http_send_error(fd, http, http == 400 ? "not_a_package" : http == 404 ? "not_found" : http == 500 ? "read_failed" : "packages_busy", err); return; }
  ps5tm_pkg_t *p = malloc(sizeof(*p));
  int icon = p && ps5tm_pkgscan_find(id, p) == 0 && p->icon_size > 0;
  free(p);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "id", id);
  cJSON_AddBoolToObject(o, "has_icon", icon);
  send_obj(fd, 200, o);
}

static void
handle_image(int fd, const ps5tm_request_t *req) {
  cJSON *b = parse_body(req);
  const char *act = jstr(b, "action"), *p = jstr(b, "path");
  char msg[64 + PS5TM_IO_TEXT_MAX] = "", name[8] = "", real[FM_PATH + 64];
  int http;
  if(act && !strcmp(act, "close")) {
    if(p && ps5tm_ntfs_path(p) && p[6] == 0) snprintf(name, sizeof(name), "%s", p + 1);
    cJSON_Delete(b);
    if(!name[0]) { ps5tm_http_send_error(fd, 400, "bad_path", "Das ist kein geöffnetes Abbild."); return; }
    char mount[16];
    snprintf(mount, sizeof(mount), "/%s", name);
    ps5tm_filemgr_search_stop(mount);              /* a search in it ends first (it holds the image) */
    http = ps5tm_ntfs_image_close(name, msg, sizeof(msg));
  } else if(act && !strcmp(act, "open")) {
    int bad = open_file_path(fd, b, real, sizeof(real), NULL, 0, NULL, "Ein Abbild auf einem NTFS-Laufwerk oder in einem Abbild lässt sich nicht öffnen. Bitte die Datei zuerst auf die Konsole kopieren.");
    cJSON_Delete(b);
    if(bad) return;
    int gate = ps5tm_drive_enter(real);            /* as every opening of a file on a drive: once open, the file itself holds an eject back */
    if(!gate) { ps5tm_http_send_error(fd, 409, "drive_ejecting", "Das Laufwerk wird gerade ausgeworfen. Danach geht es wieder."); return; }
    http = ps5tm_ntfs_image_open(real, name, msg, sizeof(msg));
    ps5tm_drive_leave(gate);
  } else {
    cJSON_Delete(b);
    ps5tm_http_send_error(fd, 400, "bad_action", "Öffnen oder schließen?");
    return;
  }
  if(http) { ps5tm_http_send_error(fd, http, http == 404 ? "not_found" : http == 409 ? "busy" : http == 500 ? "read_failed" : "image_failed", msg); return; }
  char path[16];
  snprintf(path, sizeof(path), "/%s", name);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "path", path);
  send_obj(fd, 200, o);
}
