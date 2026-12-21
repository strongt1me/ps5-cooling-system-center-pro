/* Network shares in the file manager (21.12.2026, wish of the user, after BFpilot): the connections and the places they make. The reading itself is
 * smbvol.c, behind the nodes of fm_ntfs.inc. A share is only ever read; what would change something there is refused here (smb_refused).
 *
 *   GET  /api/v1/files/places   ... {label:"NAS (SMB · Spiele)", path:"/smb/NAS", fs:"smb", writable:false, read_only_why}
 *   GET  /api/v1/files/network  -> {ok, connections:[{name, path, server, share, user, remember, has_password}], max}
 *   POST /api/v1/files/network  {action:"shares", server, user, password?, old?}                        -> {ok, server, share, shares:[...]}
 *                               {action:"save", old?, name?, server, share, user, password?, remember}  -> {ok, name, path}
 *                               {action:"remove", name}                                                 -> {ok}
 *
 * Without "password" the one of the connection `old` is used, but only for the server and user it was entered for. No answer ever holds a password.
 * "save" connects first: a connection that does not work is not kept. Errors: 502 "smb_login" (user or password) or "smb_failed", with the sentence.
 * Included by filemgr.c. */

/* 1 when p is on a network share: the answer has been sent (what: another sentence and code, for files that must be on the console first). */
static int
smb_refused(int fd, const char *p, const char *what) {
  if(!ps5tm_smb_path(p)) return 0;
  ps5tm_http_send_error(fd, what ? 409 : 403, what ? "smb_copy_first" : "smb_read_only", what ? what : FM_SMB_READONLY);
  return 1;
}

static ps5tm_smbconn_t *
fmnet_conns(unsigned *n) {
  ps5tm_smbconn_t *c = calloc(PS5TM_SMB_MAX, sizeof(*c));
  *n = c ? ps5tm_smb_conns(c, PS5TM_SMB_MAX) : 0;
  return c;
}

/* The shares among the places: from the saved list. No server is asked, the pages ask for the places every few seconds. */
static void
fmnet_places(cJSON *arr) {
  unsigned n;
  ps5tm_smbconn_t *c = fmnet_conns(&n);
  for(unsigned i = 0; i < n; i++) {
    char text[FM_NAME * 2], clean[FM_NAME * 2 + 8];
    cJSON *o = cJSON_CreateObject();
    snprintf(text, sizeof(text), "%s (SMB · %s)", c[i].name, c[i].share);
    name_for_json(clean, sizeof(clean), text);
    cJSON_AddStringToObject(o, "label", clean);
    snprintf(text, sizeof(text), "/smb/%s", c[i].name);
    cJSON_AddStringToObject(o, "path", text);
    cJSON_AddNumberToObject(o, "free_bytes", -1);
    cJSON_AddNumberToObject(o, "total_bytes", 0);
    cJSON_AddBoolToObject(o, "writable", 0);
    cJSON_AddBoolToObject(o, "ejectable", 0);
    cJSON_AddStringToObject(o, "fs", "smb");
    cJSON_AddStringToObject(o, "read_only_why", FM_SMB_READONLY);
    cJSON_AddItemToArray(arr, o);
  }
  free(c);
}

static void
fmnet_get(int fd) {
  unsigned n;
  ps5tm_smbconn_t *c = fmnet_conns(&n);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON *arr = cJSON_AddArrayToObject(o, "connections");
  for(unsigned i = 0; i < n; i++) {
    char path[FM_NAME];
    cJSON *x = cJSON_CreateObject();
    snprintf(path, sizeof(path), "/smb/%s", c[i].name);
    cJSON_AddStringToObject(x, "name", c[i].name);
    cJSON_AddStringToObject(x, "path", path);
    cJSON_AddStringToObject(x, "server", c[i].server);
    cJSON_AddStringToObject(x, "share", c[i].share);
    cJSON_AddStringToObject(x, "user", c[i].user);
    cJSON_AddBoolToObject(x, "remember", c[i].remember);
    cJSON_AddBoolToObject(x, "has_password", c[i].has_password);
    cJSON_AddItemToArray(arr, x);
  }
  cJSON_AddNumberToObject(o, "max", PS5TM_SMB_MAX);
  free(c);
  send_obj(fd, 200, o);
}

/* A text field of the body into out: missing is empty; too long or no UTF-8 is an error. */
static int
fmnet_text(const cJSON *b, const char *k, char *out, size_t n) {
  const char *v = jstr(b, k);
  out[0] = 0;
  if(!v) return 0;
  if(strlen(v) >= n || !bm_utf8_ok(v)) return -1;
  snprintf(out, n, "%s", v);
  return 0;
}

static int
fmnet_share_cb(void *ctx, const char *name) {
  char clean[FM_NAME + 8];
  if(!name_for_json(clean, sizeof(clean), name)) cJSON_AddItemToArray(ctx, cJSON_CreateString(clean));
  return 0;
}

static void
fmnet_failed(int fd, int e) {
  char msg[400];
  if(e == EEXIST) { ps5tm_http_send_error(fd, 409, "smb_name_taken", "Diesen Namen hat schon eine andere Netzwerkfreigabe."); return; }
  if(e == EINVAL) { ps5tm_http_send_error(fd, 400, "smb_bad_name", "Bitte einen Namen mit höchstens 40 Zeichen und ohne Schrägstrich eingeben."); return; }
  if(e == ENOSPC) { ps5tm_http_send_error(fd, 409, "smb_full", "Es sind höchstens 16 Netzwerkfreigaben möglich. Bitte erst eine entfernen."); return; }
  if(!ps5tm_smb_is_error(e)) snprintf(msg, sizeof(msg), "Die Netzwerkfreigabe ließ sich nicht speichern: %s", ntfs_words(e));
  ps5tm_http_send_error(fd, e == PS5TM_SMB_E_GONE ? 404 : ps5tm_smb_is_error(e) ? 502 : 500, fmn_code(e, "smb_failed"), ps5tm_smb_is_error(e) ? ntfs_words(e) : msg);
}

static void
fmnet_post(int fd, const ps5tm_request_t *req) {
  cJSON *b = parse_body(req);
  const char *act = jstr(b, "action");
  const int shares = act && !strcmp(act, "shares"), save = act && !strcmp(act, "save"), gone = act && !strcmp(act, "remove");
  char old[sizeof(((ps5tm_smbconn_t *)0)->name)] = "";
  ps5tm_smbconn_t *c = calloc(1, sizeof(*c));
  if(!c) { cJSON_Delete(b); ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher."); return; }
  int bad = !(shares || save || gone);
  bad |= fmnet_text(b, "old", old, sizeof(old)) | fmnet_text(b, "name", c->name, sizeof(c->name)) | fmnet_text(b, "server", c->server, sizeof(c->server)) |
         fmnet_text(b, "share", c->share, sizeof(c->share)) | fmnet_text(b, "user", c->user, sizeof(c->user)) | fmnet_text(b, "password", c->password, sizeof(c->password));
  cJSON *pw = cJSON_GetObjectItem(b, "password");
  c->has_password = cJSON_IsString(pw);
  if(c->has_password) memset(pw->valuestring, 0, strlen(pw->valuestring));
  c->remember = cJSON_IsTrue(cJSON_GetObjectItem(b, "remember"));
  cJSON_Delete(b);
  if(bad) ps5tm_http_send_error(fd, 400, "bad_request", "Ungültige Anfrage.");
  else if(gone) {
    const int e = ps5tm_smb_remove(c->name);
    if(e && e != ENOENT) fmnet_failed(fd, e);
    else {
      if(!e) PS5TM_INFO("files_network", "Dateien: Netzwerkfreigabe entfernt: %.120s", c->name);
      ps5tm_http_send_json(fd, 200, "{\"ok\":true}");
    }
  } else if(ps5tm_smb_tidy(c) != 0)
    ps5tm_http_send_error(fd, 400, "smb_bad_address", "Bitte die Adresse des PCs oder NAS eingeben, zum Beispiel 192.168.178.20.");
  else {
    if(!c->has_password) ps5tm_smb_fill_password(old, c);
    if(shares) {
      cJSON *o = cJSON_CreateObject(), *arr;
      cJSON_AddBoolToObject(o, "ok", 1);
      cJSON_AddStringToObject(o, "server", c->server);
      cJSON_AddStringToObject(o, "share", c->share);
      arr = cJSON_AddArrayToObject(o, "shares");
      const int e = ps5tm_smb_shares(c, fmnet_share_cb, arr);
      if(e) { cJSON_Delete(o); fmnet_failed(fd, e); }
      else send_obj(fd, 200, o);
    } else if(!c->share[0]) ps5tm_http_send_error(fd, 400, "smb_no_share", "Bitte eine Freigabe wählen oder eintragen.");
    else {
      const int e = ps5tm_smb_save(old, c);
      if(e) fmnet_failed(fd, e);
      else {
        char path[FM_NAME];
        cJSON *o = cJSON_CreateObject();
        PS5TM_INFO("files_network", "Dateien: Netzwerkfreigabe gespeichert: %.120s", c->name);
        snprintf(path, sizeof(path), "/smb/%s", c->name);
        cJSON_AddBoolToObject(o, "ok", 1);
        cJSON_AddStringToObject(o, "name", c->name);
        cJSON_AddStringToObject(o, "path", path);
        send_obj(fd, 200, o);
      }
    }
  }
  volatile char *w = c->password;
  for(size_t i = 0; i < sizeof(c->password); i++) w[i] = 0;
  free(c);
}
