/* WebDAV servers, read only: davvol.h. RFC 4918 (PROPFIND), RFC 9110/9112 (HTTP/1.1, ranges, chunks), RFC 7617 (Basic), RFC 7616 with MD5
 * (Digest). Own code, written for this app. */
#include "davvol.h"

#include <ctype.h>
#include <errno.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>

#include "ftpvol.h"
#include "ps5tm.h"
#include "third_party/libsmb2/lib/md5.h"

#ifndef PS5TM_SMB_CONNECT_S
#define PS5TM_SMB_CONNECT_S 12
#endif
#ifndef PS5TM_SMB_REPLY_S
#define PS5TM_SMB_REPLY_S   30
#endif
#define DC_LINE        8192              /* a header line; what is longer is cut */
#define DC_HEADERS     200
#define DC_TEXT        8192              /* the text of one element: a path with every byte encoded */
#define DC_LIST_BYTES  (64u << 20)
#define DC_LIST_MAX    100000u
#define DC_FRESH_MS    5000              /* a listing answers for its files this long */
#define DC_SKIP        (256u << 10)      /* read over rather than asked for anew */
#define DC_LIST_S      180               /* a listing as a whole: a server that sends a byte now and then holds nobody for ever */
#define DC_SLICE_MS    2000              /* a read hands over what it has after this long */
#define DC_SKIP_MS     30000             /* reading over to a place further on (a server without Range): at least DC_SKIP_MIN in every such while */
#define DC_SKIP_MIN    (1u << 20)

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

typedef struct { char *name; ps5tm_smbstat_t st; } dc_ent_t;
enum { DC_NONE = 0, DC_LEN, DC_CHUNKS, DC_EOF };      /* how the body under way ends */
enum { DC_OPEN = 0, DC_BASIC, DC_DIGEST };

struct ps5tm_dav {
  int       fd;                          /* -1: closed, opened again when needed */
  int       bad, keep, got;              /* got: the server has answered at least one byte */
  char      server[256], user[128], password[256];
  /* the login as the server wants it */
  int       auth, auth_ok, qop, sess;
  unsigned  nc;
  char      realm[256], nonce[1024], opaque[512];
  char      in[16384];
  size_t    in_at, in_n;
  int       body, chunk_begun;
  uint64_t  left;
  char      line[DC_LINE];
  /* the file under way */
  ps5tm_davfile_t *cur;
  uint64_t  pos;
  int       no_range;
  /* the last listing */
  char     *dir;
  dc_ent_t *ent;
  size_t    n, cap;
  unsigned  unread;                      /* entries the server refuses, or whose name is none: counted as left out, as in ftpvol.c */
  uint64_t  listed_ms;
};

struct ps5tm_davfile {
  ps5tm_dav_t *c;
  uint64_t     size;
  int          sure;                     /* a GET named this size itself; else it is what the listing said */
  char         path[];
};

/* what the head of an answer says */
typedef struct {
  int      status, has_len, chunked, coded, basic, digest, stale, qop, sess, has_range;
  uint64_t len, from, total;             /* total 0: not said */
  char     realm[256], nonce[1024], opaque[512];
  char     location[DC_LINE];
} dc_head_t;

static void
dc_scrub(void *p, size_t n) {
  volatile unsigned char *b = p;
  while(n--) *b++ = 0;
}

static uint64_t dc_until(unsigned s) { return ps5tm_mono_ms() + s * 1000ull; }

/* ------------------------------------------------------------------ text */

typedef struct { char *p; size_t n, cap; int bad; } dc_buf_t;

static void
dc_put(dc_buf_t *b, const char *s, size_t n) {
  if(b->bad) return;
  if(b->n + n + 1 > b->cap) {
    size_t cap = b->cap ? b->cap * 2 : 1024;
    while(cap < b->n + n + 1) cap *= 2;
    char *p = malloc(cap);                        /* not realloc: the old one may hold the login */
    if(!p) { b->bad = 1; return; }
    if(b->p) { memcpy(p, b->p, b->n); dc_scrub(b->p, b->n); free(b->p); }
    b->p = p;
    b->cap = cap;
  }
  memcpy(b->p + b->n, s, n);
  b->n += n;
  b->p[b->n] = 0;
}

static void dc_puts(dc_buf_t *b, const char *s) { dc_put(b, s, strlen(s)); }

__attribute__((format(printf, 2, 3))) static void
dc_putf(dc_buf_t *b, const char *fmt, ...) {
  char t[256];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(t, sizeof(t), fmt, ap);
  va_end(ap);
  dc_puts(b, t);
}

static void
dc_quoted(dc_buf_t *b, const char *name, const char *s) {
  dc_putf(b, "%s=\"", name);
  for(; *s; s++) {
    if(*s == '"' || *s == '\\') dc_put(b, "\\", 1);
    dc_put(b, s, 1);
  }
  dc_put(b, "\"", 1);
}

static void dc_free(dc_buf_t *b) { if(b->p) { dc_scrub(b->p, b->n); free(b->p); } memset(b, 0, sizeof(*b)); }

/* A path as a request names it; dir: with a slash at its end. To be freed. */
static char *
dc_encode(const char *path, int dir) {
  static const char hex[] = "0123456789ABCDEF";
  const size_t l = strlen(path);
  char *o = malloc(l * 3 + 3);
  size_t n = 0;
  if(!o) return NULL;
  for(size_t i = 0; i < l; i++) {
    const unsigned char ch = (unsigned char)path[i];
    if((ch < 0x80 && isalnum(ch)) || (ch && strchr("/-._~", ch))) o[n++] = (char)ch;
    else { o[n++] = '%'; o[n++] = hex[ch >> 4]; o[n++] = hex[ch & 15]; }
  }
  if(!n || (dir && o[n - 1] != '/')) o[n++] = '/';
  o[n] = 0;
  return o;
}

static int dc_hex(char ch) { return ch >= '0' && ch <= '9' ? ch - '0' : (ch | 32) >= 'a' && (ch | 32) <= 'f' ? (ch | 32) - 'a' + 10 : -1; }

int
ps5tm_dav_decode(char *s) {
  char *o = s;
  for(; *s; s++) {
    int ch = (unsigned char)*s;
    if(*s == '%' && dc_hex(s[1]) >= 0 && dc_hex(s[2]) >= 0) {
      ch = dc_hex(s[1]) * 16 + dc_hex(s[2]);
      s += 2;
      if(ch == '/') return -1;
    }
    if(ch < 0x20 || ch == 0x7f) return -1;
    *o++ = (char)ch;
  }
  *o = 0;
  return 0;
}

/* ------------------------------------------------------------------ the connection */

static void
dc_hangup(ps5tm_dav_t *c) {
  if(c->fd >= 0) close(c->fd);
  c->fd = -1;
  c->in_at = c->in_n = 0;
  c->body = DC_NONE;
  c->cur = NULL;
}

static int dc_lost(ps5tm_dav_t *c) { dc_hangup(c); c->bad = 1; return PS5TM_SMB_E_LOST; }

/* More from the server into c->in (which is used up): 0, 1 at the end, or -1. */
static int
dc_fill(ps5tm_dav_t *c, uint64_t until) {
  for(;;) {
    if(ps5tm_net_wait(c->fd, POLLIN, until) != 0) return -1;
    const ssize_t r = recv(c->fd, c->in, sizeof(c->in), 0);
    if(r < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
    if(r < 0) return -1;
    c->in_at = 0;
    c->in_n = (size_t)r;
    if(r) c->got = 1;
    return r == 0;
  }
}

static int
dc_line(ps5tm_dav_t *c, uint64_t until) {
  size_t l = 0;
  for(;;) {
    while(c->in_at < c->in_n) {
      const char ch = c->in[c->in_at++];
      if(ch == '\n') {
        while(l && (c->line[l - 1] == '\r' || c->line[l - 1] == ' ')) l--;
        c->line[l] = 0;
        return 0;
      }
      if(l + 1 < sizeof(c->line)) c->line[l++] = (unsigned char)ch >= 0x20 || ch == '\r' ? ch : ' ';
    }
    if(dc_fill(c, until) != 0) return -1;
  }
}

/* The body has been read to its end. */
static void
dc_whole(ps5tm_dav_t *c) {
  c->body = DC_NONE;
  c->cur = NULL;
  if(!c->keep) dc_hangup(c);
}

/* Bytes of the body, 0 at its end, or -1 (the connection is of no more use). */
static ssize_t
dc_body(ps5tm_dav_t *c, void *buf, size_t len) {
  const uint64_t until = dc_until(PS5TM_SMB_REPLY_S);
  if(c->body == DC_NONE || !len) return 0;
  if(c->body == DC_CHUNKS && !c->left) {
    if(c->chunk_begun && (dc_line(c, until) != 0 || c->line[0])) return -1;
    if(dc_line(c, until) != 0 || !isxdigit((unsigned char)c->line[0])) return -1;
    errno = 0;
    c->left = strtoull(c->line, NULL, 16);
    if(errno) return -1;
    c->chunk_begun = 1;
    if(!c->left) {
      for(unsigned i = 0; i < DC_HEADERS; i++) {
        if(dc_line(c, until) != 0) return -1;
        if(!c->line[0]) { dc_whole(c); return 0; }
      }
      return -1;
    }
  }
  if(c->body == DC_LEN && !c->left) { dc_whole(c); return 0; }
  if(c->body != DC_EOF && len > c->left) len = (size_t)c->left;
  ssize_t k;
  if(c->in_at < c->in_n) {
    k = (ssize_t)(c->in_n - c->in_at < len ? c->in_n - c->in_at : len);
    memcpy(buf, c->in + c->in_at, (size_t)k);
    c->in_at += (size_t)k;
  } else {
    for(;;) {
      if(ps5tm_net_wait(c->fd, POLLIN, until) != 0) return -1;
      k = recv(c->fd, buf, len, 0);
      if(k >= 0 || (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)) break;
    }
    if(k < 0) return -1;
    if(!k) {
      if(c->body != DC_EOF) return -1;
      c->keep = 0;
      dc_whole(c);
      return 0;
    }
  }
  if(c->body != DC_EOF) c->left -= (uint64_t)k;
  return k;
}

/* Reads what is left of an answer nobody needs, so that the connection can go on; a long one is cut off. word: is it in the text? */
static int
dc_drain(ps5tm_dav_t *c, const char *word) {
  char b[4097];
  size_t all = 0;
  int found = 0;
  ssize_t k = 0;
  while(c->body != DC_NONE && all < DC_SKIP && (k = dc_body(c, b, sizeof(b) - 1)) > 0) {
    b[k] = 0;
    if(word && strstr(b, word)) found = 1;
    all += (size_t)k;
  }
  if(c->body != DC_NONE) dc_hangup(c);
  return found;
}

static int
dc_send(ps5tm_dav_t *c, const char *b, size_t n) {
  const uint64_t until = dc_until(PS5TM_SMB_REPLY_S);
  for(size_t off = 0; off < n;) {
    const ssize_t k = send(c->fd, b + off, n - off, MSG_NOSIGNAL);
    if(k > 0) off += (size_t)k;
    else if(k < 0 && errno == EINTR) continue;
    else if(k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) && !ps5tm_net_wait(c->fd, POLLOUT, until)) continue;
    else return -1;
  }
  return 0;
}

/* ------------------------------------------------------------------ the login */

/* The end of one challenge of a WWW-Authenticate line. */
static void
dc_offer(dc_head_t *h, const char *scheme, const dc_head_t *x, int unknown) {
  if(!strcasecmp(scheme, "Basic")) h->basic = 1;
  if(strcasecmp(scheme, "Digest") || h->digest || unknown || !x->nonce[0]) return;
  h->digest = 1;
  h->stale = x->stale;
  h->qop = x->qop;
  h->sess = x->sess;
  memcpy(h->realm, x->realm, sizeof(h->realm));
  memcpy(h->nonce, x->nonce, sizeof(h->nonce));
  memcpy(h->opaque, x->opaque, sizeof(h->opaque));
}

/* `Digest realm="a", nonce="b", qop="auth", Basic realm="c"`: several in one line are allowed. */
static void
dc_challenges(dc_head_t *h, const char *s) {
  dc_head_t *x = calloc(1, sizeof(*x));
  char scheme[32] = "", word[32], val[1024];
  int unknown = 0;                                /* an algorithm or a qop this client does not know */
  if(!x) return;
  while(*s) {
    s += strspn(s, " ,\t");
    const size_t w = strcspn(s, " ,\t=");
    if(!w) { if(*s) s++; continue; }
    snprintf(word, sizeof(word), "%.*s", (int)(w > 31 ? 31 : w), s);
    s += w;
    const char *eq = s + strspn(s, " \t");
    if(*eq != '=') {
      dc_offer(h, scheme, x, unknown);
      snprintf(scheme, sizeof(scheme), "%s", word);
      memset(x, 0, sizeof(*x));
      unknown = 0;
      continue;
    }
    s = eq + 1 + strspn(eq + 1, " \t");
    size_t n = 0;
    if(*s == '"') {
      for(s++; *s && *s != '"'; s++) {
        if(*s == '\\' && s[1]) s++;
        if(n + 1 < sizeof(val)) val[n++] = *s;
      }
      if(*s) s++;
    } else for(; *s && !strchr(" ,\t", *s); s++) if(n + 1 < sizeof(val)) val[n++] = *s;
    val[n] = 0;
    if(!strcasecmp(word, "realm")) snprintf(x->realm, sizeof(x->realm), "%.255s", val);
    else if(!strcasecmp(word, "nonce")) snprintf(x->nonce, sizeof(x->nonce), "%s", val);
    else if(!strcasecmp(word, "opaque")) snprintf(x->opaque, sizeof(x->opaque), "%.511s", val);
    else if(!strcasecmp(word, "stale")) x->stale = !strcasecmp(val, "true");
    else if(!strcasecmp(word, "algorithm")) {
      x->sess = !strcasecmp(val, "MD5-sess");
      if(!x->sess && strcasecmp(val, "MD5")) unknown = 1;
    } else if(!strcasecmp(word, "qop")) {
      for(const char *q = val; *q;) {
        q += strspn(q, " ,");
        const size_t l = strcspn(q, " ,");
        if(l == 4 && !strncasecmp(q, "auth", 4)) x->qop = 1;
        q += l;
      }
      if(!x->qop && val[0]) unknown = 1;
    }
  }
  dc_offer(h, scheme, x, unknown);
  free(x);
}

static void
dc_md5(char out[33], const char *const *part, size_t n) {
  struct MD5Context m;
  unsigned char d[16];
  MD5Init(&m);
  for(size_t i = 0; i < n; i++) MD5Update(&m, (const unsigned char *)part[i], (unsigned)strlen(part[i]));
  MD5Final(d, &m);
  for(int i = 0; i < 16; i++) snprintf(out + i * 2, 3, "%02x", d[i]);
  dc_scrub(&m, sizeof(m));
}
#define DC_MD5(out, ...) dc_md5(out, (const char *const[]){ __VA_ARGS__ }, sizeof((const char *const[]){ __VA_ARGS__ }) / sizeof(char *))

static void
dc_base64(dc_buf_t *b, const char *s, size_t n) {
  static const char a[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  for(size_t i = 0; i < n; i += 3) {
    const unsigned v = (unsigned)(unsigned char)s[i] << 16 | (i + 1 < n ? (unsigned)(unsigned char)s[i + 1] << 8 : 0) | (i + 2 < n ? (unsigned char)s[i + 2] : 0);
    const char q[4] = { a[v >> 18], a[v >> 12 & 63], i + 1 < n ? a[v >> 6 & 63] : '=', i + 2 < n ? a[v & 63] : '=' };
    dc_put(b, q, 4);
  }
}

static void
dc_authorize(ps5tm_dav_t *c, dc_buf_t *b, const char *verb, const char *target) {
  if(c->auth == DC_BASIC) {
    char pair[sizeof(c->user) + sizeof(c->password) + 1];
    const int n = snprintf(pair, sizeof(pair), "%s:%s", c->user, c->password);
    dc_puts(b, "Authorization: Basic ");
    dc_base64(b, pair, (size_t)n);
    dc_puts(b, "\r\n");
    dc_scrub(pair, sizeof(pair));
  } else if(c->auth == DC_DIGEST) {
    char ha1[33], ha2[33], resp[33], cn[33], nc[16], seed[80];
    snprintf(nc, sizeof(nc), "%08x", ++c->nc);
    snprintf(seed, sizeof(seed), "%llu %p", (unsigned long long)ps5tm_mono_ms(), (void *)c);
    DC_MD5(cn, seed, nc, c->nonce);
    DC_MD5(ha1, c->user, ":", c->realm, ":", c->password);
    if(c->sess) DC_MD5(ha1, ha1, ":", c->nonce, ":", cn);
    DC_MD5(ha2, verb, ":", target);
    if(c->qop) DC_MD5(resp, ha1, ":", c->nonce, ":", nc, ":", cn, ":auth:", ha2);
    else DC_MD5(resp, ha1, ":", c->nonce, ":", ha2);
    dc_puts(b, "Authorization: Digest ");
    dc_quoted(b, "username", c->user);
    dc_quoted(b, ", realm", c->realm);
    dc_quoted(b, ", nonce", c->nonce);
    dc_quoted(b, ", uri", target);
    dc_quoted(b, ", response", resp);
    dc_puts(b, c->sess ? ", algorithm=MD5-sess" : ", algorithm=MD5");
    if(c->opaque[0]) dc_quoted(b, ", opaque", c->opaque);
    if(c->qop) dc_putf(b, ", qop=auth, nc=%s", nc);
    if(c->qop || c->sess) dc_quoted(b, ", cnonce", cn);
    dc_puts(b, "\r\n");
    dc_scrub(ha1, sizeof(ha1));
  }
}

/* 401: 0 when asking again makes sense, else why not. */
static int
dc_denied(ps5tm_dav_t *c, const dc_head_t *h) {
  if(!c->user[0]) return PS5TM_SMB_E_GUEST;
  if(!h->digest && !h->basic) return PS5TM_SMB_E_AUTH;
  /* once more after a login that was refused only when it is not the password: the nonce is too old */
  if(c->auth && !(h->digest && (h->stale || c->auth_ok))) return PS5TM_SMB_E_LOGIN;
  c->auth_ok = 0;
  c->auth = h->digest ? DC_DIGEST : DC_BASIC;
  c->qop = h->qop;
  c->sess = h->sess;
  c->nc = 0;
  memcpy(c->realm, h->realm, sizeof(c->realm));
  memcpy(c->nonce, h->nonce, sizeof(c->nonce));
  memcpy(c->opaque, h->opaque, sizeof(c->opaque));
  return 0;
}

/* ------------------------------------------------------------------ one request */

/* The value of the header line in c->line when it is that one, else NULL. */
static const char *
dc_value(const ps5tm_dav_t *c, const char *name) {
  const size_t l = strlen(name);
  if(strncasecmp(c->line, name, l) || c->line[l] != ':') return NULL;
  return c->line + l + 1 + strspn(c->line + l + 1, " \t");
}

/* The head of an answer: 0, -1 (the connection is gone), or an error when this is no HTTP. */
static int
dc_head(ps5tm_dav_t *c, dc_head_t *h) {
  const uint64_t until = dc_until(PS5TM_SMB_REPLY_S);
  const char *v;
  for(unsigned more = 0; more < 10; more++) {
    memset(h, 0, sizeof(*h));
    if(c->in_at >= c->in_n && dc_fill(c, until) != 0) return -1;
    if(c->in[c->in_at] == 0x15) return PS5TM_SMB_E_HTTPS;            /* an alert of TLS */
    if(c->in[c->in_at] != 'H') return PS5TM_SMB_E_NODAV;
    if(dc_line(c, until) != 0) return -1;
    if(strncmp(c->line, "HTTP/1.", 7) || c->line[8] != ' ' || !isdigit((unsigned char)c->line[9])) return PS5TM_SMB_E_NODAV;
    h->status = atoi(c->line + 9);
    c->keep = c->line[7] != '0';
    unsigned i = 0;
    for(; i < DC_HEADERS; i++) {
      if(dc_line(c, until) != 0) return -1;
      if(!c->line[0]) break;
      if((v = dc_value(c, "Content-Length")) && isdigit((unsigned char)*v)) { h->has_len = 1; h->len = strtoull(v, NULL, 10); }
      else if((v = dc_value(c, "Transfer-Encoding"))) h->chunked = strcasestr(v, "chunked") != NULL;
      else if((v = dc_value(c, "Content-Encoding"))) h->coded = *v && strcasecmp(v, "identity");
      else if((v = dc_value(c, "Connection"))) c->keep = strcasestr(v, "close") ? 0 : strcasestr(v, "keep-alive") ? 1 : c->keep;
      else if((v = dc_value(c, "Location"))) snprintf(h->location, sizeof(h->location), "%s", v);
      else if((v = dc_value(c, "WWW-Authenticate"))) dc_challenges(h, v);
      else if((v = dc_value(c, "Content-Range")) && !strncasecmp(v, "bytes ", 6) && isdigit((unsigned char)v[6])) {
        h->has_range = 1;
        h->from = strtoull(v + 6, NULL, 10);
        v = strchr(v, '/');
        h->total = v && isdigit((unsigned char)v[1]) ? strtoull(v + 1, NULL, 10) : 0;
      }
    }
    if(i == DC_HEADERS) return -1;
    if(h->status / 100 != 1) break;
  }
  c->left = h->chunked ? 0 : h->len;
  c->chunk_begun = 0;
  c->body = h->status == 204 || h->status == 304 ? DC_NONE : h->chunked ? DC_CHUNKS : h->has_len ? DC_LEN : DC_EOF;
  if(c->body == DC_LEN && !c->left) c->body = DC_NONE;
  if(c->body == DC_NONE) dc_whole(c);
  return 0;
}

static const char k_ask[] =
  "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<D:propfind xmlns:D=\"DAV:\"><D:prop><D:resourcetype/><D:getcontentlength/><D:getlastmodified/></D:prop></D:propfind>";

/* The path a redirect names, when it is on this server: *target is replaced. */
static int
dc_moved(const ps5tm_dav_t *c, const dc_head_t *h, char **target) {
  const char *l = h->location;
  if(!strncasecmp(l, "https:", 6)) return PS5TM_SMB_E_HTTPS;
  if(!strncasecmp(l, "http://", 7)) {
    char mine[256], its[256];
    l += 7;
    const size_t n = strcspn(l, "/?#");
    snprintf(its, sizeof(its), "%.*s", (int)(n > 255 ? 255 : n), l);
    snprintf(mine, sizeof(mine), "%s", c->server);
    char *p = its[0] ? strstr(its, ":80") : NULL;
    if(p && !p[3]) *p = 0;
    p = strstr(mine, ":80");
    if(p && !p[3]) *p = 0;
    if(strcasecmp(mine, its)) return PS5TM_SMB_E_NODAV;               /* another server never gets the login */
    l += n;
  }
  if(*l != '/' || l[1] == '/') return PS5TM_SMB_E_NODAV;
  char *t = strdup(l);
  if(!t) return ENOMEM;
  t[strcspn(t, "#")] = 0;
  for(const unsigned char *p = (const unsigned char *)t; *p; p++) if(*p <= ' ' || *p >= 0x7f) { free(t); return PS5TM_SMB_E_NODAV; }
  free(*target);
  *target = t;
  return 0;
}

/* Asks, with the login and along redirects, and gives the last answer's head; its body is still to be read. */
static int
dc_ask(ps5tm_dav_t *c, const char *verb, const char *path, int dir, int depth, uint64_t from, dc_head_t *h) {
  if(c->bad) return PS5TM_SMB_E_LOST;
  char *target = dc_encode(path, dir);
  if(!target) return ENOMEM;
  int err = 0;
  unsigned moved = 0, asked = 0;
  for(;;) {
    if(c->body != DC_NONE) dc_hangup(c);          /* a transfer that was left */
    c->cur = NULL;
    const int fresh = c->fd < 0;
    if(fresh && (err = ps5tm_net_connect(c->server, "80", dc_until(PS5TM_SMB_CONNECT_S), &c->fd, NULL, NULL)) != 0) { c->fd = -1; c->bad = 1; break; }
    dc_buf_t b = { 0 };
    dc_putf(&b, "%s ", verb);
    dc_puts(&b, target);
    dc_puts(&b, " HTTP/1.1\r\nHost: ");
    dc_puts(&b, c->server);
    dc_puts(&b, "\r\nUser-Agent: PS5-Cooling-Center\r\nAccept: */*\r\nAccept-Encoding: identity\r\n");
    dc_authorize(c, &b, verb, target);
    if(from) dc_putf(&b, "Range: bytes=%llu-\r\n", (unsigned long long)from);
    if(depth >= 0) dc_putf(&b, "Depth: %d\r\nContent-Type: application/xml; charset=utf-8\r\nContent-Length: %zu\r\n", depth, sizeof(k_ask) - 1);
    dc_puts(&b, "\r\n");
    if(depth >= 0) dc_puts(&b, k_ask);
    if(b.bad) { dc_free(&b); err = ENOMEM; break; }
    c->got = 0;
    int r = dc_send(c, b.p, b.n);
    dc_free(&b);
    r = r && !fresh ? -1 : dc_head(c, h);   /* a refusal can come while the question is still being sent */
    if(r < 0) {
      const int again = !fresh && !c->got;        /* a server closes a connection that was idle: not an error */
      dc_hangup(c);
      if(again) continue;
      err = dc_lost(c);
      break;
    }
    if(r > 0) { dc_hangup(c); c->bad = 1; err = r; break; }
    if(h->status == 401) {
      (void)dc_drain(c, NULL);
      err = ++asked > 3 ? PS5TM_SMB_E_LOGIN : dc_denied(c, h);
      if(err) { c->bad = 1; break; }
      continue;
    }
    if(c->auth) c->auth_ok = 1;
    if(h->status == 301 || h->status == 302 || h->status == 307 || h->status == 308) {
      (void)dc_drain(c, NULL);
      err = ++moved > 3 ? PS5TM_SMB_E_NODAV : dc_moved(c, h, &target);
      if(err) break;
      continue;
    }
    break;
  }
  free(target);
  return err;
}

/* What a refusal means; the rest of the answer is read. */
static int
dc_refused(ps5tm_dav_t *c, int status) {
  const int tls = dc_drain(c, status == 400 ? "HTTPS" : NULL);
  switch(status) {
    case 400: return tls ? PS5TM_SMB_E_HTTPS : EIO;
    case 403: return PS5TM_SMB_E_DENIED;
    case 404: case 409: case 410: return ENOENT;
    case 416: return PS5TM_SMB_E_LOST;            /* shorter than it was: it has changed */
    case 423: return PS5TM_SMB_E_LOCKED;
    case 429: case 503: return PS5TM_SMB_E_BUSY;
    default:  return status / 100 == 5 && status != 501 ? EIO : PS5TM_SMB_E_NODAV;
  }
}

/* ------------------------------------------------------------------ the answer to PROPFIND */

typedef struct { char *path; ps5tm_smbstat_t st; } dc_found_t;

typedef struct {
  dc_found_t *f;
  size_t      n, cap;
  int         begun, ended, err;
  /* where the reading stands */
  int         resp, stat, res, take;     /* inside <response>, <propstat>, <resourcetype>; take: text is wanted */
  int         good, gone, code, dir;     /* of the response (gone: "404", deleted since); of the propstat */
  unsigned    unread;                    /* responses that name nothing the app can take */
  uint64_t    size;
  int64_t     mtime;
  dc_found_t  one;
  char        href[DC_TEXT], text[DC_TEXT];
  size_t      tn;
} dc_xml_t;

/* "Tue, 14 Nov 2023 22:13:20 GMT"; 0: not understood */
static int64_t
dc_time(const char *s) {
  static const char mon[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
  int d, y, h, m, sec;
  char name[4];
  s = strchr(s, ',');
  if(!s || sscanf(s + 1, " %2d%*1[ -]%3[A-Za-z]%*1[ -]%4d %2d:%2d:%2d", &d, name, &y, &h, &m, &sec) != 6) return 0;
  const char *at = strstr(mon, name);
  if(!at || strlen(name) != 3 || (at - mon) % 3 || y < 1970 || y > 9999) return 0;
  const int mo = (int)(at - mon) / 3 + 1;
  const int64_t yy = y - (mo <= 2), era = yy / 400, yoe = yy - era * 400, doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  return (era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468) * 86400 + h * 3600 + m * 60 + sec;
}

/* "http://nas/dav/a%20b/" -> "/dav/a b" (the top one: ""); 0, or -1 for one that is not a clean path */
static int
dc_href(char *s) {
  char *p = s + strspn(s, " \t\r\n"), *o = s;
  size_t n = strlen(p);
  while(n && strchr(" \t\r\n", p[n - 1])) p[--n] = 0;
  char *host = strstr(p, "://");
  if(host && host < p + strcspn(p, "/")) p = host + 3 + strcspn(host + 3, "/");
  if(*p && *p != '/') return -1;
  while(*p) {                                     /* part by part: a slash inside a code is no new part */
    p += strspn(p, "/");
    const size_t l = strcspn(p, "/");
    if(!l) break;
    char *next = p + l;
    const char end = *next;
    *next = 0;
    if(ps5tm_dav_decode(p) != 0 || !strcmp(p, ".") || !strcmp(p, "..") || !*p) return -1;
    const size_t k = strlen(p);
    *o++ = '/';
    memmove(o, p, k);
    o += k;
    *next = end;
    p = next;
  }
  *o = 0;
  return 0;
}

static int
dc_is(const char *name, size_t n, const char *want) {
  const char *colon = memchr(name, ':', n);
  if(colon) { n -= (size_t)(colon + 1 - name); name = colon + 1; }
  return strlen(want) == n && !strncmp(name, want, n);
}

static void
dc_start(dc_xml_t *x, const char *nm, size_t n) {
  if(!x->begun) {
    if(!dc_is(nm, n, "multistatus")) x->err = PS5TM_SMB_E_NODAV;
    x->begun = 1;
  } else if(dc_is(nm, n, "response")) {
    x->resp = 1;
    x->good = x->gone = x->stat = x->res = 0;
    x->href[0] = 0;
    memset(&x->one, 0, sizeof(x->one));
    x->one.st.type = 'f';
  } else if(x->resp && dc_is(nm, n, "propstat")) { x->stat = 1; x->code = 0; x->dir = 0; x->size = 0; x->mtime = 0; }
  else if(x->stat && dc_is(nm, n, "resourcetype")) x->res = 1;
  else if(x->res && dc_is(nm, n, "collection")) x->dir = 1;
  if(x->resp && (dc_is(nm, n, "href") || dc_is(nm, n, "status") || dc_is(nm, n, "getcontentlength") || dc_is(nm, n, "getlastmodified"))) {
    x->take = 1;
    x->tn = 0;
    x->text[0] = 0;
  }
}

static void
dc_end(dc_xml_t *x, const char *nm, size_t n) {
  const char *t = x->text + strspn(x->text, " \t\r\n");
  if(dc_is(nm, n, "multistatus")) x->ended = 1;
  if(!x->resp) return;
  if(x->take && dc_is(nm, n, "href") && !x->stat && !x->href[0]) memcpy(x->href, x->text, x->tn + 1);
  else if(x->take && x->stat && dc_is(nm, n, "status")) { t = strchr(t, ' '); x->code = t ? atoi(t + 1) : 0; }
  else if(x->take && dc_is(nm, n, "status")) { t = strchr(t, ' '); const int code = t ? atoi(t + 1) : 0; x->gone = code == 404 || code == 410; }
  else if(x->take && x->stat && dc_is(nm, n, "getcontentlength")) x->size = isdigit((unsigned char)*t) ? strtoull(t, NULL, 10) : 0;
  else if(x->take && x->stat && dc_is(nm, n, "getlastmodified")) x->mtime = dc_time(t);
  else if(dc_is(nm, n, "resourcetype")) x->res = 0;
  else if(x->stat && dc_is(nm, n, "propstat")) {
    x->stat = 0;
    if(!x->code || x->code / 100 == 2) {
      x->good = 1;
      if(x->dir) x->one.st.type = 'd';
      if(x->size) x->one.st.size = x->size;
      if(x->mtime) x->one.st.mtime = x->mtime;
    }
  } else if(dc_is(nm, n, "response")) {
    x->resp = 0;
    if(!x->good || !x->href[0] || dc_href(x->href) != 0) {
      if(!x->gone && ++x->unread > DC_LIST_MAX) x->err = PS5TM_SMB_E_BIG;
      x->take = 0;
      return;
    }
    if(x->n >= DC_LIST_MAX + 1) { x->err = PS5TM_SMB_E_BIG; return; }
    if(x->n == x->cap) {
      const size_t cap = x->cap ? x->cap * 2 : 64;
      dc_found_t *f = realloc(x->f, cap * sizeof(*f));
      if(!f) { x->err = ENOMEM; return; }
      x->f = f;
      x->cap = cap;
    }
    if(x->one.st.type == 'd') x->one.st.size = 0;
    if(!(x->one.path = strdup(x->href))) { x->err = ENOMEM; return; }
    x->f[x->n++] = x->one;
  }
  x->take = 0;
}

static void
dc_char(dc_xml_t *x, unsigned long ch) {
  char u[4];
  size_t n;
  if(ch < 0x80) { u[0] = (char)ch; n = 1; }
  else if(ch < 0x800) { u[0] = (char)(0xC0 | ch >> 6); u[1] = (char)(0x80 | (ch & 63)); n = 2; }
  else if(ch < 0x10000) { u[0] = (char)(0xE0 | ch >> 12); u[1] = (char)(0x80 | (ch >> 6 & 63)); u[2] = (char)(0x80 | (ch & 63)); n = 3; }
  else { u[0] = (char)(0xF0 | (ch >> 18 & 7)); u[1] = (char)(0x80 | (ch >> 12 & 63)); u[2] = (char)(0x80 | (ch >> 6 & 63)); u[3] = (char)(0x80 | (ch & 63)); n = 4; }
  if(!ch || x->tn + n >= sizeof(x->text)) { x->take = 0; return; }      /* no name can be that long, or hold a zero: left out */
  memcpy(x->text + x->tn, u, n);
  x->tn += n;
  x->text[x->tn] = 0;
}

static void
dc_chars(dc_xml_t *x, const char *s, size_t n, int raw) {
  static const struct { const char *name; char ch; } k[] = { { "amp;", '&' }, { "lt;", '<' }, { "gt;", '>' }, { "quot;", '"' }, { "apos;", '\'' } };
  if(!x->take) return;
  for(size_t i = 0; i < n; i++) {
    if(s[i] != '&' || raw) {
      if(!s[i] || x->tn + 1 >= sizeof(x->text)) { x->take = 0; return; }
      x->text[x->tn++] = s[i];
      x->text[x->tn] = 0;
      continue;
    }
    char e[12];
    size_t l = 0;
    while(l + 1 < sizeof(e) && i + 1 + l < n) { e[l] = s[i + 1 + l]; if(e[l++] == ';') break; }
    e[l] = 0;
    if(e[0] == '#') {
      const unsigned long ch = e[1] == 'x' || e[1] == 'X' ? strtoul(e + 2, NULL, 16) : strtoul(e + 1, NULL, 10);
      dc_char(x, ch < 0x110000 ? ch : 0);
      i += l;
      continue;
    }
    for(size_t j = 0; j < sizeof(k) / sizeof(k[0]); j++) if(!strcmp(e, k[j].name)) { dc_char(x, (unsigned char)k[j].ch); i += l; break; }
  }
}

/* Three characters before end; the console has no memmem. */
static const char *
dc_find(const char *s, const char *end, const char *what) {
  for(; end - s >= 3; s++) if(!memcmp(s, what, 3)) return s;
  return NULL;
}

/* Reads the elements it needs; the names' prefixes (D:, d:, lp1:, none) are the server's business. Entities of a DOCTYPE are never replaced. */
static int
dc_xml(dc_xml_t *x, const char *s, size_t n) {
  const char *const end = s + n;
  while(s < end && !x->err && !x->ended) {
    const char *lt = memchr(s, '<', (size_t)(end - s));
    if(!lt) break;
    dc_chars(x, s, (size_t)(lt - s), 0);
    s = lt + 1;
    const size_t left = (size_t)(end - s);
    const char *z = NULL;
    if(left >= 3 && !strncmp(s, "!--", 3)) { z = dc_find(s + 3, end, "-->"); if(!z) break; s = z + 3; continue; }
    if(left >= 8 && !strncmp(s, "![CDATA[", 8)) { z = dc_find(s + 8, end, "]]>"); if(!z) break; dc_chars(x, s + 8, (size_t)(z - s - 8), 1); s = z + 3; continue; }
    char q = 0;
    for(z = s; z < end && (q || *z != '>'); z++) {                    /* ">" may stand inside an attribute */
      if(q) { if(*z == q) q = 0; }
      else if(*z == '"' || *z == '\'') q = *z;
    }
    if(z >= end) break;
    if(*s != '?' && *s != '!') {
      const int close = *s == '/';
      const char *nm = s + close;
      size_t l = 0;
      while(nm + l < z && !strchr(" \t\r\n/", nm[l])) l++;
      if(!close) dc_start(x, nm, l);
      if(!x->err && (close || z[-1] == '/')) dc_end(x, nm, l);
    }
    s = z + 1;
  }
  return x->err ? x->err : !x->begun ? PS5TM_SMB_E_NODAV : !x->ended ? PS5TM_SMB_E_LOST : 0;      /* half an answer is no whole folder */
}

static void
dc_xml_free(dc_xml_t *x) {
  if(!x) return;
  for(size_t i = 0; i < x->n; i++) free(x->f[i].path);
  free(x->f);
  free(x);
}

/* PROPFIND: what the server names, as clean paths. */
static int
dc_propfind(ps5tm_dav_t *c, const char *path, int depth, dc_xml_t **out) {
  *out = NULL;
  dc_head_t *h = malloc(sizeof(*h));
  dc_xml_t *x = calloc(1, sizeof(*x));
  char *b = NULL;
  size_t n = 0, cap = 0;
  int err = h && x ? dc_ask(c, "PROPFIND", path, depth > 0, depth, 0, h) : ENOMEM;
  if(!err && h->status != 207) err = dc_refused(c, h->status);
  else if(!err && h->coded) { dc_hangup(c); err = PS5TM_SMB_E_NODAV; }
  const uint64_t all = dc_until(DC_LIST_S);
  while(!err && c->body != DC_NONE) {
    if(ps5tm_mono_ms() > all) { err = dc_lost(c); break; }
    if(n == cap) {
      cap = cap ? cap * 2 : 65536;
      char *nb = cap > DC_LIST_BYTES ? NULL : realloc(b, cap);
      if(!nb) { err = cap > DC_LIST_BYTES ? PS5TM_SMB_E_BIG : ENOMEM; dc_hangup(c); break; }
      b = nb;
    }
    const ssize_t k = dc_body(c, b + n, cap - n);
    if(k < 0) err = dc_lost(c);
    else n += (size_t)k;
  }
  if(!err) err = dc_xml(x, b ? b : "", n);
  free(b);
  free(h);
  if(err) { dc_xml_free(x); return err; }
  *out = x;
  return 0;
}

/* ------------------------------------------------------------------ folders */

static void
dc_forget(ps5tm_dav_t *c) {
  for(size_t i = 0; i < c->n; i++) free(c->ent[i].name);
  free(c->ent);
  free(c->dir);
  c->ent = NULL;
  c->dir = NULL;
  c->n = c->cap = 0;
  c->unread = 0;
}

/* p is directly in the folder up (up: l characters): its name, else NULL */
static const char *
dc_child(const char *p, const char *up, size_t l) {
  const char *s = strrchr(p, '/');
  return s && (size_t)(s - p) == l && !strncmp(p, up, l) && s[1] ? s + 1 : NULL;
}

/* entry i has another one in it */
static int
dc_above(const dc_xml_t *x, size_t i) {
  const size_t l = strlen(x->f[i].path);
  for(size_t k = 0; k < x->n; k++) if(k != i && dc_child(x->f[k].path, x->f[i].path, l)) return 1;
  return 0;
}

/* The folder itself is one of the entries, usually named as it was asked for. Behind a proxy or after a redirect it has another path: then it is
   the one with the same name, the shortest one, or, when the server leaves it out, the one above them. */
static const char *
dc_base(const dc_xml_t *x, const char *want, size_t *len) {
  size_t s = 0;
  *len = strlen(want);
  while(*len && want[*len - 1] == '/') --*len;
  for(size_t i = 0; i < x->n; i++) {
    if(strlen(x->f[i].path) == *len && !strncmp(x->f[i].path, want, *len)) return want;
    if(strlen(x->f[i].path) < strlen(x->f[s].path)) s = i;
  }
  if(!x->n) return want;
  if(x->n == 1 && dc_child(x->f[0].path, want, *len)) return want;
  size_t nm = *len;
  while(nm && want[nm - 1] != '/') nm--;
  for(size_t i = 0; *len > nm && i < x->n; i++) {                     /* a folder with the same name that has one of the others in it */
    const char *p = x->f[i].path, *q = strrchr(p, '/');
    if(x->f[i].st.type == 'd' && q && strlen(q + 1) == *len - nm && !strncmp(q + 1, want + nm, *len - nm) && dc_above(x, i)) { *len = strlen(p); return p; }
  }
  const char *p = x->f[s].path;
  const int up = x->n == 1 || dc_above(x, s);
  *len = up ? strlen(p) : (size_t)(strrchr(p, '/') ? strrchr(p, '/') - p : 0);
  return p;
}

static int
dc_list(ps5tm_dav_t *c, const char *path) {
  dc_xml_t *x;
  int err = dc_propfind(c, path, 1, &x);
  if(err) return err;
  dc_forget(c);
  size_t bl;
  const char *base = dc_base(x, path, &bl);
  for(size_t i = 0; !err && i < x->n; i++) {
    if(strlen(x->f[i].path) == bl && !strncmp(x->f[i].path, base, bl)) { if(x->f[i].st.type != 'd') err = ENOTDIR; continue; }
    const char *nm = dc_child(x->f[i].path, base, bl);
    if(!nm) continue;                             /* not from this folder: a server may send anything */
    if(c->n >= DC_LIST_MAX) { err = PS5TM_SMB_E_BIG; break; }
    if(c->n == c->cap) {
      const size_t cap = c->cap ? c->cap * 2 : 64;
      dc_ent_t *e = realloc(c->ent, cap * sizeof(*e));
      if(!e) { err = ENOMEM; break; }
      c->ent = e;
      c->cap = cap;
    }
    if(!(c->ent[c->n].name = strdup(nm))) { err = ENOMEM; break; }
    c->ent[c->n++].st = x->f[i].st;
  }
  const unsigned unread = x->unread;
  dc_xml_free(x);
  if(!err && !(c->dir = strdup(path))) err = ENOMEM;
  if(err) dc_forget(c);
  else { c->listed_ms = ps5tm_mono_ms(); c->unread = unread; }
  return err;
}

int
ps5tm_dav_stat(ps5tm_dav_t *c, const char *path, ps5tm_smbstat_t *st) {
  memset(st, 0, sizeof(*st));
  if(c->bad) return PS5TM_SMB_E_LOST;
  const char *nm = strrchr(path, '/');
  if(c->dir && nm && ps5tm_mono_ms() - c->listed_ms < DC_FRESH_MS) {
    const size_t l = nm == path ? 1 : (size_t)(nm - path);
    for(size_t i = 0; strlen(c->dir) == l && !strncmp(c->dir, path, l) && i < c->n; i++)
      if(!strcmp(c->ent[i].name, nm + 1)) { *st = c->ent[i].st; return 0; }
  }
  dc_xml_t *x;
  const int err = dc_propfind(c, path, 0, &x);
  if(err) return err;
  if(x->n) *st = x->f[0].st;
  const int none = !x->n;
  dc_xml_free(x);
  return none ? ENOENT : 0;
}

int
ps5tm_dav_list(ps5tm_dav_t *c, const char *path, int (*cb)(void *ctx, const char *name, const ps5tm_smbstat_t *st), void *ctx) {
  if(c->bad) return PS5TM_SMB_E_LOST;
  int rc = dc_list(c, path);
  for(size_t i = 0; !rc && i < c->n; i++) rc = cb(ctx, c->ent[i].name, &c->ent[i].st);
  /* a name longer than any the app takes: the callers count such an entry as one that was left out, and say so (as in ftpvol.c, 30.12.2026) */
  if(!rc && c->unread) {
    char odd[400];
    ps5tm_smbstat_t st;
    memset(odd, '?', sizeof(odd) - 1);
    odd[sizeof(odd) - 1] = 0;
    memset(&st, 0, sizeof(st));
    st.type = 'o';
    for(unsigned i = 0; !rc && i < c->unread; i++) rc = cb(ctx, odd, &st);
  }
  return rc;
}

/* ------------------------------------------------------------------ files */

/* GET from that byte on; afterwards the body stands at c->pos. *len: the size of the whole file, when the server said it. */
static int
dc_get(ps5tm_davfile_t *f, uint64_t from, int *known, uint64_t *len) {
  ps5tm_dav_t *c = f->c;
  dc_head_t *h = malloc(sizeof(*h));
  *known = 0;
  int err = h ? dc_ask(c, "GET", f->path, 0, -1, from, h) : ENOMEM;
  if(!err && h->status != 200 && h->status != 206 && h->status != 204) err = dc_refused(c, h->status);
  else if(!err && (h->coded || (h->status == 206 && (!h->has_range || h->from != from)))) { dc_hangup(c); err = EIO; }
  if(!err) {
    c->pos = h->status == 206 ? from : 0;
    if(from && h->status == 200) c->no_range = 1;
    if(h->status == 206) { *known = h->total != 0; *len = h->total; }
    else if(h->status == 204) { *known = 1; *len = 0; }
    else { *known = h->has_len && !h->chunked; *len = h->len; }
    c->cur = c->body != DC_NONE ? f : NULL;
  }
  free(h);
  return err;
}

int
ps5tm_dav_fopen(ps5tm_dav_t *c, const char *path, ps5tm_davfile_t **out, uint64_t *size) {
  ps5tm_smbstat_t st;
  *out = NULL;
  int e = ps5tm_dav_stat(c, path, &st);
  if(e) return e;
  if(st.type != 'f') return EISDIR;
  const size_t l = strlen(path) + 1;
  ps5tm_davfile_t *f = malloc(sizeof(*f) + l);
  if(!f) return ENOMEM;
  f->c = c;
  f->size = st.size;
  f->sure = 0;
  memcpy(f->path, path, l);
  if(!f->size) {                                  /* empty, or the server did not say: a file must not become an empty one by that */
    int known;
    uint64_t len = 0;
    e = dc_get(f, 0, &known, &len);
    if(!e && known) { f->size = len; f->sure = 1; }
    else if(!e) {
      char one;
      const ssize_t k = dc_body(c, &one, 1);
      if(k > 0) { dc_hangup(c); e = PS5TM_SMB_E_SIZE; }
      else if(k < 0) e = dc_lost(c);
    }
    if(e) { free(f); return e; }
  }
  *out = f;
  *size = f->size;
  return 0;
}

/* The body stands at off afterwards. */
static int
dc_seek(ps5tm_davfile_t *f, uint64_t off) {
  ps5tm_dav_t *c = f->c;
  if(!(c->cur == f && c->pos <= off && (c->no_range || off - c->pos <= DC_SKIP))) {
    int known;
    uint64_t len = 0;
    const int e = dc_get(f, c->no_range ? 0 : off, &known, &len);
    if(e) return e;
    if(known && len != f->size) return dc_lost(c);                  /* another file than the one that was opened */
    if(c->cur != f) return dc_lost(c);
    if(known) f->sure = 1;
  }
  /* Reading over is not a wait for one byte after the other: a server that only trickles ends it (review 22.12.2026). */
  char skip[16384];
  uint64_t until = ps5tm_mono_ms() + DC_SKIP_MS, got = 0;
  while(c->pos < off) {
    const uint64_t left = off - c->pos;
    const ssize_t k = dc_body(c, skip, left > sizeof(skip) ? sizeof(skip) : (size_t)left);
    if(k <= 0) return dc_lost(c);
    c->pos += (uint64_t)k;
    got += (uint64_t)k;
    if(got >= DC_SKIP_MIN) { got = 0; until = ps5tm_mono_ms() + DC_SKIP_MS; }
    else if(ps5tm_mono_ms() > until) return dc_lost(c);
  }
  return 0;
}

ssize_t
ps5tm_dav_pread(ps5tm_davfile_t *f, void *buf, size_t len, uint64_t off) {
  ps5tm_dav_t *c = f->c;
  if(off >= f->size || !len) return 0;
  if(c->bad) return -PS5TM_SMB_E_LOST;
  if(len > f->size - off) len = (size_t)(f->size - off);
  if(len > (1u << 20)) len = 1u << 20;
  const int e = dc_seek(f, off);
  if(e) return -e;
  /* What came in during DC_SLICE_MS is handed over, len full or not: whoever reads asks between two calls whether to stop, and a
     server that sends a byte every half minute held a job that could not be cancelled until len was full (review 22.12.2026). */
  const uint64_t slice = ps5tm_mono_ms() + DC_SLICE_MS;
  size_t n = 0;
  while(n < len) {
    const ssize_t k = dc_body(c, (char *)buf + n, len - n);
    if(k <= 0) return -dc_lost(c);                /* shorter than it was said to be: never a whole file */
    n += (size_t)k;
    c->pos += (uint64_t)k;
    if(ps5tm_mono_ms() >= slice) break;
  }
  if(c->pos == f->size) {
    char more;
    const ssize_t k = dc_body(c, &more, 1);       /* the end of the body: the connection is free again */
    if(k < 0) return -dc_lost(c);
    if(k > 0) {
      dc_hangup(c);                               /* it has grown since the GET named its size: cut here */
      if(!f->sure) return -PS5TM_SMB_E_SIZE;      /* no GET named one, and it is longer than its listing said: not cut and called whole */
    }
  }
  return (ssize_t)n;
}

void
ps5tm_dav_fclose(ps5tm_davfile_t *f) {
  if(!f) return;
  if(f->c->cur == f) dc_hangup(f->c);
  free(f);
}

/* ------------------------------------------------------------------ sessions */

int ps5tm_dav_broken(const ps5tm_dav_t *c) { return c->bad; }

void
ps5tm_dav_close(ps5tm_dav_t *c) {
  if(!c) return;
  dc_hangup(c);
  dc_forget(c);
  dc_scrub(c, sizeof(*c));
  free(c);
}

int
ps5tm_dav_open(const char *server, const char *user, const char *password, ps5tm_dav_t **out) {
  *out = NULL;
  ps5tm_dav_t *c = calloc(1, sizeof(*c));
  if(!c) return ENOMEM;
  snprintf(c->server, sizeof(c->server), "%s", server);
  snprintf(c->user, sizeof(c->user), "%s", user);
  snprintf(c->password, sizeof(c->password), "%s", password);
  const int e = ps5tm_net_connect(server, "80", dc_until(PS5TM_SMB_CONNECT_S), &c->fd, NULL, NULL);
  if(e) { c->fd = -1; ps5tm_dav_close(c); return e; }
  *out = c;
  return 0;
}
