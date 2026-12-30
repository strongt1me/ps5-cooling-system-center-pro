/* FTP servers, read only: ftpvol.h. RFC 959, with MLSD/MLST and REST (RFC 3659), EPSV (RFC 2428) and UTF-8 (RFC 2640) where the server has
 * them; without MLSD the listing of LIST is read (Unix and Windows style). Own code, written for this app. */
#include "ftpvol.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "ps5tm.h"

#ifndef PS5TM_SMB_CONNECT_S
#define PS5TM_SMB_CONNECT_S 12
#endif
#ifndef PS5TM_SMB_REPLY_S
#define PS5TM_SMB_REPLY_S   30
#endif
#define FC_LINE        4096              /* a line of the control connection; what is longer is cut */
#define FC_LINES       2000              /* lines of one answer */
#define FC_LIST_BYTES  (64u << 20)
#define FC_LIST_MAX    100000u
#define FC_ABORT_MS    5000              /* the server's last word on a transfer that was cut off */
#define FC_LIST_S      180               /* a listing as a whole: a server that sends a byte now and then holds nobody for ever */
#define FC_SLICE_MS    2000              /* a read hands over what it has after this long */
#define FC_SKIP_MS     30000             /* reading over to a place further on: at least FC_SKIP_MIN in every such while */
#define FC_SKIP_MIN    (1u << 20)
#define FC_FRESH_MS    5000              /* a listing answers for its files this long; without MLST: longer */
#define FC_FRESH_OLD   60000

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

typedef struct { char *name; ps5tm_smbstat_t st; } fc_ent_t;

struct ps5tm_ftp {
  int                     fd;
  struct sockaddr_storage peer;          /* data connections go to the same address, whatever PASV answers */
  socklen_t               peer_len;
  int                     bad;
  int                     no_mlst, no_mlsd, no_rest, no_size, epsv;
  char                    in[8192];      /* read from the control connection, not used yet */
  size_t                  in_at, in_n;
  char                    line[FC_LINE]; /* the last line of the last answer */
  /* the transfer under way */
  int                     data;          /* -1: none */
  ps5tm_ftpfile_t        *cur;           /* the file it belongs to */
  uint64_t                pos;           /* the next byte it brings */
  /* the last listing */
  char                   *dir;
  fc_ent_t               *ent;
  size_t                  n, cap;
  unsigned                unread;        /* its lines that say something the app cannot read: counted as left out (LIST has no fixed form) */
  uint64_t                listed_ms;
};

struct ps5tm_ftpfile {
  ps5tm_ftp_t *c;
  uint64_t     size;
  int          sure;                     /* the size is the server's own word on the file (SIZE), not a line of a listing */
  char         path[];
};

/* ------------------------------------------------------------------ sockets */

int
ps5tm_net_wait(int fd, short ev, uint64_t until) {
  for(;;) {
    const uint64_t now = ps5tm_mono_ms();
    if(now >= until) return ETIMEDOUT;
    struct pollfd p = { fd, ev, 0 };
    const uint64_t left = until - now;
    const int r = poll(&p, 1, left > 1000 ? 1000 : (int)left);
    if(r > 0) return 0;
    if(r < 0 && errno != EINTR) return errno;
  }
}

static int
fc_socket(const struct sockaddr *a, socklen_t al, uint64_t until, int *out) {
  const int fd = socket(a->sa_family, SOCK_STREAM, IPPROTO_TCP);
  if(fd < 0) return errno;
  const int one = 1;
  int e = 0;
  (void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
#ifdef SO_NOSIGPIPE
  (void)setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
  (void)fcntl(fd, F_SETFD, FD_CLOEXEC);
  if(fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK) != 0) e = errno;
  if(!e && connect(fd, a, al) != 0) {
    if(errno != EINPROGRESS && errno != EINTR) e = errno;
    else if(!(e = ps5tm_net_wait(fd, POLLOUT, until))) {
      socklen_t l = sizeof(e);
      if(getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &l) != 0) e = errno;
    }
  }
  if(e) { close(fd); return e; }
  *out = fd;
  return 0;
}

static uint64_t fc_until(unsigned s) { return ps5tm_mono_ms() + s * 1000ull; }

/* ------------------------------------------------------------------ the control connection */

/* One line without its end; a longer one is cut. */
static int
fc_line(ps5tm_ftp_t *c, char *out, size_t n, uint64_t until) {
  size_t l = 0;
  for(;;) {
    while(c->in_at < c->in_n) {
      const char ch = c->in[c->in_at++];
      if(ch == '\n') {
        while(l && out[l - 1] == '\r') l--;
        out[l] = 0;
        return 0;
      }
      if(l + 1 < n) out[l++] = ch ? ch : ' ';
    }
    if(ps5tm_net_wait(c->fd, POLLIN, until) != 0) { c->bad = 1; return PS5TM_SMB_E_LOST; }
    const ssize_t r = recv(c->fd, c->in, sizeof(c->in), 0);
    if(r < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
    if(r <= 0) { c->bad = 1; return PS5TM_SMB_E_LOST; }
    c->in_at = 0;
    c->in_n = (size_t)r;
  }
}

/* An answer: its number, or 0 when the connection is gone or this is no FTP. fact: the first line inside a longer answer that begins with a
   space (what MLST says). */
static int
fc_reply(ps5tm_ftp_t *c, char *fact, size_t fn, uint64_t until) {
  char first[4] = "";
  if(fact) fact[0] = 0;
  for(unsigned i = 0; i < FC_LINES; i++) {
    if(fc_line(c, c->line, sizeof(c->line), until) != 0) return 0;
    const char *l = c->line;
    const int num = isdigit((unsigned char)l[0]) && isdigit((unsigned char)l[1]) && isdigit((unsigned char)l[2]);
    if(!first[0]) {
      if(!num || (l[3] && l[3] != ' ' && l[3] != '-')) break;
      if(l[3] != '-') return atoi(l);
      memcpy(first, l, 3);
      first[3] = 0;
    } else if(num && !strncmp(l, first, 3) && (l[3] == ' ' || !l[3])) return atoi(l);
    else if(fact && !fact[0] && l[0] == ' ') snprintf(fact, fn, "%s", l + 1);
  }
  c->bad = 1;
  return 0;
}

static int
fc_send(ps5tm_ftp_t *c, const char *verb, const char *arg) {
  const size_t vl = strlen(verb), al = arg ? strlen(arg) : 0, n = vl + (arg ? 1 + al : 0) + 2;
  for(size_t i = 0; i < al; i++)                  /* a line end in a name would be another command */
    if((unsigned char)arg[i] < 0x20 || arg[i] == 0x7f) return EINVAL;
  char *b = malloc(n);
  if(!b) return ENOMEM;
  memcpy(b, verb, vl);
  if(arg) { b[vl] = ' '; memcpy(b + vl + 1, arg, al); }
  b[n - 2] = '\r';
  b[n - 1] = '\n';
  const uint64_t until = fc_until(PS5TM_SMB_REPLY_S);
  size_t off = 0;
  int e = 0;
  while(!e && off < n) {
    const ssize_t k = send(c->fd, b + off, n - off, MSG_NOSIGNAL);
    if(k > 0) off += (size_t)k;
    else if(k < 0 && errno == EINTR) continue;
    else if(k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) { if(ps5tm_net_wait(c->fd, POLLOUT, until) != 0) e = PS5TM_SMB_E_LOST; }
    else e = PS5TM_SMB_E_LOST;
  }
  for(size_t i = 0; i < n; i++) ((volatile char *)b)[i] = 0;        /* it may be the password */
  free(b);
  if(e) c->bad = 1;
  return e;
}

/* Sends and waits: the answer's number, or 0 with *err. */
static int
fc_ask(ps5tm_ftp_t *c, const char *verb, const char *arg, char *fact, size_t fn, int *err) {
  *err = fc_send(c, verb, arg);
  if(*err) return 0;
  const int r = fc_reply(c, fact, fn, fc_until(PS5TM_SMB_REPLY_S));
  if(r == 421) c->bad = 1;                        /* "closing the connection" */
  if(!r || r == 421) { *err = PS5TM_SMB_E_LOST; return 0; }
  return r;
}

static int
fc_says(const ps5tm_ftp_t *c, const char *word) { return strcasestr(c->line, word) != NULL; }

/* A refused path. */
static int
fc_refused(ps5tm_ftp_t *c, int r) {
  if(r == 530 || r == 532) return PS5TM_SMB_E_DENIED;
  if(r == 553 || fc_says(c, "denied") || fc_says(c, "permission") || fc_says(c, "not allowed") || fc_says(c, "forbidden")) return PS5TM_SMB_E_DENIED;
  if(r == 450 && (fc_says(c, "busy") || fc_says(c, "lock") || fc_says(c, "in use"))) return PS5TM_SMB_E_LOCKED;
  if(r == 550 || r == 450 || r == 501) return ENOENT;
  return PS5TM_SMB_E_ODD;
}

static int fc_unknown(int r) { return r == 500 || r == 501 || r == 502 || r == 504; }
/* The command itself is not known, whatever it is asked for. 501 and 504 speak of its parameter: one odd name is no reason never to ask again. */
static int fc_no_command(int r) { return r == 500 || r == 502; }

/* ------------------------------------------------------------------ transfers */

/* Ends the transfer: whole = 1 when its data came to the end. Reads the server's last word on it: 0, or an error. */
static int
fc_end(ps5tm_ftp_t *c, int whole) {
  if(c->data < 0) return 0;
  close(c->data);
  c->data = -1;
  c->cur = NULL;
  const int r = fc_reply(c, NULL, 0, ps5tm_mono_ms() + (whole ? PS5TM_SMB_REPLY_S * 1000ull : FC_ABORT_MS));
  if(!r || r == 421) { c->bad = 1; return whole ? PS5TM_SMB_E_LOST : 0; }
  return whole && r / 100 != 2 ? PS5TM_SMB_E_LOST : 0;
}

/* The port of "227 ... (h1,h2,h3,h4,p1,p2)" or "229 ... (|||port|)", 0 when there is none. */
static unsigned
fc_port(const char *l, int epsv) {
  unsigned a[6] = { 0 };
  if(epsv) {
    const char *p = strchr(l, '(');
    if(!p || !p[1] || p[2] != p[1] || p[3] != p[1]) return 0;
    const unsigned long v = strtoul(p + 4, NULL, 10);
    return v > 0 && v < 65536 ? (unsigned)v : 0;
  }
  for(const char *p = l + 3; *p; p++) {
    if(!isdigit((unsigned char)*p) || isdigit((unsigned char)p[-1])) continue;
    if(sscanf(p, "%3u,%3u,%3u,%3u,%3u,%3u", &a[0], &a[1], &a[2], &a[3], &a[4], &a[5]) == 6) {
      const unsigned v = a[4] * 256 + a[5];
      return a[4] < 256 && a[5] < 256 ? v : 0;
    }
  }
  return 0;
}

/* The server opens a port and the app connects to it. */
static int
fc_data(ps5tm_ftp_t *c) {
  int err, epsv = c->epsv || c->peer.ss_family == AF_INET6;
  for(int again = 0; again < 2; again++) {
    const int r = fc_ask(c, epsv ? "EPSV" : "PASV", NULL, NULL, 0, &err);
    if(!r) return err;
    const unsigned port = r == (epsv ? 229 : 227) ? fc_port(c->line, epsv) : 0;
    if(port) {
      struct sockaddr_storage a = c->peer;
      if(a.ss_family == AF_INET6) ((struct sockaddr_in6 *)&a)->sin6_port = htons((uint16_t)port);
      else ((struct sockaddr_in *)&a)->sin_port = htons((uint16_t)port);
      if(fc_socket((struct sockaddr *)&a, c->peer_len, fc_until(PS5TM_SMB_CONNECT_S), &c->data) != 0) { c->data = -1; return PS5TM_SMB_E_DATA; }
      c->epsv = epsv;
      return 0;
    }
    if(r == 425 || r == 530) return r == 530 ? PS5TM_SMB_E_DENIED : PS5TM_SMB_E_DATA;
    epsv = !epsv;
    if(c->peer.ss_family == AF_INET6 && !epsv) break;                /* PASV knows no IPv6 */
  }
  return PS5TM_SMB_E_DATA;
}

/* Bytes of the transfer, 0 at its end, or -error. */
static ssize_t
fc_recv(ps5tm_ftp_t *c, void *buf, size_t n) {
  const uint64_t until = fc_until(PS5TM_SMB_REPLY_S);
  for(;;) {
    const ssize_t r = recv(c->data, buf, n, 0);
    if(r >= 0) return r;
    if(errno == EINTR) continue;
    if((errno != EAGAIN && errno != EWOULDBLOCK) || ps5tm_net_wait(c->data, POLLIN, until) != 0) {
      c->bad = 1;                                 /* nobody knows what the server still wants to say */
      return -PS5TM_SMB_E_LOST;
    }
  }
}

/* Opens a data connection and starts verb on it. *r: the answer. A refusal leaves no transfer behind. */
static int
fc_start(ps5tm_ftp_t *c, const char *verb, const char *arg, uint64_t from, int *r) {
  int err;
  *r = 0;
  (void)fc_end(c, 0);
  if(c->bad) return PS5TM_SMB_E_LOST;
  if((err = fc_data(c)) != 0) return err;
  if(from) {
    char num[24];
    snprintf(num, sizeof(num), "%llu", (unsigned long long)from);
    *r = fc_ask(c, "REST", num, NULL, 0, &err);
    if(*r != 350) {
      close(c->data);
      c->data = -1;
      if(!*r) return err;
      c->no_rest = 1;
      return PS5TM_SMB_E_ODD;
    }
  }
  *r = fc_ask(c, verb, arg, NULL, 0, &err);
  if(*r == 125 || *r == 150) return 0;
  close(c->data);
  c->data = -1;
  if(!*r) return err;
  if(*r / 100 == 2) return 0;                     /* finished at once (an empty folder): there is no transfer */
  return *r == 425 || *r == 426 ? PS5TM_SMB_E_DATA : fc_refused(c, *r);
}

/* ------------------------------------------------------------------ listings */

static void
fc_forget(ps5tm_ftp_t *c) {
  for(size_t i = 0; i < c->n; i++) free(c->ent[i].name);
  free(c->ent);
  free(c->dir);
  c->ent = NULL;
  c->dir = NULL;
  c->n = c->cap = 0;
}

static int
fc_add(ps5tm_ftp_t *c, const char *name, const ps5tm_smbstat_t *st) {
  if(!name[0] || !strcmp(name, ".") || !strcmp(name, "..") || strchr(name, '/')) return 0;         /* a server may send anything */
  for(const char *p = name; *p; p++) if((unsigned char)*p < 0x20 || *p == 0x7f) return 0;
  if(c->n >= FC_LIST_MAX) return PS5TM_SMB_E_BIG;
  if(c->n == c->cap) {
    const size_t nc = c->cap ? c->cap * 2 : 64;
    fc_ent_t *ne = realloc(c->ent, nc * sizeof(*ne));
    if(!ne) return ENOMEM;
    c->ent = ne;
    c->cap = nc;
  }
  if(!(c->ent[c->n].name = strdup(name))) return ENOMEM;
  c->ent[c->n++].st = *st;
  return 0;
}

static int
fc_digits(const char *p, unsigned n) {
  int v = 0;
  while(n--) { if(!isdigit((unsigned char)*p)) return -1; v = v * 10 + (*p++ - '0'); }
  return v;
}

/* "type=file;size=12;modify=20261221131500; name" -> the name, or NULL when it is none. *self: the folder itself or the one above. */
static const char *
fc_facts(char *l, ps5tm_smbstat_t *st, int *self) {
  memset(st, 0, sizeof(*st));
  *self = 0;
  char *sp = strchr(l, ' ');
  if(!sp) return NULL;
  *sp = 0;
  st->type = 'o';
  char *save = NULL;
  for(char *f = strtok_r(l, ";", &save); f; f = strtok_r(NULL, ";", &save)) {
    char *v = strchr(f, '=');
    if(!v) continue;
    *v++ = 0;
    if(!strcasecmp(f, "type")) {
      if(!strcasecmp(v, "file")) st->type = 'f';
      else if(!strcasecmp(v, "dir")) st->type = 'd';
      else if(!strcasecmp(v, "cdir") || !strcasecmp(v, "pdir")) { st->type = 'd'; *self = 1; }
    } else if(!strcasecmp(f, "size")) {
      if(isdigit((unsigned char)v[0])) st->size = strtoull(v, NULL, 10);
    } else if(!strcasecmp(f, "modify")) {
      struct tm t;
      memset(&t, 0, sizeof(t));
      const int y = fc_digits(v, 4);
      if(y >= 1970 && strlen(v) >= 14 && fc_digits(v + 4, 5) >= 0 && fc_digits(v + 9, 5) >= 0) {
        t.tm_year = y - 1900;
        t.tm_mon = fc_digits(v + 4, 2) - 1;
        t.tm_mday = fc_digits(v + 6, 2);
        t.tm_hour = fc_digits(v + 8, 2);
        t.tm_min = fc_digits(v + 10, 2);
        t.tm_sec = fc_digits(v + 12, 2);
        const time_t x = timegm(&t);
        if(x > 0) st->mtime = (int64_t)x;
      }
    }
  }
  if(st->type != 'f') st->size = 0;
  return sp + 1;
}

/* The clock of a listing is the server's own; there is nothing better than to read it as the console's. */
static int64_t
fc_when(int y, int mon, int d, int h, int mi) {
  struct tm t;
  memset(&t, 0, sizeof(t));
  if(mon < 1 || mon > 12 || d < 1 || d > 31 || h < 0 || h > 24 || mi < 0 || mi > 59) return 0;
  if(y < 0) {                                     /* "Dec 21 13:15": within the last year */
    const time_t now = time(NULL);
    struct tm n;
    localtime_r(&now, &n);
    y = n.tm_year + 1900;
  }
  t.tm_year = y - 1900;
  t.tm_mon = mon - 1;
  t.tm_mday = d;
  t.tm_hour = h;
  t.tm_min = mi;
  t.tm_isdst = -1;
  const time_t x = mktime(&t);
  return x > 0 ? (int64_t)x : 0;
}

static int
fc_month(const char *s, size_t n) {
  static const char *const m = "janfebmaraprmayjunjulaugsepoctnovdec";
  if(n != 3) return 0;
  for(int i = 0; i < 12; i++) if(!strncasecmp(s, m + i * 3, 3)) return i + 1;
  return 0;
}

/* A line of LIST: the name, or NULL when it is none ("total 12"). */
static const char *
fc_list_line(char *l, ps5tm_smbstat_t *st) {
  memset(st, 0, sizeof(*st));
  if(isdigit((unsigned char)l[0]) && (l[2] == '-' || l[4] == '-')) {              /* 12-21-26  01:15PM       <DIR>          name */
    int a = 0, b = 0, y = 0, h = 0, mi = 0, at = 0;
    char ap[3] = "", what[24] = "";
    if(sscanf(l, "%d-%d-%d %d:%d%2[APMapm] %23s%n", &a, &b, &y, &h, &mi, ap, what, &at) < 7 || !at) {
      ap[0] = 0;
      at = 0;
      if(sscanf(l, "%d-%d-%d %d:%d %23s%n", &a, &b, &y, &h, &mi, what, &at) < 6 || !at) return NULL;
    }
    if(a > 31) { const int t = a; a = b; b = y; y = t; }                          /* 2026-12-21 */
    if(y < 100) y += y < 70 ? 2000 : 1900;
    if(ap[0]) h = h % 12 + (tolower((unsigned char)ap[0]) == 'p' ? 12 : 0);
    st->mtime = fc_when(y, a, b, h, mi);
    if(!strcasecmp(what, "<DIR>")) st->type = 'd';
    else if(isdigit((unsigned char)what[0])) { st->type = 'f'; st->size = strtoull(what, NULL, 10); }
    else st->type = 'o';
    const char *n = l + at;
    while(*n == ' ') n++;
    return *n ? n : NULL;
  }
  if(!strchr("-dlbcpsDS", l[0]) || strcspn(l, " ") < 10) return NULL;             /* drwxr-xr-x  2 owner group  4096 Dec 21 13:15 name */
  st->type = l[0] == '-' ? 'f' : l[0] == 'd' ? 'd' : 'o';
  const char *w[12];
  size_t wl[12];
  unsigned n = 0;
  for(const char *p = l; *p && n < 12;) {
    while(*p == ' ') p++;
    if(!*p) break;
    w[n] = p;
    p += strcspn(p, " ");
    wl[n] = (size_t)(p - w[n]);
    n++;
  }
  const char *name = NULL;
  for(unsigned i = 2; i + 2 < n && !name; i++) {
    unsigned last = 0;
    if(!isdigit((unsigned char)w[i - 1][0])) continue;                            /* the size stands before the date */
    int mon = fc_month(w[i], wl[i]), day = 0;
    if(mon && isdigit((unsigned char)w[i + 1][0])) day = atoi(w[i + 1]);          /* Dec 21 */
    else if(isdigit((unsigned char)w[i][0]) && (mon = fc_month(w[i + 1], wl[i + 1])) != 0) day = atoi(w[i]);       /* 21 Dec */
    if(mon && i + 3 < n) {
      const char *t = w[i + 2];
      const char *colon = memchr(t, ':', wl[i + 2]);
      const int num = isdigit((unsigned char)t[0]);
      if(num && colon) {
        st->mtime = fc_when(-1, mon, day, atoi(t), atoi(colon + 1));
        if(st->mtime > (int64_t)time(NULL) + 86400) st->mtime -= 365 * 86400;
        last = i + 2;
      } else if(num) { st->mtime = fc_when(atoi(t), mon, day, 0, 0); last = i + 2; }
    } else if(wl[i] == 10 && w[i][4] == '-' && w[i][7] == '-' && memchr(w[i + 1], ':', wl[i + 1])) {                /* 2026-12-21 13:15 */
      st->mtime = fc_when(atoi(w[i]), atoi(w[i] + 5), atoi(w[i] + 8), atoi(w[i + 1]), atoi(strchr(w[i + 1], ':') + 1));
      last = i + 1;
    }
    if(last) {
      if(st->type == 'f') st->size = strtoull(w[i - 1], NULL, 10);
      name = w[last] + wl[last];
    }
  }
  if(!name && n >= 9) {                           /* a month in another language: the usual places */
    if(st->type == 'f') st->size = strtoull(w[4], NULL, 10);
    name = w[7] + wl[7];
  }
  if(!name || *name != ' ' || !name[1]) return NULL;
  name++;
  if(l[0] == 'l') { char *to = strstr(l + (name - l), " -> "); if(to) *to = 0; }
  return name;
}

/* The server let the app into the folder but refuses its listing with "not there": some say so of an empty folder ("450 No files found"), others of one
   they cannot open ("550 Failed to open directory."). The second was an empty folder here, and a copy left it out without a word (26.12.2026). */
static int
fc_empty(const ps5tm_ftp_t *c, int r) {
  static const char *const says[] = { "no files", "no such file", "no members", "no match", "cannot find", "is empty", "empty dir" };
  for(size_t i = 0; i < sizeof(says) / sizeof(says[0]); i++) if(fc_says(c, says[i])) return 1;
  return r == 450 && !fc_says(c, "open") && !fc_says(c, "fail") && !fc_says(c, "error");
}

/* A listing that ended well but without a line: vsftpd says "226 Transfer done (but failed to open directory)." of a folder it cannot open. */
static int
fc_unopened(const ps5tm_ftp_t *c) {
  return fc_says(c, "failed to open") || fc_says(c, "not open") || fc_says(c, "n't open") || fc_says(c, "permission") || fc_says(c, "denied");
}

/* Lists the folder into c->ent. */
static int
fc_list(ps5tm_ftp_t *c, const char *path) {
  int err, r;
  fc_forget(c);
  (void)fc_end(c, 0);
  if(c->bad) return PS5TM_SMB_E_LOST;
  r = fc_ask(c, "CWD", path, NULL, 0, &err);      /* LIST with a path fails on some servers when it holds a space */
  if(!r) return err;
  if(r / 100 != 2) return fc_refused(c, r);
  int mlsd = !c->no_mlsd;
  err = fc_start(c, mlsd ? "MLSD" : "LIST", NULL, 0, &r);
  if(err && mlsd && fc_unknown(r)) {
    c->no_mlsd = 1;
    mlsd = 0;
    err = fc_start(c, "LIST", NULL, 0, &r);
  }
  if(err == ENOENT) err = fc_empty(c, r) ? 0 : PS5TM_SMB_E_DENIED;
  if(err) return err;
  c->unread = 0;
  char *b = NULL;
  size_t n = 0, cap = 0;
  int whole = 0;
  const uint64_t all = fc_until(FC_LIST_S);
  while(c->data >= 0 && !err && !whole) {
    if(ps5tm_mono_ms() > all) { err = PS5TM_SMB_E_LOST; break; }
    if(cap - n < 16384) {
      const size_t nc = cap ? cap * 2 : 65536;
      char *nb = nc > FC_LIST_BYTES ? NULL : realloc(b, nc);
      if(!nb) { err = nc > FC_LIST_BYTES ? PS5TM_SMB_E_BIG : ENOMEM; break; }
      b = nb;
      cap = nc;
    }
    const ssize_t k = fc_recv(c, b + n, cap - n - 1);
    if(k < 0) err = (int)-k;
    else if(!k) whole = 1;
    else n += (size_t)k;
  }
  const int e = fc_end(c, whole);
  if(!err) err = e;
  if(!err && !n && fc_unopened(c)) err = PS5TM_SMB_E_DENIED;
  if(b) b[n] = 0;
  for(char *l = b; !err && l && l < b + n;) {
    char *end = memchr(l, '\n', (size_t)(b + n - l));
    char *next = end ? end + 1 : b + n;
    if(end) *end = 0;
    for(size_t k = strlen(l); k && l[k - 1] == '\r'; k--) l[k - 1] = 0;
    ps5tm_smbstat_t st;
    int self = 0;
    const char *name = mlsd ? fc_facts(l, &st, &self) : fc_list_line(l, &st);
    if(name && !self) err = fc_add(c, name, &st);
    else if(!name && !mlsd && l[strspn(l, " \t")] && strncasecmp(l, "total ", 6)) c->unread++;       /* "total 12" is the sum above the list */
    l = next;
  }
  free(b);
  if(!err && !(c->dir = strdup(path))) err = ENOMEM;
  if(err) fc_forget(c);
  else c->listed_ms = ps5tm_mono_ms();
  return err;
}

/* the folder above path into up; the last name comes back */
static const char *
fc_split(const char *path, char *up, size_t n) {
  const char *s = strrchr(path, '/');
  if(!s || (size_t)(s - path) + 2 > n) return NULL;
  if(s == path) snprintf(up, n, "/");
  else snprintf(up, n, "%.*s", (int)(s - path), path);
  return s + 1;
}

static const fc_ent_t *
fc_known(const ps5tm_ftp_t *c, const char *up, const char *name, uint64_t age) {
  if(!c->dir || strcmp(c->dir, up) || ps5tm_mono_ms() - c->listed_ms > age) return NULL;
  for(size_t i = 0; i < c->n; i++) if(!strcmp(c->ent[i].name, name)) return &c->ent[i];
  return NULL;
}

int
ps5tm_ftp_stat(ps5tm_ftp_t *c, const char *path, ps5tm_smbstat_t *st) {
  int err, r;
  memset(st, 0, sizeof(*st));
  if(c->bad) return PS5TM_SMB_E_LOST;
  if(!strcmp(path, "/")) { st->type = 'd'; return 0; }
  char *up = malloc(strlen(path) + 2);
  if(!up) return ENOMEM;
  const char *name = fc_split(path, up, strlen(path) + 2);
  const fc_ent_t *e = name ? fc_known(c, up, name, c->no_mlst ? FC_FRESH_OLD : FC_FRESH_MS) : NULL;
  if(e) { *st = e->st; free(up); return 0; }
  (void)fc_end(c, 0);
  if(!c->bad && !c->no_mlst) {
    char fact[FC_LINE];
    int self;
    r = fc_ask(c, "MLST", path, fact, sizeof(fact), &err);
    if(r / 100 == 2 && fact[0] && fc_facts(fact, st, &self)) { free(up); return 0; }
    if(!r) { free(up); return err; }
    if(r / 100 != 2 && !fc_unknown(r)) { free(up); return fc_refused(c, r); }
    /* Only a server that does not know the command is never asked again. One answer without facts anybody can read (a name the server
       stumbles over) switched MLST off for the whole connection before, and every file after it was looked up in a listing of its
       folder (review 22.12.2026). */
    if(fc_no_command(r)) c->no_mlst = 1;
    memset(st, 0, sizeof(*st));
  }
  err = c->bad ? PS5TM_SMB_E_LOST : name ? fc_list(c, up) : ENOENT;
  if(!err) {
    e = fc_known(c, up, name, FC_FRESH_OLD);
    if(e) *st = e->st;
    else {                                        /* hidden in the listing (a name with a dot): a folder that can be entered is there */
      r = fc_ask(c, "CWD", path, NULL, 0, &err);
      if(r / 100 == 2) { memset(st, 0, sizeof(*st)); st->type = 'd'; }
      else if(r) err = ENOENT;
    }
  }
  free(up);
  return err;
}

int
ps5tm_ftp_list(ps5tm_ftp_t *c, const char *path, int (*cb)(void *ctx, const char *name, const ps5tm_smbstat_t *st), void *ctx) {
  if(c->bad) return PS5TM_SMB_E_LOST;
  int rc = fc_list(c, path);
  for(size_t i = 0; !rc && i < c->n; i++) rc = cb(ctx, c->ent[i].name, &c->ent[i].st);
  /* a name longer than any the app takes: the callers count such an entry as one that was left out, and say so (review 30.12.2026) */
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

int
ps5tm_ftp_fopen(ps5tm_ftp_t *c, const char *path, ps5tm_ftpfile_t **out, uint64_t *size) {
  ps5tm_smbstat_t st;
  *out = NULL;
  int rc = ps5tm_ftp_stat(c, path, &st);
  if(rc) return rc;
  if(st.type != 'f') return EISDIR;
  const size_t l = strlen(path) + 1;
  ps5tm_ftpfile_t *f = malloc(sizeof(*f) + l);
  if(!f) return ENOMEM;
  f->c = c;
  f->size = st.size;
  f->sure = 0;
  memcpy(f->path, path, l);
  /* The size so far is a line of a listing, and such a line can be wrong: a format nobody reads gives 0, and a server may list less
     than it sends. The copy was an empty or a cut file then, and counted as done (review 22.12.2026). SIZE is the server's own word on
     the file as it sends it; where a server has no SIZE, a file listed as empty is looked into, and one that turns out longer than
     listed is an error at its end (ps5tm_ftp_pread). */
  (void)fc_end(c, 0);
  if(!c->bad && !c->no_size) {
    int err;
    const int r = fc_ask(c, "SIZE", path, NULL, 0, &err);
    if(!r) { free(f); return err; }
    if(r == 213) {
      const char *p = c->line + 3;
      while(*p == ' ') p++;
      errno = 0;
      const unsigned long long v = isdigit((unsigned char)*p) ? strtoull(p, NULL, 10) : 0;
      if(isdigit((unsigned char)*p) && !errno) { f->size = v; f->sure = 1; }
    } else if(fc_no_command(r)) c->no_size = 1;
  }
  if(!f->sure && !f->size) {
    int r;
    rc = c->bad ? PS5TM_SMB_E_LOST : fc_start(c, "RETR", path, 0, &r);
    if(!rc && c->data >= 0) {
      char one;
      const ssize_t k = fc_recv(c, &one, 1);
      if(k > 0) { (void)fc_end(c, 0); rc = PS5TM_SMB_E_SIZE; }
      else if(k < 0) rc = (int)-k;
      else rc = fc_end(c, 1);
    }
    if(rc) { free(f); return rc; }
  }
  *out = f;
  *size = f->size;
  return 0;
}

/* The transfer of f stands at off afterwards. */
static int
fc_seek(ps5tm_ftpfile_t *f, uint64_t off) {
  ps5tm_ftp_t *c = f->c;
  int r, err;
  if(c->cur == f && c->data >= 0 && c->pos == off) return 0;
  if(!(c->cur == f && c->data >= 0 && c->pos < off && c->no_rest)) {
    uint64_t from = c->no_rest ? 0 : off;
    err = fc_start(c, "RETR", f->path, from, &r);
    if(err && from && c->no_rest && !c->bad) err = fc_start(c, "RETR", f->path, from = 0, &r);       /* no REST: read on from the start */
    if(err) return err;
    if(c->data < 0) return PS5TM_SMB_E_LOST;
    c->cur = f;
    c->pos = from;
  }
  /* Reading over is not a wait for one byte after the other: a server that only trickles ends it (review 22.12.2026). */
  char skip[16384];
  uint64_t until = ps5tm_mono_ms() + FC_SKIP_MS, got = 0;
  while(c->pos < off) {
    const uint64_t left = off - c->pos;
    const ssize_t k = fc_recv(c, skip, left > sizeof(skip) ? sizeof(skip) : (size_t)left);
    if(k <= 0) { (void)fc_end(c, 0); return PS5TM_SMB_E_LOST; }
    c->pos += (uint64_t)k;
    got += (uint64_t)k;
    if(got >= FC_SKIP_MIN) { got = 0; until = ps5tm_mono_ms() + FC_SKIP_MS; }
    else if(ps5tm_mono_ms() > until) { (void)fc_end(c, 0); return PS5TM_SMB_E_LOST; }
  }
  return 0;
}

ssize_t
ps5tm_ftp_pread(ps5tm_ftpfile_t *f, void *buf, size_t len, uint64_t off) {
  ps5tm_ftp_t *c = f->c;
  if(off >= f->size || !len) return 0;
  if(c->bad) return -PS5TM_SMB_E_LOST;
  if(len > f->size - off) len = (size_t)(f->size - off);
  if(len > (1u << 20)) len = 1u << 20;
  const int e = fc_seek(f, off);
  if(e) return -e;
  /* What came in during FC_SLICE_MS is handed over, len full or not: whoever reads asks between two calls whether to stop, and a
     server that sends a byte every half minute held a job that could not be cancelled until len was full (review 22.12.2026). */
  const uint64_t slice = ps5tm_mono_ms() + FC_SLICE_MS;
  size_t n = 0;
  while(n < len) {
    const ssize_t k = fc_recv(c, (char *)buf + n, len - n);
    if(k < 0) return k;
    if(!k) { (void)fc_end(c, 1); return -PS5TM_SMB_E_LOST; }         /* shorter than it was said to be: never a whole file */
    n += (size_t)k;
    c->pos += (uint64_t)k;
    if(ps5tm_mono_ms() >= slice) break;
  }
  if(c->pos == f->size) {
    char more;
    const ssize_t k = fc_recv(c, &more, 1);       /* the server closes; a file that has grown since SIZE is cut here */
    if(k < 0) return k;
    if(k > 0 && !f->sure) { (void)fc_end(c, 0); return -PS5TM_SMB_E_SIZE; }      /* longer than its listing said: not cut and called whole */
    const int rc = fc_end(c, k == 0);
    if(rc) return -rc;
  }
  return (ssize_t)n;
}

void
ps5tm_ftp_fclose(ps5tm_ftpfile_t *f) {
  if(!f) return;
  if(f->c->cur == f) (void)fc_end(f->c, 0);
  free(f);
}

/* ------------------------------------------------------------------ sessions */

int ps5tm_ftp_broken(const ps5tm_ftp_t *c) { return c->bad; }

int
ps5tm_ftp_alive(ps5tm_ftp_t *c) {
  (void)fc_end(c, 0);
  if(c->bad || fc_send(c, "NOOP", NULL) != 0) return 0;
  const int r = fc_reply(c, NULL, 0, ps5tm_mono_ms() + 3000);
  if(r / 100 == 2) return 1;
  c->bad = 1;                                     /* also 421: "you were silent for too long" */
  return 0;
}

void
ps5tm_ftp_close(ps5tm_ftp_t *c) {
  if(!c) return;
  if(c->data >= 0) close(c->data);
  else if(!c->bad && c->fd >= 0) (void)fc_send(c, "QUIT", NULL);
  if(c->fd >= 0) close(c->fd);
  fc_forget(c);
  free(c);
}

/* "host:port" taken apart; usual: the port when there is none */
static void
fc_address(const char *server, const char *usual, char *host, size_t n, char *port, size_t pn) {
  const char *p = server, *end;
  if(*p == '[') { p++; end = strchr(p, ']'); if(!end) end = p + strlen(p); }
  else end = p + strcspn(p, ":");
  snprintf(host, n, "%.*s", (int)(end - p), p);
  const char *colon = strrchr(end, ':');
  snprintf(port, pn, "%s", colon && colon[1] ? colon + 1 : usual);
}

int
ps5tm_net_connect(const char *server, const char *usual, uint64_t until, int *fd, struct sockaddr_storage *peer, socklen_t *peer_len) {
  char host[256], port[16];
  struct addrinfo hints, *ai = NULL;
  fc_address(server, usual, host, sizeof(host), port, sizeof(port));
  memset(&hints, 0, sizeof(hints));
  hints.ai_socktype = SOCK_STREAM;
  if(getaddrinfo(host, port, &hints, &ai) != 0 || !ai) return PS5TM_SMB_E_NAME;
  int e = ENOENT;
  for(const struct addrinfo *a = ai; a && e; a = a->ai_next) {
    if((a->ai_family != AF_INET && a->ai_family != AF_INET6) || a->ai_addrlen > sizeof(*peer)) continue;
    e = fc_socket(a->ai_addr, a->ai_addrlen, until, fd);
    if(!e && peer) { memcpy(peer, a->ai_addr, a->ai_addrlen); *peer_len = a->ai_addrlen; }
  }
  freeaddrinfo(ai);
  return e ? PS5TM_SMB_E_SERVER : 0;
}

/* The server wants TLS: said with a number of its own (RFC 2228, 4217) or only in words. */
static int
fc_wants_tls(const ps5tm_ftp_t *c, int r) {
  return r == 534 || r == 522 || r == 533 || (r / 100 >= 4 && (fc_says(c, "TLS") || fc_says(c, "SSL") || fc_says(c, "encrypt") || fc_says(c, "secure")));
}

static int
fc_login(ps5tm_ftp_t *c, const char *user, const char *password, uint64_t until) {
  int r = fc_reply(c, NULL, 0, until);
  while(r == 120) r = fc_reply(c, NULL, 0, until);
  if(r == 421 || r == 530) return fc_wants_tls(c, r) ? PS5TM_SMB_E_TLS : PS5TM_SMB_E_BUSY;           /* too many visitors */
  if(r != 220) return PS5TM_SMB_E_NOFTP;
  const int guest = !user[0];
  int e = fc_send(c, "USER", guest ? "anonymous" : user);
  if(e) return e;
  r = fc_reply(c, NULL, 0, until);
  if(r == 331) {
    if((e = fc_send(c, "PASS", guest ? "guest@" : password)) != 0) return e == EINVAL ? PS5TM_SMB_E_LOGIN : e;
    r = fc_reply(c, NULL, 0, until);
  }
  if(r / 100 == 2) return 0;
  if(!r) return PS5TM_SMB_E_LOST;
  if(fc_wants_tls(c, r)) return PS5TM_SMB_E_TLS;
  if(r == 421 || fc_says(c, "too many")) return PS5TM_SMB_E_BUSY;
  if(r == 332 || r == 532) return PS5TM_SMB_E_ACCOUNT;
  return guest ? PS5TM_SMB_E_GUEST : PS5TM_SMB_E_LOGIN;
}

int
ps5tm_ftp_open(const char *server, const char *user, const char *password, ps5tm_ftp_t **out) {
  *out = NULL;
  ps5tm_ftp_t *c = calloc(1, sizeof(*c));
  if(!c) return ENOMEM;
  c->fd = c->data = -1;
  const uint64_t until = fc_until(PS5TM_SMB_CONNECT_S);
  int e = ps5tm_net_connect(server, "21", until, &c->fd, &c->peer, &c->peer_len), r;
  if(!e) e = fc_login(c, user, password, until);
  if(!e && (r = fc_ask(c, "OPTS", "UTF8 ON", NULL, 0, &e)) != 0) e = 0;           /* most know it, the others refuse and go on */
  if(!e && (r = fc_ask(c, "TYPE", "I", NULL, 0, &e)) != 0) e = r / 100 == 2 ? 0 : PS5TM_SMB_E_ODD;
  if(e) { c->bad = 1; ps5tm_ftp_close(c); return e; }
  *out = c;
  return 0;
}
