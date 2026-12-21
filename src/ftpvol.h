/* FTP servers for the file manager (21.12.2026, wish of the user, after BFpilot): a small client of the app's own, reading only. It has no
 * function that changes anything on a server. smbvol.c keeps the saved connections and calls this for those of the kind "ftp"; everything
 * above it (listing, looking, downloading, copying) sees no difference to a share.
 *
 * One session is one control connection and belongs to one thread at a time. Plain FTP: name, password and files are not encrypted, and
 * both pages say so. Paths are UTF-8, begin with "/" and are the ones of the server. Errors: smbvol.h. */
#ifndef PS5TM_FTPVOL_H
#define PS5TM_FTPVOL_H

#include <stdint.h>
#include <sys/socket.h>
#include <sys/types.h>

#include "smbvol.h"

typedef struct ps5tm_ftp     ps5tm_ftp_t;
typedef struct ps5tm_ftpfile ps5tm_ftpfile_t;

/* server: "host", "host:port" or "[v6]:port"; user "": anonymous. 0 and *out, or an error. */
int     ps5tm_ftp_open(const char *server, const char *user, const char *password, ps5tm_ftp_t **out);
void    ps5tm_ftp_close(ps5tm_ftp_t *c);
int     ps5tm_ftp_broken(const ps5tm_ftp_t *c);              /* 1: the connection is of no more use */
int     ps5tm_ftp_alive(ps5tm_ftp_t *c);                     /* asks the server (at most 3 s) */
int     ps5tm_ftp_stat(ps5tm_ftp_t *c, const char *path, ps5tm_smbstat_t *st);
int     ps5tm_ftp_list(ps5tm_ftp_t *c, const char *path, int (*cb)(void *ctx, const char *name, const ps5tm_smbstat_t *st), void *ctx);
int     ps5tm_ftp_fopen(ps5tm_ftp_t *c, const char *path, ps5tm_ftpfile_t **out, uint64_t *size);
ssize_t ps5tm_ftp_pread(ps5tm_ftpfile_t *f, void *buf, size_t len, uint64_t off);     /* bytes, 0 at the end, or -error */
void    ps5tm_ftp_fclose(ps5tm_ftpfile_t *f);

/* For davvol.c too. A socket that does not block, connected to "host[:port]" (usual: the port when none is named); peer may be NULL. until:
   ps5tm_mono_ms. 0 or an error. */
int     ps5tm_net_connect(const char *server, const char *usual, uint64_t until, int *fd, struct sockaddr_storage *peer, socklen_t *peer_len);
int     ps5tm_net_wait(int fd, short ev, uint64_t until);  /* 0, ETIMEDOUT or errno */

#endif
