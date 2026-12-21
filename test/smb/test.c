/* Host test of network shares in the file manager (21.12.2026): the real src/filemgr.c, src/smbvol.c and libsmb2 against server.py (run.sh).
 *   test <full|login|short|anon|odd|smb1|samba> <host:port> [user] */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "cJSON.h"
#include "ntfsvol.h"
#include "smbvol.h"
#include "ps5tm.h"

#include "fm_app.inc"

void ps5tm_smb_test_restart(void);

#define NET "/api/v1/files/network"
#define PW  "geheim 42ü"
static const char *g_srv;

static int
net(const char *fmt, ...) {
  char b[1024];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(b, sizeof(b), fmt, ap);
  va_end(ap);
  call("POST", NET, b);
  return g_status;
}

static int list(const char *q) { callq("/api/v1/files/list", q); return g_status; }

/* the whole of a file of this test's folder: is s in it? */
static int
file_has(const char *path, const char *s) {
  static char b[65536];
  FILE *f = fopen(path, "rb");
  if(!f) return 0;
  size_t n = fread(b, 1, sizeof(b) - 1, f);
  b[n] = 0;
  fclose(f);
  return strstr(b, s) != NULL;
}

/* what every kind of server must give: listing, looking, downloading, copying */
static void
reading(const char *place) {
  char q[300], from[300];
  static char buf[8 << 20];
  snprintf(q, sizeof(q), "path=%s", place);
  CHECK(list(q) == 200 && has("\"fs\":\"smb\"") && has("\"writable\":false") && has("nur gelesen") && has("\"name\":\"Ordner\"") && has("\"name\":\"gross.bin\"") && has("5255225"),
        "the share is listed");
  CHECK(has("\"mtime\":1700000000"), "the time of a file");
  snprintf(q, sizeof(q), "path=%s/Ordner", place);
  CHECK(list(q) == 200 && has("Übung ä #1.txt") && has("\"name\":\"tief\""), "a folder with an umlaut");
  snprintf(q, sizeof(q), "path=%s/fehlt", place);
  CHECK(list(q) == 404, "a folder that is not there");
  snprintf(q, sizeof(q), "path=%s/notiz.txt", place);
  size_t n = fetch("/api/v1/files/download", q, buf, sizeof(buf));
  char *body = strstr(buf, "\r\n\r\n");
  CHECK(n && body && !strcmp(body + 4, "Hallo Netz") && strstr(buf, "Content-Length: 10"), "a small download: %.300s", buf);
  snprintf(q, sizeof(q), "path=%s/leer.txt", place);
  fetch("/api/v1/files/download", q, buf, sizeof(buf));
  CHECK(strstr(buf, "Content-Length: 0"), "an empty file: %.300s", buf);
  snprintf(q, sizeof(q), "path=%s/notiz.txt", place);
  fetch("/api/v1/files/view", q, buf, sizeof(buf));
  CHECK(strstr(buf, "Hallo Netz") || has("Hallo Netz"), "looking at a file: %.300s", buf);
  snprintf(from, sizeof(from), "%s/gross.bin", place);
  CHECK(transfer("/api/v1/files/copy", from, "/data", NULL) == 200 && has("\"state\":\"done\""), "copying a file");
  size_t len = 0;
  char *big = read_file("/data/gross.bin", &len);
  int same = big && len == 5 * 1024 * 1024 + 12345;
  for(size_t i = 0; same && i < len; i++) same = big[i] == (char)(i * 131 + (i >> 9));
  CHECK(same, "the copy is the file, byte for byte (%zu)", len);
  free(big);
  snprintf(from, sizeof(from), "%s/Ordner", place);
  CHECK(transfer("/api/v1/files/copy", from, "/data", NULL) == 200 && has("\"state\":\"done\"") && exists("/data/Ordner/tief/ende.txt") && exists("/data/Ordner/Übung ä #1.txt"),
        "copying a folder");
}

/* nothing on a share is changed: every route that writes says so */
static void
refusals(const char *place) {
  static const char *const body[][2] = {
    { "/api/v1/files/mkdir", "{\"path\":\"%s\",\"name\":\"neu\"}" },          { "/api/v1/files/newfile", "{\"path\":\"%s\",\"name\":\"neu.txt\"}" },
    { "/api/v1/files/rename", "{\"path\":\"%s/notiz.txt\",\"name\":\"x\"}" }, { "/api/v1/files/chmod", "{\"path\":\"%s/notiz.txt\",\"mode\":\"0777\"}" },
    { "/api/v1/files/delete/plan", "{\"paths\":[\"%s/notiz.txt\"]}" },        { "/api/v1/files/move", "{\"paths\":[\"%s/notiz.txt\"],\"dest\":\"/data\"}" },
    { "/api/v1/files/copy", "{\"paths\":[\"/data/hier.txt\"],\"dest\":\"%s\"}" },
  };
  char b[600], q[300];
  put_file("/data/hier.txt", "h", 1);
  for(size_t i = 0; i < sizeof(body) / sizeof(body[0]); i++) {
    snprintf(b, sizeof(b), "%s", body[i][1]);
    char *at = strstr(b, "%s");
    char rest[300];
    snprintf(rest, sizeof(rest), "%s", at + 2);
    snprintf(at, sizeof(b) - (size_t)(at - b), "%s%s", place, rest);
    call("POST", body[i][0], b);
    CHECK(g_status == 403 && has("nur gelesen"), "%s is refused", body[i][0]);
  }
  snprintf(q, sizeof(q), "path=%s&name=a.txt", place);
  CHECK(upload(q, "abc") == 403 && has("nur gelesen"), "an upload is refused");
  snprintf(q, sizeof(q), "path=%s&name=a.txt&size=3", place);
  callq("/api/v1/files/upload/ready", q);
  CHECK(g_status == 403 && has("nur gelesen"), "the question before an upload");
  snprintf(b, sizeof(b), "{\"action\":\"start\",\"path\":\"%s/x.elf\"}", place);
  call("POST", "/api/v1/files/payload", b);
  CHECK(g_status == 409 && has("smb_copy_first"), "a payload has to be copied first");
  snprintf(b, sizeof(b), "{\"path\":\"%s/paket.pkg\"}", place);
  call("POST", "/api/v1/files/package", b);
  CHECK(g_status == 409 && has("smb_copy_first"), "a package has to be copied first");
  snprintf(q, sizeof(q), "path=%s/archiv.zip", place);
  callq("/api/v1/files/archive", q);
  CHECK(g_status == 409 && has("smb_copy_first"), "an archive has to be copied first");
}

static void
wait_for(const char *path) {
  for(int i = 0; i < 1500; i++) {
    callq(path, "");
    if(!has("\"state\":\"running\"")) return;
    usleep(10000);
  }
}

static void
full(void) {
  char q[400];
  static char buf[8 << 20];
  /* addresses as people type them, and wrong ones */
  CHECK(net("{\"action\":\"shares\",\"server\":\"\"}") == 400 && has("smb_bad_address"), "no address");
  CHECK(net("{\"action\":\"shares\",\"server\":\"NAS spiele\"}") == 400, "a space in the address");
  CHECK(net("{\"action\":\"shares\",\"server\":\"nas:99999\"}") == 400, "no such port");
  CHECK(net("{\"action\":\"shares\",\"server\":\"smb://%s/Spiele/Ordner\"}", g_srv) == 200 && has("\"share\":\"Spiele\"") && has("[\"Bilder & mehr\",\"Musik\",\"Spiele\"]"),
        "smb:// with a share; the hidden shares and the printer are left out");
  CHECK(net("{\"action\":\"shares\",\"server\":\"\\\\\\\\%s\\\\Musik\"}", g_srv) == 200 && has("\"share\":\"Musik\""), "\\\\server\\share");
  CHECK(net("{\"action\":\"shares\",\"server\":\"127.0.0.1:1\"}") == 502 && has("antwortet nicht") && has("smb_failed"), "nothing listens there");
  CHECK(net("{\"action\":\"shares\",\"server\":\"gibt-es-nicht.invalid\"}") == 502 && has("nicht bekannt"), "an unknown name");
  CHECK(net("{\"action\":\"shares\",\"server\":\"%s\",\"user\":\"spieler\",\"password\":\"falsch\"}", g_srv) == 502 && has("smb_login") && has("Kennwort stimmt nicht"), "a wrong password");
  CHECK(net("{\"action\":\"shares\",\"server\":\"%s\",\"user\":\"spieler\"}", g_srv) == 502 && has("smb_login") && has("fehlt das Kennwort"), "no password at all");
  CHECK(net("{\"action\":\"shares\",\"server\":\"%s\",\"user\":\"zu\",\"password\":\"egal\"}", g_srv) == 502 && has("Benutzerkonto"), "a locked account");
  CHECK(net("{\"action\":\"shares\",\"server\":\"%s\",\"user\":\"WERK\\\\spieler\",\"password\":\"" PW "\"}", g_srv) == 200, "a user with a domain");

  /* saving: only what works */
  CHECK(net("{\"action\":\"save\",\"server\":\"%s\"}", g_srv) == 400 && has("smb_no_share"), "saving needs a share");
  CHECK(net("{\"action\":\"save\",\"server\":\"%s\",\"share\":\"Fehlt\"}", g_srv) == 502 && has("gibt es auf dem Server nicht"), "a share that is not there");
  CHECK(net("{\"action\":\"save\",\"server\":\"%s\",\"share\":\"Spiele\",\"name\":\"a/b\"}", g_srv) == 400 && has("smb_bad_name"), "a slash in the name");
  callq(NET, "");
  CHECK(g_status == 200 && has("\"connections\":[]"), "nothing was saved so far");
  CHECK(net("{\"action\":\"save\",\"server\":\"%s\",\"share\":\"Spiele\",\"name\":\"NAS\",\"user\":\"spieler\",\"password\":\"" PW "\",\"remember\":true}", g_srv) == 200 && has("\"path\":\"/smb/NAS\""), "saving");
  CHECK(!has("geheim"), "no password in the answer");
  struct stat st;
  char file[600];
  snprintf(file, sizeof(file), "%s", PS5TM_SMB_FILE);
  CHECK(stat(file, &st) == 0 && (st.st_mode & 0777) == 0600 && file_has(file, PW), "the file is only for its owner and holds the remembered password");
  callq(NET, "");
  CHECK(has("\"user\":\"spieler\"") && has("\"remember\":true") && has("\"has_password\":true") && !has("geheim"), "the list of connections");
  callq("/api/v1/files/places", "");
  CHECK(has("NAS (SMB · Spiele)") && has("\"path\":\"/smb/NAS\"") && has("\"fs\":\"smb\""), "the place");
  CHECK(net("{\"action\":\"save\",\"server\":\"%s\",\"share\":\"Musik\",\"name\":\"nas\"}", g_srv) == 409 && has("smb_name_taken"), "the name is taken, whatever its case");
  CHECK(net("{\"action\":\"save\",\"server\":\"%s\",\"share\":\"Musik\"}", g_srv) == 200 && has("/smb/127.0.0.1\""), "a guest; the server's address becomes the name");

  reading("/smb/NAS");
  refusals("/smb/NAS");
  CHECK(list("path=/smb/nas/Ordner") == 200, "the name in another case");
  CHECK(list("path=/smb") == 404 && list("path=/smb/Fremd") == 404 && has("gibt es nicht (mehr)"), "no such place");
  CHECK(list("path=/smb/NAS/../../data") == 400, "no way out by ..");
  CHECK(list("path=/smb/NAS/Ordner%5Ctief") == 404 && list("path=/smb/NAS/notiz.txt%3Astrom") == 404, "a backslash and a colon are no names");
  callq("/api/v1/files/list", "path=/smb/NAS");
  CHECK(has("\"parent\":\"\""), "above the share are the places");
  CHECK(list("path=/smb/NAS/Ordner") == 200 && has("\"parent\":\"/smb/NAS\""), "the folder above");

  /* a link of the server is shown, not followed */
  CHECK(transfer("/api/v1/files/copy", "/smb/NAS/verweis", "/data", NULL) != 200 || !exists("/data/verweis"), "a link is not copied");

  /* size, search, largest, TAR */
  callq("/api/v1/files/size", "path=/smb/NAS/Ordner");
  CHECK(g_status == 200 && has("\"files\":2") && has("\"bytes\":10"), "the size of a folder");
  call("POST", "/api/v1/files/search", "{\"path\":\"/smb/NAS\",\"q\":\"ende\"}");
  CHECK(g_status == 200, "the search starts");
  wait_for("/api/v1/files/search");
  CHECK(has("/smb/NAS/Ordner/tief") && has("ende.txt"), "the search finds");
  call("POST", "/api/v1/files/largest", "{\"path\":\"/smb/NAS\"}");
  CHECK(g_status == 200, "the largest: starts");
  wait_for("/api/v1/files/largest");
  CHECK(has("gross.bin") && has("5255225"), "the largest files");
  call("POST", "/api/v1/files/download/prepare", "{\"paths\":[\"/smb/NAS/Ordner\",\"/smb/NAS/notiz.txt\"]}");
  CHECK(g_status == 200 && has("\"id\":\""), "a TAR of a selection");
  char *id = strstr(g_body, "\"id\":\"");
  if(id) {
    snprintf(q, sizeof(q), "id=%.16s", id + 6);
    size_t n = fetch("/api/v1/files/download", q, buf, sizeof(buf));
    CHECK(n > 4096 && memmem(buf, n, "Hallo Netz", 10) && memmem(buf, n, "Ordner/tief/ende.txt", 20), "the TAR holds the files (%zu)", n);
  }

  /* a taken name on the console, and an own copy in the same job */
  put_file("/data/notiz.txt", "alt", 3);
  CHECK(transfer("/api/v1/files/copy", "/smb/NAS/notiz.txt", "/data", NULL) == 409 && has("exists"), "a taken name asks");
  CHECK(transfer("/api/v1/files/copy", "/smb/NAS/notiz.txt", "/data", "replace") == 200 && file_has(FM_ROOT "/data/notiz.txt", "Hallo Netz"), "replaced");
  CHECK(transfer("/api/v1/files/copy", "/smb/NAS/notiz.txt", "/data", "keep") == 200 && exists("/data/notiz (2).txt"), "kept beside it");

  /* a server in trouble */
  CHECK(list("path=/smb/NAS/verboten") == 502 && has("erlaubt diesem Benutzer"), "access denied");
  CHECK(list("path=/smb/NAS") == 200, "and the connection goes on");
  CHECK(list("path=/smb/NAS/riesig") == 502 && has("zu viele Eintr"), "a folder with too many entries");
  CHECK(list("path=/smb/NAS/boese") == 200 && has("gut.txt") && !has("passwd") && !has("a/b"), "names that are none are left out");
  CHECK(transfer("/api/v1/files/copy", "/smb/NAS/gesperrt.bin", "/data", NULL) == 502 && has("anderen Programm gesperrt"), "a locked file");
  CHECK(transfer("/api/v1/files/copy", "/smb/NAS/kaputt.bin", "/data", NULL) == 200 && has("\"state\":\"failed\"") && !exists("/data/kaputt.bin"), "a read error leaves nothing");
  CHECK(transfer("/api/v1/files/copy", "/smb/NAS/abbruch.bin", "/data", NULL) == 200 && has("\"state\":\"failed\"") && has("abgebrochen") && !exists("/data/abbruch.bin"), "the connection breaks");
  CHECK(list("path=/smb/NAS") == 200, "a new connection after that");
  uint64_t t0 = ps5tm_mono_ms();
  CHECK(transfer("/api/v1/files/copy", "/smb/NAS/stumm.bin", "/data", NULL) == 200 && has("\"state\":\"failed\"") && has("abgebrochen") && !exists("/data/stumm.bin"), "a silent server");
  CHECK(ps5tm_mono_ms() - t0 < 12000, "ends in time (%llu ms)", (unsigned long long)(ps5tm_mono_ms() - t0));

  /* editing: the password stays for the same server and user only */
  CHECK(net("{\"action\":\"save\",\"old\":\"NAS\",\"name\":\"Keller\",\"server\":\"%s\",\"share\":\"Spiele\",\"user\":\"spieler\",\"remember\":false}", g_srv) == 200 && has("/smb/Keller"), "renamed, password kept");
  CHECK(!file_has(file, "geheim"), "no longer remembered: gone from the file");
  CHECK(list("path=/smb/Keller") == 200 && list("path=/smb/NAS") == 404, "the new name");
  char lh[80];
  snprintf(lh, sizeof(lh), "localhost%s", strchr(g_srv, ':'));
  CHECK(net("{\"action\":\"shares\",\"old\":\"Keller\",\"server\":\"%s\",\"user\":\"spieler\"}", lh) == 502 && has("fehlt das Kennwort"), "another address does not get the password");
  CHECK(net("{\"action\":\"shares\",\"old\":\"Keller\",\"server\":\"%s\",\"user\":\"spieler\"}", g_srv) == 200, "the same server does");

  ps5tm_smb_test_restart();
  callq(NET, "");
  CHECK(has("\"name\":\"Keller\"") && has("\"has_password\":false"), "after a restart the password is unknown");
  CHECK(list("path=/smb/Keller") == 502 && has("smb_login") && has("fehlt das Kennwort"), "and is asked for");
  CHECK(net("{\"action\":\"save\",\"old\":\"Keller\",\"name\":\"Keller\",\"server\":\"%s\",\"share\":\"Spiele\",\"user\":\"spieler\",\"password\":\"" PW "\",\"remember\":true}", g_srv) == 200, "entered again");
  ps5tm_smb_test_restart();
  CHECK(list("path=/smb/Keller") == 200, "remembered over a restart");
  CHECK(list("path=/smb/127.0.0.1") == 200, "the guest's too");

  CHECK(net("{\"action\":\"remove\",\"name\":\"Keller\"}") == 200 && list("path=/smb/Keller") == 404 && !file_has(file, "geheim"), "removed, with its password");
  for(int i = 0; i < 20; i++) net("{\"action\":\"save\",\"name\":\"N%d\",\"server\":\"%s\",\"share\":\"Musik\"}", i, g_srv);
  CHECK(g_status == 409 && has("smb_full"), "at most 16");

  /* a file nobody can have written */
  FILE *f = fopen(file, "wb");
  fputs("{\"v\":1,\"connections\":[{\"name\":\"../x\",\"server\":\"a\",\"share\":\"b\"},7,{\"name\":\"ok\",\"server\":\"127.0.0.1:1\",\"share\":\"S\"},{\"name\":\"OK\",\"server\":\"b\",\"share\":\"S\"}]}", f);
  fclose(f);
  ps5tm_smb_test_restart();
  callq(NET, "");
  CHECK(has("\"name\":\"ok\"") && !has("../x") && !has("\"OK\""), "broken entries are left out");
}

int
main(int argc, char **argv) {
  if(argc < 3) return 2;
  const char *m = argv[1], *user = argc > 3 ? argv[3] : "spieler";
  g_srv = argv[2];
  g_verbose = getenv("SMB_TEST_VERBOSE") != NULL;
  if(system("mkdir -p '" FM_ROOT "/data'") != 0) return 2;
  if(!strcmp(m, "full")) full();
  else if(!strcmp(m, "short")) {
    CHECK(net("{\"action\":\"save\",\"server\":\"%s\",\"share\":\"Spiele\",\"name\":\"S\"}", g_srv) == 200, "saving as a guest");
    reading("/smb/S");
  } else if(!strcmp(m, "login")) {
    CHECK(net("{\"action\":\"shares\",\"server\":\"%s\"}", g_srv) == 502 && has("smb_login") && has("keine G"), "no guests here");
    CHECK(net("{\"action\":\"shares\",\"server\":\"%s\",\"user\":\"spieler\",\"password\":\"" PW "\"}", g_srv) == 200 && has("\"Spiele\""), "the shares");
    CHECK(net("{\"action\":\"save\",\"server\":\"%s\",\"share\":\"Spiele\",\"name\":\"S\",\"user\":\"spieler\",\"password\":\"" PW "\"}", g_srv) == 200, "saving");
    reading("/smb/S");
    refusals("/smb/S");
  } else if(!strcmp(m, "odd")) {                  /* as Windows 11 does it */
    CHECK(net("{\"action\":\"shares\",\"server\":\"%s\"}", g_srv) == 502 && has("smb_login") && has("keine G"), "no guests, told with an odd status");
    CHECK(net("{\"action\":\"save\",\"server\":\"%s\",\"share\":\"Spiele\"}", g_srv) == 502 && has("keine G") && !has("Laufwerk"), "saving as a guest");
    CHECK(net("{\"action\":\"shares\",\"server\":\"%s\",\"user\":\"seltsam\",\"password\":\"x\"}", g_srv) == 502 && has("unbekannten Fehler") && !has("Laufwerk"), "an odd status for a user");
  } else if(!strcmp(m, "anon")) {
    CHECK(net("{\"action\":\"shares\",\"server\":\"%s\"}", g_srv) == 200 && has("\"Spiele\""), "without any name");
  } else if(!strcmp(m, "smb1")) {
    CHECK(net("{\"action\":\"shares\",\"server\":\"%s\"}", g_srv) == 502 && has("SMB 1 geht nicht"), "a server that hangs up");
  } else if(!strcmp(m, "samba")) {
    CHECK(net("{\"action\":\"shares\",\"server\":\"%s\",\"user\":\"%s\",\"password\":\"falsch\"}", g_srv, user) == 502 && has("Kennwort stimmt nicht"), "a wrong password");
    CHECK(net("{\"action\":\"shares\",\"server\":\"%s\",\"user\":\"%s\",\"password\":\"" PW "\"}", g_srv, user) == 200 && has("\"Spiele\"") && has("\"Tresor\"") && !has("Versteckt"), "the shares");
    CHECK(net("{\"action\":\"save\",\"server\":\"%s\",\"share\":\"Fehlt\",\"user\":\"%s\",\"password\":\"" PW "\"}", g_srv, user) == 502 && has("gibt es auf dem Server nicht"), "no such share");
    for(int i = 0; i < 2; i++) {
      CHECK(net("{\"action\":\"save\",\"server\":\"%s\",\"share\":\"%s\",\"name\":\"S%d\",\"user\":\"%s\",\"password\":\"" PW "\"}", g_srv, i ? "Tresor" : "Spiele", i, user) == 200, "saving");
      if(system("rm -rf '" FM_ROOT "/data' && mkdir -p '" FM_ROOT "/data'") != 0) return 2;
      reading(i ? "/smb/S1" : "/smb/S0");
    }
    refusals("/smb/S1");
  } else return 2;
  printf("%d ok, %d failed\n", g_ok, g_fail);
  return g_fail != 0;
}
