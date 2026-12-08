/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 gasb07 (PS4Mount 0.8.0), adapted for PS5 Cooling & System Center - Pro
 *
 * PS4Mount inside the app: scans USB drives for PS4 fake PKGs, registers them without installing them (nullfs mounts of internal
 * folders that hold symlinks to the packages), follows the kernel log and offers its list and actions to the web page.
 *
 * What was taken over as it is (https://github.com/gasb07/ps4mount, GPL-3.0-or-later; see third_party/ps4mount/): the scan, the
 * registration, the mounts, the delete window and the settings. What was replaced: the daemon around them. PS4Mount ran as a
 * payload of its own with a single-instance lock, its own web server on port 8770, a klog socket and a main loop. Here the same loop
 * runs as a thread of the app (ps4m_worker), the klog lines come from ps5tm_klog_fetch (a copy of the kernel buffer: nobody is
 * deprived of lines), the web part is the app's own routes (api.c), and the single-instance lock on port 9032 is kept so that a
 * stand-alone PS4Mount and this thread never run together. State stays in /data/ps4mount, as before, so games added by the
 * stand-alone payload keep working.
 *
 * The original header of main.c follows.
 */
/* ps4mount: run PS4 fpkgs from external storage without installing them.
 *
 * Every scan:
 *   1. A PS4 app pkg found at the root of /mnt/usbN or /mnt/extN is moved to
 *      <root>/ps4/<TITLE_ID>/app.pkg (same disk, rename only).
 *   2. For each <root>/ps4/<TITLE_ID>/app.pkg the files a real install leaves
 *      behind are generated from the pkg into an internal folder next to a symlink
 *      to the pkg, that folder is mounted over /user/app/<TITLE_ID> (nullfs) and
 *      the title is added to app.db/appinfo.db.
 *   3. Mounts whose storage disappeared are released.
 * Titles installed the normal way are never touched. */

#ifdef PS5TM_HOST_TEST
/* Host tests (Linux): the module needs FreeBSD's mount calls and a console, so only its calls to the page exist here. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ps4m.h"
void ps4m_boot(void) {}
int ps4m_set_enabled(int on, char *msg, size_t n) { snprintf(msg, n, on ? "PS4Mount ist eingeschaltet" : "PS4Mount ist ausgeschaltet"); return 0; }
char *ps4m_state_json(void) { return strdup("{}"); }
int ps4m_do_action(const char *action, const char *tid, char *msg, size_t n) { (void)action; (void)tid; snprintf(msg, n, "Host-Test"); return -1; }
int ps4m_remove_title(const char *tid, int wait_ms, int *pkg_left, char *msg, size_t n) { (void)tid; (void)wait_ms; if (pkg_left) *pkg_left = 0; snprintf(msg, n, "Host-Test"); return -1; }
int ps4m_do_config(const char *form, char *msg, size_t n) { (void)form; snprintf(msg, n, "Host-Test"); return -1; }
int ps4m_icon_png(const char *tid, unsigned char **data, size_t *len) { (void)tid; (void)data; (void)len; return -1; }
char *ps4m_log_tail(size_t max) { (void)max; return strdup(""); }
/* PS5TM_TEST_P4M=running or =standalone lets the host tests try the payload guard (payloads.c) */
int ps4m_running(void) { const char *e = getenv("PS5TM_TEST_P4M"); return e && !strcmp(e, "running"); }
int ps4m_standalone_active(char *why, size_t n) {
    const char *e = getenv("PS5TM_TEST_P4M");
    if (!e || strcmp(e, "standalone")) return 0;
    snprintf(why, n, "Sein Web-Panel antwortet auf Port 8770.");
    return 1;
}
int ps4m_title_managed(const char *tid) { (void)tid; return 0; }
int ps4m_game_running_from(const char *tid, const char *mount) { (void)tid; (void)mount; return 0; }
int ps4m_wait_drive_free(const char *mount, int ms) { (void)mount; (void)ms; return 0; }
char *ps4m_game_json(const char *tid, char *msg, size_t cap) { (void)tid; snprintf(msg, cap, "Host-Test"); return NULL; }
int ps4m_choose_update(const char *tid, const char *rel, char *msg, size_t cap) { (void)tid; (void)rel; snprintf(msg, cap, "Host-Test"); return -1; }
int ps4m_choose_dlc(const char *tid, const char *on, char *msg, size_t cap) { (void)tid; (void)on; snprintf(msg, cap, "Host-Test"); return -1; }
#else
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/uio.h>
#include <sys/user.h>
#include <time.h>
#include <unistd.h>

#include "ps4m.h"
#include "ps4m_accopy.h"
#include "ps4m_build.h"
#include "ps4m_crypto.h"
#include "ps4m_fw.h"
#include "ps4m_klogdup.h"
#include "ps4m_origin.h"
#include "ps4m_pkg.h"
#include "ps4m_pkgindex.h"
#include "ps5tm.h"
#include "sqlite_ro.h"
#include <ps5/kernel.h>

#define VERSION "PS4Mount 0.8.0"
#define LOCK_PORT 9032
#define SCAN_SECONDS 10
#define STATE_DIR "/data/ps4mount"
/* Internal folders mounted over /user/app/<TID> and /user/patch/<TID>: the files an
 * install leaves there plus app.pkg/patch.pkg as symlinks to the pkgs on the drive.
 * /user is bfs, which has no symlinks; /system_data is ufs. A delete from the
 * console only ever removes these links, never the pkgs. */
#define HOLD_DIR "/system_data/ps4mount"
#define MAX_TITLES 768 /* games per drive (PS4Mount 0.7.3; 0.7.2: 256) */
#define BATCH_QUIET 10 /* seconds without writes to the system databases between groups */
#define MAX_DLC_TIDS 8

#define MAX_SCAN_PATHS 64 /* folders searched for pkgs (PS4Mount 0.7.3; 0.7.2: 8) */
#define CONFIG_PATH STATE_DIR "/config.txt"

/* Settings, kept in CONFIG_PATH and edited in the panel. */
typedef struct {
    int batch;      /* new games are added in groups */
    int batch_size; /* games per group */
    int dlc;        /* add-ons are moved and installed */
    int dlc_copy;   /* add-ons are copied to internal storage by the system, not mounted (PS4Mount 0.7.0) */
    char paths[MAX_SCAN_PATHS][128]; /* folders searched for pkgs, relative to each drive; "" is the root */
    int npaths;
    int restore_batch; /* games removed from the library per group when moving pkgs back */
    int fast_reg;   /* (app) PS4Mount 0.6.0: /user/app shows only the new games while the system registers them; off by default */
} config_t;

#define MAX_RESTORE_BATCH 10
#define DLC_LIMIT 29 /* add-ons a running game can use (PS4Mount 0.7.0 README) */

static config_t g_cfg = {1, 5, 1, 0, {""}, 1, 5, 0};
static int g_enabled = 0; /* switched on in the page; kept in config.txt (key enabled=, written for "on" and for "off" alike by config_save()). Off from the start (21.11.2026, user; from 17.11. to 21.11. it was on): without a saved config.txt (a new installation) PS4Mount does not run, and a person's "on" stays on */


/* Weak: a firmware without them must not keep the whole app (fan control included) from loading; PS4Mount then says so. */
int sceAppInstUtilInitialize(void) __attribute__((weak));
int sceAppInstUtilAppInstallAll(void *) __attribute__((weak));
int sceAppInstUtilAppUnInstall(const char *) __attribute__((weak));

/* One lock for all state. The worker holds it while it works and lets go of it in pump_events (every wait of the original loop),
 * which is where the stand-alone payload served its web panel; the calls of the page take it there. Declared here (not
 * with the rest of the app-facing calls further down) so that ps4m_choose_update/ps4m_choose_dlc/ps4m_launch, which run
 * earlier in the file, can also use it (PS4Mount 0.7.0). */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static int lock_for_page(int ms);
/* 1 while the worker is in a round that touches the drives: set at the top of its loop, cleared just before it waits for the next round. It stays 1 where the
   round lets go of g_mu to wait (pump_events inside install_all, wait_db_quiet, readd_title, run_restore), which is what ps4m_wait_drive_free needs to see
   (22.11.2026; the lock alone is free there). Written by the worker under g_mu, read under g_mu. */
static volatile int g_pass;
void ps4m_rescan(void);
#define P4M_BUSY "PS4Mount ist gerade beschäftigt: Es fügt hinzu, entfernt oder verschiebt. Bitte gleich noch einmal versuchen."

static void mkdirs(const char *path, mode_t mode);
static int p4m_db_is_registered(const char *tid);

/* Log of the module: /data/ps4mount/log.txt as with the stand-alone payload (the page shows its end). As in PS4Mount 0.5.1 every
   line starts with date and time to the millisecond ("2026-10-15 18:08:35.284 "); a line written in several calls gets one stamp,
   a call that holds several lines gets one per line. */
static pthread_mutex_t g_log_lock = PTHREAD_MUTEX_INITIALIZER;
static FILE *g_logf;
static int g_log_at_start = 1;

static void p4m_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void p4m_printf(const char *fmt, ...) {
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0)
        return;
    size_t len = (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1;
    if ((size_t)n >= sizeof(buf))
        buf[len - 1] = '\n'; /* cut off: still a whole line, so that the next one gets its stamp */
    pthread_mutex_lock(&g_log_lock);
    if (!g_logf) {
        mkdirs(STATE_DIR, 0777);
        struct stat st;
        if (!stat(STATE_DIR "/log.txt", &st) && st.st_size > (512 << 10))
            rename(STATE_DIR "/log.txt", STATE_DIR "/log.old");
        g_logf = fopen(STATE_DIR "/log.txt", "a");
        if (g_logf)
            setvbuf(g_logf, NULL, _IOLBF, 0);
    }
    if (g_logf && ftell(g_logf) > (1 << 20)) {   /* (app) kept small while the app runs for days, not only at the start */
        fclose(g_logf);
        rename(STATE_DIR "/log.txt", STATE_DIR "/log.old");
        g_logf = fopen(STATE_DIR "/log.txt", "a");
        if (g_logf)
            setvbuf(g_logf, NULL, _IOLBF, 0);
        g_log_at_start = 1;
    }
    if (g_logf) {
        struct timespec now;
        struct tm tm;
        char day[32], stamp[48];
        clock_gettime(CLOCK_REALTIME, &now);
        localtime_r(&now.tv_sec, &tm);
        strftime(day, sizeof(day), "%Y-%m-%d %H:%M:%S", &tm);
        snprintf(stamp, sizeof(stamp), "%s.%03ld ", day, (long)(now.tv_nsec / 1000000));
        const char *p = buf, *end = buf + len;
        while (p < end) {
            if (g_log_at_start)
                fputs(stamp, g_logf);
            const char *nl = memchr(p, '\n', (size_t)(end - p));
            size_t k = nl ? (size_t)(nl - p) + 1 : (size_t)(end - p);
            fwrite(p, 1, k, g_logf);
            g_log_at_start = nl != NULL;
            p += k;
        }
    }
    pthread_mutex_unlock(&g_log_lock);
}
#define printf p4m_printf

static void notify(const char *fmt, ...) __attribute__((format(__printf__, 1, 2)));
static void notify(const char *fmt, ...) {
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    printf("[notify] %s\n", msg);
    ps5tm_notify_plain("%s", msg);
}
/* --- small fs helpers --- */

static int exists(const char *p) {
    struct stat st;
    return stat(p, &st) == 0;
}

static void mkdirs(const char *path, mode_t mode) {
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char *p = tmp + 1; *p; p++)
        if (*p == '/') {
            *p = 0;
            mkdir(tmp, mode);
            *p = '/';
        }
    mkdir(tmp, mode);
}

static int write_file(const char *path, const void *data, size_t len, mode_t mode) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd < 0)
        return -1;
    const uint8_t *p = data;
    while (len) {
        ssize_t n = write(fd, p, len);
        if (n <= 0) {
            close(fd);
            return -1;
        }
        p += n;
        len -= (size_t)n;
    }
    close(fd);
    return 0;
}

static int mounted_from(const char *mountpoint, char *from, size_t n) {
    struct statfs sf;
    if (statfs(mountpoint, &sf) || strcmp(sf.f_mntonname, mountpoint) || strcmp(sf.f_fstypename, "nullfs"))
        return 0;
    if (from)
        snprintf(from, n, "%s", sf.f_mntfromname);
    return 1;
}

/* Mounts on path from the mount table. Unlike statfs(path) this also sees a layer
 * whose source drive was disconnected (statfs on it fails). */
static int layers_on(const char *path) {
    int n = getfsstat(NULL, 0, MNT_NOWAIT), count = 0;
    if (n <= 0)
        return 0;
    struct statfs *list = malloc(sizeof(*list) * (size_t)(n + 16));
    if (!list)
        return 0;
    n = getfsstat(list, (long)(sizeof(*list) * (size_t)(n + 16)), MNT_NOWAIT);
    for (int i = 0; i < n; i++)
        if (!strcmp(list[i].f_mntonname, path))
            count++;
    free(list);
    return count;
}

/* Mounts of the game's package images (/mnt/sandbox/pfsmnt/<TID>-app0 and others). The
 * system releases them a while after the game process ended (PS4Mount 0.7.0). */
static int pfs_mounts(const char *tid) {
    int n = getfsstat(NULL, 0, MNT_NOWAIT), count = 0;
    if (n <= 0)
        return 0;
    struct statfs *list = malloc(sizeof(*list) * (size_t)(n + 16));
    if (!list)
        return 0;
    char tag[32];
    snprintf(tag, sizeof(tag), "/pfsmnt/%s-", tid);
    n = getfsstat(list, (long)(sizeof(*list) * (size_t)(n + 16)), MNT_NOWAIT);
    for (int i = 0; i < n; i++)
        count += strstr(list[i].f_mntonname, tag) != NULL;
    free(list);
    return count;
}

/* A layer is on path but cannot be read: its drive was disconnected (and maybe
 * connected again, which gives it a new mount). */
static int dead_layer(const char *path) {
    struct statfs sf;
    return statfs(path, &sf) && layers_on(path) > 0;
}

static int is_mountpoint(const char *path) {
    struct statfs sf;
    return statfs(path, &sf) == 0 && !strcmp(sf.f_mntonname, path);
}

/* --- appmeta entries copied verbatim from the pkg --- */

typedef struct {
    uint32_t id;
    const char *name;
} meta_entry_t;

static const meta_entry_t k_user_meta[] = {
    {0x1200, "icon0.png"}, {0x1220, "pic0.png"},  {0x1006, "pic1.png"},          {0x1240, "snd0.at9"},
    {0x1280, "icon0.dds"}, {0x12a0, "pic0.dds"},  {0x1004, "pronunciation.xml"}, {0x100b, "shareparam.json"},
    {0, NULL},
};

static int write_entry(pkg_t *pkg, uint32_t id, const char *path) {
    size_t len;
    uint8_t *data = p4m_pkg_entry(pkg, id, &len);
    if (!data)
        return 1; /* absent entry is fine */
    int rc = write_file(path, data, len, 0777);
    free(data);
    return rc;
}

static int write_buf(const char *path, const buf_t *b) {
    if (b->failed) { /* (app) out of memory while building it: a half-built file would break the game (PS4Mount PR #18) */
        printf("[write] %s: out of memory while building it, not written\n", path);
        return -1;
    }
    return write_file(path, b->data, b->len, 0777);
}

/* --- registration --- */

/* What the scan keeps of an add-on pkg (PS4Mount 0.7.3). Games can have hundreds of add-ons, so the pkg itself is opened
 * only when it is used. */
typedef struct {
    char content_id[37], title_id[10];
    uint64_t pkg_size;
    uint8_t digest[32];
} dlc_pkg_t;

/* An add-on: <root>/ps4/<TID>/addcont/<ADD-ON TID>/<LABEL>/ac.pkg. */
typedef struct {
    char path[PATH_MAX];
    dlc_pkg_t pkg;
    char name[128], ver[8]; /* param.sfo TITLE and VERSION */
    int data; /* 1: has data (mounted by the game), 0: only unlocks content */
} dlc_src_t;

/* STATE_DIR/<GAME TID>.dlcoff: content IDs of the add-ons turned off in the panel, one per line (PS4Mount 0.7.0).
 * Without the file, every unlock-only add-on is on, and the add-ons with data up to DLC_LIMIT (0.7.3). */
static char *dlc_off_read(const char *tid) {
    char path[64];
    snprintf(path, sizeof(path), STATE_DIR "/%s.dlcoff", tid);
    int fd = open(path, O_RDONLY);
    struct stat st;
    if (fd < 0)
        return NULL;
    size_t cap = fstat(fd, &st) ? 0 : (size_t)st.st_size; /* hundreds of add-ons: as long as the file is (0.7.3) */
    char *s = calloc(1, cap + 3);
    if (s) {
        s[0] = '\n';
        ssize_t n = read(fd, s + 1, cap);
        if (n < 0)
            n = 0;
        if (n && s[n] != '\n')
            s[n + 1] = '\n';
    }
    close(fd);
    return s;
}

static int dlc_listed(const char *list, const char *cid) {
    char line[40];
    snprintf(line, sizeof(line), "\n%.36s\n", cid);
    return strstr(list, line) != NULL;
}

/* One library folder: <root>/ps4/<TID>/app.pkg plus an optional patch.pkg and add-ons. */
typedef struct {
    char dir[PATH_MAX], app_path[PATH_MAX], patch_path[PATH_MAX];
    pkg_t app, patch;
    int has_patch;
    sfo_t app_sfo, patch_sfo;
    char name[128], ver[8], marker[PATH_MAX + 160];
    char update_issue[256]; /* why patch.pkg was ignored, empty when used or absent */
    dlc_src_t *dlc; /* add-ons in use, then the ones turned off up to ndlc_all (PS4Mount 0.7.0) */
    int ndlc, ndlc_all;
    char dlc_tids[MAX_DLC_TIDS][10]; /* add-on title IDs: /user/addcont/<TID> folders */
    int ndlc_tids;
} title_src_t;

/* PS4Mount 0.8.0: the pkgs of a drive are read once into an index, wherever they are, and used where they are. */
static p4m_pidx_t g_index[10]; /* usb0-7, ext0-1 */

/* A drive root as the module names them: /mnt/usb0..7 and /mnt/ext0..1, nothing else (a marker file under /data may say anything). */
static int root_ok(const char *root) {
    if (strlen(root) != 9 || strncmp(root, "/mnt/", 5))
        return 0;
    if (!strncmp(root + 5, "usb", 3))
        return root[8] >= '0' && root[8] <= '7';
    if (!strncmp(root + 5, "ext", 3))
        return root[8] == '0' || root[8] == '1';
    return 0;
}

static p4m_pidx_t *index_of(const char *root) { return &g_index[(root[5] == 'e' ? 8 : 0) + (root[8] - '0')]; }

/* The path is inside the folder (dir + "/..."), not merely a folder whose name starts with the same letters ("<dir>_alt", "<root>/ps4dlc"). */
static int under_dir(const char *path, const char *dir) {
    size_t n = strlen(dir);
    return !strncmp(path, dir, n) && path[n] == '/';
}

static const char *drive_rel(const char *root, const char *path);

static int read_sfo(pkg_t *pkg, sfo_t *sfo) {
    size_t len;
    uint8_t *d = p4m_pkg_entry(pkg, 0x1000, &len);
    int rc = d ? p4m_sfo_parse(d, len, sfo) : -1;
    free(d);
    return rc;
}

static void src_close(title_src_t *t) {
    p4m_pkg_close(&t->app);
    if (t->has_patch)
        p4m_pkg_close(&t->patch);
    free(t->dlc);
    t->dlc = NULL;
    t->ndlc = t->ndlc_all = 0;
}

static int dlc_cmp(const void *a, const void *b) {
    return strcmp(((const dlc_src_t *)a)->pkg.content_id, ((const dlc_src_t *)b)->pkg.content_id);
}

/* 1 when sfo lists the add-on prefix (UP0000-CUSA00000_00) as one of its add-on services. */
static int sfo_serves(const sfo_t *sfo, const char *prefix) {
    char key[32];
    for (int i = 1; i <= 7; i++) {
        snprintf(key, sizeof(key), "SERVICE_ID_ADDCONT_ADD_%d", i);
        const sfo_item_t *it = p4m_sfo_get(sfo, key);
        if (it && !it->is_int && !strncmp(it->sval, prefix, 19))
            return 1;
    }
    return 0;
}

/* A place for one more add-on, NULL when there is no memory. */
static dlc_src_t *dlc_slot(title_src_t *t, int *cap) {
    if (t->ndlc == *cap) {
        int grown = *cap ? *cap * 2 : 16;
        dlc_src_t *more = realloc(t->dlc, sizeof(*more) * (size_t)grown);
        if (!more)
            return NULL;
        t->dlc = more;
        *cap = grown;
    }
    dlc_src_t *a = &t->dlc[t->ndlc];
    memset(a, 0, sizeof(*a));
    return a;
}

static int dlc_removed(const char *content_id) {
    char rm[96];
    snprintf(rm, sizeof(rm), STATE_DIR "/%s.removed", content_id);
    return exists(rm); /* deleted on the console */
}

/* Add-ons kept next to the game by earlier versions: <dir>/addcont/<ADD-ON TID>/<LABEL>/ac.pkg. */
static void dlc_open_organized(title_src_t *t, int *cap) {
    char base[PATH_MAX];
    snprintf(base, sizeof(base), "%s/addcont", t->dir);
    DIR *d = opendir(base);
    if (!d)
        return;
    pkg_t *pkg = malloc(sizeof(*pkg));
    sfo_t *sfo = malloc(sizeof(*sfo));
    if (!pkg || !sfo) {
        free(pkg);
        free(sfo);
        closedir(d);
        return;
    }
    struct dirent *e;
    while ((e = readdir(d))) {
        if (strlen(e->d_name) != 9 || strncmp(e->d_name, "CUSA", 4))
            continue;
        char sub[PATH_MAX];
        snprintf(sub, sizeof(sub), "%s/%s", base, e->d_name);
        DIR *l = opendir(sub);
        if (!l)
            continue;
        struct dirent *f;
        while ((f = readdir(l))) {
            if (f->d_name[0] == '.' || strlen(f->d_name) != 16)
                continue;
            dlc_src_t *a = dlc_slot(t, cap);
            if (!a)
                break;
            snprintf(a->path, sizeof(a->path), "%s/%s/ac.pkg", sub, f->d_name);
            if (!exists(a->path))
                continue;
            if (p4m_pkg_open(pkg, a->path))
                continue;
            int ok = !read_sfo(pkg, sfo);
            const sfo_item_t *cat = ok ? p4m_sfo_get(sfo, "CATEGORY") : NULL;
            /* the fake key was checked when the pkg was moved here; checking it again on
             * every scan would cost an RSA operation per add-on */
            ok = cat && !strcmp(cat->sval, "ac") && !strcmp(pkg->title_id, e->d_name) &&
                 !strcmp(pkg->content_id + 20, f->d_name);
            if (ok) {
                snprintf(a->pkg.content_id, sizeof(a->pkg.content_id), "%s", pkg->content_id);
                snprintf(a->pkg.title_id, sizeof(a->pkg.title_id), "%s", pkg->title_id);
                a->pkg.pkg_size = pkg->pkg_size;
                memcpy(a->pkg.digest, pkg->digest, sizeof(a->pkg.digest));
                a->data = pkg->header[0x77] == 0x1b; /* content type: 0x1b with data, 0x1c license only */
                const sfo_item_t *it = p4m_sfo_get(sfo, "TITLE");
                snprintf(a->name, sizeof(a->name), "%s", it && !it->is_int ? it->sval : "");
                it = p4m_sfo_get(sfo, "VERSION");
                snprintf(a->ver, sizeof(a->ver), "%s", it && !it->is_int ? it->sval : "01.00");
            }
            p4m_pkg_close(pkg);
            if (ok && !dlc_removed(a->pkg.content_id))
                t->ndlc++;
        }
        closedir(l);
    }
    closedir(d);
    free(pkg);
    free(sfo);
}

/* Add-ons the index found for this game: same title ID, or the game (or its update) names the add-on's content ID
 * prefix in SERVICE_ID_ADDCONT_ADD_n, as regional versions do. A copy organized by an earlier version stays; between
 * others the highest version is used (PS4Mount 0.8.0). */
static void dlc_open_indexed(title_src_t *t, p4m_pidx_t *idx, int *cap) {
    for (int i = 0; i < idx->count; i++) {
        p4m_pidx_pkg_t *p = &idx->pkgs[i];
        if (p->kind != PIDX_ADDON || !p4m_pidx_usable(idx, p))
            continue;
        if (strcmp(p->title_id, t->app.title_id) && !sfo_serves(&t->app_sfo, p->content_id) &&
            !(t->has_patch && sfo_serves(&t->patch_sfo, p->content_id)))
            continue;
        p->claimed = 1;
        if (dlc_removed(p->content_id))
            continue;
        dlc_src_t *a = NULL;
        for (int k = 0; k < t->ndlc && !a; k++)
            if (!strcmp(t->dlc[k].pkg.content_id, p->content_id))
                a = &t->dlc[k];
        if (a && (under_dir(a->path, t->dir) || strcmp(p->ver, a->ver) <= 0))
            continue;
        if (!a && !(a = dlc_slot(t, cap)))
            return;
        else if (a == &t->dlc[t->ndlc])
            t->ndlc++;
        snprintf(a->path, sizeof(a->path), "%s", p->path);
        snprintf(a->pkg.content_id, sizeof(a->pkg.content_id), "%s", p->content_id);
        snprintf(a->pkg.title_id, sizeof(a->pkg.title_id), "%s", p->title_id);
        a->pkg.pkg_size = p->pkg_size;
        memcpy(a->pkg.digest, p->digest, sizeof(a->pkg.digest));
        a->data = p->data;
        snprintf(a->name, sizeof(a->name), "%s", p->name);
        snprintf(a->ver, sizeof(a->ver), "%s", p->ver[0] ? p->ver : "01.00");
    }
}

/* Add-ons of a game: the organized ones, then the ones the index found. Without a <TID>.dlcoff file, every unlock-only
 * add-on is on, and the add-ons with data up to DLC_LIMIT (PS4Mount 0.7.3). */
static void dlc_open(title_src_t *t, const char *root) {
    int cap = 0;
    dlc_open_organized(t, &cap);
    dlc_open_indexed(t, index_of(root), &cap);
    if (!t->ndlc)
        return;
    qsort(t->dlc, (size_t)t->ndlc, sizeof(*t->dlc), dlc_cmp);
    t->ndlc_all = t->ndlc;
    /* the add-ons turned off go after the ones in use, in the same order (PS4Mount 0.7.0) */
    char *off = dlc_off_read(t->app.title_id);
    dlc_src_t *sorted = malloc(sizeof(*sorted) * (size_t)t->ndlc);
    if (!sorted) {
        free(off);
        return;
    }
    int on = 0, k = 0;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0, data = 0; i < t->ndlc; i++) {
            int is_off = off ? dlc_listed(off, t->dlc[i].pkg.content_id) : t->dlc[i].data && data >= DLC_LIMIT;
            data += t->dlc[i].data;
            if (is_off == pass)
                sorted[k++] = t->dlc[i];
            on += !pass && !is_off;
        }
    free(off);
    memcpy(t->dlc, sorted, sizeof(*sorted) * (size_t)t->ndlc);
    free(sorted);
    t->ndlc = on;
    for (int i = 0; i < t->ndlc; i++) {
        int known = 0;
        for (int j = 0; j < t->ndlc_tids; j++)
            known |= !strcmp(t->dlc_tids[j], t->dlc[i].pkg.title_id);
        if (!known && t->ndlc_tids < MAX_DLC_TIDS)
            snprintf(t->dlc_tids[t->ndlc_tids++], 10, "%s", t->dlc[i].pkg.title_id);
    }
}

static int first_time(const char *path);
static void skip_note(const char *path, const char *tid, const char *name, const char *why);

/* <TID>.upd: the version of the update chosen in the panel for a game used where it is (PS4Mount 0.8.0). */
static void update_wanted(const char *tid, char *ver, size_t n) {
    char path[64];
    snprintf(path, sizeof(path), STATE_DIR "/%s.upd", tid);
    ver[0] = 0;
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return;
    ssize_t got = read(fd, ver, n - 1);
    close(fd);
    ver[got > 0 ? got : 0] = 0;
}

static int src_open(title_src_t *t, const char *root, const char *tid) {
    memset(t, 0, sizeof(*t));
    snprintf(t->dir, sizeof(t->dir), "%s/ps4/%s", root, tid);
    {
        char organized_app[PATH_MAX + 16], organized_patch[PATH_MAX + 16];
        snprintf(organized_app, sizeof(organized_app), "%s/app.pkg", t->dir);
        snprintf(organized_patch, sizeof(organized_patch), "%s/patch.pkg", t->dir);
        char want[16];
        update_wanted(tid, want, sizeof(want));
        p4m_pidx_resolve(index_of(root), want, tid, organized_app, organized_patch, t->app_path, t->patch_path,
                         sizeof(t->app_path));
    }
    if (p4m_pkg_open(&t->app, t->app_path) || read_sfo(&t->app, &t->app_sfo)) {
        printf("[scan] %s: unreadable app pkg\n", t->app_path);
        p4m_pkg_close(&t->app); /* (app) an unreadable param.sfo left the pkg open on every scan */
        return -1;
    }
    if (strcmp(t->app.title_id, tid)) { /* (app) the folder carries the header's id: another one is a changed pkg */
        printf("[scan] %s: title id %s in the pkg, not %s\n", t->app_path, t->app.title_id, tid);
        p4m_pkg_close(&t->app);
        return -1;
    }
    /* PS4Mount 0.7.1: a damaged param.sfo has powered the console off and damaged its storage: never registered */
    char why[64];
    if (p4m_sfo_check(&t->app_sfo, why, sizeof(why))) {
        printf("[scan] %s: not added, its param.sfo is damaged (%s)\n", t->app_path, why);
        if (first_time(t->app_path)) {
            const sfo_item_t *title = p4m_sfo_get(&t->app_sfo, "TITLE");
            notify("%s: nicht hinzugefügt, das Spielpaket ist beschädigt (%s)", title ? title->sval : tid, why);
        }
        {
            /* (app) shown under "Auf USB gefunden, nicht eingebunden": sorted into ps4/ already, it would be in no list */
            const sfo_item_t *title = p4m_sfo_get(&t->app_sfo, "TITLE");
            skip_note(t->app_path, tid, title && !title->is_int ? title->sval : "", "damaged");
        }
        p4m_pkg_close(&t->app);
        return -1;
    }
    if (exists(t->patch_path)) {
        const sfo_item_t *gv = p4m_sfo_get(&t->app_sfo, "VERSION");
        if (p4m_pkg_open(&t->patch, t->patch_path) || read_sfo(&t->patch, &t->patch_sfo)) {
            snprintf(t->update_issue, sizeof(t->update_issue), "Update ignoriert: patch.pkg ließ sich nicht lesen");
            if (t->patch.fd > 0)
                p4m_pkg_close(&t->patch);
        } else {
            /* An update only fits the title it was made for. (Master VERSION may differ:
             * installed games run with base 01.02 + update 01.00.) */
            const sfo_item_t *uv = p4m_sfo_get(&t->patch_sfo, "VERSION");
            const char *gver = gv ? gv->sval : "?", *uver = uv ? uv->sval : "?";
            if (strcmp(t->patch.title_id, tid)) {
                snprintf(t->update_issue, sizeof(t->update_issue),
                         "Update ignoriert: Es gehört zu %s Version %s, das Spiel ist %s Version %s", t->patch.title_id, uver,
                         tid, gver);
                p4m_pkg_close(&t->patch);
            } else if (p4m_sfo_check(&t->patch_sfo, why, sizeof(why))) {
                snprintf(t->update_issue, sizeof(t->update_issue),
                         "Update ignoriert: Das Update-Paket ist beschädigt (%s)", why);
                p4m_pkg_close(&t->patch);
            } else {
                t->has_patch = 1;
            }
        }
        if (t->update_issue[0] && first_time(t->patch_path)) {
            const sfo_item_t *title = p4m_sfo_get(&t->app_sfo, "TITLE");
            notify("%s: %s", title ? title->sval : tid, t->update_issue);
        }
    }
    const sfo_t *eff = t->has_patch ? &t->patch_sfo : &t->app_sfo;
    const sfo_item_t *it = p4m_sfo_get(eff, "TITLE");
    snprintf(t->name, sizeof(t->name), "%s", it ? it->sval : tid);
    it = p4m_sfo_get(eff, "APP_VER");
    snprintf(t->ver, sizeof(t->ver), "%s", it && !it->is_int ? it->sval : "01.00");
    char digest[65] = "";
    if (t->has_patch)
        for (int i = 0; i < 32; i++)
            snprintf(digest + i * 2, 3, "%02x", t->patch.digest[i]);
    snprintf(t->marker, sizeof(t->marker), "%s\n%s\n", t->dir, t->has_patch ? digest : "nopatch");
    if (!under_dir(t->app_path, t->dir) || (t->has_patch && !under_dir(t->patch_path, t->dir))) {
        /* used where they are: moving a pkg adds the game again. Organized games keep their marker, so they are not
         * added again. The drive name is left out: it can change (PS4Mount 0.8.0). */
        buf_t where = {0};
        uint8_t h[32];
        p4m_buf_printf(&where, "%s\n%s", drive_rel(root, t->app_path), t->has_patch ? drive_rel(root, t->patch_path) : "");
        p4m_sha256(where.data, where.len, h);
        p4m_buf_free(&where);
        size_t n = strlen(t->marker);
        snprintf(t->marker + n, sizeof(t->marker) - n, "at ");
        for (int i = 0; i < 32; i++) {
            n = strlen(t->marker);
            snprintf(t->marker + n, sizeof(t->marker) - n, "%02x", h[i]);
        }
        n = strlen(t->marker);
        snprintf(t->marker + n, sizeof(t->marker) - n, "\n");
    }
    if (g_cfg.dlc)
        dlc_open(t, root);
    if (t->ndlc) {
        /* one line for all add-ons, so markers of titles without add-ons stay as before */
        uint8_t h[32];
        buf_t all = {0};
        for (int i = 0; i < t->ndlc; i++)
            p4m_buf_put(&all, t->dlc[i].pkg.digest, 32);
        p4m_sha256(all.data, all.len, h);
        p4m_buf_free(&all);
        size_t n = strlen(t->marker);
        snprintf(t->marker + n, sizeof(t->marker) - n, "dlc %d ", t->ndlc);
        for (int i = 0; i < 32; i++) {
            n = strlen(t->marker);
            snprintf(t->marker + n, sizeof(t->marker) - n, "%02x", h[i]);
        }
        n = strlen(t->marker);
        snprintf(t->marker + n, sizeof(t->marker) - n, "\n");
    }
    return 0;
}

static void write_meta(pkg_t *pkg, const char *meta_dir, int *rc) {
    char q[PATH_MAX];
    for (const meta_entry_t *m = k_user_meta; m->name; m++) {
        snprintf(q, sizeof(q), "%s/%s", meta_dir, m->name);
        *rc |= write_entry(pkg, m->id, q) < 0;
    }
    for (uint32_t id = 0x1260; id <= 0x127f; id++) {
        size_t len;
        uint8_t *d = p4m_pkg_entry(pkg, id, &len);
        if (!d)
            continue;
        snprintf(q, sizeof(q), "%s/changeinfo", meta_dir);
        mkdirs(q, 0777);
        if (id == 0x1260)
            snprintf(q, sizeof(q), "%s/changeinfo/changeinfo.xml", meta_dir);
        else
            snprintf(q, sizeof(q), "%s/changeinfo/changeinfo_%02u.xml", meta_dir, id - 0x1261);
        *rc |= write_file(q, d, len, 0777);
        free(d);
    }
}

static void rm_tree(const char *path) {
    DIR *d = opendir(path);
    if (!d) {
        unlink(path);
        return;
    }
    struct dirent *e;
    char p[PATH_MAX];
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        snprintf(p, sizeof(p), "%s/%s", path, e->d_name);
        struct stat st;
        if (!lstat(p, &st) && S_ISDIR(st.st_mode))
            rm_tree(p);
        else
            unlink(p);
    }
    closedir(d);
    rmdir(path);
}

static void hold_path(char *out, size_t n, const char *kind, const char *tid) {
    snprintf(out, n, HOLD_DIR "/%s/%s", kind, tid);
}

/* Fresh internal folder for kind ("app"/"patch") with name -> pkg_path. */
static int hold_prepare(const char *kind, const char *tid, const char *name, const char *pkg_path) {
    char dir[PATH_MAX], link[PATH_MAX];
    hold_path(dir, sizeof(dir), kind, tid);
    mkdirs(dir, 0777);
    snprintf(link, sizeof(link), "%s/%s", dir, name);
    unlink(link);
    if (symlink(pkg_path, link)) {
        printf("[reg] symlink %s: %s\n", link, strerror(errno));
        return -1;
    }
    return 0;
}

/* The link of kind exists and reaches its pkg. */
static int hold_ready(const char *kind, const char *tid, const char *name) {
    char p[PATH_MAX];
    hold_path(p, sizeof(p), kind, tid);
    snprintf(p + strlen(p), sizeof(p) - strlen(p), "/%s", name);
    return exists(p);
}

static uint8_t *read_all(const char *path, size_t *len) {
    struct stat st;
    *len = 0;
    if (stat(path, &st) || st.st_size <= 0 || st.st_size > (1 << 20))
        return NULL;
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return NULL;
    uint8_t *d = malloc((size_t)st.st_size);
    if (d && read(fd, d, (size_t)st.st_size) != st.st_size) {
        free(d);
        d = NULL;
    }
    close(fd);
    if (d)
        *len = (size_t)st.st_size;
    return d;
}

/* Adds or replaces the license slot of pkg in the rif/idx of its content ID prefix,
 * keeping the slots of the game and of other add-ons. */
static int place_license(pkg_t *pkg) {
    size_t lic_len, rl, il;
    uint8_t *lic = p4m_pkg_entry(pkg, 0x400, &lic_len);
    if (!lic || lic_len != 0x400) {
        free(lic);
        printf("[reg] %s: no license.dat\n", pkg->content_id);
        return -1;
    }
    char rp[96], ip[96];
    snprintf(rp, sizeof(rp), "/user/license/fake%.19s.rif", pkg->content_id);
    snprintf(ip, sizeof(ip), "/user/license/fake%.19s.idx", pkg->content_id);
    uint8_t *old_rif = read_all(rp, &rl), *old_idx = read_all(ip, &il);
    buf_t rif = {0}, idx = {0};
    p4m_build_license(&rif, &idx, old_rif, rl, old_idx, il, pkg->content_id, lic);
    int rc = write_buf(rp, &rif) | write_buf(ip, &idx);
    free(lic);
    free(old_rif);
    free(old_idx);
    p4m_buf_free(&rif);
    p4m_buf_free(&idx);
    return rc ? -1 : 0;
}

/* Internal folder of an add-on: HOLD_DIR/addcont/<ADD-ON TID>/<LABEL>, mounted (by
 * title ID) over /user/addcont/<ADD-ON TID>. It holds ac.pkg as a symlink to the pkg on
 * the drive plus ac.json/ac.pbm. Also writes the PlayGo records, the license slot and,
 * for add-ons with data, the icon. */
static int place_dlc(const dlc_src_t *a) {
    pkg_t *pkg = malloc(sizeof(*pkg)); /* opened now: the scan keeps only dlc_pkg_t (PS4Mount 0.7.3) */
    if (!pkg || p4m_pkg_open(pkg, a->path)) {
        free(pkg);
        printf("[reg] add-on %s: pkg unreadable\n", a->pkg.content_id);
        return -1;
    }
    const char *ver = a->ver, *label = pkg->content_id + 20;
    char dir[PATH_MAX], p[PATH_MAX], q[PATH_MAX];
    snprintf(dir, sizeof(dir), HOLD_DIR "/addcont/%s/%s", pkg->title_id, label);
    mkdirs(dir, 0777);
    snprintf(q, sizeof(q), "%s/ac.pkg", dir);
    unlink(q);
    int rc = 0;
    if (symlink(a->path, q)) {
        printf("[reg] symlink %s: %s\n", q, strerror(errno));
        rc = -1;
    }
    buf_t json = {0}, pbm = {0}, pdb = {0};
    p4m_build_app_json(&json, pkg, a->path);
    p4m_build_app_pbm(&pbm, pkg, ver, a->data ? PBM_ADDCONT : PBM_LICENSE);
    p4m_build_ac_pdb(&pdb, pkg, a->path, &json);
    snprintf(q, sizeof(q), "%s/ac.json", dir);
    rc |= write_buf(q, &json);
    snprintf(q, sizeof(q), "%s/ac.pbm", dir);
    rc |= write_buf(q, &pbm);
    snprintf(q, sizeof(q), "%s/ac.pbm.backup", dir);
    rc |= write_buf(q, &pbm);
    snprintf(p, sizeof(p), "/user/playgo/addcont/%s/00", pkg->content_id);
    mkdirs(p, 0777);
    snprintf(q, sizeof(q), "%s/d0.pdb", p);
    rc |= write_buf(q, &pdb);
    snprintf(q, sizeof(q), "%s/d1.pdb", p);
    rc |= write_buf(q, &pdb);
    snprintf(q, sizeof(q), "%s/f0.pdb", p);
    rc |= write_file(q, "", 0, 0777);
    rc |= place_license(pkg);
    if (a->data) {
        snprintf(p, sizeof(p), "/user/appmeta/addcont/%s/%s", pkg->title_id, label);
        mkdirs(p, 0777);
        snprintf(q, sizeof(q), "%s/icon0.png", p);
        rc |= write_entry(pkg, 0x1200, q) < 0;
    }
    p4m_buf_free(&json);
    p4m_buf_free(&pbm);
    p4m_buf_free(&pdb);
    if (rc)
        printf("[reg] add-on %s: could not write its files\n", pkg->content_id);
    p4m_pkg_close(pkg);
    free(pkg);
    return rc ? -1 : 0;
}

/* An add-on turned off: its internal folder and records go, so the game no longer sees it (PS4Mount 0.7.0). */
static void drop_dlc(const dlc_pkg_t *pkg) {
    char p[PATH_MAX];
    snprintf(p, sizeof(p), HOLD_DIR "/addcont/%s/%s", pkg->title_id, pkg->content_id + 20);
    if (!exists(p))
        return;
    rm_tree(p);
    snprintf(p, sizeof(p), "/user/playgo/addcont/%s", pkg->content_id);
    rm_tree(p);
    snprintf(p, sizeof(p), "/user/appmeta/addcont/%s/%s", pkg->title_id, pkg->content_id + 20);
    rm_tree(p);
    printf("[reg] add-on %s turned off\n", pkg->content_id);
}

/* The ac.pkg link of every add-on exists and reaches its pkg. */
static int dlc_ready(const title_src_t *t) {
    char p[PATH_MAX];
    if (g_cfg.dlc_copy)
        return 1; /* copy mode keeps no links (PS4Mount 0.7.0, ac_reconcile does the rest) */
    for (int i = 0; i < t->ndlc; i++) {
        snprintf(p, sizeof(p), HOLD_DIR "/addcont/%s/%s/ac.pkg", t->dlc[i].pkg.title_id,
                 t->dlc[i].pkg.content_id + 20);
        if (!exists(p))
            return 0;
    }
    return 1;
}

/* --- add-ons copied to internal storage (copy mode, PS4Mount 0.7.0) --- */

/* sceAppInstUtilInstallByPackage arguments: the system copies the pkg at uri into
 * /user/addcont/<ADD-ON TID>/<LABEL>/ and writes the add-on's addcont.db row itself. */
typedef struct {
    const char *uri, *ex_uri, *playgo_scenario_id, *content_id, *content_name, *icon_url;
    uint64_t unknown_30;
    uint64_t reserved[7];
} ac_meta_t;
typedef struct {
    char content_id[0x30];
    int content_type, content_platform;
} ac_pkg_t;
typedef struct {
    char languages[30][8];
    char scenario_ids[64][3];
    char content_ids[64][0x30];
    unsigned char unknown[6480];
} ac_playgo_t;
int sceAppInstUtilInstallByPackage(ac_meta_t *, ac_pkg_t *, ac_playgo_t *) __attribute__((weak));
int sceAppInstUtilAppUnInstallAddcont(const char *title_id, const char *addcont_name) __attribute__((weak));

#define AC_POLL_SECONDS 2
#define AC_NOT_FOUND 0x80A30004 /* AppInstUtil: no such add-on */

/* One batch of copies at a time: all add-ons to install, of every game, are handed to the
 * system together after a scan, which copies them one by one in that order. The calls run in their own
 * thread; the main loop follows each copy in ac_poll (klog copy lines, then the file size). */
#define AC_RETURN_S 60 /* a call still running this long after the copy reached full size is not waited for */
#define AC_MAX_JOBS 64 /* add-ons per copy batch: the rest go in the next one (PS4Mount 0.7.3) */

typedef struct {
    int data, started, ended, copy_start, copy_end; /* copy_*: klog lines seen */
    int no_progress; /* ac.pkg was fully allocated at once: written space shows no progress */
    volatile int called, rc;
    time_t full_at; /* when the copy reached full size */
    char cid[40], game[10], pkg_path[PATH_MAX], name[128], title[128]; /* title: the game's name */
    uint64_t size;
    p4m_acwait_t wait;
} ac_job_t;

static ac_job_t g_acj[AC_MAX_JOBS];
static char g_ac_left[MAX_TITLES][10]; /* games with add-ons past the full batch: not ready after it */
static int g_ac_nleft;
static int g_acn, g_ac_ok, g_ac_bad;
static volatile int g_ac_gen; /* a new batch changes it: late returns of older calls are ignored */
static time_t g_ac_next, g_ac_since;

static int g_ac_submitted; /* the batch was handed to the system; before that it is still being built */

static int ac_busy(void) { return g_acn > 0; }

static ac_job_t *ac_job_of(const char *cid) {
    for (int i = 0; i < g_acn; i++)
        if (!g_acj[i].ended && !strcmp(g_acj[i].cid, cid))
            return &g_acj[i];
    return NULL;
}

static void ac_copy_path(char *out, size_t n, const char *cid) {
    snprintf(out, n, "/user/addcont/%.9s/%s/ac.pkg", cid + 7, cid + 20);
}

/* <CID>.acpend: written with .accopy when a copy starts, removed when it succeeded. Left
 * behind, it means a failed or partial copy that ac_reconcile still has to clean up. */
static void ac_pend_path(char *out, size_t n, const char *cid) { snprintf(out, n, STATE_DIR "/%s.acpend", cid); }

/* (app) The batch is read and the result written under g_mu: the worker empties and refills g_acj for the next batch, and a call given up on came
   back into the middle of that (review of 23.11.2026). The call itself runs without the lock, on copies of what it needs. */
static void *ac_install_thread(void *arg) {
    int gen = (int)(intptr_t)arg;
    for (int i = 0;; i++) {
        ac_job_t job;
        pthread_mutex_lock(&g_mu);
        const int go = i < g_acn && g_ac_gen == gen;
        if (go)
            job = g_acj[i];
        pthread_mutex_unlock(&g_mu);
        if (!go)
            break;
        ac_job_t *j = &job;
        ac_meta_t meta;
        ac_pkg_t info;
        char name[32];
        memset(&meta, 0, sizeof(meta));
        memset(&info, 0, sizeof(info));
        ac_playgo_t playgo; /* one per call: a call given up on may still write while a new batch makes its own */
        memset(&playgo, 0, sizeof(playgo));
        snprintf(name, sizeof(name), "%s (Zusatzinhalt)", j->game);
        meta.uri = j->pkg_path;
        meta.ex_uri = meta.playgo_scenario_id = meta.content_id = meta.icon_url = "";
        meta.content_name = name;
        int rc = sceAppInstUtilInstallByPackage ? sceAppInstUtilInstallByPackage(&meta, &info, &playgo) : -1; /* (app) weak */
        printf("[accopy] %s: InstallByPackage=0x%08x\n", meta.uri, rc);
        pthread_mutex_lock(&g_mu);
        const int mine = g_ac_gen == gen && i < g_acn; /* given up on: a newer batch owns the jobs */
        if (mine) {
            g_acj[i].rc = rc;
            g_acj[i].called = 1;
        }
        pthread_mutex_unlock(&g_mu);
        if (!mine)
            break;
    }
    return NULL;
}

/* Adds one add-on to the batch being built. 0 when added; 1 when the batch is full (it goes
 * in the next one, not a failure); -1 with why set. The free space
 * must hold every add-on of the batch. */
static int ac_queue(const dlc_src_t *a, const char *game_tid, char *why, size_t cap) {
    struct statfs sf;
    if (g_acn == AC_MAX_JOBS) {
        return 1;
    }
    if (statfs("/user", &sf)) {
        snprintf(why, cap, "freier Speicher unbekannt (%s)", strerror(errno));
        return -1;
    }
    uint64_t queued = 0;
    for (int i = 0; i < g_acn; i++)
        queued += g_acj[i].size;
    if (!p4m_accopy_space_ok((uint64_t)sf.f_bavail * sf.f_bsize, queued + a->pkg.pkg_size)) {
        snprintf(why, cap, "nicht genug freier Speicher");
        return -1;
    }
    ac_job_t *j = &g_acj[g_acn];
    memset(j, 0, sizeof(*j));
    j->data = a->data;
    snprintf(j->cid, sizeof(j->cid), "%s", a->pkg.content_id);
    snprintf(j->game, sizeof(j->game), "%s", game_tid);
    snprintf(j->pkg_path, sizeof(j->pkg_path), "%s", a->path);
    snprintf(j->name, sizeof(j->name), "%s", a->name[0] ? a->name : a->pkg.content_id);
    j->size = a->pkg.pkg_size;
    char pend[96];
    ac_pend_path(pend, sizeof(pend), j->cid);
    char mark[PATH_MAX + 32]; /* the pkg and the game it belongs to: a pkg used where it is has no game folder (PS4Mount 0.8.0) */
    snprintf(mark, sizeof(mark), "%s\ngame=%s\n", a->path, game_tid);
    if (p4m_accopy_mark(STATE_DIR, j->cid, mark) || write_file(pend, "", 0, 0666)) {
        snprintf(why, cap, "Statusdateien ließen sich nicht schreiben");
        return -1;
    }
    g_acn++;
    printf("[accopy] %s: queued %s (%llu bytes)\n", j->cid, a->path, (unsigned long long)j->size);
    return 0;
}

/* Hands the batch to the system. */
static void ac_submit(void) {
    if (!g_acn || g_ac_submitted)
        return;
    g_ac_submitted = 1;
    int gen = ++g_ac_gen;
    g_ac_ok = g_ac_bad = 0;
    g_ac_since = time(NULL);
    g_ac_next = g_ac_since + AC_POLL_SECONDS;
    for (int i = 0; i < g_acn; i++)
        p4m_acwait_start(&g_acj[i].wait, g_ac_since);
    printf("[accopy] installing %d add-on(s)\n", g_acn);
    pthread_t th;
    if (pthread_create(&th, NULL, ac_install_thread, (void *)(intptr_t)gen)) {
        for (int i = 0; i < g_acn; i++) {
            g_acj[i].called = 1;
            g_acj[i].rc = -1; /* failed at the next poll; the partial-copy cleanup undoes the marks */
        }
        return;
    }
    pthread_detach(th);
}

/* klog: the system's copy of an add-on started or ended ("...transferSessionId = 0..0-<CID>"). */
static void ac_copy_event(const char *line) {
    const char *p = strstr(line, "transferSessionId = ");
    if (!p || !ac_busy())
        return;
    p += 20;
    const char *dash = strchr(p, '-');
    if (!dash)
        return;
    char cid[40];
    snprintf(cid, sizeof(cid), "%.36s", dash + 1);
    ac_job_t *j = ac_job_of(cid);
    if (!j)
        return;
    if (strstr(line, "SendDownloadCopyEnd")) {
        j->copy_end = 1;
        g_ac_next = 0; /* followed at once, not at the next poll */
    } else {
        j->copy_start = 1;
        if (!j->started) {
            j->started = 1;
            p4m_acwait_start(&j->wait, time(NULL));
        }
    }
}

/* Uninstalls an add-on PS4Mount installed: by label, then by content ID. "Not found"
 * counts as done (the system may have removed it already). */
static int ac_uninstall(const char *cid) {
    char dtid[10];
    snprintf(dtid, sizeof(dtid), "%.9s", cid + 7);
    int rc = sceAppInstUtilAppUnInstallAddcont ? sceAppInstUtilAppUnInstallAddcont(dtid, cid + 20) : -1; /* (app) weak */
    printf("[accopy] %s: uninstall by label 0x%08x\n", cid, rc);
    if (rc) {
        int rc2 = sceAppInstUtilAppUnInstallAddcont ? sceAppInstUtilAppUnInstallAddcont(dtid, cid) : -1;
        printf("[accopy] %s: uninstall by content id 0x%08x\n", cid, rc2);
        if (!rc2 || (rc == (int)AC_NOT_FOUND && rc2 == (int)AC_NOT_FOUND))
            rc = 0;
    }
    return rc;
}

/* Uninstalls the add-ons PS4Mount copied for game (every game when NULL): their .accopy
 * file holds the pkg path and the game. */
static void ac_uninstall_copies(const char *game) {
    DIR *d = opendir(STATE_DIR);
    if (!d)
        return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (strlen(e->d_name) != 36 + 7 || strcmp(e->d_name + 36, ".accopy"))
            continue;
        char cid[40], path[96], pkg[PATH_MAX + 32] = "", tag[16], owner[24];
        snprintf(cid, sizeof(cid), "%.36s", e->d_name);
        snprintf(path, sizeof(path), STATE_DIR "/%s", e->d_name);
        int fd = open(path, O_RDONLY);
        if (fd >= 0) {
            ssize_t n = read(fd, pkg, sizeof(pkg) - 1);
            pkg[n > 0 ? n : 0] = 0;
            close(fd);
        }
        /* marks from earlier versions only hold the path, inside the game's folder */
        snprintf(tag, sizeof(tag), "/ps4/%s/", game ? game : "");
        snprintf(owner, sizeof(owner), "game=%s\n", game ? game : "");
        if (game && !strstr(pkg, tag) && !strstr(pkg, owner))
            continue;
        char copy[PATH_MAX];
        ac_copy_path(copy, sizeof(copy), cid);
        if (ac_uninstall(cid) || exists(copy))
            continue;
        p4m_accopy_unmark(STATE_DIR, cid);
        p4m_acfail_clear(STATE_DIR, cid);
        snprintf(path, sizeof(path), STATE_DIR "/%s.acpg", cid);
        unlink(path);
        ac_pend_path(path, sizeof(path), cid);
        unlink(path);
        printf("[accopy] %s: uninstalled\n", cid);
    }
    closedir(d);
}

/* Copy status of an add-on for the panel: "installed", "installing", "problem" (why set),
 * "store", "missing" (not copied) or "" (mount mode). */
static const char *ac_status(const dlc_src_t *a, int on, char *why, size_t cap) {
    const char *cid = a->pkg.content_id;
    char p[PATH_MAX];
    if (!g_cfg.dlc_copy)
        return "";
    if (ac_job_of(cid))
        return "installing";
    int marked = p4m_accopy_marked(STATE_DIR, cid);
    ac_pend_path(p, sizeof(p), cid);
    int pending = exists(p);
    ac_copy_path(p, sizeof(p), cid);
    if (!pending && marked && (!a->data || exists(p)))
        return "installed";
    if (!pending && a->data && exists(p))
        return "store";
    if (on && p4m_acfail_get(STATE_DIR, cid, why, cap) >= P4M_ACFAIL_MAX)
        return "problem";
    why[0] = 0;
    return "missing";
}

/* Copy mode: an add-on turned on is not in yet (copying or still to copy). A problem add-on
 * is never tried again, so it does not hold the game. */
static int ac_game_waiting(const title_src_t *t) {
    char why[64];
    for (int i = 0; i < t->ndlc; i++) {
        const char *st = ac_status(&t->dlc[i], 1, why, sizeof(why));
        if (!strcmp(st, "installing") || !strcmp(st, "missing"))
            return 1;
    }
    return 0;
}

/* Work that waits for the copy in progress: back to mount mode, games removed. */
static int g_ac_revert;
static char g_ac_drop[MAX_TITLES][10];
static int g_ac_ndrop;

static void ac_drop_game(const char *tid) {
    if (g_ac_ndrop < MAX_TITLES)
        snprintf(g_ac_drop[g_ac_ndrop++], 10, "%s", tid);
}

static void ac_tasks(int deleting) {
    if (ac_busy() || deleting)
        return;
    if (g_ac_revert && !g_cfg.dlc_copy) {
        printf("[accopy] mount mode: removing the copies\n");
        ac_uninstall_copies(NULL);
    }
    g_ac_revert = 0;
    for (int i = 0; i < g_ac_ndrop; i++)
        ac_uninstall_copies(g_ac_drop[i]);
    g_ac_ndrop = 0;
}

/* STATE_DIR/<CID>.acpg: the system install made /user/playgo/addcont/<CID>, so losing it
 * later (a registration of the game removes it) means the copy must be installed again. */
static void ac_playgo_note(const char *cid) {
    char p[PATH_MAX], q[96];
    snprintf(p, sizeof(p), "/user/playgo/addcont/%s", cid);
    snprintf(q, sizeof(q), STATE_DIR "/%s.acpg", cid);
    if (exists(p))
        write_file(q, "", 0, 0666);
    else
        unlink(q);
}

static int ac_playgo_ok(const char *cid) {
    char p[PATH_MAX], q[96];
    snprintf(p, sizeof(p), "/user/playgo/addcont/%s", cid);
    snprintf(q, sizeof(q), STATE_DIR "/%s.acpg", cid);
    return !exists(q) || exists(p);
}

/* One job of the batch: 1 done, -1 failed (why set), 0 still running. A copy only counts
 * as running from its klog start line, or once every job before it ended (the system copies
 * in order), so add-ons waiting in the queue are not taken for stalled. */
/* The copy is over but its result is not known from the call: done only if the system
 * wrote its files, after giving the call AC_RETURN_S to return. 1, -1 or 0 (waiting). */
static int ac_files_written(ac_job_t *j, time_t now, char *why, size_t cap) {
    if (j->called)
        return 1;
    if (!j->full_at)
        j->full_at = now;
    if (now - j->full_at < AC_RETURN_S)
        return 0;
    char dir[PATH_MAX], q[PATH_MAX + 16];
    snprintf(dir, sizeof(dir), "/user/addcont/%.9s/%s", j->cid + 7, j->cid + 20);
    snprintf(q, sizeof(q), "%s/ac.json", dir);
    int ok = exists(q);
    snprintf(q, sizeof(q), "%s/ac.pbm", dir);
    ok = ok && exists(q);
    printf("[accopy] %s: copy over, call not returned after %d s, ac.json/ac.pbm %s\n", j->cid, AC_RETURN_S,
           ok ? "present" : "missing");
    if (ok)
        return 1;
    snprintf(why, cap, "Installation wurde nicht fertig");
    return -1;
}

static int ac_job_step(ac_job_t *j, int head, int next_started, time_t now, char *why, size_t cap) {
    char p[PATH_MAX];
    if (j->called && j->rc) {
        snprintf(why, cap, "Installationsaufruf 0x%08x", j->rc);
        return -1;
    }
    if (!exists(j->pkg_path)) {
        snprintf(why, cap, "Laufwerk getrennt");
        return -1;
    }
    if (!j->data) {
        /* unlock only: nothing is copied, the call's result is the answer */
        if (j->called)
            return 1;
        if (p4m_acwait_step(&j->wait, 0, 1, now) == P4M_ACW_TIMEOUT) {
            snprintf(why, cap, "Installationsaufruf kam nie zurück");
            return -1;
        }
        return 0;
    }
    if (!j->started) {
        if (!head)
            return 0;
        j->started = 1;
        p4m_acwait_start(&j->wait, now);
    }
    /* the system creates ac.pkg at full size first: progress is the space really written,
     * and only the klog end line says the copy is done */
    struct stat st;
    ac_copy_path(p, sizeof(p), j->cid);
    uint64_t cur = stat(p, &st) ? 0 : (uint64_t)st.st_blocks * 512;
    int r = p4m_acwait_step(&j->wait, cur < j->size ? cur : j->size - 1, j->size, now);
    char dir[PATH_MAX];
    snprintf(dir, sizeof(dir), "/user/addcont/%.9s/%s", j->cid + 7, j->cid + 20);
    if (j->copy_end || p4m_accopy_files_done(dir, j->size)) /* without klog the files say it (PS4Mount 0.8.0) */
        return j->called ? 1 : ac_files_written(j, now, why, cap);
    if (next_started)
        return ac_files_written(j, now, why, cap); /* the system moved on: its end line was missed */
    if (r == P4M_ACW_TIMEOUT) {
        snprintf(why, cap, "Kopieren abgebrochen (Zeitlimit)");
        return -1;
    }
    if (cur >= j->size - j->size / 64 && cur && !j->copy_end && j->wait.last == cur && now == j->wait.grew)
        j->no_progress |= now - j->wait.start < 2 * AC_POLL_SECONDS + 1;
    if (r == P4M_ACW_STALL && !j->no_progress) {
        snprintf(why, cap, "Kopieren gestoppt");
        return -1;
    }
    return 0;
}

/* Called from the main loop: follows the batch, at most every AC_POLL_SECONDS. A failed copy
 * releases nothing for the others: each job ends on its own. */
static void ac_poll(void) {
    if (!g_ac_submitted || time(NULL) < g_ac_next)
        return;
    time_t now = time(NULL);
    g_ac_next = now + AC_POLL_SECONDS;
    int head = 1, left = 0;
    for (int i = 0; i < g_acn; i++) {
        ac_job_t *j = &g_acj[i];
        if (j->ended)
            continue;
        char why[64] = "";
        int next_started = 0;
        for (int k = i + 1; k < g_acn; k++)
            next_started |= g_acj[k].data && g_acj[k].started && g_acj[k].copy_start;
        int r = ac_job_step(j, head, next_started, now, why, sizeof(why));
        if (j->data && !r)
            head = 0;
        if (!r) {
            left++;
            continue;
        }
        j->ended = 1;
        if (r > 0) {
            j->ended = 2;
            char pend[96];
            ac_pend_path(pend, sizeof(pend), j->cid);
            unlink(pend);
            p4m_acfail_clear(STATE_DIR, j->cid);
            ac_playgo_note(j->cid);
            printf("[accopy] %s: copied\n", j->cid);
            g_ac_ok++;
        } else {
            /* .accopy and .acpend stay: ac_reconcile removes the partial copy */
            int n = p4m_acfail_add(STATE_DIR, j->cid, why);
            printf("[accopy] %s: failed (%s), %d of %d\n", j->cid, why, n, P4M_ACFAIL_MAX);
            notify("%s: Zusatzinhalt %s nicht installiert (%s)", j->game, j->name, why);
            g_ac_bad++;
        }
    }
    if (left)
        return;
    printf("[accopy] batch done in %ld s, %d installed, %d failed\n", (long)(now - g_ac_since), g_ac_ok, g_ac_bad);
    if (g_ac_ok)
        notify("%d Zusatzinhalt(e) installiert", g_ac_ok);
    /* a game is ready to play once all of its add-ons in the batch are in */
    for (int i = 0; i < g_acn; i++) {
        int first = 1, all = 1;
        for (int k = 0; k < g_acn; k++)
            if (!strcmp(g_acj[k].game, g_acj[i].game)) {
                first &= k >= i;
                all &= g_acj[k].ended == 2;
            }
        for (int k = 0; k < g_ac_nleft; k++)
            all &= strcmp(g_ac_left[k], g_acj[i].game) != 0;
        if (first && all)
            notify("%s ist spielbereit", g_acj[i].title[0] ? g_acj[i].title : g_acj[i].game);
    }
    g_ac_gen++; /* a call that has not returned yet is ignored */
    g_acn = 0;
    g_ac_nleft = 0;
    g_ac_submitted = 0;
}

static int place_files(title_src_t *t) {
    pkg_t *app = &t->app, *pat = t->has_patch ? &t->patch : NULL;
    const char *tid = app->title_id, *cid = app->content_id;
    const sfo_item_t *av = p4m_sfo_get(&t->app_sfo, "APP_VER");
    const char *app_ver = av && !av->is_int ? av->sval : "01.00";
    char p[PATH_MAX], q[PATH_MAX], hold[PATH_MAX];
    int rc = 0;

    snprintf(p, sizeof(p), "/user/appmeta/%s", tid);
    mkdirs(p, 0777);
    write_meta(app, p, &rc);
    if (pat)
        write_meta(pat, p, &rc); /* the update's artwork wins, as with a real install */

    snprintf(p, sizeof(p), "/system_data/priv/appmeta/%s", tid);
    mkdirs(p, 0777);
    snprintf(q, sizeof(q), "%s/param.sfo", p);
    rc |= write_entry(pat ? pat : app, 0x1000, q) != 0;
    snprintf(q, sizeof(q), "%s/nptitle.dat", p);
    rc |= write_entry(app, 0x402, q) < 0;
    snprintf(q, sizeof(q), "%s/npbind.dat", p);
    rc |= write_entry(app, 0x403, q) < 0;

    if (place_license(app))
        return -1;
    if (!g_cfg.dlc_copy) { /* copy mode: the system installs them (ac_reconcile), PS4Mount 0.7.0 */
        for (int i = 0; i < t->ndlc; i++)
            rc |= place_dlc(&t->dlc[i]);
        for (int i = t->ndlc; i < t->ndlc_all; i++)
            drop_dlc(&t->dlc[i].pkg);
    }

    size_t pl = 0, ppl = 0;
    uint8_t *pg = p4m_pkg_entry(app, 0x1001, &pl), *ppg = pat ? p4m_pkg_entry(pat, 0x1001, &ppl) : NULL;
    buf_t json = {0}, pbm = {0}, xml = {0}, pjson = {0}, ppbm_patch = {0}, pxml = {0}, ppbm = {0}, pdb = {0}, patch_pdb = {0};
    p4m_build_app_json(&json, app, t->app_path);
    p4m_build_app_pbm(&pbm, app, app_ver, PBM_APP);
    patch_ref_t pr = {0}, *prp = NULL;
    if (pat) {
        p4m_build_app_json(&pjson, pat, t->patch_path);
        p4m_build_app_pbm(&ppbm_patch, pat, t->ver, PBM_PATCH);
        pr = (patch_ref_t){pat, ppg, ppl, t->ver, t->patch_path, &pjson};
        prp = &pr;
    }
    if (p4m_build_app_xml(&xml, pg, pl) || p4m_build_pfs_pbm(&ppbm, app, pg, pl, prp) ||
        p4m_build_pdb(&pdb, app, t->ver, t->app_path, &json, pg, pl, prp) ||
        (pat && (p4m_build_app_xml(&pxml, ppg, ppl) || p4m_build_patch_pdb(&patch_pdb, &pr)))) {
        printf("[reg] %s: playgo-chunk.dat unusable\n", tid);
        rc = -1;
        goto out;
    }
    rc |= hold_prepare("app", tid, "app.pkg", t->app_path);
    hold_path(hold, sizeof(hold), "app", tid);
    snprintf(q, sizeof(q), "%s/app.json", hold);
    rc |= write_buf(q, &json);
    snprintf(q, sizeof(q), "%s/app.pbm", hold);
    rc |= write_buf(q, &pbm);
    snprintf(q, sizeof(q), "%s/app.pbm.backup", hold);
    rc |= write_buf(q, &pbm);
    snprintf(q, sizeof(q), "%s/app.xml", hold);
    rc |= write_buf(q, &xml);
    snprintf(p, sizeof(p), "/system_data/playgo/%s", tid);
    mkdirs(p, 0777);
    snprintf(q, sizeof(q), "%s/pfs.pbm", p);
    rc |= write_buf(q, &ppbm);
    snprintf(q, sizeof(q), "%s/pfs.pbm.backup", p);
    rc |= write_buf(q, &ppbm);
    snprintf(p, sizeof(p), "/user/playgo/app/%s/00", cid);
    mkdirs(p, 0777);
    snprintf(q, sizeof(q), "%s/d0.pdb", p);
    rc |= write_buf(q, &pdb);
    snprintf(q, sizeof(q), "%s/d1.pdb", p);
    rc |= write_buf(q, &pdb);
    snprintf(p, sizeof(p), "/user/playgo/patch/%s", cid);
    if (pat) {
        rc |= hold_prepare("patch", tid, "patch.pkg", t->patch_path);
        hold_path(hold, sizeof(hold), "patch", tid);
        snprintf(q, sizeof(q), "%s/patch.json", hold);
        rc |= write_buf(q, &pjson);
        snprintf(q, sizeof(q), "%s/patch.pbm", hold);
        rc |= write_buf(q, &ppbm_patch);
        snprintf(q, sizeof(q), "%s/patch.pbm.backup", hold);
        rc |= write_buf(q, &ppbm_patch);
        snprintf(q, sizeof(q), "%s/patch.xml", hold);
        rc |= write_buf(q, &pxml);
        snprintf(p, sizeof(p), "/user/playgo/patch/%s/00/00.00", cid);
        mkdirs(p, 0777);
        snprintf(q, sizeof(q), "%s/d0.pdb", p);
        rc |= write_buf(q, &patch_pdb);
        snprintf(q, sizeof(q), "%s/d1.pdb", p);
        rc |= write_buf(q, &patch_pdb);
    } else {
        rm_tree(p);
        hold_path(hold, sizeof(hold), "patch", tid);
        rm_tree(hold);
    }
out:
    free(pg);
    free(ppg);
    p4m_buf_free(&json);
    p4m_buf_free(&pbm);
    p4m_buf_free(&xml);
    p4m_buf_free(&pjson);
    p4m_buf_free(&ppbm_patch);
    p4m_buf_free(&pxml);
    p4m_buf_free(&ppbm);
    p4m_buf_free(&pdb);
    p4m_buf_free(&patch_pdb);
    return rc ? -1 : 0;
}

#define IOV(s) {(void *)(s), strlen(s) + 1}

/* Titles this daemon serves. */
typedef struct {
    int used, has_patch, running, ndlc, ndlc_tids;
    char dlc_tids[MAX_DLC_TIDS][10];
    time_t running_since; /* launch seen in klog; the sandbox mount appears shortly after */
    char tid[10], cid[37], name[128], dir[PATH_MAX];
} managed_t;

static managed_t g_managed[MAX_TITLES];
static int g_manual_scan; /* "Scan for games" in the panel */
static int g_scan_again; /* games were just added: scan again without waiting (PS4Mount 0.7.0) */
static int g_deleting; /* a delete screen is open: game folders are unmounted */
static int g_stop;     /* declared here for scan_root; set and read further down */
static time_t g_deleting_since;
static time_t g_deleting_close_at; /* set when the uninstall finished */

static managed_t *managed_by(const char *tid, const char *cid) {
    for (int i = 0; i < MAX_TITLES; i++)
        if (g_managed[i].used && ((tid && !strcmp(g_managed[i].tid, tid)) || (cid && !strcmp(g_managed[i].cid, cid))))
            return &g_managed[i];
    return NULL;
}

/* Whether this title is PS4Mount's: its /user/app/<TID> is a nullfs mount of our own hold folder, in turn a symlink
 * to the .pkg on a USB drive, never the title's own, fully installed copy under internal storage. The game-update
 * download/install path (updates.c) must not run its normal AppInstUtil install against such a title: tried on
 * CUSA44880 ("Hot Wheels Monster Trucks: Stunt Mayhem") on 26.10.2026, the console reported the install done, but
 * afterwards /user/app/CUSA44880/app.json still named the unchanged file on the USB drive and param.sfo still held
 * the base game's APP_VER — the "update" never reached the game PS4Mount actually starts from the drive.
 *
 * Checked by the actual mount, not g_managed: that list is the worker's own bookkeeping, built only while it scans,
 * so it is empty whenever the module is switched off — and a switched-off module's games stay mounted ("Eingebundene
 * Spiele bleiben, bis die Konsole neu startet oder Sie sie entfernen", ps4m_set_enabled). Found 26.10.2026: with
 * PS4Mount off, this returned false for every PS4Mount title, which would have sent the update bridge above right
 * back into the bug it exists to avoid. mounted_from needs no lock — it only reads the mount table. */
int ps4m_title_managed(const char *tid) {
    if (!tid || !tid[0]) return 0;
    char target[64], from[PATH_MAX], hold[PATH_MAX];
    snprintf(target, sizeof(target), "/user/app/%s", tid);
    if (!mounted_from(target, from, sizeof(from))) return 0;
    hold_path(hold, sizeof(hold), "app", tid);
    return !strcmp(from, hold);
}

/* Top mount on target: 0 none, 1 our folder, -1 something else (like a USB
 * folder mounted by an older PS4Mount). */
static int top_layer(const char *target, const char *dir) {
    struct statfs sf;
    if (statfs(target, &sf) || strcmp(sf.f_mntonname, target))
        return 0;
    return strcmp(sf.f_fstypename, "nullfs") || strcmp(sf.f_mntfromname, dir) ? -1 : 1;
}

static int nullfs_mount(const char *dir, const char *target) {
    struct iovec iov[] = {IOV("fstype"), IOV("nullfs"), IOV("from"), IOV(dir), IOV("fspath"), IOV(target)};
    if (nmount(iov, 6, 0)) {
        printf("[mount] %s -> %s: %s\n", dir, target, strerror(errno));
        return -1;
    }
    return 0;
}

/* A running PS4 title keeps /mnt/sandbox/pfsmnt/<TID>-app0 mounted. Unlike the klog
 * events this survives a restart of the daemon, so it is the reference for "running". */
/* Sandbox mounts of running titles, read from the mount table at most once a second
 * (the table holds over a thousand entries; reading it per title would be wasteful). */
static char (*g_sandboxes)[10];
static int g_nsandboxes;
static time_t g_sandboxes_at;

static void refresh_sandboxes(void) {
    if (g_sandboxes && time(NULL) == g_sandboxes_at)
        return;
    g_sandboxes_at = time(NULL);
    g_nsandboxes = 0;
    int n = getfsstat(NULL, 0, MNT_NOWAIT);
    if (n <= 0)
        return;
    struct statfs *list = malloc(sizeof(*list) * (size_t)(n + 16));
    char (*ids)[10] = realloc(g_sandboxes, sizeof(*ids) * (size_t)(n + 16));
    if (ids)
        g_sandboxes = ids;
    if (!list || !ids) {
        free(list);
        return;
    }
    n = getfsstat(list, (long)(sizeof(*list) * (size_t)(n + 16)), MNT_NOWAIT);
    static const char prefix[] = "/mnt/sandbox/pfsmnt/";
    for (int i = 0; i < n; i++) {
        const char *on = list[i].f_mntonname;
        if (strlen(on) != sizeof(prefix) - 1 + 9 + 5 || strncmp(on, prefix, sizeof(prefix) - 1) ||
            strcmp(on + sizeof(prefix) - 1 + 9, "-app0"))
            continue;
        snprintf(g_sandboxes[g_nsandboxes++], 10, "%.9s", on + sizeof(prefix) - 1);
    }
    free(list);
}

static int title_running(const char *tid) {
    refresh_sandboxes();
    for (int i = 0; i < g_nsandboxes; i++)
        if (!strcmp(g_sandboxes[i], tid))
            return 1;
    return 0;
}

/* (app) Is this PS4Mount game played right now, and do its pkgs come from the drive `mount` ("/mnt/usb0")? 1 yes, 0 no, -1 not to be
 * known (the lock is held for too long). For the eject of a drive (usbeject.c): PS4Mount's games are nullfs mounts of its own hold
 * folder, in turn links to the pkgs, so the mount table never names the drive. The drive of a game is the first line of its
 * marker /data/ps4mount/<TID>.src (<drive>/ps4/<TID>). The pkgs of a game that is not running are only links that point nowhere
 * for a while; nobody is cut off. (Audit 15.11.2026: the check on the mount table found none of these games, ever.) */
int ps4m_game_running_from(const char *tid, const char *mount) {
    if (!tid || !tid[0] || !mount || !root_ok(mount))
        return 0;
    char path[64], buf[PATH_MAX];
    snprintf(path, sizeof(path), STATE_DIR "/%s.src", tid);
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return 0;
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 9)
        return 0;
    buf[n] = 0;
    buf[strcspn(buf, "\n")] = 0;
    if (strncmp(buf, mount, 9) || buf[9] != '/')
        return 0;
    if (lock_for_page(1500)) /* title_running reads the mount table into globals that the worker uses too */
        return -1;
    int running = title_running(tid);
    pthread_mutex_unlock(&g_mu);
    return running;
}

static void unmount_all_layers(const char *target, int force);

/* Set while /user/app shows only the games being registered (see mask_user_app): the
 * other game folders are hidden then, and must not be mounted or unmounted. */
static int g_masked;

static int masked_path(const char *target) {
    if (!g_masked || strncmp(target, "/user/app/", 10))
        return 0;
    printf("[mount] %s: skipped while /user/app shows only the new games\n", target);
    return 1;
}

static int mount_dir(const char *dir, const char *target) {
    if (masked_path(target))
        return 0;
    /* /user/patch and /user/addcont only exist once the console installed an update or
     * an add-on the normal way: create the parent like the system does (0770) */
    char parent[64];
    snprintf(parent, sizeof(parent), "%s", target);
    char *slash = strrchr(parent, '/');
    if (slash && slash != parent) {
        *slash = 0;
        if (mkdir(parent, 0770) == 0)
            printf("[mount] created %s\n", parent);
    }
    mkdir(target, 0777);
    if (dead_layer(target)) {
        printf("[mount] %s: removing a layer of a disconnected drive\n", target);
        unmount_all_layers(target, 1);
    }
    int top = top_layer(target, dir);
    if (top == 1)
        return 0;
    while (top != 0) {
        if (unmount(target, 0)) {
            printf("[mount] unmount %s: %s\n", target, strerror(errno));
            return -1;
        }
        top = top_layer(target, dir);
    }
    return nullfs_mount(dir, target);
}

static void unmount_all_layers(const char *target, int force) {
    if (masked_path(target))
        return;
    for (int i = 0; i < 8 && (mounted_from(target, NULL, 0) || layers_on(target) > 0); i++)
        if (unmount(target, force ? MNT_FORCE : 0)) {
            printf("[mount] unmount %s: %s\n", target, strerror(errno));
            if (!force)
                return;
        }
}

/* Removes every layer of the title (forced: a system uninstall is about to run). */
static void unmount_title(const char *tid, char (*dtids)[10], int ndtids) {
    char target[64];
    snprintf(target, sizeof(target), "/user/app/%s", tid);
    unmount_all_layers(target, 1);
    snprintf(target, sizeof(target), "/user/patch/%s", tid);
    unmount_all_layers(target, 1);
    for (int i = 0; i < ndtids; i++) {
        snprintf(target, sizeof(target), "/user/addcont/%s", dtids[i]);
        unmount_all_layers(target, 1);
    }
}

/* Add-ons installed the normal way: their folder is never covered by a mount. */
static int addcont_installed(const char *dtid) {
    char target[64];
    snprintf(target, sizeof(target), "/user/addcont/%s", dtid);
    if (mounted_from(target, NULL, 0))
        return 0;
    DIR *d = opendir(target);
    if (!d)
        return 0;
    struct dirent *e;
    int used = 0;
    while (!used && (e = readdir(d)))
        used = e->d_name[0] != '.';
    closedir(d);
    return used;
}

/* The game was registered after the copy started (STATE_DIR/<GAME>.src is written by each
 * registration): a copy lost now was removed by that registration, not by the user (PS4Mount 0.7.0). */
static int ac_rereg(const char *tid, const char *cid) {
    char a[64], b[96];
    struct stat sa, sb;
    snprintf(a, sizeof(a), STATE_DIR "/%s.src", tid);
    snprintf(b, sizeof(b), STATE_DIR "/%s.accopy", cid);
    return !stat(a, &sa) && !stat(b, &sb) && sa.st_mtime > sb.st_mtime;
}

/* Copy mode, once per scan for a game already in the library: releases add-on folders
 * still mounted by the mount mode, then takes one step for each add-on (install, uninstall,
 * turn off). At most one copy runs at a time (PS4Mount 0.7.0). */
static void ac_reconcile(title_src_t *t) {
    if (!g_cfg.dlc_copy || !t->ndlc_all)
        return;
    const char *tid = t->app.title_id;
    for (int i = 0; i < t->ndlc_tids; i++) {
        char target[64], hold[PATH_MAX], from[PATH_MAX];
        snprintf(target, sizeof(target), "/user/addcont/%s", t->dlc_tids[i]);
        if (!mounted_from(target, from, sizeof(from)))
            continue;
        hold_path(hold, sizeof(hold), "addcont", t->dlc_tids[i]);
        if (strcmp(from, hold)) {
            printf("[accopy] %s mounted from %s, add-ons not copied\n", target, from);
            return;
        }
        unmount_all_layers(target, 1);
        if (mounted_from(target, NULL, 0))
            return;
        for (int k = 0; k < t->ndlc_all; k++)
            if (!strcmp(t->dlc[k].pkg.title_id, t->dlc_tids[i]))
                drop_dlc(&t->dlc[k].pkg);
        printf("[accopy] %s: mounted add-ons released for copying\n", target);
    }
    int submit_later = g_ac_submitted; /* a batch is running: these add-ons go in the next one */
    for (int i = 0; i < t->ndlc_all; i++) {
        dlc_src_t *a = &t->dlc[i];
        const char *cid = a->pkg.content_id;
        char p[PATH_MAX], why[64];
        ac_copy_path(p, sizeof(p), cid);
        char pend[96];
        ac_pend_path(pend, sizeof(pend), cid);
        int busy = ac_job_of(cid) != NULL;
        if (!busy && exists(pend)) {
            /* a failed or partial copy: removed before anything else is tried */
            ac_uninstall(cid);
            if (!exists(p)) {
                p4m_accopy_unmark(STATE_DIR, cid);
                unlink(pend);
                printf("[accopy] %s: failed copy removed\n", cid);
            }
            continue;
        }
        p4m_acin_t in = {0};
        in.on = i < t->ndlc;
        in.marked = p4m_accopy_marked(STATE_DIR, cid);
        /* unlock-only add-ons leave no ac.pkg: only our mark says they are there */
        in.files = a->data ? exists(p) : in.marked;
        in.store = in.files && !in.marked;
        in.rereg = in.marked && ac_rereg(tid, cid);
        in.playgo = ac_playgo_ok(cid);
        in.fails = p4m_acfail_get(STATE_DIR, cid, NULL, 0);
        in.busy = busy;
        switch (p4m_accopy_decide(&in)) {
        case P4M_AC_REINSTALL:
            if (submit_later)
                break;
            printf("[accopy] %s: lost after the game was registered again, installing again\n", cid);
            ac_uninstall(cid);
            if (exists(p))
                break; /* still there: tried again next scan */
            p4m_accopy_unmark(STATE_DIR, cid);
            /* fall through */
        case P4M_AC_INSTALL:
            if (submit_later)
                break;
            int q = ac_queue(a, tid, why, sizeof(why));
            if (!q) {
                snprintf(g_acj[g_acn - 1].title, sizeof(g_acj[0].title), "%s", t->name);
            } else if (q > 0) {
                int k = 0;
                while (k < g_ac_nleft && strcmp(g_ac_left[k], tid))
                    k++;
                if (k == g_ac_nleft && g_ac_nleft < MAX_TITLES)
                    snprintf(g_ac_left[g_ac_nleft++], 10, "%s", tid);
            } else {
                int n = p4m_acfail_add(STATE_DIR, cid, why);
                printf("[accopy] %s: not started (%s), %d of %d\n", cid, why, n, P4M_ACFAIL_MAX);
                notify("%s: Zusatzinhalt %s nicht installiert (%s)", tid, cid + 20, why);
            }
            break;
        case P4M_AC_UNINSTALL:
            if (!ac_uninstall(cid) && !(a->data && exists(p))) {
                p4m_accopy_unmark(STATE_DIR, cid);
                printf("[accopy] %s: uninstalled (turned off)\n", cid);
            }
            break;
        case P4M_AC_TURN_OFF: {
            /* deleted from the system storage screen: off until turned on in the panel */
            char path[64];
            buf_t off = {0};
            for (int k = t->ndlc; k < t->ndlc_all; k++)
                p4m_buf_printf(&off, "%s\n", t->dlc[k].pkg.content_id);
            p4m_buf_printf(&off, "%s\n", cid);
            snprintf(path, sizeof(path), STATE_DIR "/%s.dlcoff", tid);
            write_file(path, off.data, off.len, 0666);
            p4m_buf_free(&off);
            p4m_accopy_unmark(STATE_DIR, cid);
            printf("[accopy] %s: deleted on the console, turned off\n", cid);
            break;
        }
        default:
            break;
        }
    }
}

/* (app) STATE_DIR/<TID>.addcont: the add-on title IDs mount_paths last handled for the game, one per line. The module's own list is
 * empty while it is off, but its mounts stay until the console restarts: removing the game reads them here (review of 22.11.2026). */
static int addcont_record_read(const char *tid, char (*dtids)[10], int max) {
    char path[64], buf[MAX_DLC_TIDS * 10 + 16];
    snprintf(path, sizeof(path), STATE_DIR "/%s.addcont", tid);
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return 0;
    ssize_t len = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (len <= 0)
        return 0;
    buf[len] = 0;
    int n = 0;
    for (char *s = buf, *e; n < max && *s; s = e + (*e != 0)) {
        e = s + strcspn(s, "\n");
        if (e - s == 9 && !strncmp(s, "CUSA", 4))
            snprintf(dtids[n++], 10, "%.9s", s);
    }
    return n;
}

static void addcont_record_write(const char *tid, char (*dtids)[10], int n) {
    char path[64], buf[MAX_DLC_TIDS * 10 + 16], old[sizeof(buf)];
    size_t len = 0;
    for (int i = 0; i < n && i < MAX_DLC_TIDS; i++)
        len += (size_t)snprintf(buf + len, sizeof(buf) - len, "%.9s\n", dtids[i]);
    snprintf(path, sizeof(path), STATE_DIR "/%s.addcont", tid);
    if (!len) {
        unlink(path);
        return;
    }
    int fd = open(path, O_RDONLY);
    if (fd >= 0) {
        ssize_t k = read(fd, old, sizeof(old));
        close(fd);
        if (k == (ssize_t)len && !memcmp(old, buf, len))
            return; /* unchanged: nothing written on every mount */
    }
    write_file(path, buf, len, 0666);
}

/* (app) Another game still mounted lists this add-on title too (regional versions share one): its mount stays. */
static int addcont_shared(const char *dtid, const char *tid) {
    DIR *d = opendir(STATE_DIR);
    if (!d)
        return 0;
    struct dirent *e;
    int shared = 0;
    while (!shared && (e = readdir(d))) {
        if (strlen(e->d_name) != 17 || strcmp(e->d_name + 9, ".addcont") || !strncmp(e->d_name, tid, 9))
            continue;
        char other[10], dt[MAX_DLC_TIDS][10];
        snprintf(other, sizeof(other), "%.9s", e->d_name);
        if (!ps4m_title_managed(other))
            continue;
        int n = addcont_record_read(other, dt, MAX_DLC_TIDS);
        for (int i = 0; i < n && !shared; i++)
            shared = !strcmp(dt[i], dtid);
    }
    closedir(d);
    return shared;
}

/* /user/app/<TID> always, /user/patch/<TID> only with an update and
 * /user/addcont/<ADD-ON TID> for each add-on title. */
static int mount_paths(const char *tid, int has_patch, char (*dtids)[10], int ndtids) {
    char target[64], hold[PATH_MAX];
    snprintf(target, sizeof(target), "/user/app/%s", tid);
    hold_path(hold, sizeof(hold), "app", tid);
    if (mount_dir(hold, target))
        return -1;
    snprintf(target, sizeof(target), "/user/patch/%s", tid);
    hold_path(hold, sizeof(hold), "patch", tid);
    if (has_patch ? mount_dir(hold, target) : (unmount_all_layers(target, 1), 0))
        return -1;
    addcont_record_write(tid, dtids, ndtids); /* (app) read by remove_title when the module's list does not have the game */
    for (int i = 0; !g_cfg.dlc_copy && i < ndtids; i++) {
        int copying = 0;
        for (int k = 0; k < g_acn; k++)
            copying |= !g_acj[k].ended && !strncmp(g_acj[k].cid + 7, dtids[i], 9);
        if (copying) {
            printf("[mount] /user/addcont/%s: a copy is still running, not mounted\n", dtids[i]);
            continue;
        }
        if (addcont_installed(dtids[i])) {
            printf("[mount] /user/addcont/%s holds add-ons installed the normal way, not mounted\n", dtids[i]);
            continue;
        }
        snprintf(target, sizeof(target), "/user/addcont/%s", dtids[i]);
        hold_path(hold, sizeof(hold), "addcont", dtids[i]);
        if (mount_dir(hold, target))
            return -1;
    }
    return 0;
}

static int mount_title(title_src_t *t) {
    return mount_paths(t->app.title_id, t->has_patch, t->dlc_tids, t->ndlc_tids);
}

static void uninstall_forget(const char *tid);

static void manage(const title_src_t *t) {
    uninstall_forget(t->app.title_id); /* (app) taken in again: a result an earlier uninstall left to hand over is not this one's */
    managed_t *m = managed_by(t->app.title_id, NULL);
    for (int i = 0; !m && i < MAX_TITLES; i++)
        if (!g_managed[i].used)
            m = &g_managed[i];
    if (!m)
        return;
    /* keep the runtime state across rescans */
    managed_t keep = *m;
    memset(m, 0, sizeof(*m));
    m->used = 1;
    if (keep.used) {
        m->running = keep.running;
        m->running_since = keep.running_since;
    }
    m->has_patch = t->has_patch;
    m->ndlc = t->ndlc;
    m->ndlc_tids = t->ndlc_tids;
    memcpy(m->dlc_tids, t->dlc_tids, sizeof(m->dlc_tids));
    snprintf(m->tid, sizeof(m->tid), "%s", t->app.title_id);
    snprintf(m->cid, sizeof(m->cid), "%s", t->app.content_id);
    snprintf(m->name, sizeof(m->name), "%s", t->name);
    snprintf(m->dir, sizeof(m->dir), "%s", t->dir);
}


static int removed(const char *tid) {
    char p[64];
    snprintf(p, sizeof(p), STATE_DIR "/%s.removed", tid);
    return exists(p);
}

/* Real installs keep app.pkg on the internal drive; never touch those. */
static int installed_internally(const char *tid) {
    char p[64];
    snprintf(p, sizeof(p), "/user/app/%s", tid);
    if (mounted_from(p, NULL, 0))
        return 0;
    snprintf(p, sizeof(p), "/user/app/%s/app.pkg", tid);
    if (exists(p))
        return 1;
    /* installed on extended storage (USB /mnt/ext0, M.2 /mnt/ext1), as kraken.c, pkginstall.c and library.c count it: the same real
     * install, never to be registered over, removed or "re-added" (review 01.12.2026) */
    snprintf(p, sizeof(p), "/mnt/ext0/user/app/%s/app.pkg", tid);
    if (exists(p))
        return 1;
    snprintf(p, sizeof(p), "/mnt/ext1/user/app/%s/app.pkg", tid);
    return exists(p);
}

/* PS4Mount 0.6.1: the marker without the drive name: "/mnt/usb0/ps4/<TID>..." -> "/ps4/<TID>...".
 * Drives are named in the order they are mounted, so the same drive can come back
 * under another name; the registration does not depend on it. */
static const char *skip_drive(const char *marker) {
    if (strncmp(marker, "/mnt/", 5))
        return marker;
    const char *s = strchr(marker + 5, '/');
    return s ? s : marker;
}

/* The stored marker, without the drive name, is expected; it is copied to stored. */
static int marker_matches(const char *tid, const char *expected, char *stored, size_t len) {
    char path[64], buf[PATH_MAX + 256] = {0};
    snprintf(path, sizeof(path), STATE_DIR "/%s.src", tid);
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return 0;
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    snprintf(stored, len, "%s", buf);
    return n > 0 && !strcmp(skip_drive(buf), skip_drive(expected));
}

/* 1 = needs (re)registration, 0 = registered here, -1 = skip. */
/* The title is served from another connected drive: the marker names another
 * folder whose game pkg is still there. The first drive keeps it, so the same game
 * on two drives is not switched (and registered again) on every scan. */
static int served_elsewhere(const title_src_t *t) {
    char path[64], buf[PATH_MAX + 256] = {0}, pkg[PATH_MAX + 16];
    snprintf(path, sizeof(path), STATE_DIR "/%s.src", t->app.title_id);
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return 0;
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0)
        return 0;
    buf[strcspn(buf, "\n")] = 0;
    if (!strcmp(buf, t->dir))
        return 0;
    /* buf is <root>/ps4/<TID>: the game pkg may be anywhere on that drive, the index knows (PS4Mount 0.8.0) */
    char marker_root[10];
    snprintf(marker_root, sizeof(marker_root), "%.9s", buf);
    if (strlen(buf) > 9 && root_ok(marker_root) && !strncmp(buf + 9, "/ps4/", 5)) {   /* the file under /data says which drive: only a real one is used */
        char root[10], legacy_patch[PATH_MAX + 16], patch[PATH_MAX + 16], want[16];
        snprintf(root, sizeof(root), "%s", marker_root);
        snprintf(legacy_patch, sizeof(legacy_patch), "%s/patch.pkg", buf);
        snprintf(pkg, sizeof(pkg), "%s/app.pkg", buf);
        update_wanted(t->app.title_id, want, sizeof(want));
        char app[PATH_MAX + 16];
        if (!p4m_pidx_resolve(index_of(root), want, t->app.title_id, pkg, legacy_patch, app, patch, sizeof(app)))
            return exists(app);
    }
    snprintf(pkg, sizeof(pkg), "%s/app.pkg", buf);
    return exists(pkg);
}

/* PS4Mount 0.6.1: a registered game whose drive came back under another name: the links and records
 * that hold the pkg path are written again for the new folder, without registering the
 * game again. */
static int relocate(title_src_t *t, char *stored) {
    if (!strcmp(stored, t->marker))
        return 0;
    char was[PATH_MAX];
    snprintf(was, sizeof(was), "%.*s", (int)strcspn(stored, "\n"), stored);
    if (place_files(t)) {
        printf("[scan] %s: drive renamed (was %s), could not move its files\n", t->dir, was);
        return -1;
    }
    printf("[scan] %s: drive renamed (was %s), kept registered\n", t->dir, was);
    char path[64]; /* named after the folder, which src_open matched to the pkg */
    snprintf(path, sizeof(path), STATE_DIR "/%s.src", strrchr(t->dir, '/') + 1);
    return write_file(path, t->marker, strlen(t->marker), 0666);
}

static int title_state(title_src_t *t) {
    const char *tid = t->app.title_id;
    if (installed_internally(tid) || removed(tid))
        return -1;
    if (served_elsewhere(t)) {
        if (first_time(t->app_path))
            printf("[scan] %s: %s is already served from another drive, this copy is not used\n", t->dir, tid);
        return -1;
    }
    char pdb[PATH_MAX];
    snprintf(pdb, sizeof(pdb), "/user/playgo/app/%s/00/d0.pdb", t->app.content_id);
    char stored[PATH_MAX + 256];
    if (!p4m_db_is_registered(tid) || !exists(pdb) || !marker_matches(tid, t->marker, stored, sizeof(stored)) ||
        relocate(t, stored))
        return 1;
    /* folders set up by 0.3.1 and older lack the internal folder: registered again */
    return !hold_ready("app", tid, "app.pkg") || (t->has_patch && !hold_ready("patch", tid, "patch.pkg")) ||
           !dlc_ready(t);
}

static void pump_events(int ms);

/* The launch check compares /system_data/priv/appmeta/<TID>/param.sfo with the
 * update's param.sfo byte for byte; AppInstallAll writes the game's one there. */
static void enforce_patch_sfo(title_src_t *t) {
    if (!t->has_patch)
        return;
    size_t len;
    uint8_t *sfo = p4m_pkg_entry(&t->patch, 0x1000, &len);
    if (!sfo)
        return;
    char path[96];
    snprintf(path, sizeof(path), "/system_data/priv/appmeta/%s/param.sfo", t->app.title_id);
    int fd = open(path, O_RDONLY), same = 0;
    if (fd >= 0) {
        uint8_t *cur = malloc(len + 1);
        same = cur && read(fd, cur, len + 1) == (ssize_t)len && !memcmp(cur, sfo, len);
        free(cur);
        close(fd);
    }
    if (!same) {
        printf("[reg] %s: priv param.sfo was not the update's, rewritten\n", t->app.title_id);
        write_file(path, sfo, len, 0777);
    }
    free(sfo);
}

/* Registration method: see fw.h. */
typedef int (*title_dir_fn)(const char *title_id, const char *dir, void *reserved);

static int g_reg_mode = REG_ALL;
static title_dir_fn g_title_dir;
static char g_fw_text[16] = "unknown";

static const char *reg_mode_name(void) {
    return g_reg_mode == REG_ALL ? "AppInstallAll" : g_reg_mode == REG_TITLEDIR ? "AppInstallTitleDir" : "none";
}

static void check_firmware(void) {
    uint32_t fw = kernel_get_fw_version();
    unsigned major, minor;
    p4m_fw_decode(fw, &major, &minor);
    p4m_fw_text(fw, g_fw_text, sizeof(g_fw_text));
    /* looked up at runtime: linking it would stop the payload from loading where it is gone */
    uint32_t h = 0;
    if (!kernel_dynlib_handle(getpid(), "libSceAppInstUtil.sprx", &h))
        g_title_dir = (title_dir_fn)kernel_dynlib_dlsym(getpid(), h, "sceAppInstUtilAppInstallTitleDir");
    g_reg_mode = p4m_fw_reg_mode(major, g_title_dir != NULL);
    printf("[main] firmware %s (0x%08x), AppInstallTitleDir %s, registration: %s\n", g_fw_text, fw,
           g_title_dir ? "present" : "missing", reg_mode_name());
}

/* The system registration runs in its own thread: after rest mode InstallAll was seen to
 * block for good, which froze the whole daemon (panel, klog, stop request). A call still
 * running is never doubled; titles keep being checked in the database. */
static volatile int g_install_busy, g_install_rc;
static char g_install_tids[MAX_TITLES][10];
static int g_install_n;

static int register_call(const char *tid) {
    if (g_reg_mode == REG_TITLEDIR) {
        int rc = g_title_dir(tid, "/user/app/", NULL);
        printf("[reg] %s: AppInstallTitleDir=0x%08x\n", tid, rc);
        return rc == (int)0x80990002 ? 0 : rc; /* 0x80990002: already known, restored */
    }
    return sceAppInstUtilAppInstallAll ? sceAppInstUtilAppInstallAll(NULL) : -1; /* (app) weak */
}

static void *install_thread(void *arg) {
    (void)arg;
    int rc = 0;
    if (g_reg_mode == REG_TITLEDIR) {
        for (int i = 0; i < g_install_n; i++) {
            int r = register_call(g_install_tids[i]);
            if (r)
                rc = r;
        }
    } else {
        rc = register_call(NULL);
    }
    g_install_rc = rc;
    g_install_busy = 0;
    return NULL;
}

/* Registers the titles of tids that are not registered yet. */
static int install_all_start(char (*tids)[10], int n) {
    if (g_reg_mode == REG_NONE)
        return -1; /* never where it corrupts the database */
    if (g_install_busy) {
        printf("[reg] registration still running from an earlier call\n");
        return -1;
    }
    g_install_n = 0;
    for (int i = 0; i < n && g_install_n < MAX_TITLES; i++)
        if (!p4m_db_is_registered(tids[i]))
            snprintf(g_install_tids[g_install_n++], 10, "%s", tids[i]);
    g_install_busy = 1;
    pthread_t th;
    if (pthread_create(&th, NULL, install_thread, NULL)) {
        /* no thread: the call can hang for good after rest mode, and here it would hold the lock of the page; it is not made (audit 15.11.2026) */
        g_install_busy = 0;
        printf("[reg] no thread for the registration\n");
        return -1;
    }
    pthread_detach(th);
    return 0;
}

/* Registration runs in three steps so a group of games costs the system one
 * AppInstallAll and no write to its databases while it is still busy:
 *   1. register_prepare: files and mounts of each game of the group;
 *   2. one sceAppInstUtilAppInstallAll, then wait until ShellCore has the rows;
 *   3. register_finish: checks the title is registered, writes the marker. */
static int register_prepare(title_src_t *t) {
    if (place_files(t) || mount_title(t))
        return -1;
    manage(t);
    return 0;
}

/* Max mtime of the system databases (and their journals): ShellCore is busy while it changes. */
static time_t db_mtime(void) {
    static const char *files[] = {"/system_data/priv/mms/app.db", "/system_data/priv/mms/app.db-journal",
                                  "/system_data/priv/mms/appinfo.db", "/system_data/priv/mms/appinfo.db-journal",
                                  "/system_data/priv/mms/addcont.db", NULL};
    time_t t = 0;
    struct stat st;
    for (int i = 0; files[i]; i++)
        if (!stat(files[i], &st) && st.st_mtime > t)
            t = st.st_mtime;
    return t;
}

/* Waits until the system databases were not written for quiet seconds (max limit). */
static void wait_db_quiet(int quiet, int limit) {
    time_t start = time(NULL), last = db_mtime(), changed = time(NULL);
    while (time(NULL) - changed < quiet && time(NULL) - start < limit) {
        pump_events(1000);
        time_t m = db_mtime();
        if (m != last) {
            last = m;
            changed = time(NULL);
        }
    }
}

/* ShellCore registers every new title under /user/app itself; this also refreshes the
 * home screen and fetches the PSN concept. Waits while titles keep arriving. */
/* AppInstallAll walks every folder of /system_ex/app, /system_ex/rnps/apps and /user/app
 * (about 0.7 s per PS4 game, registered or not). While it runs, /user/app shows only the
 * games being added: an empty staging folder is mounted over /user/app and each new
 * game's folder on top of it. The other games stay registered (their rows are not
 * touched) and their own mounts stay in place underneath. (PS4Mount 0.6.0; in the app
 * only when the setting "fast_reg" is on, which is off by default.) */
#define STAGE_DIR HOLD_DIR "/stage"

static int open_games(uint32_t *ids, char (*tids)[10], int max);

static void stage_clear(void) {
    DIR *d = opendir(STAGE_DIR);
    if (!d)
        return;
    struct dirent *e;
    char p[PATH_MAX];
    while ((e = readdir(d)))
        if (e->d_name[0] != '.') {
            snprintf(p, sizeof(p), STAGE_DIR "/%s", e->d_name);
            rmdir(p);
        }
    closedir(d);
}

static int user_app_masked(void) {
    struct statfs sf;
    return !statfs("/user/app", &sf) && !strcmp(sf.f_mntonname, "/user/app") && !strcmp(sf.f_mntfromname, STAGE_DIR);
}

static void unmask_user_app(char (*tids)[10], int n) {
    char target[64];
    for (int i = 0; i < n; i++) {
        snprintf(target, sizeof(target), "/user/app/%s", tids[i]);
        if (user_app_masked() && mounted_from(target, NULL, 0) && unmount(target, 0) && unmount(target, MNT_FORCE))
            printf("[reg] unmount %s: %s\n", target, strerror(errno));
    }
    /* the system keeps the folder open for a moment after AppInstallAll returned */
    for (int i = 0; i < 12 && user_app_masked(); i++) {
        if (!unmount("/user/app", 0))
            break;
        pump_events(250);
    }
    if (user_app_masked() && unmount("/user/app", MNT_FORCE))
        printf("[reg] unmount /user/app: %s\n", strerror(errno));
    if (user_app_masked())
        printf("[reg] /user/app still shows only the new games\n");
    g_masked = 0;
    stage_clear();
}

/* The app (or the daemon) ended while /user/app showed only the new games: show all of them again. */
static void unmask_leftover(void) {
    static char tids[MAX_TITLES][10];
    int n = 0;
    DIR *d = opendir(STAGE_DIR);
    struct dirent *e;
    while (d && (e = readdir(d)) && n < MAX_TITLES)
        if (strlen(e->d_name) == 9)
            snprintf(tids[n++], 10, "%s", e->d_name);
    if (d)
        closedir(d);
    printf("[reg] /user/app showed only %d game(s) from an earlier run, restoring it\n", n);
    g_masked = 1;
    unmask_user_app(tids, n);
}

/* Returns 1 when /user/app now shows only the games of tids that are not registered. */
static int mask_user_app(char (*tids)[10], int n) {
    uint32_t ids[4];
    char open[4][10];
    if (!g_cfg.fast_reg || g_reg_mode != REG_ALL || open_games(ids, open, 4))
        return 0; /* off, or an open game (or an unknown state) keeps its folder in use: plain AppInstallAll */
    if (user_app_masked())
        unmask_leftover();
    stage_clear();
    mkdirs(STAGE_DIR, 0777);
    char new_tids[MAX_TITLES][10];
    int nn = 0;
    for (int i = 0; i < n && nn < MAX_TITLES; i++)
        if (!p4m_db_is_registered(tids[i])) {
            char p[PATH_MAX];
            snprintf(p, sizeof(p), STAGE_DIR "/%s", tids[i]);
            if (mkdir(p, 0777) && errno != EEXIST)
                return 0;
            snprintf(new_tids[nn++], 10, "%s", tids[i]);
        }
    if (!nn || nullfs_mount(STAGE_DIR, "/user/app"))
        return 0;
    for (int i = 0; i < nn; i++) {
        char hold[PATH_MAX], target[64];
        hold_path(hold, sizeof(hold), "app", new_tids[i]);
        snprintf(target, sizeof(target), "/user/app/%s", new_tids[i]);
        if (nullfs_mount(hold, target)) {
            unmask_user_app(new_tids, i);
            return 0;
        }
    }
    g_masked = 1;
    printf("[reg] /user/app shows only the %d new game(s) during AppInstallAll\n", nn);
    return 1;
}

static void install_all(char (*tids)[10], int n) {
    int need = 0;
    for (int i = 0; i < n; i++)
        need += !p4m_db_is_registered(tids[i]);
    if (!need)
        return;
    int masked = mask_user_app(tids, n);
    if (install_all_start(tids, n) && masked) {
        unmask_user_app(tids, n);
        masked = 0;
    }
    int done = n - need, idle = 0;
    while (done < n && idle < 30) {
        pump_events(1000);
        int now = 0;
        for (int i = 0; i < n; i++)
            now += p4m_db_is_registered(tids[i]);
        idle = now > done ? 0 : idle + 1;
        done = now;
        if (masked && !g_install_busy) {
            unmask_user_app(tids, n);
            masked = 0;
        }
    }
    /* the rows can be there before AppInstallAll returns: the other games stay hidden
     * until it does (at most two minutes) */
    for (int i = 0; masked && g_install_busy && i < 120; i++)
        pump_events(1000);
    if (masked)
        unmask_user_app(tids, n);
    printf("[reg] %s=%s0x%08x: %d of %d title(s) registered\n", reg_mode_name(), g_install_busy ? "(still running) " : "",
           g_install_rc, done, n);
    /* (app, 23.11.2026) the app's game list is read afresh: a start right after "spielbereit" found the title not yet in it
     * ("steht nicht in der Spieleliste", World War Z at the Slim) */
    if (done)
        ps5tm_library_forget();
}

/* The system databases are only ever written by the system: ShellCore keeps them
 * open with its own cache, and rows written from outside make it flag app.db as
 * corrupted (and rebuild it at the next boot). A title the system did not register
 * is tried again later. */
static int register_finish(title_src_t *t) {
    const char *tid = t->app.title_id;
    if (!p4m_db_is_registered(tid)) {
        printf("[reg] %s: not registered by the system\n", tid);
        return -1;
    }
    enforce_patch_sfo(t);
    char marker[64];
    snprintf(marker, sizeof(marker), STATE_DIR "/%s.src", tid);
    if (write_file(marker, t->marker, strlen(t->marker), 0666))
        return -1;
    manage(t);
    return 0;
}

/* Logs a skipped root file once per daemon run (any number of files). */
static int first_time(const char *path) {
    static char **seen;
    static size_t n, cap;
    for (size_t i = 0; i < n; i++)
        if (!strcmp(seen[i], path))
            return 0;
    if (n == cap) {
        size_t ncap = cap ? cap * 2 : 64;
        char **grown = realloc(seen, ncap * sizeof(*seen));
        if (!grown)
            return 1;
        seen = grown;
        cap = ncap;
    }
    seen[n] = strdup(path);
    if (seen[n])
        n++;
    return 1;
}

/* (app, 29.10.2026) The pkgs the scan leaves where they are, with the reason, for the page ("skipped" in the list): the
 * log alone left users with an empty list and no idea why. Kept beside first_time, which only quiets the log; a file
 * that is gone (sorted into ps4/, deleted, drive unplugged) drops out when the list is read. */
#define MAX_SKIPPED 128

typedef struct {
    char path[PATH_MAX], tid[10], name[128], why[16];
} skipped_t;

static skipped_t g_skipped[MAX_SKIPPED];
static int g_nskipped;
static pthread_mutex_t g_skip_mu = PTHREAD_MUTEX_INITIALIZER;

static void skip_note(const char *path, const char *tid, const char *name, const char *why) {
    pthread_mutex_lock(&g_skip_mu);
    int i = 0;
    while (i < g_nskipped && strcmp(g_skipped[i].path, path))
        i++;
    if (i < MAX_SKIPPED) {
        if (i == g_nskipped)
            g_nskipped++;
        skipped_t *s = &g_skipped[i];
        snprintf(s->path, sizeof(s->path), "%s", path);
        snprintf(s->tid, sizeof(s->tid), "%s", tid ? tid : "");
        snprintf(s->name, sizeof(s->name), "%s", name ? name : "");
        snprintf(s->why, sizeof(s->why), "%s", why);
    }
    pthread_mutex_unlock(&g_skip_mu);
}

/* Path of a file relative to the drive root it is on. */
static const char *drive_rel(const char *root, const char *path) {
    size_t n = strlen(root);
    return !strncmp(path, root, n) && path[n] == '/' ? path + n + 1 : path;
}

/* A free name for an update kept aside: replaced/patch-<time>.pkg, with -1, -2... when two are kept in the same
 * second (PS4Mount PR #18: rename() would otherwise silently replace an existing one of the same name). Relative to
 * game (<root>/ps4/<TID>), used by a choice made in the panel (apply_update_choice). 0 found, -1 none free in 100 tries. */
static int aside_name(const char *game, char *rel, size_t n) {
    char p[PATH_MAX + 64];
    snprintf(p, sizeof(p), "%s/replaced", game);
    mkdirs(p, 0777);
    long now = (long)time(NULL);
    for (int k = 0; k < 100; k++) {
        if (k)
            snprintf(rel, n, "replaced/patch-%ld-%d.pkg", now, k);
        else
            snprintf(rel, n, "replaced/patch-%ld.pkg", now);
        snprintf(p, sizeof(p), "%s/%s", game, rel);
        if (!exists(p))
            return 0;
    }
    return -1;
}

typedef struct {
    char tid[10], name[128];
    int state, ndlc, has_patch;
} title_t;

/* Titles that failed to be added wait before the next try, and the failure is
 * notified once: when the system refuses registrations, every scan would retry. */
#define RETRY_SECONDS 300

typedef struct {
    char tid[10];
    time_t until;
} retry_t;

static retry_t g_retry[MAX_TITLES];

static retry_t *retry_entry(const char *tid, int create) {
    retry_t *free_slot = NULL;
    for (int i = 0; i < MAX_TITLES; i++) {
        if (!strcmp(g_retry[i].tid, tid))
            return &g_retry[i];
        if (!free_slot && !g_retry[i].tid[0])
            free_slot = &g_retry[i];
    }
    if (create && free_slot)
        snprintf(free_slot->tid, sizeof(free_slot->tid), "%s", tid);
    return create ? free_slot : NULL;
}

static int retry_waiting(const char *tid) {
    retry_t *r = retry_entry(tid, 0);
    return r && time(NULL) < r->until;
}

/* Returns 1 the first time a title fails (to notify it), 0 for repeated failures. */
static int retry_failed(const char *tid) {
    retry_t *r = retry_entry(tid, 1);
    if (!r)
        return 1;
    int first = !r->until;
    r->until = time(NULL) + RETRY_SECONDS;
    printf("[reg] %s: next try in %d seconds\n", tid, RETRY_SECONDS);
    return first;
}

static void retry_clear(const char *tid) {
    retry_t *r = retry_entry(tid, 0);
    if (r)
        memset(r, 0, sizeof(*r));
}

/* Add-ons deleted on the console come back with their game: drive reconnected or
 * "Add to library" in the panel. */
static void clear_removed_dlc(void) {
    DIR *d = opendir(STATE_DIR);
    if (!d)
        return;
    struct dirent *e;
    char p[PATH_MAX];
    while ((e = readdir(d)))
        if (strlen(e->d_name) == 36 + 8 && !strcmp(e->d_name + 36, ".removed")) {
            snprintf(p, sizeof(p), STATE_DIR "/%s", e->d_name);
            unlink(p);
        }
    closedir(d);
}

/* Reads the drive into its index (PS4Mount 0.8.0). */
static long index_refresh(const char *root) {
    p4m_pidx_t *idx = index_of(root);
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    p4m_pidx_scan(idx, root, (const char (*)[128])g_cfg.paths, g_cfg.npaths, p4m_pidx_read_pkg);
    for (int i = 0; i < idx->count; i++)
        idx->pkgs[i].claimed = 0;
    clock_gettime(CLOCK_MONOTONIC, &t1);
    return (long)(t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000;
}

/* What the index found on a drive, for the log. */
static void index_report(const char *root, long ms) {
    static p4m_pidx_game_t games[MAX_TITLES];
    p4m_pidx_t *idx = index_of(root);
    int n = p4m_pidx_group(idx, games, MAX_TITLES), other = 0, incomplete = 0;
    for (int i = 0; i < idx->count; i++) {
        if (idx->pkgs[i].kind == PIDX_OTHER) {
            other++;
            printf("[index] not usable: %s\n", idx->pkgs[i].path);
        }
        incomplete += idx->pkgs[i].incomplete;
    }
    printf("[index] %s: %d pkg(s), %d title(s), %d not usable, %d incomplete, %d past the limit, %ld ms\n", root, idx->count,
           n, other, incomplete, idx->skipped, ms);
    for (int i = 0; i < n; i++) {
        const p4m_pidx_game_t *g = &games[i];
        printf("[index] %s game=%s update=%s add-ons=%d other copies=%d\n", g->title_id,
               g->game < 0 ? "none" : idx->pkgs[g->game].path, g->update < 0 ? "none" : idx->pkgs[g->update].path,
               g->addons, g->copies);
    }
}

/* (app) The pkgs the index found but the games do not use, with the reason, for "Auf USB gefunden, nicht eingebunden" on
 * the page (see skip_note). Rebuilt on every scan of the drive; the pkgs of PS5 games and other pkgs, which can be many on
 * a drive, fill at most NOT_PS4_LISTED lines. Updates are not listed: the update choice of the game shows them. */
#define NOT_PS4_LISTED 32

/* (app, 23.11.2026) The M.2 expansion: the console does not start a PS4Mount game from there. Tried at the Slim (FW 12.00):
 * World War Z with three add-ons registered from /mnt/ext1 and showed "ready", but every start ended in the console's own
 * process_mount and PlayGo 0x80B2150F (an error dialog on the TV); the same pkg from an exFAT USB stick started, add-ons
 * included. So its PS4 pkgs are listed with the reason "m2" and not registered. /mnt/ext0 (extended USB storage) is not
 * tried and stays as it was. */
static int is_m2(const char *root) {
    return !strcmp(root, "/mnt/ext1");
}

static void index_skips(const char *root) {
    static p4m_pidx_game_t games[MAX_TITLES];
    p4m_pidx_t *idx = index_of(root);
    size_t rl = strlen(root);
    pthread_mutex_lock(&g_skip_mu);
    for (int i = 0; i < g_nskipped;) {
        if (!strncmp(g_skipped[i].path, root, rl) && g_skipped[i].path[rl] == '/')
            g_skipped[i] = g_skipped[--g_nskipped];
        else
            i++;
    }
    pthread_mutex_unlock(&g_skip_mu);
    int ng = p4m_pidx_group(idx, games, MAX_TITLES), not_ps4 = 0;
    for (int i = 0; i < idx->count; i++) {
        const p4m_pidx_pkg_t *p = &idx->pkgs[i];
        if (p->kind == PIDX_OTHER) {
            if (!strcmp(p->why, "not_ps4") && not_ps4++ >= NOT_PS4_LISTED)
                continue;
            skip_note(p->path, p->title_id, p->name, p->why[0] ? p->why : "not_ps4");
            continue;
        }
        if (p->incomplete) {
            skip_note(p->path, p->title_id, p->name, "incomplete");
            continue;
        }
        if (is_m2(root)) {
            /* (app) games and add-ons alike; an update follows its game */
            if (p->kind == PIDX_GAME || p->kind == PIDX_ADDON)
                skip_note(p->path, p->title_id, p->name, "m2");
            continue;
        }
        if (!p4m_pidx_usable(idx, p))
            continue; /* an update kept aside */
        if (p->kind == PIDX_ADDON) {
            if (!g_cfg.dlc)
                skip_note(p->path, p->title_id, p->name, "dlc_off");
            continue;
        }
        if (p->kind != PIDX_GAME)
            continue;
        char organized[PATH_MAX];
        snprintf(organized, sizeof(organized), "%s/ps4/%s/app.pkg", root, p->title_id);
        int is_organized = exists(organized);
        if (!is_organized && installed_internally(p->title_id)) {
            skip_note(p->path, p->title_id, p->name, "internal");
            continue;
        }
        const p4m_pidx_game_t *g = NULL;
        for (int k = 0; k < ng && !g; k++)
            if (!strcmp(games[k].title_id, p->title_id))
                g = &games[k];
        const char *used = is_organized ? organized : g && g->game >= 0 ? idx->pkgs[g->game].path : "";
        if (!used[0] || !strcmp(used, p->path))
            continue;
        int same = 0;
        for (int k = 0; k < idx->count && !same; k++)
            same = !strcmp(idx->pkgs[k].path, used) && !memcmp(idx->pkgs[k].digest, p->digest, sizeof(p->digest));
        skip_note(p->path, p->title_id, p->name, same ? "duplicate" : "second_game");
    }
}

/* The games of a drive: the folders of the ps4 folder, then the ones the index found. A game installed on the console is
 * shown only when it is organized, as before. How many were put in tids; *over counts the ones that did not fit (PS4Mount
 * 0.8.0). */
static int title_list(const char *root, char (*tids)[10], int max, int *over) {
    static p4m_pidx_game_t games[MAX_TITLES];
    char lib[PATH_MAX], p[PATH_MAX];
    int n = 0;
    *over = 0;
    if (is_m2(root))
        return 0; /* (app) not started from there: listed as skipped instead (index_skips) */
    snprintf(lib, sizeof(lib), "%s/ps4", root);
    DIR *d = opendir(lib);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (strlen(e->d_name) != 9 || strncmp(e->d_name, "CUSA", 4))
            continue;
        snprintf(p, sizeof(p), "%s/%s/app.pkg", lib, e->d_name);
        if (!exists(p))
            continue;
        if (n == max)
            ++*over;
        else
            snprintf(tids[n++], 10, "%s", e->d_name);
    }
    if (d)
        closedir(d);
    int organized = n, ng = p4m_pidx_group(index_of(root), games, MAX_TITLES);
    for (int i = 0; i < ng; i++) {
        int known = games[i].game < 0 || installed_internally(games[i].title_id);
        for (int k = 0; k < organized && !known; k++)
            known = !strcmp(tids[k], games[i].title_id);
        if (known)
            continue;
        if (n == max)
            ++*over;
        else
            snprintf(tids[n++], 10, "%s", games[i].title_id);
    }
    return n;
}

/* A drive that held no pkg and no ps4 folder is not walked down to eight levels again at every pass (the pass comes every 10 s and the
 * worker holds its lock meanwhile; a drive full of PS5 games has hundreds of thousands of entries): it waits this long, unless it is new
 * or "Scan for games" was pressed (audit 15.11.2026). */
#define EMPTY_DRIVE_SECONDS 60
static time_t g_empty_until[10]; /* by index_of(), usb0-7 and ext0-1 */

static void scan_root(const char *root, int fresh, int reconnected) {
    const char *label = root + 5; /* "usb0" / "ext0" */
    const int slot = (int)(index_of(root) - g_index);
    if (!fresh && !g_manual_scan && g_empty_until[slot] > time(NULL))
        return;
    long index_ms = index_refresh(root);
    char lib[PATH_MAX];
    snprintf(lib, sizeof(lib), "%s/ps4", root);
    if (!index_of(root)->count && !exists(lib)) {
        g_empty_until[slot] = time(NULL) + EMPTY_DRIVE_SECONDS;
        if (fresh)
            printf("[scan] %s: no ps4 folder or pkg, skipped\n", root);
        return;
    }
    g_empty_until[slot] = 0;
    if (fresh)
        notify("%s wird nach PS4-Spielen abgesucht ...", label);
    if (reconnected)
        clear_removed_dlc();
    if (fresh)
        index_report(root, index_ms);
    index_skips(root);
    if (is_m2(root)) {
        /* (app) nothing registered from the M.2 expansion: the page lists its pkgs with the reason "m2" */
        static p4m_pidx_game_t m2games[MAX_TITLES];
        int ng = p4m_pidx_group(index_of(root), m2games, MAX_TITLES), with_game = 0;
        for (int i = 0; i < ng; i++)
            with_game += m2games[i].game >= 0;
        if (fresh && with_game) {
            printf("[scan] %s: %d PS4 game(s) not registered, the console does not start them from the M.2 expansion\n", root,
                   with_game);
            notify("M.2-Erweiterung: %d PS4-Spiel(e) gefunden. Von dort startet die Konsole keine PS4-Spiele; bitte auf einen "
                   "USB-Stick (exFAT) legen.", with_game);
        }
        return;
    }
    static title_t titles[MAX_TITLES];
    static char tids[MAX_TITLES][10];
    static int over_told[10]; /* games past the limit in the last notification, per drive (PS4Mount 0.7.3) */
    int count = 0, pending = 0, over = 0, found = title_list(root, tids, MAX_TITLES, &over);
    for (int i = 0; i < found; i++) {
        title_src_t src;
        if (src_open(&src, root, tids[i]))
            continue;
        if (reconnected) {
            char rm[64];
            snprintf(rm, sizeof(rm), STATE_DIR "/%s.removed", tids[i]);
            unlink(rm); /* reconnecting the USB drive brings removed games back */
        }
        title_t *t = &titles[count++];
        snprintf(t->tid, sizeof(t->tid), "%s", tids[i]);
        snprintf(t->name, sizeof(t->name), "%s", src.name);
        t->ndlc = src.ndlc;
        t->has_patch = src.has_patch;
        t->state = title_state(&src);
        if (t->state == 1 && retry_waiting(t->tid))
            t->state = -1; /* failed recently: tried again later */
        pending += t->state == 1;
        src_close(&src);
    }
    if (fresh && g_cfg.dlc) {
        /* the games just opened claimed their add-ons */
        p4m_pidx_t *idx = index_of(root);
        int waiting = 0;
        for (int i = 0; i < idx->count; i++) {
            const p4m_pidx_pkg_t *p = &idx->pkgs[i];
            if (p->kind == PIDX_ADDON && p4m_pidx_usable(idx, p) && !p->claimed && !under_dir(p->path, lib)) {
                printf("[scan] add-on %s waits for its game: %s\n", p->content_id, p->path);
                waiting++;
            }
        }
        if (waiting)
            notify("%s: %d Zusatzinhalt(e) warten auf ihr Spiel, das nicht auf diesem Laufwerk liegt (siehe Protokoll)", label,
                   waiting);
    }
    if (over && (fresh || over > over_told[slot])) {
        printf("[scan] %s: %d game(s) past the limit of %d not added\n", root, over, MAX_TITLES);
        notify("%s: %d Spiel(e) nicht hinzugefügt: PS4Mount verwaltet höchstens %d Spiele je Laufwerk", label, over,
               MAX_TITLES);
    }
    over_told[slot] = over;
    if (fresh && !count)
        notify("%s: Keine PS4-Spiele gefunden", label);
    else if (fresh)
        notify("%s: %d PS4-Spiele gefunden, %d neu oder aktualisiert", label, count, pending);
    else if (pending)
        notify("%s: %d neue oder aktualisierte PS4-Spiele", label, pending);
    /* games already in the library: keep them mounted */
    for (int i = 0; i < count; i++) {
        title_t *t = &titles[i];
        title_src_t src;
        if (t->state != 0 || src_open(&src, root, t->tid))
            continue;
        enforce_patch_sfo(&src);
        manage(&src);
        managed_t *m = managed_by(t->tid, NULL);
        int running = title_running(t->tid);
        if (m && running && !m->running) {
            m->running = 1; /* open before this daemon started (restart or crash) */
        } else if (m && !running && m->running && time(NULL) - m->running_since > 60) {
            m->running = 0; /* closed without a klog end event */
        }
        if (mount_title(&src)) {
            /* every scan (10 s) would tell again: the message at most every 5 minutes, the log line every time */
            static char told_tid[16][10];
            static time_t told_at[16];
            time_t now_t = time(NULL);
            int ti = -1, free_i = -1, oldest = 0;
            for (int q = 0; q < 16; q++) {
                if (!strcmp(told_tid[q], t->tid))
                    ti = q;
                if (!told_tid[q][0] && free_i < 0)
                    free_i = q;
                if (told_at[q] < told_at[oldest])
                    oldest = q;
            }
            if (ti < 0)
                ti = free_i >= 0 ? free_i : oldest;
            printf("[scan] %s (%s) could not be mounted\n", src.name, t->tid);
            if (strcmp(told_tid[ti], t->tid) || now_t - told_at[ti] >= 300 || now_t < told_at[ti]) {
                snprintf(told_tid[ti], sizeof(told_tid[ti]), "%s", t->tid);
                told_at[ti] = now_t;
                notify("%s (%s) ließ sich nicht einbinden", src.name, t->tid);
            }
        }
        ac_reconcile(&src);
        src_close(&src);
    }
    if (!pending)
        return;

    /* New or changed games, in groups: one AppInstallAll per group and a quiet
     * period between groups, so the system is never flooded with registrations. */
    int size = g_cfg.batch && g_cfg.batch_size > 0 ? g_cfg.batch_size : pending;
    int groups = (pending + size - 1) / size, grouped = groups > 1, done = 0, ok = 0, group = 0;
    if (grouped)
        notify("%s: %d PS4-Spiele werden in %d Gruppen zu je höchstens %d hinzugefügt", label, pending, groups, size);
    int *members = malloc(sizeof(int) * (size_t)size);
    char (*ids)[10] = malloc(10 * (size_t)size);
    int *prepared = malloc(sizeof(int) * (size_t)size);
    if (!members || !ids || !prepared) {
        free(members);
        free(ids);
        free(prepared);
        return;
    }
    for (int i = 0; i < count;) {
        int n = 0;
        for (; i < count && n < size; i++)
            if (titles[i].state == 1)
                members[n++] = i;
        if (!n)
            break;
        if (group++)
            wait_db_quiet(BATCH_QUIET, 120);
        /* The lock is let go while waiting: the page may have switched PS4Mount off or opened the delete screen meanwhile. The groups still
           to come are not registered then (audit 15.11.2026). */
        if (g_stop || !g_enabled || g_deleting || ps5tm_usbeject_settling(root))   /* (app) an eject began meanwhile: the groups still to come are not touched */
            break;
        if (grouped) {
            buf_t names = {0};
            for (int k = 0; k < n; k++)
                p4m_buf_printf(&names, "%s%s", k ? ", " : "", titles[members[k]].name);
            notify("Gruppe %d/%d, hinzugefügt werden %d-%d von %d: %.400s", group, groups, done + 1, done + n, pending,
                   names.data ? (const char *)names.data : "");
            p4m_buf_free(&names);
        }
        int np = 0;
        for (int k = 0; k < n; k++) {
            title_t *t = &titles[members[k]];
            title_src_t src;
            prepared[k] = 0;
            if (!grouped) {
                char extra[64] = "";
                if (t->ndlc)
                    snprintf(extra, sizeof(extra), " + %d add-on%s", t->ndlc, t->ndlc > 1 ? "s" : "");
                notify("Hinzufügen %d/%d: %s%s%s (%s)", done + k + 1, pending, t->name,
                       t->has_patch ? " mit Update" : "", extra, t->tid);
            }
            if (src_open(&src, root, t->tid) || register_prepare(&src)) {
                if (retry_failed(t->tid))
                    notify("%s (%s) ließ sich nicht hinzufügen, es wird alle paar Minuten neu versucht", t->name, t->tid);
            } else {
                prepared[k] = 1;
                snprintf(ids[np++], 10, "%s", t->tid);
            }
            if (src.app.fd > 0)
                src_close(&src);
        }
        install_all(ids, np);
        /* own rows only after ShellCore stopped writing to its databases */
        wait_db_quiet(3, 30);
        /* (app) the drive is being ejected: its pkgs are not opened again; the games stay as they are and the next scan, once the drive is settled, does the rest */
        const int cut = ps5tm_usbeject_settling(root);
        for (int k = 0; k < n; k++) {
            title_t *t = &titles[members[k]];
            title_src_t src;
            if (cut || !prepared[k] || removed(t->tid) || src_open(&src, root, t->tid))   /* removed meanwhile: not put back */
                continue;
            if (register_finish(&src)) {
                if (retry_failed(t->tid))
                    notify("%s (%s) ließ sich nicht hinzufügen, es wird alle paar Minuten neu versucht", t->name, t->tid);
            } else {
                retry_clear(t->tid);
                ok++;
                if (!grouped && g_cfg.dlc_copy && t->ndlc)
                    notify("%s hinzugefügt, die Zusatzinhalte werden als Nächstes installiert", t->name);
                else if (!grouped)
                    notify("%s ist spielbereit", t->name);
            }
            src_close(&src);
        }
        done += n;
    }
    free(members);
    free(ids);
    free(prepared);
    if (ok)
        g_scan_again = 1; /* their add-on copies start at the next pass, right away (PS4Mount 0.7.0) */
    if (pending > 1)
        notify("%s: %d von %d Spielen hinzugefügt%s", label, ok, pending, ok == pending ? ", spielbereit" : "");
}

/* Releases mounts over /user/app/<TID> of older versions, which mounted the drive
 * folder itself, once that folder is gone. The internal folders mounted now stay
 * while the drive is away (rest mode powers drives off): their pkg links simply
 * point to nothing until the drive is back. */
static void release_stale(void) {
    DIR *d = opendir(STATE_DIR);
    if (!d)
        return;
    struct dirent *e;
    while ((e = readdir(d))) {
        size_t n = strlen(e->d_name);
        if (n != 13 || strcmp(e->d_name + 9, ".src"))
            continue;
        char tid[10], target[64], from[PATH_MAX], pkg_path[PATH_MAX + 16];
        snprintf(tid, sizeof(tid), "%.9s", e->d_name);
        snprintf(target, sizeof(target), "/user/app/%s", tid);
        if (!mounted_from(target, from, sizeof(from)) || strncmp(from, "/mnt/", 5))
            continue;
        if (ps5tm_usbeject_settling(from)) /* (app) nothing is asked of a drive that is being ejected; looked at again once it is settled */
            continue;
        snprintf(pkg_path, sizeof(pkg_path), "%s/app.pkg", from);
        if (!exists(pkg_path)) {
            printf("[scan] releasing %s (source gone)\n", target);
            managed_t *m = managed_by(tid, NULL);
            if (m) {
                unmount_title(tid, m->dlc_tids, m->ndlc_tids);
                m->used = 0;
            } else {
                unmount_title(tid, NULL, 0);
            }
        }
    }
    closedir(d);
}

static void scan_all(void) {
    static int seen[10], first = 1;
    release_stale();
    char root[32];
    for (int i = 0; i < 10; i++) {
        if (i < 8)
            snprintf(root, sizeof(root), "/mnt/usb%d", i);
        else
            snprintf(root, sizeof(root), "/mnt/ext%d", i - 8);
        /* (app) a drive that is being ejected, or has just been, is not looked at: not even asked for its mount (statfs), let alone walked down (22.11.2026) */
        if (ps5tm_usbeject_settling(root))
            continue;   /* seen[i] stays as it was: an eject that ShadowMountPlus refused never took the drive away, and treating it as plugged in anew would bring the games the person took out back (F-354) */
        int present = is_mountpoint(root);
        if (present)
            scan_root(root, !seen[i] || g_manual_scan, !seen[i] && !first);
        seen[i] = present;
    }
    ac_submit(); /* the add-ons of every game, in one batch (PS4Mount 0.7.0) */
    first = 0;
    g_manual_scan = 0;
}


/* --- klog events --- */

static const char *after(const char *line, const char *tag) {
    const char *p = strstr(line, tag);
    return p ? p + strlen(tag) : NULL;
}

static void end_delete_window(void) {
    g_deleting = 0;
    g_deleting_close_at = 0;
    for (int i = 0; i < MAX_TITLES; i++)
        if (g_managed[i].used)
            mount_paths(g_managed[i].tid, g_managed[i].has_patch, g_managed[i].dlc_tids, g_managed[i].ndlc_tids);
    printf("[delete] window closed, game folders mounted again\n");
}

/* Screens of the two delete flows: the home screen (Options > Delete) and
 * Settings > Storage. From the first of them until focus leaves both flows the game
 * folders are unmounted, so a delete removes /user/app/<TID> cleanly (a mount point
 * cannot be removed). Returns 2 for a screen that opens the window, 1 for a screen
 * that keeps it open (menus and dialogs on the way), 0 otherwise. */
static int delete_scene(const char *name) {
    static const char *opens[] = {"AppDeleteConfirmScene", "console storage delete content", "DeleteDialogScreen", NULL};
    static const char *keeps[] = {"AppDeletingScene", "ReactPopupMenu", "Noname", "Render.NPXS40021",
                                  "storage management", NULL};
    for (int i = 0; opens[i]; i++)
        if (strstr(name, opens[i]))
            return 2;
    for (int i = 0; keeps[i]; i++)
        if (strstr(name, keeps[i]))
            return 1;
    return 0;
}

static void start_delete_window(void) {
    g_deleting_since = time(NULL);
    g_deleting_close_at = 0;
    if (g_deleting)
        return;
    g_deleting = 1;
    for (int i = 0; i < MAX_TITLES; i++) {
        managed_t *m = &g_managed[i];
        if (!m->used)
            continue;
        if (m->running || title_running(m->tid))
            continue; /* still open: unmounted when it closes (see the End event) */
        unmount_title(m->tid, m->dlc_tids, m->ndlc_tids);
    }
    printf("[delete] delete screen open, game folders unmounted\n");
}

/* Copies klog lines about our titles (and crash/mount errors) into the log. */
/* a kernel line worth keeping, once per KDUP_WINDOW_S: a system loop repeats its lines many times a second and would fill
 * the log (PS4Mount 0.8.0) */
static void trace_write(const char *line) {
    static p4m_kdup_t dup;
    char note[256];
    time_t now = time(NULL);
    while (p4m_kdup_flush(&dup, now, note, sizeof(note)))
        printf("[klog] %s\n", note);
    int r = p4m_kdup_line(&dup, line, now, note, sizeof(note));
    if (r & KDUP_NOTE)
        printf("[klog] %s\n", note);
    if (r & KDUP_WRITE)
        printf("[klog] %.300s\n", line);
}

static void trace_klog(const char *line) {
    static const char *keys[] = {"CRASH", "Trophy:Register", "_pfs_mount", "mountpfs", "PrepareProcessLaunch",
                                 "preLaunchCheck", "scePlayGoCore", "process_mount", "process_check", "sqlite",
                                 "SQLITE", "corrupt", "Corrupt", "CORRUPT", "dbr", "DBR", NULL};
    for (int i = 0; keys[i]; i++)
        if (strstr(line, keys[i])) {
            trace_write(line);
            return;
        }
    for (int i = 0; i < MAX_TITLES; i++)
        if (g_managed[i].used && strstr(line, g_managed[i].tid) && !strstr(line, "BGLayer") && !strstr(line, "PSM.UI")) {
            trace_write(line);
            return;
        }
}

/* "system file disagree [<TID>]": the system refused to start a game with an update.
 * Removing the game from the library and adding it again made it start; this is done
 * once per title and daemon run, so a game that still fails is not removed again. */
static char g_readd_tid[10];
static char g_readd_done[MAX_TITLES][10];
static int g_nreadd_done;

static void disagree_seen(const char *tid) {
    managed_t *m = managed_by(tid, NULL);
    if (!m)
        return;
    m->running = 0; /* the launch was refused */
    for (int i = 0; i < g_nreadd_done; i++)
        if (!strcmp(g_readd_done[i], tid)) {
            printf("[reg] %s: system file disagree again, it was already added again once\n", tid);
            return;
        }
    if (m->has_patch && !g_readd_tid[0])
        snprintf(g_readd_tid, sizeof(g_readd_tid), "%s", tid);
}

static void handle_klog_line(const char *line) {
    const char *p;
    char id[40];
    trace_klog(line);
    if ((p = after(line, "OnFocusActiveSceneChanged ["))) {
        /* "[from : type] -> [to : type]": follow the delete screens */
        const char *to = strstr(p, "] -> [");
        if (g_deleting)
            printf("[delete] screen %.200s\n", p);
        if (to) {
            to += 6;
            int kind = delete_scene(to);
            if (kind == 2 || (kind == 1 && g_deleting))
                start_delete_window();
            else if (!kind && g_deleting)
                end_delete_window();
        }
    } else if ((p = after(line, "launchApp("))) {
        snprintf(id, sizeof(id), "%.9s", p);
        managed_t *m = managed_by(id, NULL);
        if (m) {
            m->running = 1;
            m->running_since = time(NULL);
        }
    } else if ((p = after(line, "system file disagree ["))) {
        snprintf(id, sizeof(id), "%.9s", p);
        disagree_seen(id);
    } else if (strstr(line, "[BGFT/Telemetry] SendDownloadCopy")) {
        ac_copy_event(line); /* copy mode: the system's own copy of an add-on started or ended (PS4Mount 0.7.0) */
    } else if ((p = after(line, "[PlayGoService][End] end ("))) {
        snprintf(id, sizeof(id), "%.9s", p);
        managed_t *m = managed_by(id, NULL);
        if (m) {
            m->running = 0;
            if (g_deleting) {
                /* closed by a delete: take the folder away before the uninstall runs */
                unmount_title(m->tid, m->dlc_tids, m->ndlc_tids);
                printf("[delete] %s closed, game folder unmounted\n", m->tid);
            }
        }
    } else if ((p = after(line, "[PlayGoCore][Uninstall] end ("))) {
        snprintf(id, sizeof(id), "%.36s", p);
        managed_t *m = managed_by(NULL, id);
        if (m) {
            char path[64];
            snprintf(path, sizeof(path), STATE_DIR "/%s.removed", m->tid);
            write_file(path, m->dir, strlen(m->dir), 0666);
            snprintf(path, sizeof(path), STATE_DIR "/%s.src", m->tid);
            unlink(path);
            snprintf(path, sizeof(path), STATE_DIR "/%s.addcont", m->tid);
            unlink(path);
            char hold[PATH_MAX];
            hold_path(hold, sizeof(hold), "app", m->tid);
            rm_tree(hold);
            hold_path(hold, sizeof(hold), "patch", m->tid);
            rm_tree(hold);
            ac_drop_game(m->tid);
            notify("%s ist aus der Bibliothek entfernt. Die PKG bleibt auf dem USB-Laufwerk.", m->name);
            m->used = 0;
        } else if (strlen(id) == 36 && strspn(id, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") == 36 && g_deleting && !g_cfg.dlc_copy) {
            /* only a content id of the usual letters: it comes from the kernel log, which other programs write to as well, and goes into a path
             * that is deleted below (audit 15.11.2026) */
            /* an add-on of one of our games deleted on a delete screen: keep it out until the
             * drive is reconnected. Outside those screens the uninstall is the system's own:
             * registering a game again uninstalls its add-ons' PlayGo data, and taking that
             * for a delete removed the add-ons of the game every time a game was added. */
            for (int i = 0; i < MAX_TITLES; i++) {
                managed_t *g = &g_managed[i];
                for (int j = 0; g->used && j < g->ndlc_tids; j++) {
                    if (strncmp(id + 7, g->dlc_tids[j], 9))
                        continue;
                    char path[96], hold[PATH_MAX];
                    snprintf(path, sizeof(path), STATE_DIR "/%s.removed", id);
                    write_file(path, id, strlen(id), 0666);
                    snprintf(hold, sizeof(hold), HOLD_DIR "/addcont/%.9s/%s", id + 7, id + 20);
                    rm_tree(hold);
                    printf("[delete] add-on %s removed\n", id);
                    i = MAX_TITLES;
                    break;
                }
            }
        }
        /* the delete is done: mount the other games again shortly after */
        if (g_deleting)
            g_deleting_close_at = time(NULL) + 3;
    }
}


/* --- list, actions and settings for the page --- */

static time_t g_next_scan;
static int g_stop;

static void json_str(buf_t *b, const char *s) {
    p4m_buf_put(b, "\"", 1);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\')
            p4m_buf_put(b, "\\", 1);
        if ((unsigned char)*s >= 0x20)
            p4m_buf_put(b, s, 1);
    }
    p4m_buf_put(b, "\"", 1);
}

/* Finds the library folder of tid on any connected storage. */
static int find_root(const char *tid, char *root, size_t n) {
    for (int i = 0; i < 10; i++) {
        char r[32], la[PATH_MAX], lp[PATH_MAX], app[PATH_MAX], patch[PATH_MAX];
        if (i < 8)
            snprintf(r, sizeof(r), "/mnt/usb%d", i);
        else
            snprintf(r, sizeof(r), "/mnt/ext%d", i - 8);
        if (ps5tm_usbeject_settling(r))   /* (app) a drive that is being ejected is not looked at */
            continue;
        snprintf(la, sizeof(la), "%s/ps4/%s/app.pkg", r, tid);
        snprintf(lp, sizeof(lp), "%s/ps4/%s/patch.pkg", r, tid);
        if (is_mountpoint(r) && !p4m_pidx_resolve(index_of(r), NULL, tid, la, lp, app, patch, sizeof(app))) {
            snprintf(root, n, "%s", r);
            return 0;
        }
    }
    return -1;
}

/* --- updates and add-ons chosen in the panel, starting a game (PS4Mount 0.7.0) --- */

typedef struct {
    char rel[64]; /* patch.pkg (in use), replaced/<name> in the game folder, or version/<version> (PS4Mount 0.8.0) */
    char ver[16], name[256], path[PATH_MAX];
} update_t;

static int update_cmp(const void *a, const void *b) {
    const update_t *x = a, *y = b;
    int ax = !strcmp(x->rel, "patch.pkg"), ay = !strcmp(y->rel, "patch.pkg");
    if (ax != ay)
        return ay - ax; /* the one in use first */
    return strcmp(y->ver, x->ver); /* then the newest */
}

/* The updates of a game: patch.pkg and the ones kept in replaced/ in the game folder, then the ones the index found.
 * active is the update in use, "" for none (PS4Mount 0.8.0). */
static int list_updates(const char *root, const char *game, const char *tid, const char *active, update_t *out, int max) {
    int n = 0;
    char sub[PATH_MAX], p[PATH_MAX + 64];
    snprintf(sub, sizeof(sub), "%s/replaced", game);
    DIR *d = opendir(sub);
    struct dirent *e = NULL;
    for (int first = 1; n < max && (first || (d && (e = readdir(d)))); first = 0) {
        update_t *u = &out[n];
        if (first)
            snprintf(u->rel, sizeof(u->rel), "patch.pkg");
        else if (!e)
            break;
        else {
            size_t len = strlen(e->d_name);
            if (e->d_name[0] == '.' || len < 5 || len > 50 || strcasecmp(e->d_name + len - 4, ".pkg"))
                continue;
            snprintf(u->rel, sizeof(u->rel), "replaced/%s", e->d_name);
        }
        snprintf(p, sizeof(p), "%s/%s", game, u->rel);
        pkg_t pkg;
        if (p4m_pkg_open(&pkg, p))
            continue;
        sfo_t sfo;
        const sfo_item_t *v = read_sfo(&pkg, &sfo) ? NULL : p4m_sfo_get(&sfo, "APP_VER");
        int ok = !strcmp(pkg.title_id, tid);
        snprintf(u->ver, sizeof(u->ver), "%s", v && !v->is_int ? v->sval : "?");
        p4m_pkg_close(&pkg);
        if (!ok)
            continue;
        char was[PATH_MAX];
        if (p4m_origin_find(game, u->rel, was, sizeof(was)))
            snprintf(was, sizeof(was), "%s", u->rel);
        const char *base = strrchr(was, '/');
        snprintf(u->name, sizeof(u->name), "%s", base ? base + 1 : was);
        snprintf(u->path, sizeof(u->path), "%s", p);
        n++;
    }
    if (d)
        closedir(d);
    /* patch.pkg can be chosen too when another update is in use */
    for (int i = 0; i < n; i++)
        if (!strcmp(out[i].rel, "patch.pkg") && strcmp(out[i].path, active))
            snprintf(out[i].rel, sizeof(out[i].rel), "version/%.16s", out[i].ver);
    p4m_pidx_t *idx = index_of(root);
    int found[32], nf = p4m_pidx_updates(idx, tid, found, 32);
    for (int i = 0; i < nf; i++) {
        const p4m_pidx_pkg_t *p = &idx->pkgs[found[i]];
        update_t *u = NULL;
        for (int k = 0; k < n && !u; k++)
            if (!strcmp(out[k].ver, p->ver))
                u = &out[k];
        if (u) {
            /* one line per version: the copy in use when one of them is */
            if (!strcmp(p->path, active))
                snprintf(u->path, sizeof(u->path), "%s", p->path);
            continue;
        }
        if (n == max)
            break;
        u = &out[n++];
        memset(u, 0, sizeof(*u));
        snprintf(u->rel, sizeof(u->rel), "version/%s", p->ver);
        snprintf(u->ver, sizeof(u->ver), "%s", p->ver);
        snprintf(u->path, sizeof(u->path), "%s", p->path);
        const char *base = strrchr(p->path, '/');
        snprintf(u->name, sizeof(u->name), "%s", base ? base + 1 : p->path);
    }
    qsort(out, (size_t)n, sizeof(*out), update_cmp);
    return n;
}

/* Number of .pkg files kept in replaced/ (cheap: no pkg is opened). */
static int count_aside(const char *game) {
    char sub[PATH_MAX];
    snprintf(sub, sizeof(sub), "%s/replaced", game);
    DIR *d = opendir(sub);
    if (!d)
        return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        size_t len = strlen(e->d_name);
        n += e->d_name[0] != '.' && len >= 5 && !strcasecmp(e->d_name + len - 4, ".pkg");
    }
    closedir(d);
    return n;
}

/* The updates and add-ons of one PS4Mount game, for the panel's dialogs: {"title_id","name","dlc_limit",
 * "updates":[{"file","version","name","active"}],"dlcs":[{"content_id","name","on","data","copy","reason"}]}, malloc'd.
 * NULL when the title is not found. Runs on the big-stack thread of p4m_call (title_src_t is large) — see ps4m_game_json. */
static char *game_json_impl(const char *tid, int *busy) {
    char root[32];
    title_src_t t;
    /* The drive's package index is read here and rebuilt by the worker (realloc, compaction, sort) while it holds g_mu: like the other
       pages this one takes the lock, and says "busy" when it does not get it (audit 15.11.2026). */
    if (lock_for_page(3000)) {
        *busy = 1;
        return NULL;
    }
    if (find_root(tid, root, sizeof(root)) || src_open(&t, root, tid)) {
        pthread_mutex_unlock(&g_mu);
        return NULL;
    }
    buf_t out = {0};
    update_t ups[32]; /* (app) not static: two pages asking at once run this on two threads (11 KB, the stack is 4 MB) */
    int nu = list_updates(root, t.dir, tid, t.has_patch ? t.patch_path : "", ups, 32);
    p4m_buf_printf(&out, "{\"title_id\":\"%s\",\"name\":", tid);
    json_str(&out, t.name);
    p4m_buf_printf(&out, ",\"dlc_limit\":%d,\"updates\":[", DLC_LIMIT);
    for (int i = 0; i < nu; i++) {
        p4m_buf_printf(&out, "%s{\"file\":", i ? "," : "");
        json_str(&out, ups[i].rel);
        p4m_buf_printf(&out, ",\"version\":");
        json_str(&out, ups[i].ver);
        p4m_buf_printf(&out, ",\"name\":");
        json_str(&out, ups[i].name);
        p4m_buf_printf(&out, ",\"active\":%s}", t.has_patch && !strcmp(ups[i].path, t.patch_path) ? "true" : "false");
    }
    p4m_buf_printf(&out, "],\"dlcs\":[");
    for (int i = 0; i < t.ndlc_all; i++) {
        /* (app) escaped: past the title ID the content ID is whatever the package header says */
        p4m_buf_printf(&out, "%s{\"content_id\":", i ? "," : "");
        json_str(&out, t.dlc[i].pkg.content_id);
        p4m_buf_printf(&out, ",\"name\":");
        json_str(&out, t.dlc[i].name[0] ? t.dlc[i].name : t.dlc[i].pkg.content_id + 20);
        p4m_buf_printf(&out, ",\"on\":%s,\"data\":%s", i < t.ndlc ? "true" : "false", t.dlc[i].data ? "true" : "false");
        char why[128] = "";
        p4m_buf_printf(&out, ",\"copy\":\"%s\",\"reason\":", ac_status(&t.dlc[i], i < t.ndlc, why, sizeof(why)));
        json_str(&out, why);
        p4m_buf_printf(&out, "}");
    }
    p4m_buf_printf(&out, "]}");
    src_close(&t);
    pthread_mutex_unlock(&g_mu);
    return (char *)out.data;
}

static int game_open(const char *tid) {
    managed_t *m = managed_by(tid, NULL);
    return (m && m->running) || title_running(tid);
}

/* Changes asked in the panel, made by the worker loop between scans (PS4Mount 0.7.0). */
static char g_upd_tid[10], g_upd_rel[64], g_dlc_tid[10], *g_dlc_on;
static volatile int g_alive; /* (app) the worker thread is running; defined with the worker further down */

static int tid_ok(const char *t);

int ps4m_choose_update(const char *tid, const char *rel, char *msg, size_t cap) {
    char root[32];
    if (!tid_ok(tid)) {                              /* the id lands in file names: as strict as everywhere else (audit 15.11.2026) */
        snprintf(msg, cap, "ungültige Titel-ID");
        return -1;
    }
    const char *name = rel + 9;
    int by_version = !strncmp(rel, "version/", 8) && rel[8] && strlen(rel + 8) <= 7 &&
                     strspn(rel + 8, "0123456789.") == strlen(rel + 8);
    if (!by_version && (strncmp(rel, "replaced/", 9) || strlen(rel) >= sizeof(g_upd_rel) || strchr(name, '/') ||
                        name[0] == '.' || strlen(name) < 5 || strcasecmp(name + strlen(name) - 4, ".pkg"))) {
        snprintf(msg, cap, "ungültige Update-Datei");
        return -1;
    }
    if (!g_alive) { /* (app) only the worker carries a choice out: taken while it is off, it stayed set and blocked every later one (core audit 01.12.2026) */
        snprintf(msg, cap, "PS4Mount ist ausgeschaltet");
        return -1;
    }
    if (lock_for_page(3000)) {
        snprintf(msg, cap, P4M_BUSY);
        return -1;
    }
    int rc = -1;
    if (find_root(tid, root, sizeof(root)))
        snprintf(msg, cap, "%s liegt auf keinem angeschlossenen Laufwerk", tid);
    else if (game_open(tid))
        snprintf(msg, cap, "Erst das Spiel beenden, bevor sein Update gewechselt wird");
    else if (g_upd_tid[0] || g_dlc_tid[0])
        snprintf(msg, cap, "Gerade läuft schon eine Änderung, bitte gleich nochmal versuchen");
    else {
        snprintf(g_upd_rel, sizeof(g_upd_rel), "%s", rel);
        snprintf(g_upd_tid, sizeof(g_upd_tid), "%s", tid);
        snprintf(msg, cap, "Update von %s wird gewechselt: das Spiel wird damit neu hinzugefügt", tid);
        rc = 0;
    }
    pthread_mutex_unlock(&g_mu);
    return rc;
}

/* on: content IDs of the add-ons to keep on, comma separated (empty: all off). */
int ps4m_choose_dlc(const char *tid, const char *on, char *msg, size_t cap) {
    char root[32];
    if (!g_alive) { /* (app) as for an update: only while the worker runs (core audit 01.12.2026) */
        snprintf(msg, cap, "PS4Mount ist ausgeschaltet");
        return -1;
    }
    for (const char *p = on; *p;) {
        size_t len = strcspn(p, ",");
        if (len != 36 || strspn(p, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") < 36) {
            snprintf(msg, cap, "ungültiger Zusatzinhalt: %.40s", p);
            return -1;
        }
        p += len;
        if (*p == ',')
            p++;
    }
    /* only add-ons with data use the devices a running game mounts its packages with; the unlock-only ones do not
     * count (PS4Mount 0.7.3) */
    /* on the heap: title_src_t is some 200 KB and this runs on a request thread (512 KiB) - audit 15.11.2026 */
    title_src_t *tp = malloc(sizeof(*tp));
    if (!tp) {
        snprintf(msg, cap, "kein Speicher mehr frei");
        return -1;
    }
    if (lock_for_page(3000)) { /* the index is rebuilt by the worker under this lock (audit 15.11.2026) */
        free(tp);
        snprintf(msg, cap, P4M_BUSY);
        return -1;
    }
    if (find_root(tid, root, sizeof(root)) || src_open(tp, root, tid)) {
        pthread_mutex_unlock(&g_mu);
        free(tp);
        snprintf(msg, cap, "%s liegt auf keinem angeschlossenen Laufwerk", tid);
        return -1;
    }
    char *list = malloc(strlen(on) + 3);
    int data = 0;
    if (list) {
        snprintf(list, strlen(on) + 3, "\n%s\n", on);
        for (char *c = list; *c; c++)
            if (*c == ',')
                *c = '\n';
        for (int i = 0; i < tp->ndlc_all; i++)
            data += tp->dlc[i].data && dlc_listed(list, tp->dlc[i].pkg.content_id);
    }
    free(list);
    src_close(tp);
    free(tp);
    pthread_mutex_unlock(&g_mu);
    if (data > DLC_LIMIT) {
        snprintf(msg, cap, "Höchstens %d Zusatzinhalte mit Daten können an sein (reine Freischaltungen zählen nicht)",
                 DLC_LIMIT);
        return -1;
    }
    if (lock_for_page(3000)) {
        snprintf(msg, cap, P4M_BUSY);
        return -1;
    }
    int rc = -1;
    if (find_root(tid, root, sizeof(root)))
        snprintf(msg, cap, "%s liegt auf keinem angeschlossenen Laufwerk", tid);
    else if (game_open(tid))
        snprintf(msg, cap, "Erst das Spiel beenden, bevor seine Zusatzinhalte geändert werden");
    else if (g_upd_tid[0] || g_dlc_tid[0])
        snprintf(msg, cap, "Gerade läuft schon eine Änderung, bitte gleich nochmal versuchen");
    else {
        free(g_dlc_on);
        if (!(g_dlc_on = strdup(on)))
            snprintf(msg, cap, "kein Speicher mehr frei");
        else {
            snprintf(g_dlc_tid, sizeof(g_dlc_tid), "%s", tid);
            snprintf(msg, cap, "Zusatzinhalte von %s werden geändert: das Spiel wird damit neu hinzugefügt", tid);
            rc = 0;
        }
    }
    pthread_mutex_unlock(&g_mu);
    return rc;
}

/* The update chosen in the panel becomes patch.pkg; the one in use is kept aside. Both
 * keep their original names for "Move pkgs back" (PS4Mount 0.7.0). */
static void apply_update_choice(const char *tid, const char *rel) {
    char root[32], game[PATH_MAX], from[PATH_MAX + 64], cur[PATH_MAX + 16], aside[64], old[PATH_MAX + 64];
    char was_cur[PATH_MAX], was_new[PATH_MAX];
    if (find_root(tid, root, sizeof(root)) || game_open(tid))
        return;
    char wanted[64];
    snprintf(wanted, sizeof(wanted), STATE_DIR "/%s.upd", tid);
    if (!strncmp(rel, "version/", 8)) {
        /* nothing on the drive changes: the next scan uses it and adds the game again (PS4Mount 0.8.0) */
        write_file(wanted, rel + 8, strlen(rel + 8), 0666);
        printf("[panel] %s: update %s chosen\n", tid, rel + 8);
        notify("%s: Update gewechselt, das Spiel wird neu hinzugefügt", tid);
        return;
    }
    unlink(wanted);
    snprintf(game, sizeof(game), "%s/ps4/%s", root, tid);
    snprintf(from, sizeof(from), "%s/%s", game, rel);
    snprintf(cur, sizeof(cur), "%s/patch.pkg", game);
    if (!exists(from) || aside_name(game, aside, sizeof(aside)))
        return;
    snprintf(old, sizeof(old), "%s/%s", game, aside);
    int had = exists(cur), have_cur = !p4m_origin_find(game, "patch.pkg", was_cur, sizeof(was_cur)),
        have_new = !p4m_origin_find(game, rel, was_new, sizeof(was_new));
    if (had && rename(cur, old)) {
        notify("Update von %s ließ sich nicht wechseln: %s", tid, strerror(errno));
        return;
    }
    if (rename(from, cur)) {
        notify("Update von %s ließ sich nicht wechseln: %s", tid, strerror(errno));
        if (had)
            rename(old, cur);
        return;
    }
    if (had && have_cur)
        p4m_origin_add(game, aside, was_cur);
    /* without a record, the last one for patch.pkg would name the update kept aside */
    p4m_origin_add(game, "patch.pkg", have_new ? was_new : rel + 9);
    printf("[panel] %s: update %s now in use, %s kept as %s\n", tid, rel, had ? "patch.pkg" : "none", aside);
    notify("%s: Update gewechselt, das Spiel wird neu hinzugefügt", tid);
}

/* The add-ons not in on are turned off (written to <TID>.dlcoff) (PS4Mount 0.7.0). */
static void apply_dlc_choice(const char *tid, const char *on) {
    char root[32], path[64];
    title_src_t t;
    if (find_root(tid, root, sizeof(root)) || game_open(tid) || src_open(&t, root, tid))
        return;
    char *list = malloc(strlen(on) + 3);
    buf_t off = {0};
    if (list) {
        snprintf(list, strlen(on) + 3, "\n%s\n", on);
        for (char *c = list; *c; c++)
            if (*c == ',')
                *c = '\n';
        for (int i = 0; i < t.ndlc_all; i++)
            if (!dlc_listed(list, t.dlc[i].pkg.content_id))
                p4m_buf_printf(&off, "%s\n", t.dlc[i].pkg.content_id);
            else if (i >= t.ndlc)
                p4m_acfail_clear(STATE_DIR, t.dlc[i].pkg.content_id); /* turned on again: tried anew */
        snprintf(path, sizeof(path), STATE_DIR "/%s.dlcoff", tid);
        write_file(path, off.data ? (const char *)off.data : "", off.len, 0666);
        printf("[panel] %s: add-ons changed, %zu bytes of turned-off ids\n", tid, off.len);
        notify("%s: Zusatzinhalte geändert, das Spiel wird neu hinzugefügt", tid);
    }
    free(list);
    p4m_buf_free(&off);
    src_close(&t);
}

void ps4m_games_json(buf_t *out) {
    p4m_buf_printf(out, "{\"version\":");
    json_str(out, VERSION);
    p4m_buf_printf(out, ",\"games\":[");
    int first = 1;
    for (int i = 0; i < 10; i++) {
        char root[32];
        if (i < 8)
            snprintf(root, sizeof(root), "/mnt/usb%d", i);
        else
            snprintf(root, sizeof(root), "/mnt/ext%d", i - 8);
        if (ps5tm_usbeject_settling(root))   /* (app) the page asks every 5 s: not a drive that is being ejected */
            continue;
        if (!is_mountpoint(root))
            continue;
        static char tids[MAX_TITLES][10];
        int over, found = title_list(root, tids, MAX_TITLES, &over);
        for (int k = 0; k < found; k++) {
            title_src_t t;
            if (src_open(&t, root, tids[k]))
                continue;
            const char *tid = tids[k], *state, *mount = "";
            char target[64], from[PATH_MAX];
            snprintf(target, sizeof(target), "/user/app/%s", tid);
            int mounted = mounted_from(target, from, sizeof(from));
            if (mounted) {
                struct statfs sf;
                statfs(target, &sf);
                mount = sf.f_flags & MNT_RDONLY ? "ro" : "rw";
            }
            managed_t *m = managed_by(tid, NULL);
            if (installed_internally(tid))
                state = "internal";
            else if (served_elsewhere(&t))
                state = "duplicate";
            else if (removed(tid))
                state = "removed";
            else if (m && m->running)
                state = "running";
            else if (mounted && p4m_db_is_registered(tid))
                state = g_cfg.dlc_copy && ac_game_waiting(&t) ? "addons" : "ready";
            else
                state = "pending";
            p4m_buf_printf(out, "%s{\"title_id\":\"%s\",\"name\":", first ? "" : ",", tid);
            json_str(out, t.name);
            p4m_buf_printf(out, ",\"version\":");
            json_str(out, t.ver);
            p4m_buf_printf(out, ",\"has_patch\":%s,\"size\":%llu,\"state\":\"%s\",\"mount\":\"%s\",\"source\":",
                       t.has_patch ? "true" : "false",
                       (unsigned long long)(t.app.pkg_size + (t.has_patch ? t.patch.pkg_size : 0)), state, mount);
            /* the folder the game pkg is read from, not the game's state folder */
            char where[PATH_MAX + 16];
            snprintf(where, sizeof(where), "%s", t.app_path[0] ? t.app_path : t.dir);
            char *slash = t.app_path[0] ? strrchr(where, '/') : NULL;
            if (slash && slash != where)
                *slash = 0;
            json_str(out, where);
            int usable[32], nu = p4m_pidx_updates(index_of(root), tid, usable, 32);
            p4m_buf_printf(out, ",\"dlc\":%d,\"dlc_total\":%d,\"updates\":%d,\"update_issue\":", t.ndlc, t.ndlc_all,
                       (nu > t.has_patch ? nu : t.has_patch) + count_aside(t.dir));
            json_str(out, t.update_issue);
            p4m_buf_printf(out, "}");
            first = 0;
            src_close(&t);
        }
    }
    /* (app) the pkgs the scan left where they are: path, the drive (/mnt/usb0), title ID and name when the header has
       them, and why (skip_note) */
    p4m_buf_printf(out, "],\"skipped\":[");
    pthread_mutex_lock(&g_skip_mu);
    first = 1;
    for (int i = 0; i < g_nskipped;) {
        const skipped_t *s = &g_skipped[i];
        /* (app) no stat on a drive that is being ejected: the entry is shown as it was (review 08.12.2026, K-6) */
        if (!ps5tm_usbeject_settling(s->path) && !exists(s->path)) {
            g_skipped[i] = g_skipped[--g_nskipped];
            continue;
        }
        const char *slash = strncmp(s->path, "/mnt/", 5) ? NULL : strchr(s->path + 5, '/');
        int ml = slash ? (int)(slash - s->path) : 0;
        p4m_buf_printf(out, "%s{\"path\":", first ? "" : ",");
        json_str(out, s->path);
        p4m_buf_printf(out, ",\"mount\":\"%.*s\",\"title_id\":", ml, s->path);
        json_str(out, s->tid);
        p4m_buf_printf(out, ",\"name\":");
        json_str(out, s->name);
        p4m_buf_printf(out, ",\"why\":\"%s\"}", s->why);
        first = 0;
        i++;
    }
    pthread_mutex_unlock(&g_skip_mu);
    p4m_buf_printf(out, "]}");
}

int ps4m_icon(const char *tid, buf_t *out) {
    char p[PATH_MAX], root[32];
    snprintf(p, sizeof(p), "/user/appmeta/%s/icon0.png", tid);
    int fd = open(p, O_RDONLY);
    if (fd >= 0) {
        char tmp[65536];
        ssize_t n;
        while ((n = read(fd, tmp, sizeof(tmp))) > 0)
            p4m_buf_put(out, tmp, (size_t)n);
        close(fd);
        return out->len ? 0 : -1;
    }
    if (find_root(tid, root, sizeof(root)))
        return -1;
    char la[PATH_MAX], lp[PATH_MAX], patch[PATH_MAX];
    snprintf(la, sizeof(la), "%s/ps4/%s/app.pkg", root, tid);
    snprintf(lp, sizeof(lp), "%s/ps4/%s/patch.pkg", root, tid);
    p4m_pidx_resolve(index_of(root), NULL, tid, la, lp, p, patch, sizeof(p));
    pkg_t pkg;
    if (p4m_pkg_open(&pkg, p))
        return -1;
    size_t len;
    uint8_t *png = p4m_pkg_entry(&pkg, 0x1200, &len);
    p4m_pkg_close(&pkg);
    if (!png)
        return -1;
    p4m_buf_put(out, png, len);
    free(png);
    return 0;
}

int ps4m_add(const char *tid, char *msg, size_t cap) {
    char rm[64], root[32];
    if (find_root(tid, root, sizeof(root))) {
        snprintf(msg, cap, "%s liegt auf keinem angeschlossenen USB-Laufwerk", tid);
        return -1;
    }
    snprintf(rm, sizeof(rm), STATE_DIR "/%s.removed", tid);
    unlink(rm);
    clear_removed_dlc();
    g_next_scan = 0;
    snprintf(msg, cap, "%s wird zur Bibliothek hinzugefügt", tid);
    return 0;
}

/* sceAppInstUtilAppUnInstall in its own thread, waited for at most UNINSTALL_WAIT seconds:
 * a call that never returns (as InstallAll did after rest mode) must not freeze PS4Mount.
 * The wait does not serve the panel (this also runs from a panel request). */
#define UNINSTALL_WAIT 60

static volatile int g_uninstall_busy, g_uninstall_rc;
static volatile int g_uninstall_unreported;  /* (app) the last call timed out: its result, once there, belongs to the next call for that title */
static char g_uninstall_tid[10];

/* (app) The result of a timed-out uninstall of tid is no longer to be handed over: the title is gone from the library, or it was taken in again
   (review of 23.11.2026: kept, it answered the next delete of the game after it was added again, and the system uninstall never ran). */
static void uninstall_forget(const char *tid) {
    if (g_uninstall_unreported && !strcmp(g_uninstall_tid, tid))
        g_uninstall_unreported = 0;
}

static void *uninstall_thread(void *arg) {
    (void)arg;
    g_uninstall_rc = sceAppInstUtilAppUnInstall ? sceAppInstUtilAppUnInstall(g_uninstall_tid) : -1; /* (app) weak */
    g_uninstall_busy = 0;
    return NULL;
}

/* 0 or the system error; -2 while an earlier call is still running or this one timed out. */
static int uninstall_title(const char *tid) {
    if (g_uninstall_busy) {
        printf("[remove] %s: an earlier uninstall (%s) is still running\n", tid, g_uninstall_tid);
        return -2;
    }
    /* (app) The game delete asks again after a time-out: the uninstall it started may have finished meanwhile, and the library may not
       show it yet. A second uninstall would then fail for a game that is gone (review of 22.11.2026): hand over the first one's result. */
    if (g_uninstall_unreported && !strcmp(g_uninstall_tid, tid)) {
        g_uninstall_unreported = 0;
        printf("[remove] %s: the earlier uninstall ended with 0x%08x\n", tid, (unsigned)g_uninstall_rc);
        return g_uninstall_rc;
    }
    g_uninstall_unreported = 0;
    snprintf(g_uninstall_tid, sizeof(g_uninstall_tid), "%s", tid);
    g_uninstall_busy = 1;
    pthread_t th;
    if (pthread_create(&th, NULL, uninstall_thread, NULL)) {
        /* (app) not called here instead: it would run without a time limit while g_mu is held, and one that never returned would hold PS4Mount and every
           eject for good (review of 23.11.2026; install_all_start gives up the same way) */
        g_uninstall_busy = 0;
        printf("[remove] %s: no thread for the uninstall\n", tid);
        return -1;
    }
    pthread_detach(th);
    for (int i = 0; i < UNINSTALL_WAIT * 10 && g_uninstall_busy; i++)
        usleep(100000);
    if (g_uninstall_busy) {
        printf("[remove] %s: uninstall did not return within %d s\n", tid, UNINSTALL_WAIT);
        g_uninstall_unreported = 1;
        return -2;
    }
    return g_uninstall_rc;
}

/* (app) Whether the app pkg the game's hold folder links to is still there (stat follows the link). */
static int app_pkg_left(const char *tid) {
    char hold[PATH_MAX], link[PATH_MAX + 16];
    struct stat st;
    hold_path(hold, sizeof(hold), "app", tid);
    snprintf(link, sizeof(link), "%s/app.pkg", hold);
    return stat(link, &st) == 0 && S_ISREG(st.st_mode);
}

static int remove_title(const char *tid, char *msg, size_t cap, int *pkg_left_out);

int ps4m_remove(const char *tid, char *msg, size_t cap) {
    return remove_title(tid, msg, cap, NULL) ? -1 : 0;   /* (app) the page and the module know only "done" or "not" */
}

static int remove_title(const char *tid, char *msg, size_t cap, int *pkg_left_out) {
    managed_t *m = managed_by(tid, NULL);
    /* (app) looked at before the unmount: whether the pkg is still on the drive (22.11.2026: after its pkgs were deleted, the message said the pkg stays) */
    const int pkg_left = app_pkg_left(tid);
    if (pkg_left_out)
        *pkg_left_out = pkg_left;
    if (installed_internally(tid)) { /* (app) a game installed on the console is not PS4Mount's to remove */
        printf("[web] remove %s refused: installed on the console\n", tid);
        snprintf(msg, cap, "%s ist fest auf der Konsole installiert; PS4Mount entfernt es nicht", tid);
        return -1;
    }
    if ((m && m->running) || title_running(tid)) {
        printf("[web] remove %s refused: game running\n", tid);
        snprintf(msg, cap, "Bitte das Spiel erst beenden, bevor es entfernt wird");
        return -1;
    }
    if (m)
        unmount_title(tid, m->dlc_tids, m->ndlc_tids);
    else {
        unmount_title(tid, NULL, 0);
        /* (app) Not in this run's list (the module is off, or the pkgs are gone, and the game delete found it by the mount table): the
           add-on titles mount_paths recorded for it, and the game's own title ID (the usual case, also for mounts from before the
           record). Unmounted when PS4Mount's hold folder is mounted there and no other mounted game lists the same add-on title, so no
           add-on mount outlives the uninstall (review of 22.11.2026). */
        char dtids[MAX_DLC_TIDS + 1][10];
        int nd = addcont_record_read(tid, dtids, MAX_DLC_TIDS);
        snprintf(dtids[nd++], 10, "%s", tid);
        for (int i = 0; i < nd; i++) {
            char ac[64], from[PATH_MAX];
            snprintf(ac, sizeof(ac), "/user/addcont/%s", dtids[i]);
            if (mounted_from(ac, from, sizeof(from)) && !strncmp(from, HOLD_DIR "/addcont/", strlen(HOLD_DIR "/addcont/")) &&
                !addcont_shared(dtids[i], tid))
                unmount_all_layers(ac, 1);
        }
    }
    char a[64], b[64];
    snprintf(a, sizeof(a), "/user/app/%s", tid);
    snprintf(b, sizeof(b), "/user/patch/%s", tid);
    if (mounted_from(a, NULL, 0) || mounted_from(b, NULL, 0)) {
        /* never let the system uninstall run while the USB folder is reachable */
        snprintf(msg, cap, "%s ließ sich nicht aushängen; es wurde nichts entfernt", tid);
        return -1;
    }
    char path[64];
    snprintf(path, sizeof(path), STATE_DIR "/%s.removed", tid);
    write_file(path, tid, strlen(tid), 0666);
    snprintf(path, sizeof(path), STATE_DIR "/%s.src", tid);
    unlink(path);
    snprintf(path, sizeof(path), STATE_DIR "/%s.addcont", tid);
    unlink(path);
    const int registered = p4m_db_is_registered(tid);
    /* (app) Gone from the library: whatever an earlier, timed-out uninstall of this title left to hand over is settled. Kept, it would
       answer for the next delete of the same game after it was added again, and the system uninstall would never run (review of
       23.11.2026). */
    if (!registered)
        uninstall_forget(tid);
    int rc = registered ? uninstall_title(tid) : 0;
    if (m)
        m->used = 0;
    if (!rc)
        ac_drop_game(tid);
    if (rc && rc != -2) {
        /* (app) the console kept the title in its library: it is not "removed", else it would stay unmounted with a tile that does not
           start, and no scan would mount it again (review 08.12.2026, K-9). -2 (still being uninstalled) keeps the mark. */
        snprintf(path, sizeof(path), STATE_DIR "/%s.removed", tid);
        unlink(path);
        g_next_scan = 0;
    }
    printf("[web] remove %s: uninstall=0x%08x\n", tid, rc);
    if (rc == -2)
        snprintf(msg, cap, "Die Konsole hat %s noch nicht fertig entfernt; bitte gleich noch einmal versuchen", tid);
    else
        snprintf(msg, cap, rc ? "%s ließ sich nicht entfernen (0x%08x)"
                           : pkg_left ? "%s ist aus der Bibliothek entfernt. Die PKG bleibt auf dem USB-Laufwerk."
                                      : "%s ist aus der Bibliothek entfernt.",
                 tid, rc);
    /* (app) -3: the system uninstall is still running (or an earlier one is): everything else is done, a second call only asks again */
    return rc == -2 ? -3 : rc ? -1 : 0;
}

/* Removes a game refused with "system file disagree" from the library and adds it again. */
static void readd_title(const char *tid) {
    char msg[256], name[128];
    managed_t *m = managed_by(tid, NULL);
    snprintf(name, sizeof(name), "%s", m ? m->name : tid);
    if (g_nreadd_done < MAX_TITLES)
        snprintf(g_readd_done[g_nreadd_done++], 10, "%s", tid);
    pump_events(5000); /* let the system finish the refused launch */
    notify("%s startete nicht (Systemdatei passt nicht): Das Spiel wird neu in die Bibliothek aufgenommen", name);
    int rc = ps4m_remove(tid, msg, sizeof(msg));
    printf("[reg] %s: removed to add it again: %s\n", tid, msg);
    if (!rc)
        wait_db_quiet(3, 30);
    ps4m_add(tid, msg, sizeof(msg));
}

/* --- moving pkgs back where they came from --- */

static void clean_name(char *s) {
    for (; *s; s++)
        if (strchr("\\/:*?\"<>|", *s) || (unsigned char)*s < 0x20) /* (app) '/' too */
            *s = '_';
}

/* Moves <game_dir>/<rel> to its recorded original path (or fallback, relative to the
 * drive root, for pkgs moved before origins were recorded). 1 moved, 0 nothing there,
 * -1 failed. */
/* (app) A recorded origin from origin.txt on the drive: relative, no "..", no empty part, so the pkg stays on its drive. */
static int origin_path_ok(const char *p) {
    if (!p[0] || p[0] == '/' || strstr(p, "//") || strchr(p, '\\'))
        return 0;
    for (const char *c = p; *c; c = strchr(c, '/') ? strchr(c, '/') + 1 : c + strlen(c))
        if (!strncmp(c, "..", 2) && (c[2] == '/' || !c[2]))
            return 0;
    return 1;
}

static int restore_pkg(const char *root, const char *game_dir, const char *rel, const char *fallback) {
    char src[PATH_MAX], orig[PATH_MAX], dst[PATH_MAX], dir[PATH_MAX];
    snprintf(src, sizeof(src), "%s/%s", game_dir, rel);
    struct stat st;
    if (stat(src, &st))
        return 0;
    if (p4m_origin_find(game_dir, rel, orig, sizeof(orig)) || !origin_path_ok(orig)) {
        snprintf(orig, sizeof(orig), "%s", fallback);
        clean_name(orig);
    }
    snprintf(dir, sizeof(dir), "%s/%s", root, orig);
    char *slash = strrchr(dir, '/');
    if (slash && slash > dir + strlen(root))
        *slash = 0, mkdirs(dir, 0777); /* the original folder may be gone */
    if (p4m_origin_free_path(root, orig, dst, sizeof(dst)) || rename(src, dst)) {
        printf("[restore] %s: %s\n", src, strerror(errno));
        return -1;
    }
    printf("[restore] %s -> %s\n", src, dst);
    return 1;
}

static void unlink_in(const char *dir, const char *const *names) {
    char p[PATH_MAX];
    for (; *names; names++) {
        snprintf(p, sizeof(p), "%s/%s", dir, *names);
        unlink(p);
    }
}

/* Moves every pkg of one game folder back and removes what PS4Mount created for it.
 * Folders are only removed when empty, so nothing else is ever deleted. */
static void restore_files(const char *root, const char *tid, const char *name, int *moved, int *failed) {
    static const char *const generated[] = {"app.json", "app.pbm", "app.pbm.backup", "app.xml", "patch.json",
                                            "patch.pbm", "patch.pbm.backup", "patch.xml", NULL};
    static const char *const ac_generated[] = {"ac.json", "ac.pbm", "ac.pbm.backup", NULL};
    char game[PATH_MAX], rel[PATH_MAX], fb[PATH_MAX], sub[PATH_MAX];
    snprintf(game, sizeof(game), "%s/ps4/%s", root, tid);
    int rc;
#define RESTORE(r, f)                                                                                                  \
    do {                                                                                                               \
        rc = restore_pkg(root, game, r, f);                                                                            \
        *moved += rc > 0;                                                                                              \
        *failed += rc < 0;                                                                                             \
    } while (0)
    snprintf(fb, sizeof(fb), "%s - %s - game.pkg", tid, name);
    RESTORE("app.pkg", fb);
    snprintf(fb, sizeof(fb), "%s - %s - update.pkg", tid, name);
    RESTORE("patch.pkg", fb);
    snprintf(sub, sizeof(sub), "%s/replaced", game);
    DIR *d = opendir(sub);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        snprintf(rel, sizeof(rel), "replaced/%s", e->d_name);
        snprintf(fb, sizeof(fb), "%s - %s - older update %s", tid, name, e->d_name);
        RESTORE(rel, fb);
    }
    if (d)
        closedir(d);
    rmdir(sub);
    snprintf(sub, sizeof(sub), "%s/addcont", game);
    d = opendir(sub);
    while (d && (e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        char tdir[PATH_MAX], hold[PATH_MAX];
        snprintf(tdir, sizeof(tdir), "%s/%s", sub, e->d_name);
        DIR *l = opendir(tdir);
        struct dirent *f;
        while (l && (f = readdir(l))) {
            if (f->d_name[0] == '.')
                continue;
            char ldir[PATH_MAX + 64];
            snprintf(ldir, sizeof(ldir), "%s/%s", tdir, f->d_name);
            snprintf(rel, sizeof(rel), "addcont/%s/%s/ac.pkg", e->d_name, f->d_name);
            snprintf(fb, sizeof(fb), "%s - %s - %s.pkg", e->d_name, name, f->d_name);
            RESTORE(rel, fb);
            unlink_in(ldir, ac_generated);
            rmdir(ldir);
            snprintf(hold, sizeof(hold), HOLD_DIR "/addcont/%s/%s", e->d_name, f->d_name);
            rm_tree(hold);
        }
        if (l)
            closedir(l);
        rmdir(tdir);
        snprintf(hold, sizeof(hold), HOLD_DIR "/addcont/%s", e->d_name);
        rmdir(hold); /* kept while other games still use add-ons of this title */
    }
    if (d)
        closedir(d);
#undef RESTORE
    rmdir(sub);
    unlink_in(game, generated); /* written next to the pkgs by versions before 0.3.2 */
    char marker[64];
    snprintf(marker, sizeof(marker), "%s/" ORIGIN_FILE, game);
    char probe[PATH_MAX];
    snprintf(probe, sizeof(probe), "%s/app.pkg", game);
    if (!exists(probe)) /* keep the record while a pkg could not be moved */
        unlink(marker);
    rmdir(game);
    snprintf(probe, sizeof(probe), HOLD_DIR "/app/%s", tid);
    rm_tree(probe);
    snprintf(probe, sizeof(probe), HOLD_DIR "/patch/%s", tid);
    rm_tree(probe);
}

/* Add-on title IDs of a game folder (its /user/addcont mounts). */
static int folder_dlc_tids(const char *game, char (*tids)[10], int max) {
    char sub[PATH_MAX];
    snprintf(sub, sizeof(sub), "%s/addcont", game);
    DIR *d = opendir(sub);
    int n = 0;
    struct dirent *e;
    while (d && n < max && (e = readdir(d)))
        if (strlen(e->d_name) == 9 && !strncmp(e->d_name, "CUSA", 4))
            snprintf(tids[n++], 10, "%s", e->d_name);
    if (d)
        closedir(d);
    return n;
}

/* Takes one game out of the library (through the system) and unmounts it. */
static int restore_unregister(const char *root, const char *tid) {
    char game[PATH_MAX], dtids[MAX_DLC_TIDS][10];
    managed_t *rm = managed_by(tid, NULL);
    if ((rm && rm->running) || title_running(tid)) { /* (app) checked before anything is unmounted */
        printf("[restore] %s kept: the game is running\n", tid);
        return -1;
    }
    snprintf(game, sizeof(game), "%s/ps4/%s", root, tid);
    int nd = folder_dlc_tids(game, dtids, MAX_DLC_TIDS);
    unmount_title(tid, dtids, nd);
    char msg[256];
    if (!installed_internally(tid) && ps4m_remove(tid, msg, sizeof(msg))) {
        printf("[restore] %s kept: %s\n", tid, msg);
        return -1;
    }
    return 0;
}

static void restore_clear_state(const char *tid) {
    char p[64];
    snprintf(p, sizeof(p), STATE_DIR "/%s.removed", tid);
    unlink(p);
    snprintf(p, sizeof(p), STATE_DIR "/%s.src", tid);
    unlink(p);
    snprintf(p, sizeof(p), STATE_DIR "/%s.addcont", tid);
    unlink(p);
    retry_clear(tid);
}

/* Requests from the panel, run by the main loop: some titles, or all of them. */
static char g_restore_tids[MAX_TITLES][10];
static int g_restore_n, g_restore_all;

/* --- closing the open game --- */

typedef struct {
    uint32_t app_id;
    uint64_t unknown1;
    char title_id[10];
    uint32_t app_type;
    char unknown2[0x36];
    char app_spare[160]; /* (app) room: the layout is not known for every firmware */
} app_info_t;

/* (app) weak, and no sceSystemServiceKillApp: games are closed the way "Spiel beenden" does it (procmgr.c, SIGKILL), which
   needs no service call that may be missing or unreliable on some firmware */
int sceKernelGetAppInfo(pid_t pid, app_info_t *info) __attribute__((weak));

/* Open games: processes named eboot.bin (PS4 and PS5 games alike). Fills up to max
 * app ids and title ids, returns how many are open. */
static int open_games(uint32_t *ids, char (*tids)[10], int max) {
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0}, n = 0;
    size_t len = 0;
    if (!sceKernelGetAppInfo)
        return -1; /* (app) unknown */
    if (sysctl(mib, 4, NULL, &len, NULL, 0) || !len)
        return -1; /* (app) unknown, not "none open" */
    len += len / 4; /* processes started meanwhile */
    uint8_t *buf = malloc(len);
    if (!buf || sysctl(mib, 4, buf, &len, NULL, 0)) {
        free(buf);
        return -1;
    }
    for (size_t off = 0; off + sizeof(struct kinfo_proc) <= len;) {
        struct kinfo_proc *ki = (struct kinfo_proc *)(buf + off);
        if (ki->ki_structsize < (int)sizeof(*ki) || (size_t)ki->ki_structsize > len - off)
            break;
        app_info_t info;
        memset(&info, 0, sizeof(info));
        if (!strcmp(ki->ki_comm, "eboot.bin") && !sceKernelGetAppInfo(ki->ki_pid, &info) && info.app_id &&
            (!strncmp(info.title_id, "CUSA", 4) || !strncmp(info.title_id, "PPSA", 4))) { /* (app) games only */
            if (n < max) {
                ids[n] = info.app_id;
                snprintf(tids[n], 10, "%.9s", info.title_id);
            }
            n++;
        }
        off += (size_t)ki->ki_structsize;
    }
    free(buf);
    return n;
}

/* Every pkg operation that takes games out of the library closes the open game first,
 * whichever it is: a game left open keeps reading pkgs that are being moved. 0 once no
 * game is open; -1 when one did not close within 30 seconds. why names the reason shown
 * in the notification (PS4Mount 0.7.0: also used to close a game before starting another). */
static int close_open_games(const char *why) {
    /* (app) A dump reads the running game: it is not closed then (kernel panic of 16.11.2026), and nothing waits 30 s for it to go. */
    if (ps5tm_dump_source_busy()) {
        notify("Ein Dump läuft und liest das Spiel; das Spiel wird nicht geschlossen");
        return -1;
    }
    uint32_t ids[8];
    char tids[8][10];
    int n = open_games(ids, tids, 8);
    if (n < 0) {
        printf("[restore] the list of processes could not be read\n");
        return -1; /* (app) do not move pkgs a game might still read */
    }
    if (!n)
        return 0;
    for (int i = 0; i < n && i < 8; i++) {
        managed_t *m = managed_by(tids[i], NULL);
        notify("%s wird geschlossen, %s", m ? m->name : tids[i], why);
        int rc = ps5tm_procmgr_close_game(tids[i], 5000); /* (app) SIGKILL, as "Spiel beenden" */
        printf("[close] %s (app 0x%08x): %d\n", tids[i], ids[i], rc);
    }
    char closing[8][10];
    int nc = n < 8 ? n : 8;
    memcpy(closing, tids, sizeof(closing[0]) * (size_t)nc);
    for (int s = 0; s < 30; s++) {
        pump_events(1000);
        int mounted = 0;
        for (int i = 0; i < nc; i++)
            mounted |= title_running(closing[i]);
        if (!open_games(ids, tids, 8) && !mounted) {
            /* its package images are released last: a game started before that cannot read its own files
               (0x80020060), measured on PS4Mount 0.7.0 */
            for (int w = 0; w < 20; w++) {
                int left = 0;
                for (int i = 0; i < nc; i++)
                    left += pfs_mounts(closing[i]);
                if (!left)
                    break;
                pump_events(1000);
            }
            pump_events(2000); /* let the system finish unmounting the game */
            for (int i = 0; i < MAX_TITLES; i++)
                g_managed[i].running = 0;
            return 0;
        }
    }
    return -1;
}

/* Folders of games on every connected drive (or only tid), with their name. */
typedef struct {
    char root[32], tid[10], name[128];
} restore_item_t;

/* only: n title ids to keep, or NULL for every game. */
static int restore_collect(char (*only)[10], int nonly, restore_item_t *items, int max) {
    int n = 0;
    for (int i = 0; i < 10 && n < max; i++) {
        char root[32], lib[PATH_MAX];
        if (i < 8)
            snprintf(root, sizeof(root), "/mnt/usb%d", i);
        else
            snprintf(root, sizeof(root), "/mnt/ext%d", i - 8);
        if (!is_mountpoint(root))
            continue;
        snprintf(lib, sizeof(lib), "%s/ps4", root);
        DIR *d = opendir(lib);
        struct dirent *e;
        while (d && n < max && (e = readdir(d))) {
            if (strlen(e->d_name) != 9 || strncmp(e->d_name, "CUSA", 4))
                continue;
            int wanted = !only;
            for (int k = 0; k < nonly && !wanted; k++)
                wanted = !strcmp(only[k], e->d_name);
            if (!wanted)
                continue;
            restore_item_t *it = &items[n++];
            snprintf(it->root, sizeof(it->root), "%s", root);
            snprintf(it->tid, sizeof(it->tid), "%s", e->d_name);
            snprintf(it->name, sizeof(it->name), "%s", e->d_name);
            char p[PATH_MAX];
            snprintf(p, sizeof(p), "%s/%s/app.pkg", lib, e->d_name);
            pkg_t pkg;
            sfo_t sfo;
            if (exists(p) && !p4m_pkg_open(&pkg, p)) {
                const sfo_item_t *t = read_sfo(&pkg, &sfo) ? NULL : p4m_sfo_get(&sfo, "TITLE");
                if (t) {
                    snprintf(it->name, sizeof(it->name), "%s", t->sval);
                    clean_name(it->name);
                }
                p4m_pkg_close(&pkg);
            }
        }
        if (d)
            closedir(d);
    }
    return n;
}

/* Moves the pkgs of the requested games (only, or all when NULL) back, in groups of the
 * restore setting: the games of a group leave the library one at a time, their pkgs are
 * moved, and the next group waits until the system databases are idle. */
static void run_restore(char (*only)[10], int nonly) {
    static restore_item_t items[MAX_TITLES];
    int n = restore_collect(only, nonly, items, MAX_TITLES), moved = 0, failed = 0, done = 0, kept = 0;
    if (!n) {
        notify("Keine PS4Mount-Spiele zum Zurückverschieben");
        return;
    }
    if (close_open_games("um die PKGs zurückzuverschieben")) {
        notify("Das laufende Spiel ließ sich nicht schließen; es wurden keine PKGs zurückverschoben");
        return;
    }
    int size = g_cfg.restore_batch;
    if (n == 1)
        notify("Die PKGs von %s werden zurückverschoben ...", items[0].name);
    else
        notify("Die PKGs von %d Spiel(en) werden an ihren alten Ort zurückverschoben, %d auf einmal ...", n, size);
    for (int i = 0; i < n; i += size) {
        if (i)
            wait_db_quiet(BATCH_QUIET, 120);
        int end = i + size < n ? i + size : n;
        for (int k = i; k < end; k++) {
            if (restore_unregister(items[k].root, items[k].tid)) {
                kept++;
                continue;
            }
            /* one removal at a time: the next waits until the system databases are idle */
            wait_db_quiet(3, 30);
            restore_files(items[k].root, items[k].tid, items[k].name, &moved, &failed);
            done++;
        }
    }
    /* the uninstall events arrive late and mark the games as removed: clear that, so a
     * game added again later is not taken for one removed on the console */
    pump_events(3000);
    for (int i = 0; i < n; i++)
        restore_clear_state(items[i].tid);
    clear_removed_dlc();
    g_next_scan = 0;
    if (n == 1 && done)
        notify("%s: %d PKG-Datei(en) zurückverschoben%s", items[0].name, moved,
               failed ? ", einige ließen sich nicht verschieben (siehe Protokoll)" : "");
    else if (n > 1)
        notify("%d PKG-Datei(en) von %d Spiel(en) zurückverschoben%s%s", moved, done,
               failed ? ", einige ließen sich nicht verschieben (siehe Protokoll)" : "",
               kept ? ", einige Spiele ließen sich nicht aus der Bibliothek nehmen (siehe Protokoll)" : "");
}

int ps4m_restore(const char *tids, char *msg, size_t cap) {
    if (g_restore_all || g_restore_n) {
        snprintf(msg, cap, "Es werden schon PKGs zurückverschoben; bitte warten, bis das fertig ist");
        return -1;
    }
    if (!tids) {
        g_restore_all = 1;
        snprintf(msg, cap, "Das laufende Spiel wird geschlossen, dann werden die PKGs aller Spiele an ihren alten Ort zurückverschoben");
        return 0;
    }
    int n = 0;
    for (const char *p = tids; *p;) {
        size_t len = strcspn(p, ",");
        char tid[10], root[32];
        if (len != 9 || strncmp(p, "CUSA", 4) || strspn(p + 4, "0123456789") < 5) {
            snprintf(msg, cap, "Ungültige Titel-ID: %.20s", p);
            return -1;
        }
        snprintf(tid, sizeof(tid), "%.9s", p);
        if (find_root(tid, root, sizeof(root))) {
            snprintf(msg, cap, "%s liegt auf keinem angeschlossenen Laufwerk", tid);
            return -1;
        }
        int dup = 0;
        for (int i = 0; i < n; i++)
            dup |= !strcmp(g_restore_tids[i], tid);
        if (!dup && n < MAX_TITLES)
            snprintf(g_restore_tids[n++], 10, "%s", tid);
        p += len;
        if (*p == ',')
            p++;
    }
    if (!n) {
        snprintf(msg, cap, "Keine Spiele ausgewählt");
        return -1;
    }
    g_restore_n = n;
    if (n == 1)
        snprintf(msg, cap, "Das laufende Spiel wird geschlossen, dann werden die PKGs von %s an ihren alten Ort zurückverschoben",
                 g_restore_tids[0]);
    else
        snprintf(msg, cap, "Das laufende Spiel wird geschlossen, dann werden die PKGs von %d Spielen zurückverschoben, %d auf einmal", n,
                 g_cfg.restore_batch);
    return 0;
}

/* --- settings --- */

/* A scan folder: relative to the drive, "" for the root. Folders inside ps4/ (where
 * PS4Mount keeps the games) and anything leaving the drive are refused. */
static int clean_scan_path(const char *in, char *out, size_t n, char *why, size_t wn) {
    while (*in == ' ' || *in == '/')
        in++;
    snprintf(out, n, "%s", in);
    size_t l = strlen(out);
    while (l && (out[l - 1] == ' ' || out[l - 1] == '/' || out[l - 1] == '\r'))
        out[--l] = 0;
    if (l >= 120) {
        snprintf(why, wn, "Ordnername zu lang: %.40s ...", out);
        return -1;
    }
    if (strchr(out, '\\') || strchr(out, ':') || strstr(out, "//")) {
        snprintf(why, wn, "Ungültiger Ordner: %s", out);
        return -1;
    }
    for (const char *c = out; *c; c = strchr(c, '/') ? strchr(c, '/') + 1 : c + strlen(c))
        if (!strncmp(c, "..", 2) && (c[2] == '/' || !c[2])) {
            snprintf(why, wn, "Ordner außerhalb des Laufwerks sind nicht erlaubt: %s", out);
            return -1;
        }
    if (!strncasecmp(out, "ps4", 3) && (!out[3] || out[3] == '/')) {
        snprintf(why, wn, "Der Ordner ps4 wird immer durchsucht und muss nicht eingetragen werden");
        return -1;
    }
    return 0;
}

/* 0 when the file is in place, -1 when it could not be written (audit 17.11.2026: a choice that is lost with a half-written file would come back as the
   old one: the file is written whole under another name and put in place, and the answer is looked at). Since 21.11.2026 PS4Mount is off from the start,
   so it is the "on" that this keeps across a restart of the app, as it kept the "off" before. */
static int config_save(void) {
    int rc = -1;
    buf_t b = {0};
    p4m_buf_printf(&b, "batch=%d\nbatch_size=%d\ndlc=%d\ndlc_copy=%d\nrestore_batch=%d\nenabled=%d\nfast_reg=%d\n", g_cfg.batch,
               g_cfg.batch_size, g_cfg.dlc, g_cfg.dlc_copy, g_cfg.restore_batch, g_enabled, g_cfg.fast_reg);
    for (int i = 0; i < g_cfg.npaths; i++)
        p4m_buf_printf(&b, "path=%s\n", g_cfg.paths[i]);
    if (b.failed) { /* (app) PS4Mount PR #18 */
        printf("[config] out of memory: settings not saved\n");
    } else if (write_file(CONFIG_PATH ".tmp", b.data, b.len, 0666) == 0 && rename(CONFIG_PATH ".tmp", CONFIG_PATH) == 0) {
        rc = 0;
    } else {
        printf("[config] settings not saved: %s\n", strerror(errno));
        unlink(CONFIG_PATH ".tmp");
    }
    p4m_buf_free(&b);
    return rc;
}

static void config_load(void) {
    FILE *f = fopen(CONFIG_PATH, "r");
    if (!f) {
        /* No file: a new installation, the defaults stand (PS4Mount off). Any other reason (the drive is unreadable): not on by guess - a choice that
           could not be read must not turn into "on". */
        if (errno != ENOENT) {
            printf("[config] settings unreadable (%s): PS4Mount stays off until it is switched on in the page\n", strerror(errno));
            g_enabled = 0;
        }
        return;
    }
    config_t c = g_cfg;
    c.npaths = 0;
    char line[256], why[160], path[128];
    int over = 0; /* folders past MAX_SCAN_PATHS (PS4Mount 0.7.3) */
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "batch=", 6))
            c.batch = atoi(line + 6) != 0;
        else if (!strncmp(line, "batch_size=", 11))
            c.batch_size = atoi(line + 11);
        else if (!strncmp(line, "dlc=", 4))
            c.dlc = atoi(line + 4) != 0;
        else if (!strncmp(line, "dlc_copy=", 9))
            c.dlc_copy = atoi(line + 9) != 0;
        else if (!strncmp(line, "enabled=", 8))
            g_enabled = atoi(line + 8) != 0;
        else if (!strncmp(line, "fast_reg=", 9))
            c.fast_reg = atoi(line + 9) != 0;
        else if (!strncmp(line, "restore_batch=", 14))
            c.restore_batch = atoi(line + 14);
        else if (!strncmp(line, "path=", 5) && !clean_scan_path(line + 5, path, sizeof(path), why, sizeof(why))) {
            if (c.npaths < MAX_SCAN_PATHS)
                snprintf(c.paths[c.npaths++], sizeof(c.paths[0]), "%s", path);
            else
                over++;
        }
    }
    if (ferror(f)) { /* a read that broke off half way: nothing of it is taken, and "off" must not turn into "on" by a line that was not read */
        printf("[config] settings unreadable (%s): PS4Mount stays off until it is switched on in the page\n", strerror(errno));
        fclose(f);
        g_enabled = 0;
        return;
    }
    fclose(f);
    if (c.batch_size < 1 || c.batch_size > 50)
        c.batch_size = 5;
    if (c.restore_batch < 1 || c.restore_batch > MAX_RESTORE_BATCH)
        c.restore_batch = 5;
    if (!c.npaths) { /* the root and the folder pkg (the app's addition: many people keep their pkgs there) */
        c.paths[0][0] = 0;
        snprintf(c.paths[1], sizeof(c.paths[1]), "pkg");
        c.npaths = 2;
    }
    g_cfg = c;
    printf("[config] batch=%d batch_size=%d dlc=%d restore_batch=%d fast_reg=%d folders=%d\n", g_cfg.batch, g_cfg.batch_size,
           g_cfg.dlc, g_cfg.restore_batch, g_cfg.fast_reg, g_cfg.npaths);
    if (over)
        notify("Einstellungen: %d Ordner ignoriert, PS4Mount durchsucht höchstens %d Ordner", over, MAX_SCAN_PATHS);
}

void ps4m_config_json(buf_t *out) {
    p4m_buf_printf(out,
               "{\"batch\":%s,\"batch_size\":%d,\"dlc\":%s,\"dlc_copy\":%s,\"restore_batch\":%d,\"max_restore_batch\":%d,"
               "\"fast_reg\":%s,\"paths\":[",
               g_cfg.batch ? "true" : "false", g_cfg.batch_size, g_cfg.dlc ? "true" : "false",
               g_cfg.dlc_copy ? "true" : "false", g_cfg.restore_batch, MAX_RESTORE_BATCH, g_cfg.fast_reg ? "true" : "false");
    for (int i = 0; i < g_cfg.npaths; i++) {
        char shown[130];
        snprintf(shown, sizeof(shown), "/%s", g_cfg.paths[i]);
        p4m_buf_printf(out, "%s", i ? "," : "");
        json_str(out, shown);
    }
    p4m_buf_printf(out, "]}");
}

static void url_decode(const char *in, size_t len, char *out, size_t n) {
    size_t o = 0;
    for (size_t i = 0; i < len && o + 1 < n; i++) {
        if (in[i] == '+')
            out[o++] = ' ';
        else if (in[i] == '%' && i + 2 < len) {
            char hex[3] = {in[i + 1], in[i + 2], 0};
            out[o++] = (char)strtol(hex, NULL, 16);
            i += 2;
        } else
            out[o++] = in[i];
    }
    out[o] = 0;
}

/* body: batch=0|1&batch_size=N&dlc=0|1&restore_batch=N&paths=<folders, one per line> (form
 * encoded); keys left out keep their value. */
int ps4m_config_set(const char *body, char *msg, size_t cap) {
    config_t c = g_cfg;
    char value[MAX_SCAN_PATHS * 128], why[160] = ""; /* the folder list is the longest value (PS4Mount 0.7.3) */
    for (const char *p = body; p && *p;) {
        const char *amp = strchr(p, '&'), *eq = strchr(p, '=');
        size_t len = amp ? (size_t)(amp - p) : strlen(p);
        if (eq && eq < p + len) {
            url_decode(eq + 1, (size_t)(p + len - eq - 1), value, sizeof(value));
            size_t k = (size_t)(eq - p);
            if (k == 5 && !strncmp(p, "batch", 5))
                c.batch = atoi(value) != 0;
            else if (k == 10 && !strncmp(p, "batch_size", 10))
                c.batch_size = atoi(value);
            else if (k == 3 && !strncmp(p, "dlc", 3))
                c.dlc = atoi(value) != 0;
            else if (k == 8 && !strncmp(p, "dlc_copy", 8))
                c.dlc_copy = atoi(value) != 0;
            else if (k == 8 && !strncmp(p, "fast_reg", 8))
                c.fast_reg = atoi(value) != 0;
            else if (k == 13 && !strncmp(p, "restore_batch", 13)) {
                char *end;
                long v = strtol(value, &end, 10);
                c.restore_batch = *value && !*end ? (int)v : 0;
            } else if (k == 5 && !strncmp(p, "paths", 5)) {
                c.npaths = 0;
                for (char *line = strtok(value, "\n"); line; line = strtok(NULL, "\n")) {
                    char path[128];
                    if (clean_scan_path(line, path, sizeof(path), why, sizeof(why))) {
                        snprintf(msg, cap, "Nicht gespeichert: %s", why);
                        return -1;
                    }
                    int dup = 0;
                    for (int i = 0; i < c.npaths; i++)
                        dup |= !strcmp(c.paths[i], path);
                    if (dup)
                        continue;
                    if (c.npaths == MAX_SCAN_PATHS) {
                        snprintf(msg, cap, "Nicht gespeichert: höchstens %d Ordner", MAX_SCAN_PATHS);
                        return -1;
                    }
                    snprintf(c.paths[c.npaths++], sizeof(c.paths[0]), "%s", path);
                }
            }
        }
        p = amp ? amp + 1 : NULL;
    }
    if (c.batch_size < 1 || c.batch_size > 50) {
        snprintf(msg, cap, "Nicht gespeichert: Spiele pro Gruppe müssen zwischen 1 und 50 liegen");
        return -1;
    }
    if (c.restore_batch < 1 || c.restore_batch > MAX_RESTORE_BATCH) {
        snprintf(msg, cap, "Nicht gespeichert: Spiele pro Gruppe beim Zurückverschieben müssen eine Zahl von 1 bis %d sein",
                 MAX_RESTORE_BATCH);
        return -1;
    }
    if (!c.npaths) {
        snprintf(msg, cap, "Nicht gespeichert: Mindestens ein Ordner nötig (/ ist die oberste Ebene des Laufwerks)");
        return -1;
    }
    if (g_cfg.dlc_copy && !c.dlc_copy)
        g_ac_revert = 1; /* back to mount mode: the copies are removed again (PS4Mount 0.7.0) */
    g_cfg = c;
    const int cfg_saved = config_save() == 0;
    printf("[config] saved: batch=%d batch_size=%d dlc=%d restore_batch=%d fast_reg=%d folders=%d\n", c.batch, c.batch_size, c.dlc,
           c.restore_batch, c.fast_reg, c.npaths);
    g_next_scan = 0;
    snprintf(msg, cap, cfg_saved ? "Einstellungen gespeichert" : "Die Einstellungen gelten jetzt, ließen sich aber nicht speichern: Nach einem Neustart der App sind sie wieder die alten");
    return 0;
}


/* --- the app's side: lock, klog, worker thread, calls from the page --- */

static volatile int g_alive;          /* the worker thread is running */
static int g_lock_sock = -1;          /* single-instance lock on port 9032 (as the stand-alone PS4Mount) */
static uint64_t g_klog_after;         /* the newest kernel-log line seen */

/* (app) The stand-alone PS4Mount (ps4mount.elf) must never run beside this module: both would register, mount and unmount the
   same games. The lock on 9032 alone is not enough: rest mode closes the sockets of payloads (the stand-alone one's lock too),
   and a payload may be named anything. So any of three signs counts (15.10.2026, wish of the user): its web panel answers on
   port 8770 (the app never listens there), the lock on 9032 is held while this module does not hold it, or a process is named
   like it. While one is seen, the module does not start but waits, and takes over by itself once the stand-alone one is gone. */
#define P4M_PANEL_PORT 8770
static char g_standalone_why[160];    /* why the module waits for the stand-alone one; "" when it does not (under g_mu) */
static volatile int g_sa_waiting;     /* the waiter thread runs */

/* 1 when something accepts a connection on 127.0.0.1:port within 300 ms */
static int port_answers(int port) {
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0)
        return 0;
    int fl = fcntl(s, F_GETFL, 0);
    if (fl >= 0)
        fcntl(s, F_SETFL, fl | O_NONBLOCK);
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int ok = 0;
    if (!connect(s, (struct sockaddr *)&a, sizeof(a))) {
        ok = 1;
    } else if (errno == EINPROGRESS) {
        fd_set w;
        FD_ZERO(&w);
        FD_SET(s, &w);
        struct timeval tv = {0, 300 * 1000};
        if (select(s + 1, NULL, &w, NULL, &tv) == 1) {
            int err = 0;
            socklen_t l = sizeof(err);
            ok = !getsockopt(s, SOL_SOCKET, SO_ERROR, &err, &l) && !err;
        }
    }
    close(s);
    return ok;
}

/* "ps4mount" in a process name, any case */
static int name_is_ps4mount(const char *name) {
    char low[sizeof(((ps5tm_process_t *)0)->name)];
    size_t i = 0;
    for (; name[i] && i + 1 < sizeof(low); i++)
        low[i] = (char)((name[i] >= 'A' && name[i] <= 'Z') ? name[i] + 32 : name[i]);
    low[i] = 0;
    return strstr(low, "ps4mount") != NULL;
}

/* 1, with the reason in why, when a stand-alone PS4Mount runs. mine: this module holds the lock on 9032 itself right now (then
   that lock says nothing). Never called with g_mu held: it may wait up to 0.6 s. */
static int standalone_seen(int mine, char *why, size_t n) {
    if (port_answers(P4M_PANEL_PORT)) {
        snprintf(why, n, "Sein Web-Panel antwortet auf Port 8770.");
        return 1;
    }
    if (!mine && port_answers(LOCK_PORT)) {
        snprintf(why, n, "Es hält die Sperre auf Port 9032.");
        return 1;
    }
    ps5tm_process_t procs[96];
    unsigned np = ps5tm_procmgr_list(procs, 96);
    for (unsigned i = 0; i < np; i++) {
        if (procs[i].is_self || !name_is_ps4mount(procs[i].name))
            continue;
        char shown[48];
        size_t k = 0;
        for (const char *c = procs[i].name; *c && k + 1 < sizeof(shown); c++)   /* for the page's JSON: no quotes, no control */
            shown[k++] = (*c == '"' || *c == '\\' || (unsigned char)*c < 0x20) ? '?' : *c;
        shown[k] = 0;
        snprintf(why, n, "Es läuft als Prozess „%s“ (PID %d).", shown, procs[i].pid);
        return 1;
    }
    return 0;
}

int ps4m_standalone_active(char *why, size_t n) {
    return standalone_seen(g_alive, why, n);
}

int ps4m_running(void) {
    return g_alive;
}

static void waiter_start(void);

void ps4m_rescan(void) {
    g_next_scan = 0;
    g_manual_scan = 1;
}

/* Titles listed in app.db, read at most once a second; a read that fails keeps the last list. */
static char (*g_ids)[12];
static int g_nids, g_read_ok;
static time_t g_ids_at;

#define P4M_MAX_IDS 2048

static int p4m_db_is_registered(const char *tid) {
    time_t now = time(NULL);
    if (now != g_ids_at) {                  /* (app) at most once a second, also after a failed read */
        g_ids_at = now;
        if (!g_ids)
            g_ids = malloc(sizeof(*g_ids) * P4M_MAX_IDS);
        if (g_ids) {
            int n = ps5tm_library_installed_ids(g_ids, P4M_MAX_IDS);
            if (n >= 0) {
                g_nids = n < P4M_MAX_IDS ? n : P4M_MAX_IDS;
                g_read_ok = 1;
            }
        }
    }
    /* (app) never read: "unknown" counts as registered, so that nothing is registered again with InstallAll (which would
       also take along whatever else waits under /user/app) while the database cannot be read */
    if (!g_read_ok || !g_ids)
        return 1;
    for (int i = 0; i < g_nids; i++)
        if (!strcmp(g_ids[i], tid))
            return 1;
    return 0;
}

static int instance_lock(void) {
    int s = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(LOCK_PORT);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (s < 0 || bind(s, (struct sockaddr *)&a, sizeof(a)) || listen(s, 1)) {
        if (s >= 0)
            close(s);
        return -1;
    }
    return s;
}

/* Rest mode closes the network sockets of payloads: a lock that stopped listening is found here and opened again. */
static int still_listening(int s) {
    int on = 0;
    socklen_t n = sizeof(on);
    return s >= 0 && !getsockopt(s, SOL_SOCKET, SO_ACCEPTCONN, &on, &n) && on;
}

/* The kernel-log lines since the last look, handled with the lock held. */
static void klog_poll(void) {
    static ps5tm_klog_line_t lines[64];
    for (int round = 0; round < 8; round++) {
        uint64_t newest = 0;
        int more = 0, lost = 0;
        pthread_mutex_unlock(&g_mu);
        unsigned n = ps5tm_klog_fetch(g_klog_after, 64, lines, &newest, &more, &lost);
        pthread_mutex_lock(&g_mu);
        for (unsigned i = 0; i < n; i++) {
            g_klog_after = lines[i].seq;
            if (!lines[i].marker)
                handle_klog_line(lines[i].text);
        }
        if (!n || !more)
            break;
    }
}

/* Waits ms milliseconds and follows the kernel log meanwhile; the lock is free while waiting. */
static void pump_events(int ms) {
    pthread_mutex_unlock(&g_mu);
    for (int waited = 0; waited < ms; waited += 250) {
        usleep(250 * 1000);
        pthread_mutex_lock(&g_mu);
        klog_poll();
        pthread_mutex_unlock(&g_mu);
    }
    pthread_mutex_lock(&g_mu);
}

static void *ps4m_worker(void *arg) {
    (void)arg;
    /* (app) Initialize can block for good while the installer service is not up: on a thread of its own, at most 10 s
       (tile.c), and before the lock is taken, so that the page never waits behind it */
    int irc = ps5tm_appinst_init();
    pthread_mutex_lock(&g_mu);
    if (irc)
        printf("[main] sceAppInstUtilInitialize: 0x%08x%s\n", (unsigned)irc, irc == -0xDEAD ? " (timed out)" : irc == -0xBADD ? " (missing on this firmware)" : "");
    if (!sceAppInstUtilAppInstallAll || !sceAppInstUtilAppUnInstall)
        printf("[main] AppInstallAll/AppUnInstall missing on this firmware: games are only added one at a time, if at all\n");
    mkdirs(STATE_DIR, 0777);
    check_firmware();   /* since 0.4.4: InstallAll from 6.00 on, below that one title at a time, or none */
    if (g_reg_mode == REG_ALL && !sceAppInstUtilAppInstallAll) /* (app) the call is weak: missing, the next way or none */
        g_reg_mode = g_title_dir ? REG_TITLEDIR : REG_NONE;
    {
        /* start at the end of the log: what happened before is not ours */
        static ps5tm_klog_line_t one[1];
        uint64_t newest = 0;
        int more = 0, lost = 0;
        ps5tm_klog_fetch(0, 1, one, &newest, &more, &lost);
        g_klog_after = newest;
    }
    if (user_app_masked())   /* 0.6.0: an earlier run ended while /user/app showed only the new games (after the klog anchor: waiting polls it) */
        unmask_leftover();
    g_stop = 0;
    g_next_scan = 0;
    unlink(STATE_DIR "/stop");
    if (g_reg_mode == REG_ALL)
        notify("PS4Mount läuft in PS5 Cooling & System Center");
    else if (g_reg_mode == REG_TITLEDIR)
        notify("PS4Mount läuft (Firmware %s: Spiele werden einzeln hinzugefügt)", g_fw_text);
    else
        notify("PS4Mount: Firmware %s wird noch nicht unterstützt. Zum Schutz der Systemdatenbank werden keine Spiele hinzugefügt.", g_fw_text);
    printf("[main] worker started\n");
    int give_way = 0, seen = 0;
    while (!g_stop && g_enabled) {
        g_pass = 1;
        if (exists(STATE_DIR "/stop")) {
            unlink(STATE_DIR "/stop");
            break;
        }
        if (!still_listening(g_lock_sock)) {
            if (g_lock_sock >= 0)
                close(g_lock_sock);
            if ((g_lock_sock = instance_lock()) < 0) {
                /* (app) someone else took the lock (after rest mode): the stand-alone PS4Mount; this module gives way and waits
                   (until 15.10.2026 it switched itself off for the session) */
                snprintf(g_standalone_why, sizeof(g_standalone_why), "Es hält die Sperre auf Port 9032.");
                give_way = 1;
                break;
            }
            printf("[main] instance lock opened again\n");
        }
        /* (app) once per scan: a stand-alone PS4Mount that got going beside this module (both locks were gone after rest mode)
           makes this one give way; seen twice in a row, so that a stand-alone one that only tried to start and quit at once
           because of our lock does not count */
        if (time(NULL) >= g_next_scan && !g_deleting) {
            char why[160];
            pthread_mutex_unlock(&g_mu);
            int sa = standalone_seen(1, why, sizeof(why));
            pthread_mutex_lock(&g_mu);
            seen = sa ? seen + 1 : 0;
            if (seen >= 2) {
                snprintf(g_standalone_why, sizeof(g_standalone_why), "%s", why);
                give_way = 1;
                break;
            }
        }
        if (g_deleting && g_deleting_close_at && time(NULL) >= g_deleting_close_at)
            end_delete_window();
        if (g_deleting && time(NULL) - g_deleting_since > 600)
            end_delete_window(); /* the line of the screen change was missed */
        /* 0.5.0: moving pkgs back (asked by the page) and adding a title again after the system took it out */
        /* (app) what the person asked for on the drives (put the pkgs back, choose an update or add-ons, add a game again) waits while a drive is being ejected
           and for 30 s after it (the flags stay set): none of it starts under the eject (22.11.2026) */
        if ((g_restore_n || g_restore_all) && !ps5tm_usbeject_active()) {
            run_restore(g_restore_all ? NULL : g_restore_tids, g_restore_n);
            g_restore_n = 0;
            g_restore_all = 0;
            continue;
        }
        if ((g_upd_tid[0] || g_dlc_tid[0]) && !g_deleting && !ps5tm_usbeject_active()) {
            if (g_upd_tid[0])
                apply_update_choice(g_upd_tid, g_upd_rel);
            if (g_dlc_tid[0])
                apply_dlc_choice(g_dlc_tid, g_dlc_on ? g_dlc_on : "");
            g_upd_tid[0] = g_dlc_tid[0] = 0;
            g_next_scan = 0;
            continue;
        }
        if (g_readd_tid[0] && !g_deleting && !ps5tm_usbeject_active()) {
            char tid[10];
            snprintf(tid, sizeof(tid), "%s", g_readd_tid);
            g_readd_tid[0] = 0;
            readd_title(tid);
            g_next_scan = 0; /* its add-on copies start now, not at the next scan (PS4Mount 0.7.0) */
            continue;
        }
        /* (app) no scan while a drive is being ejected or settles: a registration on another drive ends in InstallAll, and that reads the pkgs of every
           title through the hold links, those on the drive being cut off too (review of 23.11.2026). The scan waits; g_next_scan stays due. */
        if (time(NULL) >= g_next_scan && !g_deleting && !ps5tm_usbeject_active()) {
            if (g_reg_mode != REG_NONE)
                scan_all();
            else if (g_manual_scan)
                notify("Firmware %s wird noch nicht unterstützt: Es werden keine Spiele hinzugefügt", g_fw_text);
            g_manual_scan = 0;
            g_next_scan = time(NULL) + (g_scan_again ? 0 : SCAN_SECONDS);
            g_scan_again = 0;
        }
        ac_poll();
        ac_tasks(g_deleting);
        g_pass = 0;             /* between two rounds: an eject may go through (ps4m_wait_drive_free) */
        pump_events(1000);
    }
    g_pass = 0;
    if (give_way) {
        notify("PS4Mount der App hält an: Das eigenständige PS4Mount läuft. Danach übernimmt die App wieder.");
        printf("[main] the stand-alone PS4Mount runs (%s): this module gives way\n", g_standalone_why);
    } else {
        notify("PS4Mount wurde beendet");
    }
    printf("[main] worker stopped\n");
    g_upd_tid[0] = g_dlc_tid[0] = 0; /* (app) a choice nobody carried out does not wait for the next start (core audit 01.12.2026) */
    if (g_lock_sock >= 0) {
        close(g_lock_sock);
        g_lock_sock = -1;
    }
    g_alive = 0;
    pthread_mutex_unlock(&g_mu);
    if (give_way)
        waiter_start();
    return NULL;
}

/* The page never waits long for the lock: the worker may hold it for a minute (an uninstall that does not answer, a group of
   registrations), and requests that pile up behind it would fill every connection of the web server (review 15.10.2026).
   0 when it is taken within ms. */
static int lock_for_page(int ms) {
    for (int waited = 0;; waited += 50) {
        if (!pthread_mutex_trylock(&g_mu))
            return 0;
        if (waited >= ms)
            return -1;
        usleep(50 * 1000);
    }
}

/* (app) See ps4m.h. Not "the lock is free": the worker lets go of g_mu in the middle of a round (pump_events), then reads and writes the drive on. Looked at here:
 * the round marker, ShellCore's InstallAll (it reads the pkgs through the links of the hold folders, without g_mu), and add-on copies from this drive (the
 * system reads the pkg: ac.pkg is copied from the drive). Polled every 50 ms; the first moment all three are clear is the one. */
int ps4m_wait_drive_free(const char *mount, int ms) {
    size_t ml = mount ? strlen(mount) : 0;
    for (int waited = 0;; waited += 50) {
        int busy = 1;
        if (!pthread_mutex_trylock(&g_mu)) {
            busy = g_pass || g_install_busy;
            for (int i = 0; i < g_acn && !busy; i++)
                busy = !g_acj[i].ended && ml && !strncmp(g_acj[i].pkg_path, mount, ml) && g_acj[i].pkg_path[ml] == '/';
            pthread_mutex_unlock(&g_mu);
        }
        if (!busy)
            return 0;
        if (waited >= ms)
            return -1;
        usleep(50 * 1000);
    }
}

#define P4M_WAITS "Das eigenständige PS4Mount (ps4mount.elf) läuft schon. Die App lädt PS4Mount deshalb nicht ein zweites Mal und übernimmt von selbst, sobald es beendet ist."

/* Starts the thread (the lock on 9032 first). Returns 0; 1 when a stand-alone PS4Mount runs (the module waits for it, msg says so);
   or -1 with a text in msg. Takes g_mu itself, so that two starts at once (the page and the app's start) cannot both open the
   instance lock. */
static int worker_start(char *msg, size_t n) {
    char why[160];
    /* (app) never a second PS4Mount: looked at before anything is loaded (without the lock: it may take up to 0.6 s) */
    int sa = !g_alive && standalone_seen(0, why, sizeof(why));
    if (lock_for_page(3000)) {
        snprintf(msg, n, P4M_BUSY);
        return -1;
    }
    if (g_alive) {
        g_stop = 0; /* off and on again quickly: the stop not yet carried out is taken back */
        pthread_mutex_unlock(&g_mu);
        snprintf(msg, n, "PS4Mount läuft schon");
        return 0;
    }
    if (!sa && (g_lock_sock = instance_lock()) < 0) {
        snprintf(why, sizeof(why), "Es hält die Sperre auf Port 9032.");
        sa = 1;
    }
    if (sa) {
        snprintf(g_standalone_why, sizeof(g_standalone_why), "%s", why);
        pthread_mutex_unlock(&g_mu);
        printf("[main] the stand-alone PS4Mount runs (%s): not loaded a second time, waiting for it to end\n", why);
        waiter_start();
        snprintf(msg, n, P4M_WAITS);
        return 1;
    }
    g_standalone_why[0] = 0;
    g_alive = 1;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 8 * 1024 * 1024); /* title_src_t is a few hundred KB on the stack, as in the original */
    pthread_t th;
    int rc = pthread_create(&th, &attr, ps4m_worker, NULL);
    pthread_attr_destroy(&attr);
    if (rc) {
        g_alive = 0;
        close(g_lock_sock);
        g_lock_sock = -1;
        pthread_mutex_unlock(&g_mu);
        snprintf(msg, n, "Der Dienst ließ sich nicht starten");
        return -1;
    }
    pthread_mutex_unlock(&g_mu);
    snprintf(msg, n, "PS4Mount ist eingeschaltet");
    return 0;
}

/* (app) Waits while a stand-alone PS4Mount runs and starts the module once it is gone, as long as the module stays switched on.
   One at a time; looks every 15 s. */
static void *standalone_waiter(void *arg) {
    (void)arg;
    for (;;) {
        sleep(15);
        pthread_mutex_lock(&g_mu);
        int go = g_enabled && !g_alive;
        pthread_mutex_unlock(&g_mu);
        if (!go)
            break;
        char why[160];
        if (standalone_seen(0, why, sizeof(why))) {
            pthread_mutex_lock(&g_mu);
            snprintf(g_standalone_why, sizeof(g_standalone_why), "%s", why);
            pthread_mutex_unlock(&g_mu);
            continue;
        }
        __atomic_store_n(&g_sa_waiting, 0, __ATOMIC_RELEASE);   /* worker_start may need a new waiter (it saw the lock taken) */
        char msg[200];
        int rc = worker_start(msg, sizeof(msg));
        if (rc == 0) {
            printf("[main] the stand-alone PS4Mount is gone: this module took over\n");
            PS5TM_INFO("ps4m_takeover", "PS4Mount: Das eigenständige PS4Mount ist beendet, die App hat übernommen.");
        }
        if (rc >= 0)
            return NULL;        /* started, or a new waiter runs */
        if (__atomic_exchange_n(&g_sa_waiting, 1, __ATOMIC_ACQ_REL))
            return NULL;        /* busy, and another waiter got going meanwhile */
    }
    __atomic_store_n(&g_sa_waiting, 0, __ATOMIC_RELEASE);
    return NULL;
}

static void waiter_start(void) {
    if (__atomic_exchange_n(&g_sa_waiting, 1, __ATOMIC_ACQ_REL))
        return;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 256 * 1024);
    pthread_t th;
    if (pthread_create(&th, &attr, standalone_waiter, NULL))
        __atomic_store_n(&g_sa_waiting, 0, __ATOMIC_RELEASE);
    pthread_attr_destroy(&attr);
}

/* --- calls from the page (api.c) --- */

void ps4m_boot(void) {
    static int booted; /* main.c calls this for every new listener (rest mode, a new network): once is enough */
    if (booted)
        return;
    booted = 1;
    pthread_mutex_lock(&g_mu);
    config_load();
    int on = g_enabled;
    pthread_mutex_unlock(&g_mu);
    if (on) {
        char msg[200];
        int rc = worker_start(msg, sizeof(msg));
        if (rc == 1)
            PS5TM_INFO("ps4m_boot", "PS4Mount: %s", msg);
        else if (rc)
            PS5TM_WARN("ps4m_boot", "PS4Mount: %s", msg);
    }
}

static int still_mounted(const char *target) { return mounted_from(target, NULL, 0) || layers_on(target) > 0; }

/* PS4Mount 0.7.2: switching off unmounts every game first, so that rest mode (which powers the drive off) never finds a game
 * mounted from it. Never forced: a forced unmount of a folder in use can bring the system down. Refused while a game is open;
 * when a folder stays busy all games are mounted again. 0 once none is left, else -1 with the reason in msg. Holds g_mu. */
static int unmount_games(char *msg, size_t cap) {
    uint32_t ids[1];
    char tids[1][10], target[64];
    if (open_games(ids, tids, 1) > 0) {   /* (app) -1 = unknown: the unmounts below are not forced and fail on a folder in use */
        managed_t *m = managed_by(tids[0], NULL);
        snprintf(msg, cap, "Bitte zuerst %s beenden, dann lässt sich PS4Mount ausschalten.", m && m->name[0] ? m->name : tids[0]);
        printf("[main] not switched off: %s is open\n", tids[0]);
        return -1;
    }
    int busy = 0;
    for (int i = 0; i < MAX_TITLES; i++) {
        managed_t *m = &g_managed[i];
        if (!m->used)
            continue;
        snprintf(target, sizeof(target), "/user/app/%s", m->tid);
        unmount_all_layers(target, 0);
        busy += still_mounted(target);
        snprintf(target, sizeof(target), "/user/patch/%s", m->tid);
        unmount_all_layers(target, 0);
        busy += still_mounted(target);
        for (int j = 0; j < m->ndlc_tids; j++) {
            snprintf(target, sizeof(target), "/user/addcont/%s", m->dlc_tids[j]);
            unmount_all_layers(target, 0);
            busy += still_mounted(target);
        }
    }
    if (!busy)
        return 0;
    for (int i = 0; i < MAX_TITLES; i++)
        if (g_managed[i].used)
            mount_paths(g_managed[i].tid, g_managed[i].has_patch, g_managed[i].dlc_tids, g_managed[i].ndlc_tids);
    snprintf(msg, cap, "%d Spielordner sind noch in Benutzung. Bitte gleich noch einmal versuchen.", busy);
    printf("[main] not switched off: %d folder(s) still in use, mounted again\n", busy);
    return -1;
}

int ps4m_set_enabled(int on, char *msg, size_t n) {
    if (lock_for_page(3000)) {
        snprintf(msg, n, P4M_BUSY);
        return -1;
    }
    config_load();
    if (!on && g_alive && unmount_games(msg, n)) {
        pthread_mutex_unlock(&g_mu);
        return -1;
    }
    g_enabled = on != 0;
    const int saved = config_save() == 0;
    if (!on) {
        g_stop = 1;
        /* what was asked for and not yet done does not wait for the next start (it would close a game at once then) */
        g_restore_n = 0;
        g_restore_all = 0;
        g_readd_tid[0] = 0;
    }
    pthread_mutex_unlock(&g_mu);
    if (on) {
        int rc = worker_start(msg, n);
        if (!saved && rc <= 0) /* the "on" could not be written: with an old "off" in the file the next start of the app would find it off again (a whole message of its own, so that it is translated) */
            snprintf(msg, n, "PS4Mount ist eingeschaltet. Das Einschalten ließ sich aber nicht speichern: Nach einem Neustart der App gilt wieder die alte Einstellung.");
        return rc > 0 ? 0 : rc;   /* waiting for the stand-alone one is no failure: switched on, msg says what happens */
    }
    snprintf(msg, n, saved ? "PS4Mount ist ausgeschaltet, die Spiele sind ausgehängt. Eingeschaltet hängt PS4Mount sie wieder ein."
                           : "PS4Mount ist ausgeschaltet, die Spiele sind ausgehängt. Das Ausschalten ließ sich aber nicht speichern: Nach einem Neustart der App läuft PS4Mount wieder.");
    return 0;
}

/* {"ok":true,"enabled":…,"running":…,"version":…,"config":{…},"games":[…]} as a malloc'd string. */
/* The last answer: given (marked "busy") while the worker holds the lock for long. */
static pthread_mutex_t g_json_mu = PTHREAD_MUTEX_INITIALIZER;
static char *g_json_last;

static char *state_json_impl(void) {
    if (lock_for_page(1500)) {
        char *c = NULL;
        pthread_mutex_lock(&g_json_mu);
        if (g_json_last && g_json_last[0] == '{') {
            size_t l = strlen(g_json_last);
            c = malloc(l + 16);
            if (c) {
                memcpy(c, "{\"busy\":true,", 13);
                memcpy(c + 13, g_json_last + 1, l); /* the rest and its NUL */
            }
        }
        pthread_mutex_unlock(&g_json_mu);
        return c ? c : strdup("{\"ok\":true,\"busy\":true,\"enabled\":true,\"running\":true,\"games\":[],\"config\":{}}");
    }
    buf_t games = {0}, cfg = {0}, out = {0};
    ps4m_games_json(&games);
    ps4m_config_json(&cfg);
    int enabled = g_enabled, alive = g_alive;
    char sa[sizeof(g_standalone_why)];
    snprintf(sa, sizeof(sa), "%s", g_standalone_why);
    pthread_mutex_unlock(&g_mu);
    /* games is {"version":…,"games":[…]}: put the state in front of its fields and the settings at its end */
    const char *g = games.data ? (const char *)games.data : "{}";
    size_t gl = strlen(g);
    p4m_buf_printf(&out, "{\"ok\":true,\"enabled\":%s,\"running\":%s,", enabled ? "true" : "false", alive ? "true" : "false");
    /* (app) why the module waits: the stand-alone PS4Mount runs (the texts hold no quotes; a process name was cleaned) */
    if (enabled && !alive && sa[0])
        p4m_buf_printf(&out, "\"standalone\":\"%s\",", sa);
    if (gl > 2) {
        p4m_buf_put(&out, g + 1, gl - 2);
        p4m_buf_printf(&out, ",\"config\":%s}", cfg.data ? (const char *)cfg.data : "{}");
    } else {
        p4m_buf_printf(&out, "\"games\":[],\"config\":%s}", cfg.data ? (const char *)cfg.data : "{}");
    }
    p4m_buf_free(&games);
    p4m_buf_free(&cfg);
    char *res = (char *)out.data;
    if (res) {
        pthread_mutex_lock(&g_json_mu);
        free(g_json_last);
        g_json_last = strdup(res);
        pthread_mutex_unlock(&g_json_mu);
    }
    return res;
}

/* CUSA and five digits, as the module's own checks want it */
static int tid_ok(const char *t) {
    if (!t || strlen(t) != 9 || strncmp(t, "CUSA", 4))
        return 0;
    for (int i = 4; i < 9; i++)
        if (t[i] < '0' || t[i] > '9')
            return 0;
    return 1;
}

/* action: "scan"; "add", "remove", "restore" (tid; for "restore" a comma-separated list of title IDs); "restore_all".
   Returns 0 or -1; msg says what happened. Moving back runs in the worker, which must be running. */
int ps4m_do_action(const char *action, const char *tid, char *msg, size_t n) {
    int rc = -1;
    /* (app) "remove" uninstalls through AppInstUtil, which only the worker initialises: with the module off nobody may have (review of
       22.11.2026). Before the lock, bounded to 10 s, once per process. */
    if (!strcmp(action, "remove")) {   /* action is never NULL: api.c compares it before the call, as the code below does */
        const int irc = ps5tm_appinst_init();
        if (irc) {
            snprintf(msg, n, "Der Installationsdienst der Konsole ist nicht bereit (0x%08x). Es wurde nichts entfernt.", (unsigned)irc);
            return -1;
        }
    }
    if (lock_for_page(3000)) {
        snprintf(msg, n, P4M_BUSY);
        return -1;
    }
    if (g_masked) { /* 0.6.0: the other games are hidden for a moment; adding, removing and moving wait until they show again */
        pthread_mutex_unlock(&g_mu);
        snprintf(msg, n, P4M_BUSY);
        return -1;
    }
    if (!strcmp(action, "scan")) {
        ps4m_rescan();
        snprintf(msg, n, g_alive ? "Die Laufwerke werden jetzt abgesucht" : "PS4Mount ist ausgeschaltet; bitte zuerst einschalten");
        rc = g_alive ? 0 : -1;
    } else if (!strcmp(action, "restore_all") || !strcmp(action, "restore")) {
        if (!g_alive)
            snprintf(msg, n, "PS4Mount ist ausgeschaltet; bitte zuerst einschalten");
        else if (!strcmp(action, "restore_all"))
            rc = ps4m_restore(NULL, msg, n);
        else if (tid && tid[0])
            rc = ps4m_restore(tid, msg, n);
        else
            snprintf(msg, n, "Keine Spiele ausgewählt");
    } else if (tid_ok(tid)) {
        if (!strcmp(action, "add"))
            rc = ps4m_add(tid, msg, n);
        else if (!strcmp(action, "remove"))
            rc = ps4m_remove(tid, msg, n);
        else
            snprintf(msg, n, "Unbekannte Aktion");
    } else {
        snprintf(msg, n, "Unbekannte Aktion oder Titel-ID");
    }
    pthread_mutex_unlock(&g_mu);
    return rc;
}

/* (app) See ps4m.h: the action "remove" for the game delete of the app, which waits and tries again while the module is busy. */
int ps4m_remove_title(const char *tid, int wait_ms, int *pkg_left, char *msg, size_t n) {
    if (pkg_left)
        *pkg_left = 0;
    if (!tid_ok(tid)) {
        snprintf(msg, n, "Unbekannte Titel-ID");
        return -1;
    }
    /* The game delete finds a PS4Mount game by the mount table, so it gets here also with the module switched off, when no worker has
       initialised AppInstUtil in this process: that happens here, before anything is unmounted (otherwise the uninstall fails and the
       game stays listed but unmounted). The games of a stand-alone PS4Mount are its own. Both before the lock: they may wait (review
       of 22.11.2026). */
    char why[160];
    if (!g_alive && ps4m_standalone_active(why, sizeof(why))) {
        snprintf(msg, n, "Ein eigenständiges PS4Mount läuft. %s Entferne das Spiel dort.", why);
        return -1;
    }
    const int irc = ps5tm_appinst_init();
    if (irc) {
        snprintf(msg, n, "Der Installationsdienst der Konsole ist nicht bereit (0x%08x). Es wurde nichts entfernt.", (unsigned)irc);
        return -1;
    }
    if (lock_for_page(wait_ms)) {
        snprintf(msg, n, P4M_BUSY);
        return -2;
    }
    if (g_masked) {
        pthread_mutex_unlock(&g_mu);
        snprintf(msg, n, P4M_BUSY);
        return -2;
    }
    int rc = remove_title(tid, msg, n, pkg_left);
    pthread_mutex_unlock(&g_mu);
    return rc;
}

int ps4m_do_config(const char *form, char *msg, size_t n) {
    if (lock_for_page(3000)) {
        snprintf(msg, n, P4M_BUSY);
        return -1;
    }
    int rc = ps4m_config_set(form, msg, n);
    pthread_mutex_unlock(&g_mu);
    return rc;
}

static int icon_impl(const char *tid, unsigned char **data, size_t *len) {
    if (!tid_ok(tid) || lock_for_page(1500))
        return -1;
    buf_t b = {0};
    int rc = ps4m_icon(tid, &b);
    pthread_mutex_unlock(&g_mu);
    if (rc || !b.data || !b.len) {
        p4m_buf_free(&b);
        return -1;
    }
    *data = b.data;
    *len = b.len;
    return 0;
}


/* The page's calls run on a thread with a big stack: title_src_t and pkg_t are large, and a request thread has little. */
typedef struct {
    char *json;
    const char *tid;
    unsigned char **data;
    size_t *len;
    int rc;
    int which;
    int busy; /* the lock of the worker was not to be had in time */
} p4m_call_t;

static void *p4m_call_main(void *p) {
    p4m_call_t *c = p;
    if (c->which == 0)
        c->json = state_json_impl();
    else if (c->which == 1)
        c->rc = icon_impl(c->tid, c->data, c->len);
    else
        c->json = game_json_impl(c->tid, &c->busy);
    return NULL;
}

static int p4m_call(p4m_call_t *c) {
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 4 * 1024 * 1024);
    int rc = pthread_create(&th, &at, p4m_call_main, c);
    pthread_attr_destroy(&at);
    if (rc)
        return -1;
    pthread_join(th, NULL);
    return 0;
}

char *ps4m_state_json(void) {
    p4m_call_t c = {0};
    c.which = 0;
    return p4m_call(&c) ? NULL : c.json;
}

int ps4m_icon_png(const char *tid, unsigned char **data, size_t *len) {
    p4m_call_t c = {0};
    c.which = 1;
    c.tid = tid;
    c.data = data;
    c.len = len;
    return p4m_call(&c) ? -1 : c.rc;
}

/* The updates and add-ons of one PS4Mount game, malloc'd JSON (PS4Mount 0.7.0, game_json_impl does the work on the
   big-stack thread). NULL with a sentence in msg when the title is not found. */
char *ps4m_game_json(const char *tid, char *msg, size_t cap) {
    if (!tid_ok(tid)) {
        snprintf(msg, cap, "ungültige Titel-ID");
        return NULL;
    }
    p4m_call_t c = {0};
    c.which = 2;
    c.tid = tid;
    if (p4m_call(&c) || !c.json) {
        if (c.busy)
            snprintf(msg, cap, P4M_BUSY);
        else
            snprintf(msg, cap, "%s liegt auf keinem angeschlossenen Laufwerk", tid);
        return NULL;
    }
    return c.json;
}

/* The last bytes of the module's log as a malloc'd string. */
char *ps4m_log_tail(size_t max) {
    if (max > (1u << 20))
        max = 1u << 20;                     /* the one caller asks for 16 KB; no way to ask for SIZE_MAX (max + 1 would wrap) */
    FILE *f = fopen(STATE_DIR "/log.txt", "rb");
    if (!f)
        return strdup("");
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    long from = size > (long)max ? size - (long)max : 0;
    fseek(f, from, SEEK_SET);
    char *s = calloc(1, max + 1);
    if (s) {
        size_t r = fread(s, 1, max, f);
        s[r] = 0;
    }
    fclose(f);
    return s ? s : strdup("");
}

#endif /* PS5TM_HOST_TEST */
