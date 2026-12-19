/* What lies beside an image after a change that broke off (17.12.2026).
 *
 * Before imgedit.c writes into a .ffpkg or .ffpfs it keeps the old bytes of every place in <image>.undo. When the app or the
 * console stops in the middle, the image is half written and that file is the only way back. Until now only the next change of
 * the same image took it back (amprindex.c, amprlib.c): a copy, a move, a conversion or an unpack in between worked with the
 * half-written image and left the .undo behind. Broken off at random places on the PC, a .ffpfs copied that way had missing or
 * wrong files in 26 of 100 tries (written in order) and in 100 of 100 (sectors in any order); with its .undo it came back whole
 * every time. With "Original danach: löschen" the way back went too.
 *
 * So every way of the app that reads, renames or starts an image asks ps5tm_image_settle() first, and after a start the app looks for
 * such images on its own (imgsearch.c: a game started from the home screen does not go through the app). It costs two lstat() when no
 * .undo is there. Nothing is written into an image that is mounted: then the caller is refused with the reason. */

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "imgedit.h"
#include "ps5tm.h"

#define IU_PATH 1100

/* Held while the app writes into an image (amprindex.c) and while a broken-off change is taken back: the .undo of a change that
   is still under way must never be played back. */
static pthread_mutex_t g_write = PTHREAD_MUTEX_INITIALIZER;

void ps5tm_image_write_begin(void) { pthread_mutex_lock(&g_write); }
void ps5tm_image_write_end(void)   { pthread_mutex_unlock(&g_write); }

/* Only these two kinds are changed in place (imgedit.c). */
static int
is_editable(const char *path) {
  const size_t n = path ? strlen(path) : 0;
  return n > 6 && (!strcasecmp(path + n - 6, ".ffpkg") || !strcasecmp(path + n - 6, ".ffpfs"));
}

static int
is_file(const char *path) {
  struct stat st;
  return lstat(path, &st) == 0 && S_ISREG(st.st_mode);
}

/* What lies beside the image: 2 its .undo, or a .undo.neu that is complete - on a drive that lost the rename with the power the image may be half
   written all the same - or cannot be read now; 1 only a .undo.neu that broke off while it was written, before the image was touched. 0 nothing.
   Until 19.12.2026 every .undo.neu alone counted as 1, and a start, a copy or a conversion went ahead on such an image while it was mounted or a job
   ran. */
static int
left_over(const char *path) {
  char u[IU_PATH];
  if(!is_editable(path) || snprintf(u, sizeof(u), "%s.undo.neu", path) >= (int)sizeof(u)) return 0;
  if(is_file(u)) {
    u[strlen(u) - 4] = 0;
    if(is_file(u)) return 2;
    return imged_part_state(path) != 0 ? 2 : 1;
  }
  u[strlen(u) - 4] = 0;
  return is_file(u) ? 2 : 0;
}

int ps5tm_image_undo_there(const char *path) { return left_over(path) != 0; }

/* 1 the image is mounted, 0 it is not, -1 not to be known now. The internal storage has two names (/data is /user/data): asked for both. */
static int
mounted(const char *path) {
  char other[IU_PATH] = "";
  if(!strncmp(path, "/user/data/", 11)) snprintf(other, sizeof(other), "%s", path + 5);
  else if(!strncmp(path, "/data/", 6)) snprintf(other, sizeof(other), "/user%s", path);
  const char *const names[2] = { path, other };
  int rc = 0;
  for(int i = 0; i < 2 && names[i][0]; i++) {
    const int k = ps5tm_kraken_image_state(names[i]);
    if(k > 0) return 1;
    if(k < 0) rc = -1;
    const int s = ps5tm_smp_image_mounted(names[i]);
    if(s > 0) return 1;
    if(s < 0) rc = -1;
  }
  return rc;
}

#define ANY_JOB (-2)

/* self: ANY_JOB, the caller is the job that runs; else no other job than self (-1: none at all) may be under way, it could be reading the image.
   *what (PS5TM_IMG_*): what there was, for the search (imgsearch.c). */
static int
settle(const char *path, int self, char *why, size_t n, int *what) {
  if(why && n) why[0] = 0;
  *what = PS5TM_IMG_WHOLE;
  if(!is_editable(path)) return 0;
  const int gate = ps5tm_drive_enter(path);
  if(gate == 0) {
    snprintf(why, n, "Das Laufwerk wird gerade ausgeworfen. Bitte gleich noch einmal.");
    *what = PS5TM_IMG_LATER;
    return -1;
  }
  int rc = 0, held;
  char job[160];
  const int left = left_over(path);
  if(left) {
    *what = PS5TM_IMG_LATER;
    if(self != ANY_JOB && ps5tm_jobs_busy_except(self, 0, job, sizeof(job))) {
      if(left == 2) { snprintf(why, n, "%s. Bitte danach noch einmal.", job); rc = -1; }
    } else if(pthread_mutex_trylock(&g_write) != 0) {
      snprintf(why, n, "Die App schreibt gerade in ein Abbild. Bitte danach noch einmal.");
      rc = -1;
    } else {
      if(!left_over(path)) {
        *what = PS5TM_IMG_WHOLE;                               /* the change that was under way a moment ago is finished */
      } else if((held = mounted(path)) != 0) {
        if(left == 2) {
          snprintf(why, n, "%s", held > 0
                   ? "Eine Änderung an diesem Abbild wurde mitten im Schreiben unterbrochen. Die App nimmt sie zurück, sobald das "
                     "Abbild nicht mehr eingehängt ist: bitte das Spiel beenden und aushängen, dann noch einmal."
                   : "Eine Änderung an diesem Abbild wurde mitten im Schreiben unterbrochen. Ob es noch eingehängt ist, lässt sich gerade "
                     "nicht feststellen. Bitte gleich noch einmal; hilft das nicht, die Konsole neu starten.");
          if(held > 0) *what = PS5TM_IMG_MOUNTED;
          rc = -1;
        }
      } else {
        char jw[400] = "";
        const int r = imged_recover(path, jw, sizeof(jw));
        *what = r < 0 ? PS5TM_IMG_DEFECT : r == 1 ? PS5TM_IMG_BACK : PS5TM_IMG_WHOLE;
        /* r == 2: the journal does not fit the image and was set aside. Mostly it is another copy's; but it is also what a change looks like that
           the power cut in the middle of a sector. The image is used as it is, and the person is told once, whoever came by first - a job, a start
           or the search (until 19.12.2026 only the log knew). */
        if(r == 2) {
          const char *nm = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
          ps5tm_notify_plain("Abbild „%s“: Ein Undo-Journal daneben passte nicht dazu und wurde beiseitegelegt. Läuft das Spiel nicht, bitte das Abbild prüfen.", nm);
        }
        if(r < 0) {
          snprintf(why, n, "%s", jw[0] ? jw : "Das Undo-Journal neben dem Abbild ist nicht lesbar.");
          rc = -1;
        }
        if(r) PS5TM_WARN("image_undo", "%.200s: %.300s", path, jw);
      }
      pthread_mutex_unlock(&g_write);
    }
  }
  ps5tm_drive_leave(gate);
  return rc;
}

int ps5tm_image_settle(const char *path, char *why, size_t n) { int what; return settle(path, ANY_JOB, why, n, &what); }
int ps5tm_image_settle_idle(const char *path, int self, char *why, size_t n) { int what; return settle(path, self, why, n, &what); }
int ps5tm_image_settle_search(const char *path, char *why, size_t n) { int what; (void)settle(path, -1, why, n, &what); return what; }

/* ShadowMountPlus mounts no image that changed within the last ten seconds (stability_wait_seconds; its log: "modified 3s ago, waiting..."). A start
   right after the app wrote into the image - a change taken back, an index just built - was refused with an error on the screen (0x80940033, console
   test 17.12.2026). So the rest of that time is waited for here. It goes by the younger of mtime and ctime, as there. Returns the seconds waited. */
#ifndef IU_REST_S
#define IU_REST_S 10
#endif
int
ps5tm_image_rest(const char *path) {
  struct stat st;
  const int gate = ps5tm_drive_enter(path);
  if(gate == 0) return 0;
  const int have = lstat(path, &st) == 0 && S_ISREG(st.st_mode);
  ps5tm_drive_leave(gate);
  if(!have) return 0;
  const long long age = (long long)time(NULL) - (long long)(st.st_ctime > st.st_mtime ? st.st_ctime : st.st_mtime);
  if(age < 0 || age >= IU_REST_S) return 0;
  const int left = IU_REST_S - (int)age + 1;
  PS5TM_INFO("image_rest", "%.200s wurde gerade geändert: ShadowMountPlus hängt es erst nach %d s ein, so lange wartet die App.", path, left);
  for(int i = 0; i < left * 4; i++) usleep(250 * 1000);
  return left;
}

/* The image itself was deleted by the app: what belongs to it alone goes too. A .undo.fremd or .undo.defekt stays, as everywhere. */
void
ps5tm_image_undo_delete(const char *path) {
  static const char *const tails[] = { ".undo", ".undo.neu" };
  char u[IU_PATH];
  if(!is_editable(path) || is_file(path)) return;
  for(size_t i = 0; i < sizeof(tails) / sizeof(tails[0]); i++)
    if(snprintf(u, sizeof(u), "%s%s", path, tails[i]) < (int)sizeof(u) && is_file(u)) (void)unlink(u);
}

/* The image was renamed inside its drive: the .undo goes with it, never over a file that is there. One of the two names may end in
   .off (dupimg.c). */
void
ps5tm_image_undo_follow(const char *from, const char *to) {
  static const char *const tails[] = { ".undo", ".undo.neu" };
  char a[IU_PATH], b[IU_PATH];
  struct stat st;
  if(!is_editable(from) && !is_editable(to)) return;
  for(size_t i = 0; i < sizeof(tails) / sizeof(tails[0]); i++) {
    if(snprintf(a, sizeof(a), "%s%s", from, tails[i]) >= (int)sizeof(a) || snprintf(b, sizeof(b), "%s%s", to, tails[i]) >= (int)sizeof(b)) return;
    if(!is_file(a) || lstat(b, &st) == 0) continue;
    if(rename(a, b) != 0) PS5TM_WARN("image_undo", "%.200s ließ sich nicht mit dem Abbild umbenennen: %s", a, strerror(errno));
  }
}
