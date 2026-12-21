/* WebDAV servers for the file manager (21.12.2026, wish of the user, after BFpilot): a small client of the app's own, reading only: PROPFIND and
 * GET, nothing that changes a server. smbvol.c keeps the saved connections and calls this for those of the kind "dav".
 *
 * Plain http:// with Basic or Digest; no https. One session belongs to one thread at a time; its connection is opened again when the server has
 * closed it. Paths are UTF-8, not encoded, begin with "/" and are the ones of the server. Errors: smbvol.h. */
#ifndef PS5TM_DAVVOL_H
#define PS5TM_DAVVOL_H

#include <stdint.h>
#include <sys/types.h>

#include "smbvol.h"

typedef struct ps5tm_dav     ps5tm_dav_t;
typedef struct ps5tm_davfile ps5tm_davfile_t;

/* server: "host", "host:port" or "[v6]:port"; user "": no login. Only connects: whether the login is right the first question says. */
int     ps5tm_dav_open(const char *server, const char *user, const char *password, ps5tm_dav_t **out);
void    ps5tm_dav_close(ps5tm_dav_t *c);
int     ps5tm_dav_broken(const ps5tm_dav_t *c);
int     ps5tm_dav_stat(ps5tm_dav_t *c, const char *path, ps5tm_smbstat_t *st);
int     ps5tm_dav_list(ps5tm_dav_t *c, const char *path, int (*cb)(void *ctx, const char *name, const ps5tm_smbstat_t *st), void *ctx);
int     ps5tm_dav_fopen(ps5tm_dav_t *c, const char *path, ps5tm_davfile_t **out, uint64_t *size);
ssize_t ps5tm_dav_pread(ps5tm_davfile_t *f, void *buf, size_t len, uint64_t off);     /* bytes, 0 at the end, or -error */
void    ps5tm_dav_fclose(ps5tm_davfile_t *f);

/* "%20" in s becomes a space; what is no such code stays. -1: a slash or a control character was hidden in one. */
int     ps5tm_dav_decode(char *s);

#endif
