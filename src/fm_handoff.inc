/* A folder and its selection handed from the Vollbild-App to a phone or PC (20.12.2026): the TV cannot save a download, so the Vollbild-App shows a
 * QR code that opens the file manager of the web interface in that folder, with the entries selected.
 *
 *   POST /api/v1/files/handoff {path, names[]}   keeps them for FH_KEEP_MS under a short key: {ok, key, url, svg (the QR code of url)}
 *   GET  /api/v1/files/handoff?key=              {ok, path, names[]}; 404 when it is not (or no longer) there
 *
 * The address in the code is the app's own (as /api/v1/qr) with "#fm=<key>" behind it: only the key travels, not the path, so the code stays small
 * (qr.c takes up to 106 bytes) whatever the folder is called. Nothing is read from a drive here: the page opens the folder as any other. */

#define FH_SLOTS   8
#define FH_KEEP_MS (30u * 60u * 1000u)
#define FH_NAMES   FM_SEL_MAX

typedef struct {
  char     key[11];
  char     path[FM_PATH];
  char    *names;                                 /* the names as a JSON array, as they came */
  uint64_t at_ms;
} fh_slot_t;

static fh_slot_t g_hand[FH_SLOTS];

static void
fh_put(int fd, const ps5tm_request_t *req) {
  cJSON *b = parse_body(req);
  const char *p = jstr(b, "path");
  const cJSON *arr = b ? cJSON_GetObjectItem(b, "names") : NULL;
  int bad = !p || !path_plain(p) || strlen(p) >= FM_PATH || (arr && !cJSON_IsArray(arr)) || (arr && cJSON_GetArraySize(arr) > FH_NAMES);
  const cJSON *it;
  if(!bad && arr) cJSON_ArrayForEach(it, arr) if(!cJSON_IsString(it) || !name_ok(it->valuestring)) bad = 1;
  if(bad) {
    cJSON_Delete(b);
    ps5tm_http_send_error(fd, 400, "bad_request", "Ungültiger Ordner oder Name.");
    return;
  }
  char *names = arr ? cJSON_PrintUnformatted(arr) : strdup("[]");
  char base[96], url[160];
  if(ps5tm_web_url(base, sizeof(base)) != 0) {
    cJSON_Delete(b);
    free(names);
    ps5tm_http_send_error(fd, 404, "no_address", "Die Konsole hat gerade keine Netzwerkadresse.");
    return;
  }
  char tok[33];
  make_token(tok);
  char key[11];
  snprintf(key, sizeof(key), "%.10s", tok);
  snprintf(url, sizeof(url), "%s#fm=%s", base, key);
  char *svg = malloc(8192);
  if(!names || !svg || ps5tm_qr_svg(url, svg, 8192) != 0) {
    cJSON_Delete(b);
    free(names);
    free(svg);
    ps5tm_http_send_error(fd, 500, "qr_failed", "Der QR-Code ließ sich nicht erzeugen.");
    return;
  }
  pthread_mutex_lock(&g_lock);
  fh_slot_t *slot = &g_hand[0];
  for(int i = 1; i < FH_SLOTS; i++)
    if(g_hand[i].at_ms < slot->at_ms) slot = &g_hand[i];                      /* the oldest goes (or one never used) */
  free(slot->names);
  snprintf(slot->key, sizeof(slot->key), "%s", key);
  snprintf(slot->path, sizeof(slot->path), "%s", p);
  slot->names = names;
  slot->at_ms = ps5tm_mono_ms();
  pthread_mutex_unlock(&g_lock);
  cJSON_Delete(b);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddBoolToObject(o, "ok", 1);
  cJSON_AddStringToObject(o, "key", key);
  cJSON_AddStringToObject(o, "url", url);
  cJSON_AddStringToObject(o, "svg", svg);
  free(svg);
  send_obj(fd, 200, o);
}

static void
fh_get(int fd, const ps5tm_request_t *req) {
  char key[16];
  if(query_value(req->query, "key", key, sizeof(key)) != 0 || strlen(key) != 10) {
    ps5tm_http_send_error(fd, 400, "bad_key", "Ungültiger Schlüssel.");
    return;
  }
  cJSON *o = NULL;
  const uint64_t now = ps5tm_mono_ms();
  pthread_mutex_lock(&g_lock);
  for(int i = 0; i < FH_SLOTS; i++) {
    const fh_slot_t *s = &g_hand[i];
    if(!s->names || strcmp(s->key, key) || now - s->at_ms > FH_KEEP_MS) continue;
    o = cJSON_CreateObject();
    cJSON_AddBoolToObject(o, "ok", 1);
    cJSON_AddStringToObject(o, "path", s->path);
    cJSON *names = cJSON_Parse(s->names);
    cJSON_AddItemToObject(o, "names", names ? names : cJSON_CreateArray());
    break;
  }
  pthread_mutex_unlock(&g_lock);
  if(!o) { ps5tm_http_send_error(fd, 404, "expired", "Dieser QR-Code gilt nicht mehr. Bitte in der Vollbild-App einen neuen zeigen lassen."); return; }
  send_obj(fd, 200, o);
}
