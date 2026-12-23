/* Network shares (SMB 2 and 3), read only: smbvol.h. The way libsmb2 is used here follows BFpilot 5.0's src/smb.c (MIT, credits in
 * THIRD_PARTY_NOTICES.md): its context registry under a lock, the limits for a folder, the list of shares over IPC$.
 *
 * Passwords: in memory, and in PS5TM_SMB_FILE only when the user ticked "Kennwort auf der Konsole merken" (the file is for its owner only,
 * but its text is plain; both pages say so). Never in the log, never in an answer. */
#include "smbvol.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include <smb2/smb2.h>
#include <smb2/libsmb2.h>
#include <smb2/libsmb2-raw.h>
#include <smb2/libsmb2-dcerpc.h>
#include <smb2/libsmb2-dcerpc-srvsvc.h>

#include "cJSON.h"
#include "davvol.h"
#include "ftpvol.h"
#include "ps5tm.h"

#ifndef PS5TM_SMB_FILE
#define PS5TM_SMB_FILE     PS5TM_DATA_DIR "/files-network.json"
#endif
#ifndef PS5TM_SMB_CONNECT_S
#define PS5TM_SMB_CONNECT_S 12           /* the address and the login */
#endif
#ifndef PS5TM_SMB_REPLY_S
#define PS5TM_SMB_REPLY_S   30           /* one answer: the disks of a NAS may have to start first */
#endif
#define SV_SESSIONS        8             /* at once, the kept ones included */
#define SV_IDLE            3             /* kept for the next request */
#define SV_IDLE_MS         45000
#define SV_ECHO_MS         4000          /* kept longer than this: asked whether the server is still there */
#define SV_DIR_ENTRIES     100002u       /* with "." and ".." */
#define SV_DIR_BYTES       (64u << 20)
#define SV_READ_MAX        (1u << 20)
#define SV_NAME_CHARS      40

struct ps5tm_smbses {
  struct smb2_context *c;                /* smb; else NULL */
  ps5tm_ftp_t         *ftp;              /* ftp; else NULL */
  ps5tm_dav_t         *dav;              /* dav; else NULL */
  char                 start[128];       /* ftp, dav: the folder the connection starts in */
  unsigned             rev;              /* the connection's revision it was made for */
  uint64_t             used_ms;
  int                  bad;              /* broken: never kept */
};

struct ps5tm_smbfile {
  ps5tm_smbses_t *s;
  struct smb2fh  *fh;
  ps5tm_ftpfile_t *ff;
  ps5tm_davfile_t *df;
};

typedef struct { ps5tm_smbconn_t c; unsigned rev; } sv_rec_t;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;       /* the connections and the kept sessions */
static sv_rec_t        g_rec[PS5TM_SMB_MAX];
static unsigned        g_n, g_rev;
static int             g_loaded;
static ps5tm_smbses_t *g_idle[SV_IDLE];
static pthread_mutex_t g_ctx_lock = PTHREAD_MUTEX_INITIALIZER;   /* libsmb2 lists its contexts in one global chain */
static unsigned        g_ctx_n;

static void
scrub(void *p, size_t n) {
  volatile unsigned char *b = p;
  while(n--) *b++ = 0;
}

/* ------------------------------------------------------------------ words */

int ps5tm_smb_is_error(int e) { return e >= PS5TM_SMB_E_FIRST && e < PS5TM_SMB_E_END; }

const char *
ps5tm_smb_words(int e) {
  switch(e) {
    case PS5TM_SMB_E_LOGIN:    return "Anmeldung abgelehnt: Benutzer oder Kennwort stimmt nicht.";
    case PS5TM_SMB_E_GUEST:    return "Der Server lässt keine Gäste zu. Bitte Benutzer und Kennwort eintragen.";
    case PS5TM_SMB_E_PASSWORD: return "Für diese Verbindung fehlt das Kennwort. Bitte noch einmal eingeben.";
    case PS5TM_SMB_E_ACCOUNT:  return "Der Server lässt dieses Benutzerkonto nicht zu (gesperrt, deaktiviert oder Kennwort abgelaufen).";
    case PS5TM_SMB_E_SERVER:   return "Der Server antwortet nicht. Ist er eingeschaltet, und stimmt die Adresse?";
    case PS5TM_SMB_E_NAME:     return "Dieser Name ist im Netzwerk nicht bekannt. Bitte die IP-Adresse eingeben.";
    case PS5TM_SMB_E_PROTO:    return "Der Server hat die Verbindung sofort beendet. Gebraucht wird SMB 2 oder 3; SMB 1 geht nicht.";
    case PS5TM_SMB_E_ODD:      return "Der Server hat die Verbindung mit einem unbekannten Fehler abgelehnt.";
    case PS5TM_SMB_E_SHARE:    return "Diese Freigabe gibt es auf dem Server nicht.";
    case PS5TM_SMB_E_DENIED:   return "Der Server erlaubt diesem Benutzer den Zugriff nicht.";
    case PS5TM_SMB_E_LOCKED:   return "Die Datei ist auf dem Server gerade von einem anderen Programm gesperrt.";
    case PS5TM_SMB_E_LOST:     return "Die Verbindung zum Server ist abgebrochen.";
    case PS5TM_SMB_E_BIG:      return "In diesem Ordner liegen zu viele Einträge (über 100.000).";
    case PS5TM_SMB_E_BUSY:     return "Zu viele Verbindungen gleichzeitig. Bitte gleich noch einmal.";
    case PS5TM_SMB_E_GONE:     return "Diese Verbindung gibt es nicht (mehr).";
    case PS5TM_SMB_E_START:    return "Den Startordner gibt es auf dem Server nicht.";
    case PS5TM_SMB_E_NOFTP:    return "Unter dieser Adresse antwortet kein FTP-Server.";
    case PS5TM_SMB_E_TLS:      return "Der Server verlangt eine verschlüsselte Verbindung (FTPS). Das kann die App nicht.";
    case PS5TM_SMB_E_DATA:     return "Die Anmeldung klappt, aber der Server öffnet keine Verbindung für Daten. Bitte seine Firewall prüfen (passiver Modus).";
    case PS5TM_SMB_E_NODAV:    return "Unter dieser Adresse antwortet kein WebDAV-Server. Stimmen Adresse und Startordner?";
    case PS5TM_SMB_E_HTTPS:    return "Der Server verlangt eine verschlüsselte Verbindung (https). Das kann die App nicht.";
    case PS5TM_SMB_E_AUTH:     return "Der Server verlangt eine Anmeldung, die die App nicht kann. Möglich sind Basic und Digest.";
    case PS5TM_SMB_E_SIZE:     return "Der Server liefert für diese Datei mehr Daten, als er angekündigt hat.";
    default:                   return "Netzwerkfehler.";
  }
}

/* What went wrong in session s: from the server's own status when it sent one, else from libsmb2's return value. A session whose connection
   is gone is marked, so that it is not kept. */
static int
sv_error(ps5tm_smbses_t *s, int rc) {
  const uint32_t nt = (uint32_t)smb2_get_nterror(s->c);
  switch(nt) {
    case SMB2_STATUS_SUCCESS: break;
    case SMB2_STATUS_LOGON_FAILURE:
    case SMB2_STATUS_WRONG_PASSWORD:
    case SMB2_STATUS_NO_SUCH_USER: return PS5TM_SMB_E_LOGIN;
    case SMB2_STATUS_ACCOUNT_RESTRICTION:
    case SMB2_STATUS_INVALID_LOGON_HOURS:
    case SMB2_STATUS_PASSWORD_EXPIRED:
    case SMB2_STATUS_PASSWORD_MUST_CHANGE:
    case SMB2_STATUS_ACCOUNT_DISABLED:
    case SMB2_STATUS_ACCOUNT_EXPIRED:
    case SMB2_STATUS_ACCOUNT_LOCKED_OUT:
    case SMB2_STATUS_LOGON_NOT_GRANTED:
    case SMB2_STATUS_LOGON_TYPE_NOT_GRANTED: return PS5TM_SMB_E_ACCOUNT;
    case SMB2_STATUS_BAD_NETWORK_NAME: return PS5TM_SMB_E_SHARE;
    case SMB2_STATUS_ACCESS_DENIED:
    case SMB2_STATUS_NETWORK_ACCESS_DENIED: return PS5TM_SMB_E_DENIED;
    case SMB2_STATUS_SHARING_VIOLATION:
    case SMB2_STATUS_FILE_LOCK_CONFLICT: return PS5TM_SMB_E_LOCKED;
    case SMB2_STATUS_FILE_IS_A_DIRECTORY: return EISDIR;
    case SMB2_STATUS_NOT_A_DIRECTORY: return ENOTDIR;
    case SMB2_STATUS_INSUFFICIENT_RESOURCES: s->bad = 1; return PS5TM_SMB_E_BIG;      /* our own limit (smb2_set_directory_limits) */
    case SMB2_STATUS_NETWORK_NAME_DELETED:
    case SMB2_STATUS_USER_SESSION_DELETED: s->bad = 1; return PS5TM_SMB_E_LOST;
    default: {
      const int e = nterror_to_errno(nt);
      if(e == ENOENT || e == ENOTDIR || e == EIO) return e;
      s->bad = 1;                                 /* an answer nobody expects here: the next request starts with a new connection */
      return e == ENETRESET || e == EPIPE || e == ETIMEDOUT ? PS5TM_SMB_E_LOST : EIO;
    }
  }
  /* smb2_lstat's chain of three requests keeps only the errno of the server's answer; a lost connection is EIO, ETIMEDOUT ... */
  if(rc == -ENOMEM || rc == -ENOENT || rc == -ENOTDIR) return -rc;
  if(rc == -EACCES || rc == -EPERM) return PS5TM_SMB_E_DENIED;
  if(rc == -ETXTBSY) return PS5TM_SMB_E_LOCKED;
  s->bad = 1;
  return PS5TM_SMB_E_LOST;
}

/* the status of an earlier request must not explain this one */
static void sv_fresh(ps5tm_smbses_t *s) { smb2_set_error(s->c, ""); }

/* ------------------------------------------------------------------ what people type */

static int
sv_text_ok(const char *s) {
  for(const unsigned char *c = (const unsigned char *)s; *c; c++)
    if(*c < 0x20 || *c == 0x7f) return 0;
  return 1;
}

static void
sv_trim(char *s) {
  size_t a = 0, n = strlen(s);
  while(s[a] == ' ') a++;
  while(n > a && s[n - 1] == ' ') n--;
  memmove(s, s + a, n - a);
  s[n - a] = 0;
}

/* "Spiele\\alt/", "//Spiele/alt" -> "/Spiele/alt"; "/" -> "". 0, or -1 for a path with "." or "..". */
static int
sv_start_folder(char *s, size_t n) {
  char out[sizeof(((ps5tm_smbconn_t *)0)->share) + 2];
  size_t l = 0;
  for(const char *p = s; *p;) {
    const size_t skip = strspn(p, "/"), part = strcspn(p + skip, "/");
    p += skip;
    if(!part) break;
    if((part == 1 && p[0] == '.') || (part == 2 && !strncmp(p, "..", 2)) || l + 1 + part >= n) return -1;
    out[l++] = '/';
    memcpy(out + l, p, part);
    l += part;
    p += part;
  }
  memcpy(s, out, l);
  s[l] = 0;
  return 0;
}

int
ps5tm_smb_tidy(ps5tm_smbconn_t *c) {
  const int dav = c->kind == PS5TM_NET_DAV, far = dav || c->kind == PS5TM_NET_FTP;
  char *s = c->server;
  sv_trim(s);
  sv_trim(c->share);
  sv_trim(c->user);
  sv_trim(c->name);
  for(char *p = s; *p; p++) if(*p == '\\') *p = '/';
  if(dav && !strncasecmp(s, "https://", 8)) return -3;
  const char *scheme = dav ? "http://" : far ? "ftp://" : "smb://";
  size_t skip = !strncasecmp(s, scheme, strlen(scheme)) ? strlen(scheme) : 0;
  while(s[skip] == '/') skip++;
  memmove(s, s + skip, strlen(s + skip) + 1);
  char *slash = strchr(s, '/');
  if(slash) {
    *slash++ = 0;
    if(!far) slash[strcspn(slash, "/")] = 0;
    if(dav) {                                     /* an address as a browser shows it, "http://nas/dav/Meine%20Filme" */
      if(ps5tm_dav_decode(slash) != 0) return -2;
      const size_t a = strlen(slash), b = strlen(c->share);
      if(a && b) {
        if(a + b + 2 > sizeof(c->share)) return -2;
        memmove(c->share + a + 1, c->share, b + 1);
        memcpy(c->share, slash, a);
        c->share[a] = '/';
      }
    }
    if(!c->share[0] && strlen(slash) < sizeof(c->share)) snprintf(c->share, sizeof(c->share), "%s", slash);
  }
  for(char *p = c->share; *p; p++) if(*p == '\\') *p = '/';
  if(far && sv_start_folder(c->share, sizeof(c->share)) != 0) return -2;
  skip = far ? 0 : strspn(c->share, "/");
  memmove(c->share, c->share + skip, strlen(c->share + skip) + 1);
  size_t n = strlen(c->share);
  while(n && c->share[n - 1] == '/') c->share[--n] = 0;
  if(!s[0] || (!far && strchr(c->share, '/')) || !sv_text_ok(c->share) || !sv_text_ok(c->user) || !sv_text_ok(c->password)) return -1;
  for(const char *p = s; *p; p++)
    if((unsigned char)*p <= ' ' || *p == 0x7f || strchr("\"'<>|?*#@%&;,=()", *p)) return -1;
  const char *port = s[0] == '[' ? strchr(s, ']') : s;
  if(!port) return -1;
  port = strchr(port, ':');
  if(port) {                                      /* one colon, a number after it */
    const size_t l = strspn(port + 1, "0123456789");
    const long v = strtol(port + 1, NULL, 10);
    if(!l || port[1 + l] || v < 1 || v > 65535) return -1;
  }
  return 0;
}

/* The name of a place is one part of a path: no slash, no "." or "..", at most 40 characters. */
static int
sv_name_ok(const char *s) {
  unsigned chars = 0;
  if(!s[0] || !strcmp(s, ".") || !strcmp(s, "..") || strpbrk(s, "/\\") || !sv_text_ok(s)) return 0;
  for(const char *c = s; *c; c++) chars += ((unsigned char)*c & 0xC0) != 0x80;
  return chars <= SV_NAME_CHARS;
}

/* ------------------------------------------------------------------ the saved connections */

static int
sv_find(const char *name, size_t len) {
  for(unsigned i = 0; i < g_n; i++)
    if(strlen(g_rec[i].c.name) == len && !strncasecmp(g_rec[i].c.name, name, len)) return (int)i;
  return -1;
}

static void
sv_get(const cJSON *o, const char *k, char *out, size_t n) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
  snprintf(out, n, "%s", cJSON_IsString(v) && strlen(v->valuestring) < n ? v->valuestring : "");
}

static void
sv_load_locked(void) {
  if(g_loaded) return;
  g_loaded = 1;
  g_n = 0;
  const int fd = open(PS5TM_SMB_FILE, O_RDONLY | O_NOFOLLOW);
  if(fd < 0) return;
  const size_t cap = 64 * 1024;
  char *buf = malloc(cap);
  size_t n = 0;
  while(buf && n + 1 < cap) {
    const ssize_t r = read(fd, buf + n, cap - 1 - n);
    if(r < 0 && errno == EINTR) continue;
    if(r <= 0) break;
    n += (size_t)r;
  }
  close(fd);
  if(!buf) return;
  buf[n] = 0;
  cJSON *root = cJSON_Parse(buf);
  scrub(buf, n);
  free(buf);
  const cJSON *e;
  cJSON_ArrayForEach(e, cJSON_GetObjectItemCaseSensitive(root, "connections")) {
    if(g_n >= PS5TM_SMB_MAX) break;
    ps5tm_smbconn_t *c = &g_rec[g_n].c;
    memset(c, 0, sizeof(*c));
    char kind[8];
    sv_get(e, "kind", kind, sizeof(kind));        /* not there: smb */
    c->kind = kind[0] ? ps5tm_net_kind_of(kind) : PS5TM_NET_SMB;
    if(c->kind < 0) continue;                     /* of a later version */
    sv_get(e, "name", c->name, sizeof(c->name));
    sv_get(e, "server", c->server, sizeof(c->server));
    sv_get(e, "share", c->share, sizeof(c->share));
    sv_get(e, "user", c->user, sizeof(c->user));
    c->remember = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(e, "remember"));
    cJSON *pw = cJSON_GetObjectItemCaseSensitive(e, "password");
    if(c->remember && cJSON_IsString(pw)) {
      sv_get(e, "password", c->password, sizeof(c->password));
      c->has_password = 1;
      scrub(pw->valuestring, strlen(pw->valuestring));
    }
    if(!c->user[0]) c->has_password = 1;
    if(ps5tm_smb_tidy(c) != 0 || (c->kind == PS5TM_NET_SMB && !c->share[0]) || !sv_name_ok(c->name) || sv_find(c->name, strlen(c->name)) >= 0) { scrub(c, sizeof(*c)); continue; }
    g_rec[g_n++].rev = ++g_rev;
  }
  cJSON_Delete(root);
}

static int
sv_write_locked(void) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "v", 1);
  cJSON *arr = cJSON_AddArrayToObject(root, "connections");
  for(unsigned i = 0; i < g_n; i++) {
    const ps5tm_smbconn_t *c = &g_rec[i].c;
    cJSON *o = cJSON_CreateObject();
    if(c->kind) cJSON_AddStringToObject(o, "kind", ps5tm_net_kind(c->kind));
    cJSON_AddStringToObject(o, "name", c->name);
    cJSON_AddStringToObject(o, "server", c->server);
    cJSON_AddStringToObject(o, "share", c->share);
    cJSON_AddStringToObject(o, "user", c->user);
    cJSON_AddBoolToObject(o, "remember", c->remember);
    if(c->remember && c->user[0]) cJSON_AddStringToObject(o, "password", c->password);
    cJSON_AddItemToArray(arr, o);
  }
  char *txt = cJSON_PrintUnformatted(root);
  cJSON *o;
  cJSON_ArrayForEach(o, arr) {
    cJSON *pw = cJSON_GetObjectItemCaseSensitive(o, "password");
    if(pw) scrub(pw->valuestring, strlen(pw->valuestring));
  }
  cJSON_Delete(root);
  if(!txt) return ENOMEM;
  const size_t len = strlen(txt);
  size_t off = 0;
  int eno = 0;
  unlink(PS5TM_SMB_FILE ".tmp");                  /* one left behind may have other rights */
  const int fd = open(PS5TM_SMB_FILE ".tmp", O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
  if(fd < 0) eno = errno ? errno : EIO;
  else {
    (void)fchmod(fd, 0600);
    while(!eno && off < len) {
      const ssize_t k = write(fd, txt + off, len - off);
      if(k < 0 && errno == EINTR) continue;
      if(k <= 0) eno = errno ? errno : EIO;
      else off += (size_t)k;
    }
    if(!eno && fsync(fd) != 0) eno = errno ? errno : EIO;
    if(close(fd) != 0 && !eno) eno = errno ? errno : EIO;
    if(!eno && rename(PS5TM_SMB_FILE ".tmp", PS5TM_SMB_FILE) != 0) eno = errno ? errno : EIO;
    if(eno) unlink(PS5TM_SMB_FILE ".tmp");
  }
  scrub(txt, len);
  free(txt);
  return eno;
}

unsigned
ps5tm_smb_conns(ps5tm_smbconn_t *out, unsigned max) {
  pthread_mutex_lock(&g_lock);
  sv_load_locked();
  unsigned n = 0;
  for(; n < g_n && n < max; n++) {
    out[n] = g_rec[n].c;
    scrub(out[n].password, sizeof(out[n].password));
  }
  pthread_mutex_unlock(&g_lock);
  return n;
}

void
ps5tm_smb_fill_password(const char *name, ps5tm_smbconn_t *c) {
  pthread_mutex_lock(&g_lock);
  sv_load_locked();
  const int i = name ? sv_find(name, strlen(name)) : -1;
  /* only for the server it was entered for: a changed address must not be sent another server's password */
  if(i >= 0 && g_rec[i].c.kind == c->kind && g_rec[i].c.has_password && !strcasecmp(g_rec[i].c.server, c->server) && !strcmp(g_rec[i].c.user, c->user)) {
    memcpy(c->password, g_rec[i].c.password, sizeof(c->password));
    c->has_password = 1;
  }
  pthread_mutex_unlock(&g_lock);
}

/* ------------------------------------------------------------------ sessions */

static void
sv_end(ps5tm_smbses_t *s) {
  if(!s) return;
  if(s->ftp || s->dav) {
    ps5tm_ftp_close(s->ftp);
    ps5tm_dav_close(s->dav);
    pthread_mutex_lock(&g_ctx_lock);
    g_ctx_n--;
    pthread_mutex_unlock(&g_ctx_lock);
    free(s);
    return;
  }
  if(!s->bad) {
    smb2_set_timeout(s->c, 2);
    (void)smb2_disconnect_share(s->c);
  }
  pthread_mutex_lock(&g_ctx_lock);
  smb2_destroy_context(s->c);
  g_ctx_n--;
  pthread_mutex_unlock(&g_ctx_lock);
  free(s);
}

/* While connecting, EIO is a refusal of the server: the words for a broken disk would be wrong. */
static int sv_no_disk(int e) { return e == EIO || e == ENOENT || e == ENOTDIR || e == EISDIR ? PS5TM_SMB_E_ODD : e; }

/* One attempt. password NULL: anonymous. */
static int
sv_try(const ps5tm_smbconn_t *c, const char *share, const char *user, const char *domain, const char *password, ps5tm_smbses_t **out) {
  ps5tm_smbses_t *s = calloc(1, sizeof(*s));
  if(!s) return ENOMEM;
  pthread_mutex_lock(&g_ctx_lock);
  const int full = g_ctx_n >= SV_SESSIONS;
  if(!full && (s->c = smb2_init_context()) != NULL) g_ctx_n++;
  pthread_mutex_unlock(&g_ctx_lock);
  if(!s->c) { free(s); return full ? PS5TM_SMB_E_BUSY : ENOMEM; }
  smb2_set_user(s->c, user);
  smb2_set_domain(s->c, domain);
  smb2_set_password(s->c, password);
  smb2_set_version(s->c, SMB2_VERSION_ANY);
  smb2_set_security_mode(s->c, SMB2_NEGOTIATE_SIGNING_ENABLED);     /* signed or encrypted when the server asks for it */
  smb2_set_directory_limits(s->c, SV_DIR_ENTRIES, SV_DIR_BYTES);
  smb2_set_timeout(s->c, PS5TM_SMB_CONNECT_S);
  sv_fresh(s);
  const int rc = smb2_connect_share(s->c, c->server, share, NULL);
  if(rc) {
    int e = PS5TM_SMB_E_SERVER;
    if(smb2_get_nterror(s->c)) e = sv_error(s, rc);
    else if(rc == -ENOMEM) e = ENOMEM;
    else if(strstr(smb2_get_error(s->c), "Signing required")) e = PS5TM_SMB_E_GUEST;      /* no name, no key: this server signs everything */
    else if(strstr(smb2_get_error(s->c), "Can not resolve")) e = PS5TM_SMB_E_NAME;
    else if(strstr(smb2_get_error(s->c), "remote side disconnected") || strstr(smb2_get_error(s->c), "Read from socket failed")) e = PS5TM_SMB_E_PROTO;
    s->bad = 1;
    sv_end(s);
    return sv_no_disk(e);
  }
  smb2_set_timeout(s->c, PS5TM_SMB_REPLY_S);
  s->used_ms = ps5tm_mono_ms();
  *out = s;
  return 0;
}

static int
sv_connect_far(const ps5tm_smbconn_t *c, ps5tm_smbses_t **out) {
  if(c->user[0] && !c->has_password) return PS5TM_SMB_E_PASSWORD;
  ps5tm_smbses_t *s = calloc(1, sizeof(*s));
  if(!s) return ENOMEM;
  pthread_mutex_lock(&g_ctx_lock);
  int e = g_ctx_n >= SV_SESSIONS ? PS5TM_SMB_E_BUSY : 0;
  if(!e) g_ctx_n++;
  pthread_mutex_unlock(&g_ctx_lock);
  if(!e && (e = c->kind == PS5TM_NET_DAV ? ps5tm_dav_open(c->server, c->user, c->password, &s->dav)
                                         : ps5tm_ftp_open(c->server, c->user, c->password, &s->ftp)) != 0) {
    pthread_mutex_lock(&g_ctx_lock);
    g_ctx_n--;
    pthread_mutex_unlock(&g_ctx_lock);
  }
  if(e) { free(s); return e; }
  snprintf(s->start, sizeof(s->start), "%s", c->share);
  s->used_ms = ps5tm_mono_ms();
  *out = s;
  return 0;
}

static int
sv_connect(const ps5tm_smbconn_t *c, const char *share, ps5tm_smbses_t **out) {
  if(c->kind != PS5TM_NET_SMB) return sv_connect_far(c, out);
  if(!c->user[0]) {
    /* as a guest: by name with an empty password (Samba's "map to guest", Windows' guest account), then without any name */
    int e = sv_try(c, share, "Guest", "", "", out);
    if(e == PS5TM_SMB_E_LOGIN || e == PS5TM_SMB_E_ACCOUNT || e == PS5TM_SMB_E_DENIED) {
      const int first = e;
      e = sv_try(c, share, "", "", NULL, out);
      if(e == PS5TM_SMB_E_LOGIN || e == PS5TM_SMB_E_ACCOUNT || e == PS5TM_SMB_E_DENIED || e == PS5TM_SMB_E_PROTO || e == PS5TM_SMB_E_GUEST ||
         e == PS5TM_SMB_E_ODD)                      /* Windows 11 answers the attempt without a name with a status of its own */
        e = first == PS5TM_SMB_E_DENIED ? first : PS5TM_SMB_E_GUEST;
    }
    return e;
  }
  if(!c->has_password) return PS5TM_SMB_E_PASSWORD;
  char dom[128] = "";
  const char *user = c->user, *sl = strchr(c->user, '\\');
  if(sl) { snprintf(dom, sizeof(dom), "%.*s", (int)(sl - c->user), c->user); user = sl + 1; }
  return sv_try(c, share, user, dom, c->password, out);
}

/* The kept sessions that are too old or whose connection was changed: closed. Called without g_lock. */
static void
sv_sweep(void) {
  ps5tm_smbses_t *old[SV_IDLE];
  unsigned n = 0;
  const uint64_t now = ps5tm_mono_ms();
  pthread_mutex_lock(&g_lock);
  for(unsigned i = 0; i < SV_IDLE; i++) {
    ps5tm_smbses_t *s = g_idle[i];
    if(!s) continue;
    int known = 0;
    for(unsigned k = 0; k < g_n; k++) known |= g_rec[k].rev == s->rev;
    if(known && now - s->used_ms < SV_IDLE_MS) continue;
    s->bad = 1;                                   /* long silent (rest mode?): not asked to say goodbye */
    old[n++] = s;
    g_idle[i] = NULL;
  }
  pthread_mutex_unlock(&g_lock);
  while(n) sv_end(old[--n]);
}

static const char *const g_kind[PS5TM_NET_KINDS] = { "smb", "ftp", "dav" };

const char *ps5tm_net_kind(int kind) { return kind >= 0 && kind < PS5TM_NET_KINDS ? g_kind[kind] : ""; }

int
ps5tm_net_kind_of(const char *s) {
  for(int i = 0; i < PS5TM_NET_KINDS; i++) if(!strcmp(s, g_kind[i])) return i;
  return -1;
}

int
ps5tm_net_path_kind(const char *p) {
  for(int i = 0; p && i < PS5TM_NET_KINDS; i++)
    if(p[0] == '/' && !strncmp(p + 1, g_kind[i], 3) && (p[4] == 0 || p[4] == '/')) return i;
  return -1;
}

int ps5tm_smb_path(const char *p) { return ps5tm_net_path_kind(p) >= 0; }

int
ps5tm_smb_open(const char *p, ps5tm_smbses_t **out, const char **rest) {
  *out = NULL;
  if(!ps5tm_smb_path(p) || !p[4] || !p[5]) return PS5TM_SMB_E_GONE;
  const char *name = p + 5;
  const size_t l = strcspn(name, "/");
  *rest = name[l] ? name + l : "/";
  sv_sweep();
  ps5tm_smbconn_t *c = malloc(sizeof(*c));
  if(!c) return ENOMEM;
  ps5tm_smbses_t *s = NULL;
  unsigned rev = 0;
  pthread_mutex_lock(&g_lock);
  sv_load_locked();
  int i = sv_find(name, l);
  if(i >= 0 && g_rec[i].c.kind != ps5tm_net_path_kind(p)) i = -1;
  if(i >= 0) {
    *c = g_rec[i].c;
    rev = g_rec[i].rev;
    for(unsigned k = 0; k < SV_IDLE && !s; k++)
      if(g_idle[k] && g_idle[k]->rev == rev) { s = g_idle[k]; g_idle[k] = NULL; }
  }
  pthread_mutex_unlock(&g_lock);
  int e = i < 0 ? PS5TM_SMB_E_GONE : 0;
  if(s && s->ftp && ps5tm_mono_ms() - s->used_ms > SV_ECHO_MS) {
    if(!ps5tm_ftp_alive(s->ftp)) { sv_end(s); s = NULL; }
  } else if(s && s->c && ps5tm_mono_ms() - s->used_ms > SV_ECHO_MS) {
    smb2_set_timeout(s->c, 3);
    if(smb2_echo(s->c) != 0) { s->bad = 1; sv_end(s); s = NULL; }
    else smb2_set_timeout(s->c, PS5TM_SMB_REPLY_S);
  }
  if(!e && !s) {
    e = sv_connect(c, c->share, &s);
    if(!e) s->rev = rev;
  }
  scrub(c, sizeof(*c));
  free(c);
  if(!e) *out = s;
  return e;
}

void
ps5tm_smb_close(ps5tm_smbses_t *s) {
  if(!s) return;
  s->used_ms = ps5tm_mono_ms();
  if((s->ftp && ps5tm_ftp_broken(s->ftp)) || (s->dav && ps5tm_dav_broken(s->dav))) s->bad = 1;
  if(!s->bad) {
    pthread_mutex_lock(&g_lock);
    int known = 0;
    for(unsigned k = 0; k < g_n; k++) known |= g_rec[k].rev == s->rev;
    for(unsigned k = 0; known && s && k < SV_IDLE; k++)
      if(!g_idle[k]) { g_idle[k] = s; s = NULL; }
    pthread_mutex_unlock(&g_lock);
  }
  sv_end(s);
}

/* ------------------------------------------------------------------ reading */

/* "/Ordner/Datei" as the protocol wants it: without the first slash. A name with a backslash or a colon (a stream of another file) is none a
   Windows server can have, and would mean something else there. */
static const char *
sv_inside(const char *path) {
  while(*path == '/') path++;
  return strpbrk(path, "\\:") ? NULL : path;
}

/* The same path on an FTP or WebDAV server, below the folder the connection starts in: to be freed, NULL: no memory. */
static char *
sv_far_path(const ps5tm_smbses_t *s, const char *path) {
  const size_t n = strlen(s->start) + strlen(path) + 2;
  char *p = malloc(n);
  while(path[0] == '/' && path[1] == '/') path++;
  if(p) snprintf(p, n, "%s%s", s->start, strcmp(path, "/") || !s->start[0] ? path : "");
  return p;
}

static void
sv_fill(ps5tm_smbstat_t *st, const struct smb2_stat_64 *x) {
  memset(st, 0, sizeof(*st));
  st->type = x->smb2_type == SMB2_TYPE_DIRECTORY ? 'd' : x->smb2_type == SMB2_TYPE_FILE ? 'f' : 'o';
  st->size = st->type == 'f' ? x->smb2_size : 0;
  st->mtime = (int64_t)x->smb2_mtime;
  st->id = x->smb2_ino;
}

int
ps5tm_smb_stat(ps5tm_smbses_t *s, const char *path, ps5tm_smbstat_t *st) {
  if(s->ftp || s->dav) {
    if(!strcmp(path, "/")) { memset(st, 0, sizeof(*st)); st->type = 'd'; return 0; }        /* listing it says whether it is there */
    char *fp = sv_far_path(s, path);
    const int e = !fp ? ENOMEM : s->dav ? ps5tm_dav_stat(s->dav, fp, st) : ps5tm_ftp_stat(s->ftp, fp, st);
    free(fp);
    return e;
  }
  const char *p = sv_inside(path);
  struct smb2_stat_64 x;
  if(!p) return ENOENT;
  if(s->bad) return PS5TM_SMB_E_LOST;
  memset(&x, 0, sizeof(x));
  sv_fresh(s);
  const int rc = smb2_lstat(s->c, p, &x);
  if(rc) return sv_error(s, rc);
  sv_fill(st, &x);
  if(!*p) st->type = 'd';
  return 0;
}

int
ps5tm_smb_list(ps5tm_smbses_t *s, const char *path, int (*cb)(void *ctx, const char *name, const ps5tm_smbstat_t *st), void *ctx) {
  if(s->ftp || s->dav) {
    char *fp = sv_far_path(s, path);
    const int e = !fp ? ENOMEM : s->dav ? ps5tm_dav_list(s->dav, fp, cb, ctx) : ps5tm_ftp_list(s->ftp, fp, cb, ctx);
    free(fp);
    if(e != ENOENT || strcmp(path, "/") != 0) return e;
    return s->dav && !s->start[0] ? PS5TM_SMB_E_NODAV : PS5TM_SMB_E_START;      /* a web server that knows no such page */
  }
  const char *p = sv_inside(path);
  if(!p) return ENOENT;
  if(s->bad) return PS5TM_SMB_E_LOST;
  sv_fresh(s);
  struct smb2dir *d = smb2_opendir(s->c, p);      /* reads the whole folder */
  if(!d) return sv_error(s, -EIO);
  int rc = 0;
  const struct smb2dirent *e;
  while(!rc && (e = smb2_readdir(s->c, d)) != NULL) {
    if(!e->name || !e->name[0] || !strcmp(e->name, ".") || !strcmp(e->name, "..") || strchr(e->name, '/')) continue;   /* a server may send anything */
    ps5tm_smbstat_t st;
    sv_fill(&st, &e->st);
    rc = cb(ctx, e->name, &st);
  }
  smb2_closedir(s->c, d);
  return rc;
}

int
ps5tm_smb_fopen(ps5tm_smbses_t *s, const char *path, ps5tm_smbfile_t **out, uint64_t *size) {
  if(s->ftp || s->dav) {
    char *fp = sv_far_path(s, path);
    ps5tm_smbfile_t *x = calloc(1, sizeof(*x));
    int e = !fp || !x ? ENOMEM : s->dav ? ps5tm_dav_fopen(s->dav, fp, &x->df, size) : ps5tm_ftp_fopen(s->ftp, fp, &x->ff, size);
    free(fp);
    if(e) { free(x); x = NULL; }
    else x->s = s;
    *out = x;
    return e;
  }
  const char *p = sv_inside(path);
  *out = NULL;
  if(!p) return ENOENT;
  if(!*p) return EISDIR;
  if(s->bad) return PS5TM_SMB_E_LOST;
  ps5tm_smbfile_t *f = calloc(1, sizeof(*f));
  if(!f) return ENOMEM;
  f->s = s;
  sv_fresh(s);
  f->fh = smb2_open(s->c, p, O_RDONLY);
  if(!f->fh) {
    const int e = sv_error(s, -EIO);
    free(f);
    return e;
  }
  struct smb2_stat_64 x;
  memset(&x, 0, sizeof(x));
  const int rc = smb2_fstat(s->c, f->fh, &x);
  const int e = rc ? sv_error(s, rc) : x.smb2_type != SMB2_TYPE_FILE ? EISDIR : 0;
  if(e) { ps5tm_smb_fclose(f); return e; }
  *size = x.smb2_size;
  *out = f;
  return 0;
}

ssize_t
ps5tm_smb_pread(ps5tm_smbfile_t *f, void *buf, size_t len, uint64_t off) {
  if(!len) return 0;
  if(f->s->bad) return -PS5TM_SMB_E_LOST;
  if(f->ff) return ps5tm_ftp_pread(f->ff, buf, len, off);
  if(f->df) return ps5tm_dav_pread(f->df, buf, len, off);
  sv_fresh(f->s);
  const int rc = smb2_pread(f->s->c, f->fh, buf, len > SV_READ_MAX ? SV_READ_MAX : (uint32_t)len, off);
  return rc >= 0 ? rc : -(ssize_t)sv_error(f->s, rc);
}

void
ps5tm_smb_fclose(ps5tm_smbfile_t *f) {
  if(!f) return;
  if(f->ff || f->df) { ps5tm_ftp_fclose(f->ff); ps5tm_dav_fclose(f->df); free(f); return; }
  /* on a broken connection the handle goes with the session */
  if(!f->s->bad && smb2_close(f->s->c, f->fh) != 0) f->s->bad = 1;
  free(f);
}

/* ------------------------------------------------------------------ shares, saving */

typedef struct { int done, rc; int (*cb)(void *, const char *); void *ctx; } sv_enum_t;

static void
sv_shares_cb(struct smb2_context *c, int status, void *data, void *priv) {
  sv_enum_t *r = priv;
  r->rc = status;
  r->done = 1;
  if(status || !data) return;
  struct srvsvc_NetrShareEnum_rep *rep = data;
  /* The count is a number the server wrote, and the array is as long as the library decoded it (max_count): a server that names more
     entries than it sent had the loop read past the end, and one that sent none a null pointer (review 22.12.2026). */
  const struct srvsvc_SHARE_INFO_1_carray *a = rep->ses.ShareInfo.Level1.Buffer;
  uint32_t n = rep->ses.ShareInfo.Level1.EntriesRead;
  if(!a || !a->share_info_1) n = 0;
  else if(n > a->max_count) n = a->max_count;
  for(uint32_t i = 0; !r->rc && i < n && i < 1024; i++) {
    const struct srvsvc_SHARE_INFO_1 *sh = a->share_info_1 + i;
    const char *nm = sh->netname.utf8;
    if((sh->type & 3) != SHARE_TYPE_DISKTREE || !nm || !nm[0] || nm[strlen(nm) - 1] == '$' || strpbrk(nm, "/\\") || !sv_text_ok(nm)) continue;
    r->rc = r->cb(r->ctx, nm);
  }
  smb2_free_data(c, data);
}

int
ps5tm_smb_shares(const ps5tm_smbconn_t *c, int (*cb)(void *ctx, const char *name), void *ctx) {
  ps5tm_smbses_t *s = NULL;
  int e = sv_connect(c, "IPC$", &s);
  if(e) return e;
  sv_enum_t r = { 0, 0, cb, ctx };
  sv_fresh(s);
  int rc = smb2_share_enum_async(s->c, SHARE_INFO_1, sv_shares_cb, &r);
  const uint64_t until = ps5tm_mono_ms() + PS5TM_SMB_CONNECT_S * 1000u;
  while(!rc && !r.done) {
    struct pollfd pf = { smb2_get_fd(s->c), (short)smb2_which_events(s->c), 0 };
    if(ps5tm_mono_ms() > until) rc = -ETIMEDOUT;
    else if(poll(&pf, 1, 200) < 0 && errno != EINTR) rc = -EIO;
    else if(pf.revents && smb2_service(s->c, pf.revents) < 0) rc = -EIO;
  }
  if(!rc) rc = r.rc;
  if(rc < 0) { e = sv_no_disk(sv_error(s, rc)); s->bad = 1; }
  else e = rc;
  sv_end(s);                                      /* here, while r is still there for its callback */
  return e;
}

/* s cut to at most chars characters and bytes bytes, between two characters. */
static void
sv_cut(char *s, unsigned chars, size_t bytes) {
  unsigned k = 0;
  for(char *c = s; *c; c++) {
    if(((unsigned char)*c & 0xC0) == 0x80) continue;
    if(k++ == chars || (size_t)(c - s) + 4 > bytes) { *c = 0; return; }
  }
}

/* The host without port and domain as a name ("192.168.1.20" stays whole). At most as long as a name may be (sv_name_ok): a longer one
   was saved, shown, and dropped as unreadable at the next start (review 22.12.2026). */
static void
sv_default_name(int kind, const char *server, char *out, size_t n) {
  char h[256];
  snprintf(h, sizeof(h), "%s", server[0] == '[' ? server + 1 : server);
  h[strcspn(h, server[0] == '[' ? "]" : ":")] = 0;
  const size_t digits = strspn(h, "0123456789.");
  if(h[digits] && server[0] != '[') h[strcspn(h, ".")] = 0;
  if(!sv_name_ok(h)) snprintf(h, sizeof(h), "%s", kind == PS5TM_NET_DAV ? "WebDAV" : kind == PS5TM_NET_FTP ? "FTP" : "Freigabe");
  sv_cut(h, SV_NAME_CHARS, n - 1);
  snprintf(out, n, "%s", h);
  if(sv_find(out, strlen(out)) < 0) return;
  sv_cut(h, SV_NAME_CHARS - (unsigned)strlen(" (99)"), n - 1 - strlen(" (99)"));
  for(unsigned k = 2; sv_find(out, strlen(out)) >= 0 && k < 100; k++) snprintf(out, n, "%s (%u)", h, k);
}

static int sv_any(void *ctx, const char *name, const ps5tm_smbstat_t *st) { (void)ctx; (void)name; (void)st; return -1; }

int
ps5tm_smb_save(const char *old, ps5tm_smbconn_t *c) {
  if(c->kind == PS5TM_NET_SMB && !c->share[0]) return PS5TM_SMB_E_SHARE;
  if(c->name[0] && !sv_name_ok(c->name)) return EINVAL;
  if(!c->user[0]) { scrub(c->password, sizeof(c->password)); c->remember = 0; c->has_password = 1; }
  ps5tm_smbses_t *s = NULL;
  int e = sv_connect(c, c->share, &s);
  if(e) return e;
  ps5tm_smbstat_t st;
  e = s->ftp || s->dav ? ps5tm_smb_list(s, "/", sv_any, NULL) : ps5tm_smb_stat(s, "/", &st);
  if(e == -1) e = 0;
  /* the login alone does not say that this user may look inside */
  sv_end(s);
  if(e) return sv_no_disk(e);
  pthread_mutex_lock(&g_lock);
  sv_load_locked();
  const int at = old && old[0] ? sv_find(old, strlen(old)) : -1;
  if(!c->name[0]) {
    if(at >= 0) snprintf(c->name, sizeof(c->name), "%s", g_rec[at].c.name);
    else sv_default_name(c->kind, c->server, c->name, sizeof(c->name));
  }
  const int twin = sv_find(c->name, strlen(c->name));
  if(old && old[0] && at < 0) e = PS5TM_SMB_E_GONE;
  else if(twin >= 0 && twin != at) e = EEXIST;
  else if(at < 0 && g_n >= PS5TM_SMB_MAX) e = ENOSPC;
  else {
    const unsigned i = at >= 0 ? (unsigned)at : g_n;
    sv_rec_t *was = malloc(sizeof(*was));
    if(!was) e = ENOMEM;
    else {
      *was = g_rec[i];
      g_rec[i].c = *c;
      g_rec[i].rev = ++g_rev;
      if(at < 0) g_n++;
      e = sv_write_locked();
      if(e) { g_rec[i] = *was; if(at < 0) g_n--; }
      scrub(was, sizeof(*was));
      free(was);
    }
  }
  pthread_mutex_unlock(&g_lock);
  sv_sweep();
  return e;
}

int
ps5tm_smb_remove(const char *name) {
  pthread_mutex_lock(&g_lock);
  sv_load_locked();
  const int i = sv_find(name, strlen(name));
  int e = i < 0 ? ENOENT : 0;
  sv_rec_t *was = e ? NULL : malloc(sizeof(g_rec));
  if(!e && !was) e = ENOMEM;
  if(!e) {
    const unsigned n = g_n;
    memcpy(was, g_rec, sizeof(g_rec));
    memmove(&g_rec[i], &g_rec[i + 1], sizeof(g_rec[0]) * (g_n - (unsigned)i - 1));
    scrub(&g_rec[--g_n], sizeof(g_rec[0]));
    e = sv_write_locked();
    if(e) { memcpy(g_rec, was, sizeof(g_rec)); g_n = n; }
    scrub(was, sizeof(g_rec));
  }
  free(was);
  pthread_mutex_unlock(&g_lock);
  sv_sweep();
  return e;
}

#ifdef PS5TM_HOST_TEST
/* the host test's restart of the app: what is in memory goes, the file stays */
void ps5tm_smb_test_restart(void);
void
ps5tm_smb_test_restart(void) {
  pthread_mutex_lock(&g_lock);
  scrub(g_rec, sizeof(g_rec));
  g_n = 0;
  g_loaded = 0;
  pthread_mutex_unlock(&g_lock);
  sv_sweep();
}
#endif
