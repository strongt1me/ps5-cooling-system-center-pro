/* ShadowMountPlus's own interface, where it has one.
 *
 * Version 1.7beta2 on the test console (29.09.2026) answers on port 10101:
 * POST /api/v1/<route> with a JSON body, and every answer carries
 * "status": 0 on success. Used here:
 *
 *   /version              capabilities: list_games, move_game_source,
 *                         unpack_game_image, storage_job_status, ...
 *   /games                every title it manages — "path" is the real image
 *                         file or folder, "runtime_path" where an image is
 *                         mounted (/mnt/shadowmnt/...), "source_type" folder
 *                         or image, "image_type" exfatfs, ufs (.ffpkg), pfs
 *                         (.ffpfs) or pfsc (.ffpfsc), "mounted"
 *   /games/move           {title_id, destination_dir}: a storage job
 *   /games/unpack         {title_id, destination_dir, delete_source}: an
 *                         image unpacked into a folder, as a storage job
 *   /games/storage/status the one job it runs at a time
 *   /games/storage/cancel {job_id}
 *
 * The app only asks. Moving and unpacking are done by ShadowMountPlus itself,
 * so that its own bookkeeping — which title lives where, what is mounted —
 * stays right; a move behind its back would leave a registration pointing at
 * nothing for minutes. Without ShadowMountPlus none of this is offered.
 *
 * A plain local HTTP/1.1 client: one connection per call, Connection: close,
 * a body of either Content-Length or chunked encoding, short timeouts. */

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include "ps5tm.h"
#include "smpmount.h"
#include "smphold.h"
#include "vercmp.h"
#include "third_party/cJSON.h"

#define SMP_PORT        10101
#define SMP_MAX_BODY    (2u * 1024 * 1024)
#define SMP_GAMES_TTL   10000
#define SMP_DOWN_TTL    30000          /* not asked again before this */

static pthread_mutex_t   g_lock = PTHREAD_MUTEX_INITIALIZER;
static ps5tm_smp_game_t *g_games;
static int               g_count = -1; /* -1: not reachable at last ask */
static uint64_t          g_games_ms;
static char              g_version[32];
static char              g_caps[512];  /* ",cap1,cap2," */
/* 1: the last ask of /version on 127.0.0.1:10101 was answered by Kraken Mount, not by ShadowMountPlus. Kraken Mount v0.4.1 and later answer a part of
   ShadowMountPlus's API on that address (for apps that only know ShadowMountPlus); a copy started by the app has that moved away (patch_kraken.py,
   kraken.c), a copy started otherwise has not. Its games are not ShadowMountPlus's, and it knows none of the routes the app sends there (eject,
   mount, move ...), so the app takes ShadowMountPlus as not reachable and sends it nothing (26.11.2026). */
static int               g_not_smp;
static uint64_t          g_port_seen_ms;        /* when an ask last got an answer on the port and so found out who holds it (g_not_smp) */


/* Waits for fd until events or the deadline; 1 ready, 0 timeout, -1 error. */
static int
wait_fd(int fd, short events, uint64_t deadline) {
  for(;;) {
    uint64_t now = ps5tm_mono_ms();
    if(now >= deadline) return 0;
    struct pollfd p = { fd, events, 0 };
    int r = poll(&p, 1, (int)(deadline - now));
    if(r > 0) return (p.revents & (events | POLLHUP)) ? 1 : -1;
    if(r == 0) return 0;
    if(errno != EINTR) return -1;
  }
}

/* The body of a chunked answer, decoded in place. Returns its length, or -1. */
static long
dechunk(char *body, size_t len) {
  size_t in = 0, out = 0;
  for(;;) {
    char *end = NULL;
    unsigned long n = strtoul(body + in, &end, 16);
    if(!end || end == body + in) return -1;
    char *crlf = strstr(end, "\r\n");
    if(!crlf) return -1;
    in = (size_t)(crlf - body) + 2;
    if(n == 0) return (long)out;
    /* Compared as len - in, never in + n: a size like fffffffffffffffe wraps
       the sum and sails past the check into a memmove of a negative length. */
    if(in > len || n > len - in) return -1;
    memmove(body + out, body + in, n);
    out += n;
    in  += n + 2;                           /* the chunk's own CRLF */
    if(in > len) return -1;
  }
}

/* POSTs body to /api/v1<route> and returns the parsed answer, or NULL. */
static cJSON *
post(const char *route, const char *body, int timeout_ms) {
  uint64_t deadline = ps5tm_mono_ms() + (uint64_t)timeout_ms;
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if(fd < 0) return NULL;
  int fl = fcntl(fd, F_GETFL, 0);
  fcntl(fd, F_SETFL, fl | O_NONBLOCK);

  struct sockaddr_in sa;
  memset(&sa, 0, sizeof(sa));
  sa.sin_family      = AF_INET;
  sa.sin_port        = htons(SMP_PORT);
  sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if(connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0 && errno != EINPROGRESS) {
    close(fd);
    return NULL;
  }
  int soerr = 0;
  socklen_t sl = sizeof(soerr);
  if(wait_fd(fd, POLLOUT, deadline) != 1 ||
     getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl) != 0 || soerr != 0) {
    close(fd);
    return NULL;
  }

  size_t blen = body ? strlen(body) : 0;
  char   head[256];
  int hn = snprintf(head, sizeof(head),
                    "POST /api/v1%s HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n"
                    "Content-Type: application/json\r\nContent-Length: %zu\r\n"
                    "Connection: close\r\n\r\n", route, SMP_PORT, blen);
  if(hn <= 0 || (size_t)hn >= sizeof(head)) { close(fd); return NULL; }

  const char *parts[2] = { head, body ? body : "" };
  size_t      lens[2]  = { (size_t)hn, blen };
  for(int i = 0; i < 2; i++) {
    size_t off = 0;
    while(off < lens[i]) {
      ssize_t w = send(fd, parts[i] + off, lens[i] - off, 0);
      if(w > 0) { off += (size_t)w; continue; }
      if(w < 0 && (errno == EAGAIN || errno == EINTR) &&
         wait_fd(fd, POLLOUT, deadline) == 1)
        continue;
      close(fd);
      return NULL;
    }
  }

  size_t cap = 16384, got = 0;
  char  *buf = malloc(cap + 1);
  if(!buf) { close(fd); return NULL; }
  for(;;) {
    if(got == cap) {
      if(cap >= SMP_MAX_BODY) break;
      char *nb = realloc(buf, cap * 2 + 1);
      if(!nb) break;
      buf = nb;
      cap *= 2;
    }
    ssize_t r = recv(fd, buf + got, cap - got, 0);
    if(r > 0) { got += (size_t)r; continue; }
    if(r == 0) break;
    if((errno == EAGAIN || errno == EINTR) && wait_fd(fd, POLLIN, deadline) == 1)
      continue;
    break;
  }
  close(fd);
  buf[got] = 0;

  cJSON *json = NULL;
  char  *sep  = strstr(buf, "\r\n\r\n");
  if(sep && !strncmp(buf, "HTTP/1.", 7)) {
    *sep = 0;
    char  *payload = sep + 4;
    size_t plen    = got - (size_t)(payload - buf);
    int chunked = 0;
    for(char *h = strstr(buf, "\r\n"); h; h = strstr(h + 2, "\r\n")) {
      if(!strncasecmp(h + 2, "Transfer-Encoding:", 18) && strstr(h + 2, "chunked"))
        chunked = 1;
    }
    long n = chunked ? dechunk(payload, plen) : (long)plen;
    if(n >= 0) json = cJSON_ParseWithLength(payload, (size_t)n);
  }
  free(buf);
  return json;
}

static int
status_ok(const cJSON *j) {
  const cJSON *s = j ? cJSON_GetObjectItem(j, "status") : NULL;
  return cJSON_IsNumber(s) && s->valueint == 0;
}

/* An answer of /version from Kraken Mount ("kraken_mount_version") rather than from ShadowMountPlus ("shadowmount_version"). */
static int
answer_is_kraken(const cJSON *ver) {
  return ver && cJSON_GetObjectItem(ver, "kraken_mount_version") != NULL && cJSON_GetObjectItem(ver, "shadowmount_version") == NULL;
}

static int
copy_str(const cJSON *j, const char *key, char *out, size_t out_len) {
  const cJSON *v = cJSON_GetObjectItem(j, key);
  int len = snprintf(out, out_len, "%s", cJSON_IsString(v) ? v->valuestring : "");
  return len >= 0 && (size_t)len < out_len;          /* 0: cut short */
}

/* The list and the version, at most every SMP_GAMES_TTL; after a failed ask
   not again for SMP_DOWN_TTL, so a console without ShadowMountPlus pays one
   refused connection now and then. Called with g_lock held, and returns with it
   held; the asking itself runs WITHOUT the lock (up to 5.5 s when ShadowMountPlus
   is slow, and every other caller waited that long; review 19.10.2026). One ask at
   a time: a caller that comes meanwhile waits for its answer instead of asking too. */
static int            g_refreshing;
static pthread_cond_t g_refresh_cv = PTHREAD_COND_INITIALIZER;

static int g_asked;                             /* the list was asked for at least once; a forget does not reset it */

static void
refresh_locked(void) {
  while(g_refreshing) pthread_cond_wait(&g_refresh_cv, &g_lock);
  uint64_t now = ps5tm_mono_ms();
  uint64_t ttl = g_count < 0 ? SMP_DOWN_TTL : SMP_GAMES_TTL;
  if(g_games_ms && now - g_games_ms < ttl) return;
  /* While a drive is being ejected (and for the settling time after it) the list is not asked for again: ShadowMountPlus answers it with a stat() of every
     game's source, and some of them lie on the drive that the console is cutting off (21.11.2026). What was known stays. */
  if(g_asked && ps5tm_usbeject_active()) return;                /* g_asked, not g_games_ms: a forget (ps5tm_smp_forget) must not open the way (F6) */
  g_games_ms = now;
  g_asked = 1;
  g_refreshing = 1;
  pthread_mutex_unlock(&g_lock);

  char version[sizeof(g_version)] = "", caps[sizeof(g_caps)] = ",";
  ps5tm_smp_game_t *games_out = NULL;
  int count = -1;

  cJSON *ver = post("/version", "{}", 1500);
  const int kraken = answer_is_kraken(ver), answered = ver != NULL;
  if(status_ok(ver) && !kraken) {
    copy_str(ver, "shadowmount_version", version, sizeof(version));
    const cJSON *capl = cJSON_GetObjectItem(ver, "capabilities");
    const cJSON *c;
    cJSON_ArrayForEach(c, capl) {
      if(!cJSON_IsString(c)) continue;
      size_t used = strlen(caps);
      snprintf(caps + used, sizeof(caps) - used, "%s,", c->valuestring);
    }
    cJSON *list = post("/games", "{\"include_size\":false}", 4000);
    const cJSON *games = status_ok(list) ? cJSON_GetObjectItem(list, "games") : NULL;
    /* as long as the answer (review 08.12.2026, K-5: cut at 256, a title behind that one counted as not managed: a hold was let go, a
       repair wrote into a mounted image); only a list beyond the bound is cut, and that is said once */
    int n = cJSON_IsArray(games) ? cJSON_GetArraySize(games) : 0;
    if(n > PS5TM_SMP_MAX_GAMES) {
      static int said;
      if(!said) PS5TM_WARN("smp_games_cut", "ShadowMountPlus nennt %d Spiele; die App nimmt nur die ersten %d.", n, PS5TM_SMP_MAX_GAMES);
      said = 1;
      n = PS5TM_SMP_MAX_GAMES;
    }
    if(cJSON_IsArray(games) && (games_out = calloc(n > 0 ? (size_t)n : 1, sizeof(ps5tm_smp_game_t)))) {
      int k = 0;
      const cJSON *g;
      cJSON_ArrayForEach(g, games) {
        if(k >= n) break;
        ps5tm_smp_game_t *e = &games_out[k];
        memset(e, 0, sizeof(*e));
        copy_str(g, "title_id", e->title_id, sizeof(e->title_id));
        /* A path that does not fit is left out: cut short it would name another folder, and the app copies,
           moves and deletes by these paths. */
        int fits = copy_str(g, "path", e->path, sizeof(e->path));
        fits &= copy_str(g, "runtime_path", e->runtime_path, sizeof(e->runtime_path));
        copy_str(g, "source_type", e->source_type, sizeof(e->source_type));
        copy_str(g, "image_type", e->image_type, sizeof(e->image_type));
        e->mounted   = cJSON_IsTrue(cJSON_GetObjectItem(g, "mounted"));
        e->available = cJSON_IsTrue(cJSON_GetObjectItem(g, "source_available"));
        copy_str(g, "fakelib_mode", e->fakelib_mode, sizeof(e->fakelib_mode));       /* 1.7beta5: the mode it resolved */
        const cJSON *fe = cJSON_GetObjectItem(g, "fakelib_effective_enabled");
        e->fakelib_effective = cJSON_IsBool(fe) ? cJSON_IsTrue(fe) : -1;
        /* Only absolute paths without a way up: they are shown, copied from and
           handed back to ShadowMountPlus. */
        if(!fits || !e->title_id[0] || e->path[0] != '/' || ps5tm_path_has_dotdot(e->path))
          continue;
        k++;
      }
      count = k;
    }
    cJSON_Delete(list);
  }
  cJSON_Delete(ver);

  pthread_mutex_lock(&g_lock);
  if(count >= 0) {
    free(g_games);
    g_games = games_out;
    snprintf(g_version, sizeof(g_version), "%s", version);
    snprintf(g_caps, sizeof(g_caps), "%s", caps);
  } else {
    free(games_out);
    g_version[0] = 0;
    g_caps[0] = 0;
  }
  g_count = count;
  /* No answer (nothing listens, or Kraken Mount is busy with a scan) says nothing about who holds the port: what was seen stays, so a busy Kraken Mount
     does not open the way for requests (ps5tm_smp_call asks again first) and a port nobody answers on is not logged as "ShadowMountPlus is back"
     (Slim, 03.12.2026). */
  if(answered) {
    if(kraken != g_not_smp)                     /* said once when it changes, under the lock: no other ask runs now */
      PS5TM_WARN("smp_port_kraken", kraken ? "Auf 127.0.0.1:10101 antwortet Kraken Mount statt ShadowMountPlus. Die App schickt dorthin keine Aufträge für ShadowMountPlus."
                                           : "Auf 127.0.0.1:10101 antwortet wieder ShadowMountPlus.");
    g_not_smp = kraken;
    g_port_seen_ms = ps5tm_mono_ms();
  }
  g_refreshing = 0;
  pthread_cond_broadcast(&g_refresh_cv);
}

int
ps5tm_smp_find(const char *title_id, ps5tm_smp_game_t *out) {
  if(!title_id || !out) return -1;
  pthread_mutex_lock(&g_lock);
  refresh_locked();
  int rc = -1;
  for(int i = 0; i < g_count; i++) {
    if(strcmp(g_games[i].title_id, title_id)) continue;
    *out = g_games[i];
    rc = 0;
    break;
  }
  pthread_mutex_unlock(&g_lock);
  return rc;
}

int
ps5tm_smp_images(int ask, char (**out)[256]) {
  *out = NULL;
  int n = 0;
  pthread_mutex_lock(&g_lock);
  if(ask) {
    if(g_count < 0) g_games_ms = 0;                /* it did not answer: asked again at once, not after SMP_DOWN_TTL */
    refresh_locked();
  }
  if(g_count < 0) n = -1;
  else *out = malloc(sizeof(**out) * (size_t)(g_count ? g_count : 1));
  for(int i = 0; *out && i < g_count; i++) {
    const size_t l = strlen(g_games[i].path);
    if(!g_games[i].available || l < 7) continue;
    if(strcasecmp(g_games[i].path + l - 6, ".ffpkg") && strcasecmp(g_games[i].path + l - 6, ".ffpfs")) continue;
    memcpy((*out)[n++], g_games[i].path, l + 1);
  }
  pthread_mutex_unlock(&g_lock);
  return *out ? n : -1;
}

/* path NULL: is something mounted below /mnt/shadowmnt? A ShadowMountPlus that ended leaves its images mounted there. Else: is this image mounted there
   (smpmount.h)? 1 yes, for NULL also not to be known; 0 no. */
static int
shadow_mounts_left(const char *path) {
  int count = getfsstat(NULL, 0, MNT_NOWAIT), left = 0;
  struct statfs *list = count > 0 ? malloc(sizeof(*list) * (size_t)(count + 16)) : NULL;
  if(list) count = getfsstat(list, (long)(sizeof(*list) * (size_t)(count + 16)), MNT_NOWAIT);
  if(!list || count <= 0) { free(list); return !path; }
  for(int i = 0; i < count && !left; i++)
    left = path ? smp_mount_is_of(list[i].f_mntonname, path) : !strncmp(list[i].f_mntonname, "/mnt/shadowmnt/", 15);
  free(list);
  return left;
}

/* 1 when ShadowMountPlus has exactly this image file mounted: by its path, or the same file under another path (the file manager may have come
   to it through another folder). 0 not; -1 not to be known now: it does not answer while something is still mounted below /mnt/shadowmnt, or it is
   not asked because a drive is being ejected. Asked afresh (17.12.2026, imgundo.c). */
int
ps5tm_smp_image_mounted(const char *path) {
  if(!path || path[0] != '/') return 0;
  if(shadow_mounts_left(path)) return 1;           /* the kernel says so, also while a new game is being registered and the list does not name it yet */
  if(ps5tm_usbeject_active()) return -1;
  const char *base = strrchr(path, '/');
  struct stat want;
  const int have = lstat(path, &want) == 0;
  ps5tm_smp_forget();
  for(int from = 0;;) {
    char other[sizeof(((ps5tm_smp_game_t *)0)->path)] = "";
    pthread_mutex_lock(&g_lock);
    refresh_locked();
    const int silent = g_count < 0;
    for(; from < g_count && !other[0]; from++) {
      const char *b = g_games[from].mounted ? strrchr(g_games[from].path, '/') : NULL;
      if(b && !strcmp(b, base)) snprintf(other, sizeof(other), "%s", g_games[from].path);
    }
    pthread_mutex_unlock(&g_lock);
    if(!other[0]) return silent && shadow_mounts_left(NULL) ? -1 : 0;
    if(!strcmp(other, path)) return 1;
    struct stat st;
    const int gate = ps5tm_drive_enter(other);
    const int same = have && gate != 0 && lstat(other, &st) == 0 && st.st_dev == want.st_dev && st.st_ino == want.st_ino;
    ps5tm_drive_leave(gate);
    if(same) return 1;
  }
}

/* What the last ask found, without asking (audit 17.11.2026, F-180): 1 when ShadowMountPlus answered then - or has never been asked, so
   that a caller that only wants to know whether to look closer errs on the side of looking -, 0 when it did not answer. */
int
ps5tm_smp_last_known_up(void) {
  pthread_mutex_lock(&g_lock);
  int up = g_games_ms == 0 || g_count >= 0;
  pthread_mutex_unlock(&g_lock);
  return up;
}

/* ShadowMountPlus answered on its port (not Kraken Mount in its place) at the last ask, and that ask is at most ms old. Sends nothing: kraken.c
   looks every few seconds and must not ask ShadowMountPlus itself (28.11.2026). */
int
ps5tm_smp_answered_recently(unsigned ms) {
  pthread_mutex_lock(&g_lock);
  const int up = g_games_ms != 0 && g_count >= 0 && ps5tm_mono_ms() - g_games_ms <= ms;
  pthread_mutex_unlock(&g_lock);
  return up;
}

/* Kraken Mount answered on ShadowMountPlus's port at the last ask, and that ask came after since_ms (ps5tm_mono_ms; 0 = any). Sends nothing.
   A copy without the app's port change does that: one loaded with an older app (0.4.4 with v2.3.2, whose change missed it) or one sent by hand
   (03.12.2026). */
int
ps5tm_smp_port_kraken_after(uint64_t since_ms) {
  pthread_mutex_lock(&g_lock);
  const int k = g_not_smp && g_port_seen_ms > since_ms;
  pthread_mutex_unlock(&g_lock);
  return k;
}

int
ps5tm_smp_available(char *version, size_t version_len) {
  pthread_mutex_lock(&g_lock);
  refresh_locked();
  int up = g_count >= 0;
  if(version) snprintf(version, version_len, "%s", up ? g_version : "");
  pthread_mutex_unlock(&g_lock);
  return up;
}

int
ps5tm_smp_can(const char *capability) {
  char want[64];
  snprintf(want, sizeof(want), ",%s,", capability);
  pthread_mutex_lock(&g_lock);
  refresh_locked();
  int yes = g_count >= 0 && strstr(g_caps, want) != NULL;
  pthread_mutex_unlock(&g_lock);
  return yes;
}

/* ps5tm_smp_can from what is known, never asking ShadowMountPlus: the eject asks it just before it cuts a drive off, and an ask is a stat() of every game's
   source (21.11.2026). 0 when the capabilities were never read (the caller then takes the asking way once). */
int
ps5tm_smp_can_cached(const char *capability) {
  char want[64];
  snprintf(want, sizeof(want), ",%s,", capability);
  pthread_mutex_lock(&g_lock);
  int yes = g_games_ms != 0 && g_count >= 0 && strstr(g_caps, want) != NULL;
  pthread_mutex_unlock(&g_lock);
  return yes;
}

/* Does ShadowMountPlus put the fakelib of a game and that of its backport folder together (1.7beta14 on)? From what is known, never asking: the
   callers have the list read just before. 0 while it does not answer. */
int
ps5tm_smp_merges_fakelib(void) {
  pthread_mutex_lock(&g_lock);
  const int yes = g_count >= 0 && ps5tm_smp_ver_merges(g_version);
  pthread_mutex_unlock(&g_lock);
  return yes;
}

/* The list is stale the moment a job moves something. */
void
ps5tm_smp_forget(void) {
  pthread_mutex_lock(&g_lock);
  g_games_ms = 0;
  pthread_mutex_unlock(&g_lock);
}

cJSON *
ps5tm_smp_call(const char *route, const cJSON *body, int timeout_ms,
               char *err, size_t err_len) {
  /* Kraken Mount answered on ShadowMountPlus's port at the last ask: asked again (it may have gone meanwhile); while it is there, nothing is sent */
  pthread_mutex_lock(&g_lock);
  const int was_kraken = g_not_smp;
  pthread_mutex_unlock(&g_lock);
  if(was_kraken) {
    cJSON *ver = post("/version", "{}", 1500);
    /* Only an answer that is ShadowMountPlus's own lets the request through. No answer in time (Kraken Mount busy with a scan) proves nothing: the
       request would go to whoever holds the port (review 28.11.2026). */
    const int smp_back = status_ok(ver) && !answer_is_kraken(ver), kraken = answer_is_kraken(ver);
    cJSON_Delete(ver);
    if(!smp_back) {
      snprintf(err, err_len, kraken ? "ShadowMountPlus ist nicht erreichbar: Auf seinem Port antwortet Kraken Mount." : "ShadowMountPlus antwortet nicht.");
      return NULL;
    }
    pthread_mutex_lock(&g_lock);
    if(g_not_smp) PS5TM_WARN("smp_port_kraken", "Auf 127.0.0.1:10101 antwortet wieder ShadowMountPlus.");
    g_not_smp = 0;
    g_games_ms = 0;                             /* the list is asked again with ShadowMountPlus */
    pthread_mutex_unlock(&g_lock);
  }
  char *txt = body ? cJSON_PrintUnformatted(body) : NULL;
  cJSON *ans = post(route, txt ? txt : "{}", timeout_ms);
  free(txt);

  /* Everything the app mounts goes through here: smphold.c writes it down, so that a game mounted and never started (which keeps
     every other launch from starting, "Device busy") is unmounted again. A mount without an answer may have gone through, so it is
     written down too; the watcher drops it when ShadowMountPlus says it is not mounted. */
  const cJSON *tid = body ? cJSON_GetObjectItem(body, "title_id") : NULL;
  if(cJSON_IsString(tid)) {
    if(!strcmp(route, "/games/mount") && (!ans || status_ok(ans))) ps5tm_smphold_note(tid->valuestring, 1);
    else if(!strcmp(route, "/games/unmount") && ans && status_ok(ans)) ps5tm_smphold_note(tid->valuestring, 0);
  }

  if(!ans) {
    snprintf(err, err_len, "ShadowMountPlus antwortet nicht.");
    return NULL;
  }
  if(!status_ok(ans)) {
    const cJSON *e = cJSON_GetObjectItem(ans, "error");
    snprintf(err, err_len, "ShadowMountPlus: %s",
             cJSON_IsString(e) && e->valuestring[0] ? e->valuestring
                                                    : "Auftrag abgelehnt.");
    cJSON_Delete(ans);
    return NULL;
  }
  return ans;
}
