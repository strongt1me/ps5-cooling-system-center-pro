/* Minimal HTTP/1.1 server (one detached thread per connection).
 *
 * Deliberately dependency-free: the payload SDK ships no libmicrohttpd, and
 * the API surface here is small enough that a hand-rolled parser is safer
 * than pulling in a web stack.
 */

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include "ps5tm.h"

#define MAX_HEADER_BYTES 16384
#define MAX_BODY_BYTES   65536

/* One thread and 16 KiB per connection, on a console whose heap is small: a
   cap keeps a flood of connections from starving the fan controller that
   shares the process. A page load keeps six or so open at once. */
#define MAX_CONNECTIONS  24
#define LOOPBACK_RESERVE 6     /* places above MAX_CONNECTIONS only for 127.x (review of 21.11.2026) */

/* Wall-clock budgets for receiving a request. SO_RCVTIMEO alone only drops a
   client that goes completely silent; one that sends a byte every few seconds
   used to hold its thread for as long as it liked. */
#define HEADER_BUDGET_MS 15000
#define BODY_BUDGET_MS   20000

static atomic_int g_connections;

/* One client may hold at most MAX_PER_PEER of the connections (loopback excepted: the app's own helpers). Measured
   26.10.2026: 40 half-sent requests from one machine filled all 24 places for the whole header budget and every other
   client, the console's own browser included, got a 503. */
#define MAX_PER_PEER 16
#define PEER_SLOTS   32
static pthread_mutex_t g_peer_lock = PTHREAD_MUTEX_INITIALIZER;
static struct { uint32_t ip; int n; } g_peer[PEER_SLOTS];

/* The app's own helpers on the loopback (the full-screen tile, the console's browser, the app itself) have a limit of their own instead of none
   (audit 11.11.2026, F-08): a tile that retried every few seconds against a slow server could take all 24 places. 12 is more than a
   page load (about six) and the tile's two threads need. */
#define MAX_LOOPBACK 12
static atomic_int g_loopback;

/* Copies src into dst, at most n-1 characters, anything but letters, digits, space and . , - _ / : replaced by "?": log text must not carry
   brackets or other characters the kernel-log readers could take for a marker. */
static void
plain_copy(char *dst, size_t n, const char *src) {
  size_t o = 0;
  for(; *src && o + 1 < n; src++) {
    unsigned char c = (unsigned char)*src;
    int plain = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == ' ' || c == '.' || c == ',' ||
                c == '-' || c == '_' || c == '/' || c == ':';
    dst[o++] = plain ? (char)c : '?';
  }
  dst[o] = 0;
}

static int
peer_acquire(uint32_t ip) {
  if((ntohl(ip) >> 24) == 127) {
    if(atomic_fetch_add(&g_loopback, 1) >= MAX_LOOPBACK) { atomic_fetch_sub(&g_loopback, 1); return 0; }
    return 1;
  }
  int ok = 1, free_slot = -1;
  pthread_mutex_lock(&g_peer_lock);
  for(int i = 0; i < PEER_SLOTS; i++) {
    if(g_peer[i].n > 0 && g_peer[i].ip == ip) {
      if(g_peer[i].n >= MAX_PER_PEER) ok = 0; else g_peer[i].n++;
      free_slot = -2;
      break;
    }
    if(g_peer[i].n == 0 && free_slot == -1) free_slot = i;
  }
  if(free_slot >= 0) { g_peer[free_slot].ip = ip; g_peer[free_slot].n = 1; }
  pthread_mutex_unlock(&g_peer_lock);
  return ok;
}

static void
peer_release(uint32_t ip) {
  if((ntohl(ip) >> 24) == 127) { atomic_fetch_sub(&g_loopback, 1); return; }
  pthread_mutex_lock(&g_peer_lock);
  for(int i = 0; i < PEER_SLOTS; i++)
    if(g_peer[i].n > 0 && g_peer[i].ip == ip) { g_peer[i].n--; break; }
  pthread_mutex_unlock(&g_peer_lock);
}

typedef struct { int fd; uint32_t peer; } conn_arg_t;


/* A client that reads too slowly holds its connection thread (24 at most) for as long as the answer takes; a stuck phone
   or a deliberate trickle could take all of them. Each write may block 10 s (SO_SNDTIMEO); besides, an answer must move
   at least 64 KiB in every 30 s, or the connection is given up (review 19.10.2026). One thread serves one connection,
   so the counters are per thread. */
#define SLOW_WINDOW_MS  30000
#define SLOW_MIN_BYTES  (64 * 1024)
static __thread uint64_t t_win_ms;
static __thread size_t   t_win_bytes;

static int
write_all(int fd, const void *buf, size_t len) {
  const char *p = buf;
  while(len) {
    ssize_t n = write(fd, p, len);
    if(n > 0) {
      p += n;
      len -= (size_t)n;
      uint64_t now = ps5tm_mono_ms();
      t_win_bytes += (size_t)n;
      if(!t_win_ms) t_win_ms = now;
      if(now - t_win_ms >= SLOW_WINDOW_MS) {
        if(t_win_bytes < SLOW_MIN_BYTES && len) return -1;
        t_win_ms = now;
        t_win_bytes = 0;
      }
      continue;
    }
    if(n < 0 && errno == EINTR) continue;
    return -1;
  }
  return 0;
}

/* the same rule for the downloads of the file manager, which write their body themselves (review 24.11.2026) */
int
ps5tm_http_write_all(int fd, const void *buf, size_t len) {
  return write_all(fd, buf, len);
}

/* Closing a socket with unread request bytes in it makes TCP send a reset, and the browser shows a network error
   instead of the answer just written. So: end the sending side, read away what the client still sends (1 s, 64 KiB
   at most), then close. */
static void
close_after_answer_ms(int fd, unsigned ms) {
  shutdown(fd, SHUT_WR);
  struct timeval tv = { (time_t)(ms / 1000), (suseconds_t)((ms % 1000) * 1000) };
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  char sink[4096];
  size_t total = 0;
  uint64_t t0 = ps5tm_mono_ms();
  while(total < 64 * 1024 && ps5tm_mono_ms() - t0 < ms) {
    ssize_t n = read(fd, sink, sizeof(sink));
    if(n <= 0) break;
    total += (size_t)n;
  }
  close(fd);
}

static void
close_after_answer(int fd) {
  close_after_answer_ms(fd, 1000);
}


void
ps5tm_http_send(int fd, int status, const char *status_text,
                const char *ctype, const void *body, size_t len,
                const char *extra_headers) {
  ps5tm_http_send_cc(fd, status, status_text, ctype, body, len, extra_headers, "no-store");
}

/* The same with a Cache-Control of the caller's choice: the pages of the web interface go out with "no-cache" and an
   ETag, so a browser keeps them and only asks whether they are still current (19.10.2026). */
void
ps5tm_http_send_cc(int fd, int status, const char *status_text,
                   const char *ctype, const void *body, size_t len,
                   const char *extra_headers, const char *cache_control) {
  /* Room for the page's security headers on top of the usual five lines. When
     it does not fit, nothing is sent at all, which is why this is not tight. */
  char head[1024];
  int n = snprintf(head, sizeof(head),
                   "HTTP/1.1 %d %s\r\n"
                   "Content-Type: %s\r\n"
                   "Content-Length: %zu\r\n"
                   "Cache-Control: %s\r\n"
                   "Connection: close\r\n"
                   "X-Content-Type-Options: nosniff\r\n"
                   "%s\r\n",
                   status, status_text, ctype, len, cache_control,
                   extra_headers ? extra_headers : "");
  if(n < 0 || n >= (int)sizeof(head)) return;

  if(write_all(fd, head, (size_t)n) != 0) return;
  if(len) write_all(fd, body, len);
}


/* Covers are up to a few hundred kilobytes and a page loads dozens of them,
   so the file goes out in chunks rather than through one buffer, and the
   browser may keep it: the URL carries the database's timestamp and changes
   whenever the cover does. */
int
ps5tm_http_send_file(int fd, const char *path, const char *ctype,
                     size_t max_bytes, unsigned max_age_s) {
  int in = open(path, O_RDONLY);
  if(in < 0) return -1;
  struct stat st;
  if(fstat(in, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 ||
     (uint64_t)st.st_size > max_bytes) {
    close(in);
    return -1;
  }

  char head[256];
  int n = snprintf(head, sizeof(head),
                   "HTTP/1.1 200 OK\r\n"
                   "Content-Type: %s\r\n"
                   "Content-Length: %lld\r\n"
                   "Cache-Control: private, max-age=%u\r\n"
                   "X-Content-Type-Options: nosniff\r\n"
                   "Connection: close\r\n\r\n",
                   ctype, (long long)st.st_size, max_age_s);
  if(n < 0 || n >= (int)sizeof(head)) { close(in); return -1; }

  /* From here on the answer is under way; a client that hangs up mid-file
     is not an error to report. */
  if(write_all(fd, head, (size_t)n) == 0) {
    char   buf[8192];
    off_t  left = st.st_size;
    while(left > 0) {
      ssize_t r = read(in, buf, sizeof(buf));
      if(r <= 0 || write_all(fd, buf, (size_t)r) != 0) break;
      left -= r;
    }
  }
  close(in);
  return 0;
}


/* Bytes that are in memory already (an icon read out of a package), which the browser may keep for max_age_s. */
void
ps5tm_http_send_cached(int fd, const char *ctype, const void *body, size_t len, unsigned max_age_s) {
  char head[256];
  int n = snprintf(head, sizeof(head),
                   "HTTP/1.1 200 OK\r\n"
                   "Content-Type: %s\r\n"
                   "Content-Length: %zu\r\n"
                   "Cache-Control: private, max-age=%u\r\n"
                   "X-Content-Type-Options: nosniff\r\n"
                   "Connection: close\r\n\r\n",
                   ctype, len, max_age_s);
  if(n < 0 || n >= (int)sizeof(head)) return;
  if(write_all(fd, head, (size_t)n) == 0 && len) write_all(fd, body, len);
}


/* A file as a download. Logs can be tens of megabytes, so it goes out in
   chunks like a cover; the name is the caller's and must hold no quote or
   control character (it is put between quotes in the header). */
int
ps5tm_http_send_download(int fd, const char *path, const char *ctype,
                         const char *filename, uint64_t max_bytes) {
  for(const char *p = filename; *p; p++)
    if(*p == '"' || *p == '\\' || (unsigned char)*p < 0x20) return -1;
  int in = open(path, O_RDONLY);
  if(in < 0) return -1;
  struct stat st;
  if(fstat(in, &st) != 0 || !S_ISREG(st.st_mode) || (uint64_t)st.st_size > max_bytes) {
    close(in);
    return -1;
  }

  char head[512];
  int n = snprintf(head, sizeof(head),
                   "HTTP/1.1 200 OK\r\n"
                   "Content-Type: %s\r\n"
                   "Content-Length: %lld\r\n"
                   "Content-Disposition: attachment; filename=\"%s\"\r\n"
                   "Cache-Control: no-store\r\n"
                   "X-Content-Type-Options: nosniff\r\n"
                   "Connection: close\r\n\r\n",
                   ctype, (long long)st.st_size, filename);
  if(n < 0 || n >= (int)sizeof(head)) { close(in); return -1; }

  if(write_all(fd, head, (size_t)n) == 0) {
    char   buf[8192];
    off_t  left = st.st_size;
    while(left > 0) {
      ssize_t r = read(in, buf, sizeof(buf));
      if(r <= 0 || write_all(fd, buf, (size_t)r) != 0) break;
      left -= r;
    }
  }
  close(in);
  return 0;
}


void
ps5tm_http_send_json(int fd, int status, const char *json) {
  const char *text = status == 200 ? "OK"
                   : status == 202 ? "Accepted"
                   : status == 400 ? "Bad Request"
                   : status == 403 ? "Forbidden"
                   : status == 404 ? "Not Found"
                   : status == 405 ? "Method Not Allowed"
                   : status == 409 ? "Conflict"
                   : status == 411 ? "Length Required"
                   : status == 413 ? "Payload Too Large"
                   : status == 414 ? "URI Too Long"
                   : status == 415 ? "Unsupported Media Type"
                   : status == 501 ? "Not Implemented"
                   : status == 502 ? "Bad Gateway"
                   : status == 503 ? "Service Unavailable"
                   : status == 507 ? "Insufficient Storage"
                   : "Internal Server Error";
  ps5tm_http_send(fd, status, text, "application/json",
                  json, strlen(json), NULL);
}


/* Bytes of the UTF-8 sequence a lead byte starts (1 for ASCII and for a stray byte). */
static size_t
utf8_seq_len(unsigned char c) {
  return c >= 0xF0 && c < 0xF8 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
}

/* Escapes the few characters that can appear in our own messages. When the room runs out, the text ends before a
   character, never inside one: a cut-off umlaut was invalid UTF-8 in the JSON (audit 03.12.2026, H-4). */
static void
json_escape(const char *in, char *out, size_t out_len) {
  size_t o = 0;
  for(size_t i = 0; in[i] && o + 7 < out_len; i++) {
    unsigned char c = (unsigned char)in[i];
    if(c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = (char)c; }
    else if(c == '\n')        { out[o++] = '\\'; out[o++] = 'n';     }
    else if(c == '\r')        { out[o++] = '\\'; out[o++] = 'r';     }
    else if(c == '\t')        { out[o++] = '\\'; out[o++] = 't';     }
    else if(c < 0x20)         { o += (size_t)snprintf(out + o, out_len - o,
                                                      "\\u%04x", c); }
    else if(c >= 0x80) {      /* a whole character or nothing (at most 4 bytes; the loop keeps 7 free) */
      size_t k = utf8_seq_len(c), j = 1;
      while(j < k && ((unsigned char)in[i + j] & 0xC0) == 0x80) j++;
      memcpy(out + o, in + i, j);
      o += j;
      i += j - 1;
    }
    else                      { out[o++] = (char)c; }
  }
  out[o] = 0;
}

/* How many bytes of s fit into max without cutting a UTF-8 character (for a "%.*s" into the log). */
static int
utf8_prefix(const char *s, size_t max) {
  size_t n = strnlen(s, max + 1);
  if(n <= max) return (int)n;
  n = max;
  while(n && ((unsigned char)s[n] & 0xC0) == 0x80) n--;   /* s[n] is the first byte left out: step back to its lead */
  return (int)n;
}


/* Reads and throws away whatever of a refused body has not been read yet. Without this, closing the connection on an early refusal
   (name taken, no room, wrong size, another upload running) while the sender is still streaming resets the TCP connection instead of
   delivering the answer: the browser then reports a bare "connection broke" instead of the JSON error (review 04.11.2026, console report).
   A sender that claims 10^12 bytes and sends one every few seconds must not hold the thread (and an upload lock) for good: at most 64 MiB
   and 15 s (audit 11.11.2026, F-15), then the answer goes out and the connection closes. Best-effort: a read error is not reported, the
   real error already is. Shared by the file manager and the other raw-body receivers (audit 30.11.2026). */
void
ps5tm_http_drain(int fd, size_t already, size_t total) {
  if(already >= total) return;
  char     buf[4096];
  size_t   left = total - already, budget = (size_t)64 << 20;
  uint64_t t0 = ps5tm_mono_ms();
  while(left && budget) {
    if(ps5tm_mono_ms() - t0 > 15000) return;
    size_t want = left < sizeof(buf) ? left : sizeof(buf);
    if(want > budget) want = budget;
    ssize_t r = read(fd, buf, want);
    if(r < 0 && errno == EINTR) continue;
    if(r <= 0) return;
    left -= (size_t)r;
    budget -= (size_t)r;
  }
}


void
ps5tm_http_send_error(int fd, int status, const char *code,
                      const char *message) {
  /* Callers keep up to 640 bytes for a refusal that names a game or a path (api.c: the USB eject, closing a game), and a
     cut message is not translated by the page any more: room for 640 bytes with every one of them escaped twice over
     (audit 03.12.2026, H-4; the frame adds less than 64). */
  char esc_code[128], esc_msg[1408], body[1600];
  json_escape(code ? code : "error", esc_code, sizeof(esc_code));
  json_escape(message ? message : "", esc_msg, sizeof(esc_msg));
  snprintf(body, sizeof(body),
           "{\"ok\":false,\"code\":\"%s\",\"message\":\"%s\"}",
           esc_code, esc_msg);
  /* A fault of the console side (5xx) is said in the log too, not only to the browser that asked (review 15.10.2026). */
  if(status >= 500) {
    static uint64_t last_ms;                        /* at most one a second: an overload must not wash the log empty */
    uint64_t now = ps5tm_mono_ms(), last = __atomic_load_n(&last_ms, __ATOMIC_RELAXED);
    if(!last || now - last >= 1000) {
      __atomic_store_n(&last_ms, now, __ATOMIC_RELAXED);
      const char *c = code ? code : "error", *m = message ? message : "";
      PS5TM_WARN("http_error", "Antwort %d (%.*s): %.*s", status, utf8_prefix(c, 60), c, utf8_prefix(m, 200), m);
    }
  }
  ps5tm_http_send_json(fd, status, body);
}


/* The first CRLFCRLF at or after `from` in the first `n` bytes of p (raw bytes: a NUL does not hide it, unlike strstr); NULL when
   it is not there (yet). */
static char *
find_head_end(char *p, size_t from, size_t n) {
  for(size_t i = from; i + 4 <= n; i++)
    if(p[i] == '\r' && p[i + 1] == '\n' && p[i + 2] == '\r' && p[i + 3] == '\n') return p + i;
  return NULL;
}


/* Case-insensitive header lookup within the raw header block. */
static const char *
find_header(const char *headers, const char *name) {
  size_t nlen = strlen(name);
  for(const char *p = headers; *p; ) {
    /* Terminating the header block overwrites the last line's CRLF, so the
       final header ends at the NUL rather than at "\r\n". Missing that case
       hid whichever header the client happened to send last. */
    const char *eol      = strstr(p, "\r\n");
    size_t      line_len = eol ? (size_t)(eol - p) : strlen(p);

    if(line_len > nlen && strncasecmp(p, name, nlen) == 0 && p[nlen] == ':') {
      const char *v = p + nlen + 1;
      while(*v == ' ' || *v == '\t') v++;
      return v;
    }

    if(!eol) break;
    p = eol + 2;
  }
  return NULL;
}


/* How many times a header appears. Two Content-Length lines are how a request
   gets read differently by two parties; this server takes the first, so it
   refuses a request that has a second. */
static int
count_header(const char *headers, const char *name) {
  size_t nlen = strlen(name);
  int    n    = 0;
  for(const char *p = headers; *p; ) {
    const char *eol      = strstr(p, "\r\n");
    size_t      line_len = eol ? (size_t)(eol - p) : strlen(p);
    if(line_len > nlen && strncasecmp(p, name, nlen) == 0 && p[nlen] == ':') n++;
    if(!eol) break;
    p = eol + 2;
  }
  return n;
}


/* Copies one header's value, trimmed, into `out`. 0 = header absent,
   -1 = present but too long for `out` (treated as hostile), else its length. */
static int
header_value(const char *headers, const char *name, char *out, size_t out_len) {
  out[0] = 0;
  const char *v = find_header(headers, name);
  if(!v) return 0;
  size_t n = 0;
  while(v[n] && v[n] != '\r' && v[n] != '\n') n++;
  while(n && (v[n - 1] == ' ' || v[n - 1] == '\t')) n--;
  if(n >= out_len) return -1;
  memcpy(out, v, n);
  out[n] = 0;
  return (int)n;
}


/* ------------------------------------------------------- cross-site guard
 *
 * The API has no login, and some of it is destructive: power off, moving a
 * game with "delete the source", killing payloads, rewriting the settings. A
 * web page open in the owner's browser can send a POST to the console's LAN
 * address without any permission — a "simple" cross-origin request needs no
 * preflight, and the body is parsed as JSON whatever its Content-Type says.
 * Two checks close that:
 *
 *   Host    DNS rebinding makes such a page re-resolve its own name to the
 *           console, so the Host header carries that name. Only an IP address,
 *           localhost, a bare local name or a well-known LAN suffix passes.
 *   Origin  Browsers add it to every cross-site POST. When it is there it has
 *           to name this very server. Tools like curl send none and pass.
 */
static int
host_allowed(const char *host) {
  char name[160];

  if(host[0] == '[') {                              /* [IPv6] or [IPv6]:port */
    const char *end = strchr(host, ']');
    if(!end || (size_t)(end - host) >= sizeof(name)) return 0;
    memcpy(name, host + 1, (size_t)(end - host - 1));
    name[end - host - 1] = 0;
    struct in6_addr a6;
    return inet_pton(AF_INET6, name, &a6) == 1;
  }

  const char *colon = strrchr(host, ':');
  size_t      len   = colon ? (size_t)(colon - host) : strlen(host);
  if(len == 0 || len >= sizeof(name)) return 0;
  memcpy(name, host, len);
  name[len] = 0;

  struct in_addr a4;
  if(inet_pton(AF_INET, name, &a4) == 1) return 1;
  /* Names without a dot are no longer taken (only localhost), nor .fritz.box: a single name is completed with the search domain the router hands out
     (a FritzBox: fritz.box), and .box is a public top-level domain (fritz.box itself was registered by others in 2024) - whoever controls such a name's
     DNS reaches the app through a page of theirs by DNS rebinding (review of 21.11.2026, S1; the user chose: IP addresses and local names only).
     The endings below are not delegated in the public DNS. */
  if(!strchr(name, '.')) return strcasecmp(name, "localhost") == 0;

  static const char *const lan[] = {
    ".local", ".lan", ".home", ".home.arpa", ".internal", ".localdomain",
    ".intranet",
  };
  for(size_t i = 0; i < sizeof(lan) / sizeof(lan[0]); i++) {
    size_t sl = strlen(lan[i]);
    if(len > sl && strcasecmp(name + len - sl, lan[i]) == 0) return 1;
  }
  return 0;
}


static int
origin_allowed(const char *origin, const char *host) {
  const char *p;
  if(!strncasecmp(origin, "http://", 7))       p = origin + 7;
  else if(!strncasecmp(origin, "https://", 8)) p = origin + 8;
  else return 0;                                    /* "null", file://, ... */
  size_t n = strcspn(p, "/");
  return host[0] && strlen(host) == n && strncasecmp(p, host, n) == 0;
}


/* Letters, digits and a few separators; everything else becomes '?'. Log lines
   also land in the kernel message buffer, which the game-state and button
   parsers read for markers such as "[…]" and "Name(0x…)" — and the text here
   is the stranger's own. A page that names its path "/MicMuteKeyPressed"
   must not get to put a button press into that buffer. */
static void
plain_text(const char *in, char *out, size_t out_len) {
  size_t o = 0;
  for(; in && *in && o + 1 < out_len; in++) {
    unsigned char c = (unsigned char)*in;
    int plain = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
                (c >= 'a' && c <= 'z') ||
                c == '.' || c == '-' || c == '_' || c == '/' || c == ':';
    out[o++] = plain ? (char)c : '?';
  }
  out[o] = 0;
}

/* Said at most every half minute: a hostile page must not be able to fill the
   log with its own refusals. */
static void
log_refused(const char *what, const char *method, const char *path,
            const char *value) {
  static uint64_t last_ms;
  uint64_t now  = ps5tm_mono_ms();
  uint64_t last = __atomic_load_n(&last_ms, __ATOMIC_RELAXED);
  if(last && now - last < 30000) return;
  __atomic_store_n(&last_ms, now, __ATOMIC_RELAXED);

  char m[12], p[64], v[64];
  plain_text(method, m, sizeof(m));
  plain_text(path,   p, sizeof(p));
  plain_text(value,  v, sizeof(v));
  PS5TM_WARN("http_refused",
             "Anfrage abgelehnt (%s): %s %s von %s. Eine fremde "
             "Webseite im Browser darf die Konsole nicht steuern.",
             what, m, p, v);
}


/* Sets the receive timeout to what is left of a budget, never less than a
   fifth of a second. */
static void
rcv_timeout_until(int fd, uint64_t deadline_ms) {
  uint64_t now  = ps5tm_mono_ms();
  long     left = deadline_ms > now ? (long)(deadline_ms - now) : 0;
  if(left < 200) left = 200;
  struct timeval tv = { left / 1000, (left % 1000) * 1000 };
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
}


static void *
serve_connection(void *arg) {
  int fd = (int)(intptr_t)arg;

  /* A wedged client must not tie up a thread forever. */
  struct timeval tv = { 10, 0 };
  setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

  char  *raw = malloc(MAX_HEADER_BYTES + 1);
  ps5tm_request_t req;
  memset(&req, 0, sizeof(req));

  struct sockaddr_in peer;
  socklen_t          peer_len = sizeof(peer);
  if(getpeername(fd, (struct sockaddr *)&peer, &peer_len) == 0 &&
     peer.sin_family == AF_INET)
    inet_ntop(AF_INET, &peer.sin_addr, req.peer, sizeof(req.peer));

  /* Out of memory used to close the connection without a word, which looks
     from the outside exactly like a crashed server and is miserable to
     diagnose. Say so instead — the reply below needs no allocation. */
  if(!raw) {
    static const char oom[] =
        "HTTP/1.1 503 Service Unavailable\r\n"
        "Content-Type: application/json; charset=utf-8\r\n"
        "Content-Length: 84\r\n"
        "Connection: close\r\n\r\n"
        "{\"ok\":false,\"code\":\"out_of_memory\","
        "\"message\":\"Zu wenig Arbeitsspeicher im Payload.\"}";
    (void)!write(fd, oom, sizeof(oom) - 1);
    PS5TM_ERROR("http_out_of_memory",
                "Für eine Anfrage konnten %d Bytes nicht belegt werden. "
                "Läuft der Payload mehrfach, oder ist das eingebettete "
                "Kachel-Paket zu groß?", MAX_HEADER_BYTES + 1);
    close_after_answer(fd);
    return NULL;
  }

  /* Read until the end of the header block, within a fixed wall-clock budget
     rather than per read. */
  size_t   got = 0;
  char    *header_end = NULL;
  uint64_t started = ps5tm_mono_ms();
  while(got < MAX_HEADER_BYTES && ps5tm_mono_ms() - started < HEADER_BUDGET_MS) {
    rcv_timeout_until(fd, started + HEADER_BUDGET_MS);
    ssize_t n = read(fd, raw + got, MAX_HEADER_BYTES - got);
    if(n <= 0) break;
    size_t from = got >= 3 ? got - 3 : 0;
    got += (size_t)n;
    raw[got] = 0;
    if((header_end = find_head_end(raw, from, got)) != NULL) break;
  }
  /* A NUL inside the head: strstr() used to stop at it, so such a head never "ended" and held its thread for the whole
     header budget (15 s) before the 400. Refused at once now. */
  if(header_end && memchr(raw, 0, (size_t)(header_end - raw))) header_end = NULL;

  if(!header_end) {
    ps5tm_http_send_error(fd, 400, "bad_request", "Ungültige Anfrage.");
    free(raw);
    close_after_answer(fd);
    return NULL;
  }
  *header_end = 0;
  const char *headers    = strstr(raw, "\r\n");
  headers = headers ? headers + 2 : "";
  const char *body_start = header_end + 4;
  size_t      body_have  = got - (size_t)(body_start - raw);

  /* Request line: METHOD SP TARGET SP VERSION */
  char target[sizeof(req.path) + sizeof(req.query)];
  _Static_assert(sizeof(target) == 3584, "the request line's width below is written out for this size");
  if(sscanf(raw, "%7s %3583s", req.method, target) != 2) {
    ps5tm_http_send_error(fd, 400, "bad_request", "Ungültige Statuszeile.");
    free(raw);
    close_after_answer(fd);
    return NULL;
  }

  /* A target that filled the whole field was probably cut: refuse it rather than act on a shortened path. */
  if(strlen(target) >= sizeof(target) - 1) {
    ps5tm_http_send_error(fd, 414, "uri_too_long", "Die Adresse ist zu lang.");
    free(raw);
    close_after_answer(fd);
    return NULL;
  }
  char *qmark = strchr(target, '?');
  if(qmark) *qmark = 0;
  /* Path and query each have a field of their own: one that does not fit was refused too, never cut (an upload's name
     would have been shortened; review 15.10.2026). */
  if(strlen(target) >= sizeof(req.path) || (qmark && strlen(qmark + 1) >= sizeof(req.query))) {
    ps5tm_http_send_error(fd, 414, "uri_too_long", "Die Adresse ist zu lang.");
    free(raw);
    close_after_answer(fd);
    return NULL;
  }
  if(qmark) snprintf(req.query, sizeof(req.query), "%s", qmark + 1);
  snprintf(req.path, sizeof(req.path), "%.*s",
           (int)sizeof(req.path) - 1, target);

  /* Cross-site guard, before any handler or upload path sees the request. */
  {
    char host[160], origin[200];
    int  hl = header_value(headers, "Host",   host,   sizeof(host));
    int  ol = header_value(headers, "Origin", origin, sizeof(origin));
    int  reads = !strcmp(req.method, "GET") || !strcmp(req.method, "HEAD");
    const char *refused = NULL;
    if(hl < 0 || ol < 0)                      refused = "Kopfzeile zu lang";
    else if(hl > 0 && !host_allowed(host))    refused = "Host";
    else if(!reads && ol > 0 && !origin_allowed(origin, host))
                                              refused = "Origin";
    else if(!strncmp(req.path, "/api/", 5)) {
      /* Fetch metadata (review of 21.11.2026): a request that a page of another site starts - an <img>, a form - is refused for the API, reads
         too: some reads have effects (the file manager's reads hold an eject back, a refresh fetches the payload lists). Browsers send the header
         only to https and to localhost, not to http://192.168.x.x: over the network the page is opened with, such a read gets through, unseen by the
         page that started it, and does no more than the two things named (review 30.12.2026). Whatever changes something is a POST or DELETE, and
         for those the Origin check above holds with every browser. */
      char sfs[32];
      int sl = header_value(headers, "Sec-Fetch-Site", sfs, sizeof(sfs));
      if(sl < 0 || (sl > 0 && strcasecmp(sfs, "same-origin") && strcasecmp(sfs, "none"))) refused = "Sec-Fetch-Site";
    }
    if(refused) {
      log_refused(refused, req.method, req.path, refused[0] == 'O' ? origin : host);
      ps5tm_http_send_error(fd, 403, "forbidden_origin",
          "Abgelehnt: Die Weboberfläche ist nur direkt über die IP-Adresse "
          "der Konsole zu bedienen, nicht von einer fremden Webseite aus.");
      free(raw);
      close_after_answer(fd);   /* the request body is unread: a plain close would reset the answer away */
      return NULL;
    }
  }

  {
    char enc[160];
    req.gzip_ok = 0;
    if(header_value(headers, "Accept-Encoding", enc, sizeof(enc)) > 0)
      for(const char *c = enc; *c; c++)
        if(!strncasecmp(c, "gzip", 4)) { req.gzip_ok = 1; break; }
    req.if_none_match[0] = 0;
    if(header_value(headers, "If-None-Match", req.if_none_match, sizeof(req.if_none_match)) <= 0) req.if_none_match[0] = 0;
    char ua[160], og[160];
    if(header_value(headers, "User-Agent", ua, sizeof(ua)) <= 0) ua[0] = 0;
    if(header_value(headers, "Origin", og, sizeof(og)) <= 0) og[0] = 0;
    plain_copy(req.agent, sizeof(req.agent), ua);
    plain_copy(req.origin, sizeof(req.origin), og);
  }

  const char *cl = find_header(headers, "Content-Length");
  size_t want = 0;
  if(cl && count_header(headers, "Content-Length") > 1) {
    ps5tm_http_send_error(fd, 400, "bad_request", "Mehrere Content-Length-Angaben.");
    free(raw);
    close_after_answer(fd);
    return NULL;
  }
  if(cl) {
    /* digits only: strtoul("-1") is the largest number there is, and would pass the size checks of the uploads */
    while(*cl == ' ' || *cl == '\t') cl++;
    char *ce = NULL;
    errno = 0;
    unsigned long long v = (*cl >= '0' && *cl <= '9') ? strtoull(cl, &ce, 10) : 0;
    while(ce && (*ce == ' ' || *ce == '\t')) ce++;                  /* trailing blanks only: "Content-Length: 1 2" is no 1 */
    if(!(*cl >= '0' && *cl <= '9') || errno || (ce && *ce && *ce != '\r' && *ce != '\n')) {
      ps5tm_http_send_error(fd, 400, "bad_request", "Ungültige Content-Length.");
      free(raw);
      close_after_answer(fd);
      return NULL;
    }
    want = (size_t)v;
  }

  /* Only a body with a Content-Length is read. A chunked one (curl -T -, a script that streams) used to reach the
     handlers as an empty body: an upload of the file manager then wrote an empty file and said it went well (audit
     03.12.2026, H-3). Refused before any route sees it; requests without the header (every browser) are unaffected. */
  if(find_header(headers, "Transfer-Encoding")) {
    ps5tm_http_send_error(fd, 411, "length_required",
                          "Die Anfrage braucht eine Content-Length-Angabe; Transfer-Encoding (chunked) wird nicht unterstützt.");
    free(raw);
    close_after_answer(fd);
    return NULL;
  }

  /* The tile package is ten megabytes and must never be held in memory — that
     is what broke the app when it was embedded. It streams straight to disk
     instead, and is the only path allowed to exceed the body limit. */
  if(!strcmp(req.path, "/api/v1/tile/upload") && !strcmp(req.method, "POST")) {
    /* The header budget is spent; from here on a sender may be silent for ten
       seconds at a time, and the handler keeps the clock on the whole. */
    rcv_timeout_until(fd, ps5tm_mono_ms() + 10000);
    ps5tm_api_receive_upload(fd, body_start, body_have, want);
    free(raw);
    close(fd);
    return NULL;
  }

  /* The avatar textures are a few hundred kilobytes together — under the body
     limit, but they arrive as raw bytes rather than JSON, so they take the
     same straight-to-disk path instead of being decoded into a request. */
  if(!strcmp(req.path, "/api/v1/profile/avatar/file") && !strcmp(req.method, "POST")) {
    rcv_timeout_until(fd, ps5tm_mono_ms() + 10000);
    ps5tm_api_receive_avatar_file(fd, req.query, body_start, body_have, want);
    free(raw);
    close(fd);
    return NULL;
  }

  /* The text of a saved kernel log: a few megabytes of lines, which the page has
     and the console does not, so it comes as a raw body and goes to disk the same way. */
  if(!strcmp(req.path, "/api/v1/klog/save") && !strcmp(req.method, "POST")) {
    rcv_timeout_until(fd, ps5tm_mono_ms() + 10000);
    ps5tm_api_receive_klog_save(fd, req.query, body_start, body_have, want);
    free(raw);
    close(fd);
    return NULL;
  }

  /* A picture for the full-screen app (backdrops.c): a JPEG of a few hundred kilobytes the page made. */
  if(!strcmp(req.path, "/api/v1/backdrops/upload") && !strcmp(req.method, "POST")) {
    rcv_timeout_until(fd, ps5tm_mono_ms() + 10000);
    ps5tm_api_receive_backdrop(fd, req.query, body_start, body_have, want);
    free(raw);
    close(fd);
    return NULL;
  }

  /* One megabyte of a package the browser sends while the console installs it: straight into the ring in memory
     (pkglive.c), one piece per request. */
  if(!strcmp(req.path, "/api/v1/packages/live/segment") && (!strcmp(req.method, "PUT") || !strcmp(req.method, "POST"))) {
    rcv_timeout_until(fd, ps5tm_mono_ms() + 10000);
    ps5tm_pkglive_receive(fd, req.query, body_start, body_have, want);
    free(raw);
    close(fd);
    return NULL;
  }

  /* A file from the file manager: any size, straight to disk (filemgr.c). */
  if(!strcmp(req.path, "/api/v1/files/upload") && !strcmp(req.method, "POST")) {
    rcv_timeout_until(fd, ps5tm_mono_ms() + 10000);
    ps5tm_filemgr_receive_upload(fd, req.query, body_start, body_have, want);
    free(raw);
    close(fd);
    return NULL;
  }

  if(want > MAX_BODY_BYTES) {
    ps5tm_http_send_error(fd, 400, "payload_too_large",
                          "Anfrage ist zu groß.");
    free(raw);
    close_after_answer(fd);
    return NULL;
  }

  if(want) {
    req.body = malloc(want + 1);
    if(!req.body) {
      ps5tm_http_send_error(fd, 500, "alloc_failed", "Kein Speicher.");
      free(raw);
      close(fd);
      return NULL;
    }
    size_t   have = body_have < want ? body_have : want;
    uint64_t body_deadline = ps5tm_mono_ms() + BODY_BUDGET_MS;
    memcpy(req.body, body_start, have);
    while(have < want && ps5tm_mono_ms() < body_deadline) {
      rcv_timeout_until(fd, body_deadline);
      ssize_t n = read(fd, req.body + have, want - have);
      if(n <= 0) break;
      have += (size_t)n;
    }
    req.body[have] = 0;
    req.body_len   = have;
    if(have < want) {                     /* cut off (time budget or a read error): never hand on a partial body */
      ps5tm_http_send_error(fd, 400, "incomplete_body", "Die Anfrage kam nicht vollständig an.");
      free(req.body);
      free(raw);
      close(fd);
      return NULL;
    }
  }

  if(!strncmp(req.path, "/api/", 5)) ps5tm_reqstats_note(req.method, req.path, req.peer, req.agent);
  ps5tm_api_handle(fd, &req);

  free(req.body);
  free(raw);
  close(fd);
  return NULL;
}


/* The bind address (the setting's text) the listener is open for, and one that could not be bound while the old listener
   stayed. The accept loop compares the setting with them each second, so a change on the settings page takes effect
   without a restart: "127.0.0.1" used to leave the listener open to the home network until the next start, with the page
   saying "saved" (audit 03.12.2026, H-1). */
static pthread_mutex_t g_bind_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_bound_addr[sizeof(((ps5tm_config_t *)0)->bind_address)];
static char g_bind_failed[sizeof(((ps5tm_config_t *)0)->bind_address)];


static void *
connection_thread(void *arg) {
  conn_arg_t ca = *(conn_arg_t *)arg;
  free(arg);
  serve_connection((void *)(intptr_t)ca.fd);
  peer_release(ca.peer);
  atomic_fetch_sub(&g_connections, 1);
  return NULL;
}


int
ps5tm_http_bind(unsigned port) {
  int srv = socket(AF_INET, SOCK_STREAM, 0);
  if(srv < 0) {
    PS5TM_ERROR("http_socket_failed",
                "Socket konnte nicht erstellt werden (errno %d).", errno);
    return -1;
  }

  int one = 1;
  setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port   = htons((uint16_t)port);
  addr.sin_addr.s_addr = htonl(INADDR_ANY);

  /* The address comes from the settings, which the web page itself writes: a
     typo there must never leave the page unreachable for good. inet_addr()
     read garbage as 255.255.255.255, bind() then failed on every retry, and
     the saved setting made it fail again after each restart — with the page
     that could have corrected it being the thing that was down. */
  char bind_addr[sizeof(g_config.bind_address)];
  ps5tm_config_lock();
  snprintf(bind_addr, sizeof(bind_addr), "%s", g_config.bind_address);
  ps5tm_config_unlock();

  int wildcard = 1;
  if(bind_addr[0] && strcmp(bind_addr, "0.0.0.0")) {
    struct in_addr want;
    if(inet_pton(AF_INET, bind_addr, &want) == 1) {
      addr.sin_addr = want;
      wildcard = 0;
    } else {
      PS5TM_WARN("http_bind_address_invalid",
                 "Die Bind-Adresse \"%.40s\" ist keine IPv4-Adresse; die "
                 "Weboberfläche lauscht stattdessen auf allen Adressen.",
                 bind_addr);
    }
  }

  int brc = bind(srv, (struct sockaddr *)&addr, sizeof(addr));
  if(brc != 0 && !wildcard && errno == EADDRNOTAVAIL) {
    PS5TM_WARN("http_bind_address_unavailable",
               "Die Konsole hat die Adresse %.40s nicht; die Weboberfläche "
               "lauscht stattdessen auf allen Adressen.", bind_addr);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    brc = bind(srv, (struct sockaddr *)&addr, sizeof(addr));
  }

  if(brc != 0) {
    int eno = errno;
    close(srv);
    /* EADDRINUSE is reported separately so the caller can pick another port
       instead of retrying the same busy one forever. SO_REUSEADDR above only
       covers sockets in TIME_WAIT, not a live listener. */
    if(eno == EADDRINUSE) return -2;
    PS5TM_ERROR("http_bind_failed",
                "Die Weboberfläche konnte Port %u nicht belegen "
                "(Fehler %d: %s).", port, eno, strerror(eno));
    return -1;
  }

  if(listen(srv, 128) != 0) {
    int eno = errno;
    close(srv);
    PS5TM_ERROR("http_listen_failed",
                "listen() auf Port %u fehlgeschlagen (errno %d).", port, eno);
    return -1;
  }

  pthread_mutex_lock(&g_bind_lock);
  snprintf(g_bound_addr, sizeof(g_bound_addr), "%s", bind_addr);
  g_bind_failed[0] = 0;
  pthread_mutex_unlock(&g_bind_lock);
  return srv;
}


/* Where does the setting `addr` stand? 1 = the listener is open for it, 0 = it could not be bound and the old listener
   stayed, -1 = not taken over yet. */
static int
bind_state(const char *addr) {
  pthread_mutex_lock(&g_bind_lock);
  int st = !strcmp(addr, g_bound_addr) ? 1 : !strcmp(addr, g_bind_failed) ? 0 : -1;
  pthread_mutex_unlock(&g_bind_lock);
  return st;
}

/* For PUT /api/v1/config and the import: waits until the accept loop (one-second tick) has taken a changed bind address
   over, at most timeout_ms. 1 = in effect, 0 = could not be bound (the old address stays until the next start), -1 = no
   word within the time. */
int
ps5tm_http_wait_bind(const char *addr, unsigned timeout_ms) {
  uint64_t t0 = ps5tm_mono_ms();
  for(;;) {
    int st = bind_state(addr);
    if(st >= 0) return st;
    if(ps5tm_mono_ms() - t0 >= timeout_ms) return -1;
    usleep(50 * 1000);
  }
}


int
ps5tm_http_port_free(unsigned port) {
  int s = socket(AF_INET, SOCK_STREAM, 0);
  if(s < 0) return 1;                          /* cannot tell; do not stand in the way */

  int one = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

  struct sockaddr_in addr;
  memset(&addr, 0, sizeof(addr));
  addr.sin_family      = AF_INET;
  addr.sin_port        = htons((uint16_t)port);
  addr.sin_addr.s_addr = htonl(INADDR_ANY);
  int free_now = (bind(s, (struct sockaddr *)&addr, sizeof(addr)) == 0);
  close(s);
  return free_now;
}


/* A descriptor kept in reserve for accept() under pressure (F-01); -1 until opened or when /dev/null cannot be opened. */
static int g_spare_fd = -1;

/* accept() failed for lack of resources: free the reserve, take one waiting connection and drop it (the client gets
   a clean close instead of a reset), take the reserve back, pause. Logged at most once a minute. */
static void
accept_shed(int srv, int eno) {
  static uint64_t last_log_ms;
  static unsigned suppressed;
  uint64_t now = ps5tm_mono_ms();
  if(last_log_ms == 0 || now - last_log_ms >= 60000) {
    PS5TM_WARN("http_accept_resource",
               "Die Weboberfläche kann gerade keine neue Verbindung annehmen (Fehler %d: %s, %u weitere seit der "
               "letzten Meldung). Der Zugang bleibt offen; die Konsole hat Dateien, Puffer oder Speicher knapp.",
               eno, strerror(eno), suppressed);
    last_log_ms = now;
    suppressed = 0;
  } else {
    suppressed++;
  }
  if(g_spare_fd >= 0) {
    close(g_spare_fd);
    g_spare_fd = -1;
    int shed = accept(srv, NULL, NULL);
    if(shed >= 0) close(shed);
  }
  g_spare_fd = open("/dev/null", O_RDONLY);
  usleep(250 * 1000);
}

/* Can a client still connect to the listener? The console drops listening sockets when the network changes (Wi-Fi off and on, a
   cable pulled): the process runs on, select() sees nothing wrong, and nobody gets in any more (the same trap PatchDL 0.3.4 fixed
   for its web server). A connect to the socket's own address that is refused says the listener is gone; a timeout or any other
   error says nothing about it. The connection is closed at once, the server reads an empty request and drops it. */
static int
listener_refused(int srv) {
  struct sockaddr_in sa;
  socklen_t          sl = sizeof(sa);
  if(getsockname(srv, (struct sockaddr *)&sa, &sl) != 0 || sa.sin_family != AF_INET) return 0;
  if(sa.sin_addr.s_addr == htonl(INADDR_ANY)) sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  if(fd < 0) return 0;
  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
  int refused = 0;
  if(connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
    if(errno == ECONNREFUSED) refused = 1;
    else if(errno == EINPROGRESS) {
      struct pollfd pfd = { fd, POLLOUT, 0 };
      int err = 0;
      socklen_t el = sizeof(err);
      if(poll(&pfd, 1, 2000) == 1 && getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el) == 0) refused = err == ECONNREFUSED;
    }
  }
  close(fd);
  return refused;
}


/* A refusal by the accept loop itself (over a limit, no thread): the answer goes out without waiting. Reading the rest of
   the request for 100 ms first (close_after_answer_ms) held the only accepting thread each time: a client that kept opening
   connections and sent nothing took the loop away from everybody else, the console's own helpers on 127.x too (audit
   03.12.2026, H-2). The socket is made non-blocking: the short answer fits into its empty send buffer, what of the request
   has arrived already is read away so that the close does not reset the answer, and nothing is waited for. */
static void
refuse_now(int fd, const char *code, const char *message) {
  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
  if(code) ps5tm_http_send_error(fd, 503, code, message);
  shutdown(fd, SHUT_WR);
  char sink[4096];
  for(int i = 0; i < 16 && read(fd, sink, sizeof(sink)) > 0; i++) {}
  close(fd);
}


int
ps5tm_http_run(int srv, unsigned port) {
  PS5TM_INFO("http_started",
             "Weboberfläche gestartet "
             "(Port %u).", port);

  if(g_spare_fd < 0) g_spare_fd = open("/dev/null", O_RDONLY);   /* reserve for accept() under pressure (F-01) */
  unsigned idle = 0;
  for(;;) {
    /* A one-second accept timeout keeps the loop responsive to a port
       change made through the settings page. */
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(srv, &rfds);
    struct timeval tv = { 1, 0 };

    int rc = select(srv + 1, &rfds, NULL, NULL, &tv);

    char want_addr[sizeof(g_config.bind_address)];
    ps5tm_config_lock();
    unsigned desired = g_config.http_port;
    snprintf(want_addr, sizeof(want_addr), "%s", g_config.bind_address);
    ps5tm_config_unlock();
    ps5tm_config_tick();           /* a timed probe session may be due */
    if(desired != port) {
      close(srv);
      PS5TM_INFO("http_rebind",
                 "Port geändert: %u → %u, Server wird neu gebunden.",
                 port, desired);
      return 0;
    }

    /* The bind address changed (H-1). The new listener is opened first and the old one closed only then: connections
       already accepted - the PUT that made the change among them - run on, they do not hang on the listener. Where the
       system does not let two listeners share the port (EADDRINUSE), the old one is closed and the bind loop in main.c
       opens the new one, as on a port change. Any other failure keeps the old listener and says so: the PUT reports it
       (ps5tm_http_wait_bind) and the setting is tried again at the next start. */
    if(bind_state(want_addr) < 0) {
      int nsrv = ps5tm_http_bind(port);
      if(nsrv >= 0) {
        close(srv);
        srv = nsrv;
        idle = 0;
        PS5TM_INFO("http_rebind_address",
                   "Bind-Adresse geändert: Die Weboberfläche lauscht jetzt auf %s (Port %u).", want_addr, port);
        continue;
      }
      if(nsrv == -2) {
        close(srv);
        PS5TM_INFO("http_rebind_address",
                   "Bind-Adresse geändert (%s): Die Weboberfläche wird auf Port %u neu gebunden.", want_addr, port);
        return 0;
      }
      pthread_mutex_lock(&g_bind_lock);
      snprintf(g_bind_failed, sizeof(g_bind_failed), "%s", want_addr);
      pthread_mutex_unlock(&g_bind_lock);
      PS5TM_ERROR("http_rebind_address_failed",
                  "Die Bind-Adresse %s ließ sich nicht übernehmen; die Weboberfläche lauscht weiter auf %s. "
                  "Die Einstellung ist gespeichert und gilt nach dem nächsten Start der App.",
                  want_addr, g_bound_addr[0] ? g_bound_addr : "0.0.0.0");
      continue;
    }

    /* A dead listener does not block — select() returns -1 immediately, every
     * time. `rc <= 0 → continue` then stops being a one-second idle wait and
     * becomes a loop with nothing in it: one core pinned at 100 % inside a
     * program whose entire purpose is to keep the console cool, and the web
     * UI silent while the fan controller carries on regulating.
     *
     * The socket can die under us — the console suspends and resumes, the
     * network drops, the address changes. Nothing here can repair that, so
     * the listener is handed back instead: returning 0 lands in the bind loop
     * in main.c, which is already built to open a fresh one and to wait
     * patiently if it cannot. EINTR is the one case that means nothing at
     * all. */
    if(rc < 0) {
      if(errno == EINTR) continue;
      int eno = errno;
      close(srv);
      PS5TM_WARN("http_listener_lost",
                 "Die Weboberfläche hat ihren Zugang verloren (Fehler %d: %s) "
                 "— das passiert typischerweise nach dem Ruhezustand oder "
                 "einem Netzwerkwechsel. Sie wird auf Port %u neu geöffnet; "
                 "die Lüftersteuerung lief die ganze Zeit weiter.",
                 eno, strerror(eno), port);
      return 0;
    }

    if(rc == 0) {                              /* the one-second idle tick */
      if(++idle >= 10) {                       /* every ten seconds: is the listener still there? */
        idle = 0;
        if(listener_refused(srv)) {
          close(srv);
          PS5TM_WARN("http_listener_refused",
                     "Die Weboberfläche nimmt keine Verbindungen mehr an (die Konsole hat den Zugang nach einem "
                     "Netzwerkwechsel beendet). Sie wird auf Port %u neu geöffnet; die Lüftersteuerung lief weiter.", port);
          return 0;
        }
      }
      continue;
    }
    idle = 0;
    if(!FD_ISSET(srv, &rfds)) continue;

    struct sockaddr_in peer;
    socklen_t peer_len = sizeof(peer);
    memset(&peer, 0, sizeof(peer));
    int cl_fd = accept(srv, (struct sockaddr *)&peer, &peer_len);
    if(cl_fd < 0) {
      /* A single connection going away between select() and accept() is
         routine and says nothing about the listener. Anything else means the
         listener itself is gone, and gets the same treatment as above. */
      if(errno == EINTR || errno == ECONNABORTED ||
         errno == EAGAIN || errno == EWOULDBLOCK) continue;
      int eno = errno;
      /* Running out of descriptors, buffers or memory (audit 11.11.2026, F-01) is a shortage of the whole system,
         not a sign that the listener is gone. Closing it here made things worse: every waiting client got a reset
         and the new socket() often failed on the same shortage. The listener stays; one waiting connection is shed
         with the reserve descriptor, and the loop pauses briefly. */
      if(eno == EMFILE || eno == ENFILE || eno == ENOBUFS || eno == ENOMEM) {
        accept_shed(srv, eno);
        continue;
      }
      close(srv);
      PS5TM_WARN("http_accept_failed",
                 "Die Weboberfläche kann keine Verbindungen mehr annehmen "
                 "(Fehler %d: %s). Sie wird auf Port %u neu geöffnet.",
                 eno, strerror(eno), port);
      return 0;
    }

    int nodelay = 1;
    setsockopt(cl_fd, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));
#ifdef SO_NOSIGPIPE
    /* a peer that hangs up in the middle of an answer costs EPIPE, never a signal: SIGPIPE is ignored and blocked anyway (main.c), this holds even where
       neither applies (the save-data mount takes the default action for its calls, savemnt.c) */
    setsockopt(cl_fd, SOL_SOCKET, SO_NOSIGPIPE, &nodelay, sizeof(nodelay));
#endif

    /* Over the cap: say so and hang up, rather than add another thread. The console itself (127.x: the full-screen app, the console's browser) has
       LOOPBACK_RESERVE places above it, so that clients of the network cannot lock it out (review of 21.11.2026, S3). */
    const int loopback = (ntohl(peer.sin_addr.s_addr) >> 24) == 127;
    if(atomic_load(&g_connections) >= MAX_CONNECTIONS + (loopback ? LOOPBACK_RESERVE : 0)) {
      refuse_now(cl_fd, "too_many_connections", "Zu viele gleichzeitige Verbindungen.");
      continue;
    }
    if(!peer_acquire(peer.sin_addr.s_addr)) {
      refuse_now(cl_fd, "too_many_connections_peer", "Zu viele gleichzeitige Verbindungen von dieser Adresse.");
      continue;
    }
    atomic_fetch_add(&g_connections, 1);

    conn_arg_t *ca = malloc(sizeof(*ca));
    if(!ca) {
      peer_release(peer.sin_addr.s_addr);
      atomic_fetch_sub(&g_connections, 1);
      close(cl_fd);
      continue;
    }
    ca->fd = cl_fd;
    ca->peer = peer.sin_addr.s_addr;

    pthread_t tid;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    /* A stack of known size instead of the system's small default: handlers parse JSON and build answers on it
       (review 15.10.2026; 24 connections at most, so at most 12 MiB). */
    pthread_attr_setstacksize(&attr, 512 * 1024);
    int trc = pthread_create(&tid, &attr, connection_thread, ca);
    if(trc != 0) {
      free(ca);
      peer_release(peer.sin_addr.s_addr);
      atomic_fetch_sub(&g_connections, 1);
      /* The other way a request can die without a trace: no thread, so
         nobody ever reads it. From the outside this is indistinguishable
         from a crashed server, so it gets said out loud. */
      static const char busy[] =
          "HTTP/1.1 503 Service Unavailable\r\n"
          "Content-Type: application/json; charset=utf-8\r\n"
          "Content-Length: 74\r\n"
          "Connection: close\r\n\r\n"
          "{\"ok\":false,\"code\":\"no_thread\","
          "\"message\":\"Kein Arbeitsthread verfügbar.\"}";
      (void)!write(cl_fd, busy, sizeof(busy) - 1);
      PS5TM_ERROR("http_thread_failed",
                  "Eine Anfrage konnte nicht bearbeitet werden, die Konsole "
                  "gab keinen Arbeitsplatz mehr her (Fehler %d). Läuft diese "
                  "App womöglich mehrfach?", trc);
      refuse_now(cl_fd, NULL, NULL);
    }
    pthread_attr_destroy(&attr);
  }
}
