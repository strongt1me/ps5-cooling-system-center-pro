/* Older copies of the app that the console starts on its own (selfcopies.c, 20.12.2026): the ELF in a ps5_autoloader folder and the
   Payload Manager's copy from the app's own source. */
#ifndef PS5TM_SELFCOPIES_H
#define PS5TM_SELFCOPIES_H

#include <stddef.h>
#include <stdint.h>

#define PS5TM_SC_MAX 16

enum { PS5TM_SC_AUTOLOADER = 0, PS5TM_SC_PLDMGR = 1 };

typedef struct {
  char    id[320];          /* the folder copy: its path; the Payload Manager's: "pldmgr:" and its slot */
  int     kind;             /* PS5TM_SC_AUTOLOADER, PS5TM_SC_PLDMGR */
  char    place[48];        /* "USB-Stick usb0", "Daten der Konsole", "Payload Manager" (German, the page translates) */
  char    dir[200];         /* the ps5_autoloader folder; "" for the Payload Manager */
  char    name[128];        /* the file in it */
  char    version[24];      /* its version, without "v" */
  int     line;             /* the first line of autoload.txt that names it, 0 none; Payload Manager, added by hand: its place in the autoloader there */
  int     rename;           /* the old version is in the file name: the new copy gets the new one, autoload.txt with it */
  char    new_name[128];    /* the name after the replacement (the old one when rename is 0) */
  char    slot[128];        /* the Payload Manager's slot ("repo/<id>@<hash>"; "local/<name>": added by hand) */
  int64_t size, mtime;      /* of the file when it was found: a copy that changed since is left alone */
} ps5tm_sc_copy_t;

/* The copies older than target (a version without "v"), at most max. Reads the folders of the console's autoloaders (removable drives only
   through the drive gate) and asks the Payload Manager on 127.0.0.1:8084. Never writes, apart from removing its own unfinished
   ".ps5cc-*.part" files. */
int ps5tm_sc_scan(const char *target, ps5tm_sc_copy_t *out, int max);

/* 1: the file at path is a copy of the app of exactly this version (the search lists only older ones). Unreadable or gone: 0. */
int ps5tm_sc_is_version(const char *path, const char *ver);

/* Replaces a folder copy by src (a checked ELF of version new_ver on /data): the new file first, then autoload.txt, then the old file.
   0 done, else -1 with why (the copy is then as it was). */
int ps5tm_sc_replace(const ps5tm_sc_copy_t *c, const char *src, const char *new_ver, char *why, size_t wn);

/* Asks the Payload Manager to update its copy from the app's source (it downloads and checks the file itself). A copy added by hand is replaced by
   one from that source, which is entered there for it; place in its autoloader kept. 0 done, else -1 with why. */
int ps5tm_sc_pm_update(const ps5tm_sc_copy_t *c, const char *new_ver, char *why, size_t wn);
int ps5tm_sc_pm_local(const ps5tm_sc_copy_t *c);       /* 1: a copy added to the Payload Manager by hand */

/* ---- for the host test */
int  ps5tm_sc_mark_version(const unsigned char *buf, size_t n, char *ver, size_t vn);         /* "PS5CC-VERSION:<v>:" in buf: 0 and ver */
int  ps5tm_sc_new_name(const char *name, const char *old_ver, const char *new_ver, char *out, size_t n);  /* 1 renamed, 0 same, -1 too long */
int  ps5tm_sc_pm_file_version(const char *name, char *ver, size_t vn);                        /* "PS5_Cooling_System_Center_v<v>.elf": 0 and ver */
/* nocase: capitals and small letters count as the same (a stick: exFAT and FAT32 do not tell them apart) */
int  ps5tm_sc_autoload_line(const char *txt, size_t n, const char *name, int nocase);        /* first line naming name, 0 none */
int  ps5tm_sc_autoload_rewrite(const char *txt, size_t n, const char *old_name, const char *new_name, int nocase, char **out, size_t *on);  /* lines changed */
void ps5tm_sc_set_roots(const char *const *roots, int n);                                     /* other folders than the console's */

#endif
