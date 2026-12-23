/* Network shares (SMB 2 and 3) for the file manager (21.12.2026, wish of the user, after BFpilot): the connections the user saved, and reading
 * from them. Nothing is ever written to a share: this module has no function for it. The protocol is libsmb2 (src/third_party/libsmb2).
 * Since the same day a connection can also be an FTP server (ftpvol.c, /ftp/<name>) or a WebDAV server (davvol.c, /dav/<name>): `share` is
 * then the folder it starts in.
 *
 * A share is the path /smb/<name>, its folders /smb/<name>/... A session (one connection to the server) belongs to one thread from
 * ps5tm_smb_open to ps5tm_smb_close; a few healthy ones are kept for a moment, so that the next folder needs no new login.
 *
 * Errors are errno values (ENOENT, ENOTDIR, EISDIR, ENOMEM, ENAMETOOLONG ...) or one of PS5TM_SMB_E_*, which no errno value has;
 * ps5tm_smb_words gives the sentence for those. */
#ifndef PS5TM_SMBVOL_H
#define PS5TM_SMBVOL_H

#include <stdint.h>
#include <sys/types.h>

#define PS5TM_SMB_MAX      16            /* saved connections */

enum {
  PS5TM_SMB_E_FIRST = 20000,
  PS5TM_SMB_E_LOGIN = PS5TM_SMB_E_FIRST, /* user or password wrong */
  PS5TM_SMB_E_GUEST,                     /* no guests: the server wants a user */
  PS5TM_SMB_E_PASSWORD,                  /* not kept on the console: it has to be entered again */
  PS5TM_SMB_E_ACCOUNT,                   /* account locked, disabled, expired */
  PS5TM_SMB_E_SERVER,                    /* no answer from the address */
  PS5TM_SMB_E_NAME,                      /* the address's name is not known in the network */
  PS5TM_SMB_E_PROTO,                     /* the server hung up before the login: SMB 1 only? */
  PS5TM_SMB_E_ODD,                       /* the server refused the connection with a status nobody expects */
  PS5TM_SMB_E_SHARE,                     /* no such share */
  PS5TM_SMB_E_DENIED,
  PS5TM_SMB_E_LOCKED,                    /* the file is open elsewhere */
  PS5TM_SMB_E_LOST,                      /* the connection broke */
  PS5TM_SMB_E_BIG,                       /* a folder with too many entries */
  PS5TM_SMB_E_BUSY,                      /* too many connections at once */
  PS5TM_SMB_E_GONE,                      /* no connection of that name */
  PS5TM_SMB_E_START,                     /* the folder an FTP or WebDAV connection starts in is not there */
  PS5TM_SMB_E_NOFTP,                     /* something answers there, but no FTP server */
  PS5TM_SMB_E_TLS,                       /* the FTP server wants an encrypted connection */
  PS5TM_SMB_E_DATA,                      /* FTP: logged in, but no data connection (a firewall) */
  PS5TM_SMB_E_NODAV,                     /* something answers there, but it is no WebDAV */
  PS5TM_SMB_E_HTTPS,                     /* the server wants https */
  PS5TM_SMB_E_AUTH,                      /* WebDAV: a login other than Basic and Digest (MD5) */
  PS5TM_SMB_E_SIZE,                      /* FTP, WebDAV: more bytes of a file than the server said it has */
  PS5TM_SMB_E_END
};

/* What one connection is. The password never leaves the module: ps5tm_smb_conns blanks it. */
enum { PS5TM_NET_SMB = 0, PS5TM_NET_FTP = 1, PS5TM_NET_DAV = 2, PS5TM_NET_KINDS };

typedef struct {
  int  kind;                             /* PS5TM_NET_* */
  char name[128];                        /* the place's name, at most 40 characters */
  char server[256];                      /* host or address, with :port when it is not the usual one */
  char share[128];                       /* ftp, dav: "/Folder/below", "" = the top one */
  char user[128];                        /* "" = guest (ftp: anonymous); "DOMAIN\user" */
  char password[256];
  int  remember;                         /* the password is kept in the file */
  int  has_password;                     /* it is known (kept, or entered since the app started); always 1 for a guest */
} ps5tm_smbconn_t;

typedef struct ps5tm_smbses  ps5tm_smbses_t;
typedef struct ps5tm_smbfile ps5tm_smbfile_t;

typedef struct {
  char     type;                         /* 'd' folder, 'f' file, 'o' link */
  uint64_t size;
  int64_t  mtime;
  uint64_t id;
} ps5tm_smbstat_t;

int         ps5tm_smb_path(const char *p);                   /* "/smb", "/ftp", "/dav" or below */
const char *ps5tm_net_kind(int kind);                        /* "smb", "ftp", "dav" */
int         ps5tm_net_kind_of(const char *s);                /* the kind of that name, -1: none */
int         ps5tm_net_path_kind(const char *p);              /* the kind of a page path, -1: none */
int         ps5tm_smb_is_error(int e);                       /* one of PS5TM_SMB_E_* */
const char *ps5tm_smb_words(int e);

unsigned    ps5tm_smb_conns(ps5tm_smbconn_t *out, unsigned max);
/* c->server as people type it ("\\NAS\Spiele", "smb://nas/Spiele", "nas/Spiele"): the host to c->server, a share to c->share when that is
   empty. 0, or -1 when it is no address. */
/* For ftp and dav the rest of an address like "ftp://nas/Spiele/alt" becomes the start folder (dav: the folder typed is below it); -2: such a
   folder cannot be; -3: https. */
int         ps5tm_smb_tidy(ps5tm_smbconn_t *c);
/* The password of the saved connection `name` into c, when c still means the same server and user. */
void        ps5tm_smb_fill_password(const char *name, ps5tm_smbconn_t *c);
/* The shares a server shows (without the hidden ones, NAME$), by cb; its other return value ends the list. */
int         ps5tm_smb_shares(const ps5tm_smbconn_t *c, int (*cb)(void *ctx, const char *name), void *ctx);
/* Connects once with c; kept only when that worked. old: the connection it replaces ("" or NULL: a new one). An empty name becomes the
   server's; the name used comes back in c->name. 0, an error, or EEXIST (another connection has the name), ENOSPC (PS5TM_SMB_MAX). */
int         ps5tm_smb_save(const char *old, ps5tm_smbconn_t *c);
int         ps5tm_smb_remove(const char *name);              /* 0, ENOENT, or why the file could not be written */

/* A session for the page path p; *rest is the path inside the share ("/" the share itself), inside p. */
int         ps5tm_smb_open(const char *p, ps5tm_smbses_t **s, const char **rest);
void        ps5tm_smb_close(ps5tm_smbses_t *s);
int         ps5tm_smb_stat(ps5tm_smbses_t *s, const char *path, ps5tm_smbstat_t *st);
/* cb gets every entry but "." and ".."; what it returns other than 0 ends the list and is the result. */
int         ps5tm_smb_list(ps5tm_smbses_t *s, const char *path, int (*cb)(void *ctx, const char *name, const ps5tm_smbstat_t *st), void *ctx);
int         ps5tm_smb_fopen(ps5tm_smbses_t *s, const char *path, ps5tm_smbfile_t **f, uint64_t *size);
ssize_t     ps5tm_smb_pread(ps5tm_smbfile_t *f, void *buf, size_t len, uint64_t off);   /* bytes, 0 at the end, or -error */
void        ps5tm_smb_fclose(ps5tm_smbfile_t *f);

#endif
