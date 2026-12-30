/* Host test of WebDAV servers in the file manager (21.12.2026): the real src/filemgr.c, src/smbvol.c and src/davvol.c against server.py (run.sh).
 *   test <full|style|login|guest|ntlm|ssh|tls|https|web|web404|silent> <host:port> */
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
#include "davvol.h"
#include "ntfsvol.h"
#include "smbvol.h"
#include "ps5tm.h"

#include "fm_app.inc"

void ps5tm_smb_test_restart(void);

static const char g_fs[] = "dav", *g_time = "\"mtime\":1700000000";
#include "fm_nettest.inc"

#define SAVE "{\"action\":\"save\",\"kind\":\"dav\",\"server\":\"%s\""
#define LOGIN ",\"user\":\"spieler\",\"password\":\"" PW "\""

/* reading at any place, and over again */
static void
anywhere(const char *path) {
  static const uint64_t at[] = { 0, 4096, 5000000, 100, 200000, 5255224, 5255225, 2097152, 2097152 };
  ps5tm_smbses_t *s = NULL;
  ps5tm_smbfile_t *f = NULL;
  const char *rest = "";
  uint64_t size = 0;
  CHECK(ps5tm_smb_open(path, &s, &rest) == 0 && ps5tm_smb_fopen(s, rest, &f, &size) == 0 && size == 5255225, "opened by hand");
  for(size_t i = 0; f && i < sizeof(at) / sizeof(at[0]); i++) {
    unsigned char b[4096];
    const ssize_t k = ps5tm_smb_pread(f, b, sizeof(b), at[i]);
    const uint64_t want = size - at[i] < sizeof(b) ? size - at[i] : sizeof(b);
    int same = k == (ssize_t)want;
    for(ssize_t j = 0; same && j < k; j++) same = b[j] == (unsigned char)((at[i] + (uint64_t)j) * 131 + ((at[i] + (uint64_t)j) >> 9));
    CHECK(same, "reading at %llu (%zd)", (unsigned long long)at[i], k);
  }
  ps5tm_smb_fclose(f);
  ps5tm_smbstat_t one;
  CHECK(ps5tm_smb_stat(s, "/notiz.txt", &one) == 0 && one.size == 10, "a question after a transfer that was cut off");
  ps5tm_smb_close(s);
}

static void
full(void) {
  char q[400];
  static char buf[8 << 20];
  struct stat st;
  const char *file = PS5TM_SMB_FILE;
  /* the window */
  CHECK(net("{\"action\":\"save\",\"kind\":\"dav\",\"server\":\"\"}") == 400 && has("smb_bad_address") && has("http://"), "no address");
  CHECK(net(SAVE "}", "https://nas/dav") == 400 && has("https"), "no https");
  CHECK(net(SAVE "}", "http://nas:99999") == 400, "no such port");
  CHECK(net(SAVE "}", "http://nas/a%2Fb") == 400 && has("smb_bad_folder"), "a hidden slash");
  CHECK(net(SAVE "}", "http://nas/a/%2e%2e/b") == 400 && has("smb_bad_folder"), "a hidden way up");
  CHECK(net(SAVE ",\"share\":\"../x\"}", g_srv) == 400 && has("smb_bad_folder"), "no way up by the start folder");
  CHECK(net("{\"action\":\"shares\",\"kind\":\"dav\",\"server\":\"%s\"}", g_srv) == 400, "there are no shares to look for");
  CHECK(net(SAVE "}", "127.0.0.1:1") == 502 && has("antwortet nicht"), "nothing listens there");
  CHECK(net(SAVE "}", "gibt-es-nicht.invalid") == 502 && has("nicht bekannt"), "an unknown name");
  CHECK(net(SAVE ",\"user\":\"spieler\",\"password\":\"falsch\"}", g_srv) == 502 && has("smb_login") && has("Kennwort stimmt nicht"), "a wrong password");
  CHECK(net(SAVE ",\"user\":\"spieler\"}", g_srv) == 502 && has("smb_login") && has("fehlt das Kennwort"), "no password at all");
  CHECK(net(SAVE ",\"user\":\"spieler\",\"password\":\"a\\r\\nX: y\"}", g_srv) == 400, "a line end in the password is no header");
  CHECK(net(SAVE LOGIN ",\"share\":\"Spiele/fehlt\"}", g_srv) == 502 && has("Startordner gibt es"), "a start folder that is not there");
  CHECK(net(SAVE LOGIN ",\"share\":\"Spiele/notiz.txt\"}", g_srv) == 502, "a file is no start folder");
  callq(NET, "");
  CHECK(g_status == 200 && has("\"connections\":[]"), "nothing was saved so far");
  CHECK(net(SAVE ",\"share\":\"\\\\Spiele\\\\\",\"name\":\"NAS\",\"remember\":true" LOGIN "}", g_srv) == 200 && has("\"path\":\"/dav/NAS\"") && !has("geheim"), "saving");
  CHECK(stat(file, &st) == 0 && (st.st_mode & 0777) == 0600 && file_has(file, PW) && file_has(file, "\"dav\""), "the file");
  callq(NET, "");
  CHECK(has("\"kind\":\"dav\"") && has("\"share\":\"/Spiele\"") && has("\"has_password\":true") && !has("geheim"), "the list of connections");
  callq("/api/v1/files/places", "");
  CHECK(has("NAS (WebDAV · /Spiele)") && has("\"path\":\"/dav/NAS\"") && has("\"fs\":\"dav\"") && has("Vom Server wird nur gelesen"), "the place");
  CHECK(net("{\"action\":\"save\",\"kind\":\"dav\",\"server\":\"HTTP://%s/Bilder%%20%%26%%20mehr\",\"name\":\"nas\"" LOGIN "}", g_srv) == 409 && has("smb_name_taken"), "the name is taken");
  CHECK(net("{\"action\":\"save\",\"kind\":\"dav\",\"server\":\"http://%s/Spiele/\",\"share\":\"/Ordner\",\"name\":\"Tief\"" LOGIN "}", g_srv) == 200, "an address with a folder, and one below it");
  callq("/api/v1/files/places", "");
  CHECK(has("Tief (WebDAV · /Spiele/Ordner)"), "both together");
  CHECK(list("path=/dav/Tief") == 200 && has("\"name\":\"tief\"") && has("Übung"), "it begins in that folder");
  CHECK(list("path=/dav/Tief/tief") == 200 && has("ende.txt"), "and goes on from there");
  CHECK(net(SAVE LOGIN ",\"name\":\"Oben\"}", g_srv) == 200 && list("path=/dav/Oben") == 200 && has("\"name\":\"Spiele\"") && has("Bilder & mehr"), "the top folder");
  CHECK(list("path=/dav/Oben/Bilder%20%26%20mehr") == 200 && has("\"entries\":[]"), "a folder with nothing in it");

  reading("/dav/NAS");
  refusals("/dav/NAS");
  CHECK(list("path=/dav") == 404 && list("path=/dav/Fremd") == 404 && list("path=/ftp/NAS") == 404 && has("gibt es nicht (mehr)"), "no such place");
  CHECK(list("path=/dav/NAS/../../data") == 400, "no way out by ..");
  CHECK(list("path=/dav/NAS/Ordner%0D%0AX:%20y") != 200, "a line end in a path is no header");
  CHECK(list("path=/dav/NAS/notiz.txt") != 200, "a file is no folder");
  CHECK(list("path=/dav/NAS") == 200 && has("\"parent\":\"\"") && !has("\"system\":true"), "above it are the places");

  callq("/api/v1/files/size", "path=/dav/NAS/Ordner");
  CHECK(g_status == 200 && has("\"files\":2") && has("\"bytes\":10"), "the size of a folder");
  call("POST", "/api/v1/files/search", "{\"path\":\"/dav/NAS\",\"q\":\"ende\"}");
  wait_for("/api/v1/files/search");
  CHECK(has("/dav/NAS/Ordner/tief") && has("ende.txt"), "the search finds");
  call("POST", "/api/v1/files/download/prepare", "{\"paths\":[\"/dav/NAS/Ordner\",\"/dav/NAS/notiz.txt\"]}");
  char *id = strstr(g_body, "\"id\":\"");
  CHECK(g_status == 200 && id, "a TAR of a selection");
  if(id) {
    snprintf(q, sizeof(q), "id=%.16s", id + 6);
    size_t n = fetch("/api/v1/files/download", q, buf, sizeof(buf));
    CHECK(n > 4096 && memmem(buf, n, "Hallo Netz", 10) && memmem(buf, n, "Ordner/tief/ende.txt", 20), "the TAR holds the files (%zu)", n);
  }
  anywhere("/dav/NAS/gross.bin");
  int good = 1;
  for(int i = 0; i < 60; i++) good &= list(i & 1 ? "path=/dav/NAS/Ordner" : "path=/dav/NAS") == 200;
  CHECK(good, "many questions: the nonce gets too old on the way");

  /* a server in trouble */
  CHECK(list("path=/dav/NAS/verboten") == 502 && has("erlaubt diesem Benutzer"), "access denied");
  CHECK(list("path=/dav/NAS") == 200, "and the connection goes on");
  CHECK(list("path=/dav/NAS/riesig") == 502 && has("zu viele Eintr"), "a folder with too many entries");
  CHECK(list("path=/dav/NAS/boese") == 200 && has("gut.txt") && !has("passwd") && !has("a/b") && !has("zeile") && !has("null") && has("\"entries\":[{\"name\":\"gut.txt\"") && !strstr(strstr(g_body, "gut.txt") + 1, "\"name\":"),
        "names that are none are left out: %.600s", g_body);
  CHECK(has("\"total\":9,") && has("\"truncated\":true"), "and it says that there is more than it shows (not counting what is from other folders): %.600s", g_body);
  CHECK(list("path=/dav/NAS/teils") == 200 && has("da.txt") && !has("nicht.txt") && has("\"truncated\":true"), "an entry the server refuses is counted as left out: %.300s", g_body);
  CHECK(list("path=/dav/NAS/weg") == 200 && has("da.txt") && !has("nicht.txt") && has("\"truncated\":false"), "one that is gone since is not: %.300s", g_body);
  CHECK(list("path=/dav/NAS/doctype") == 200 && !has("boom"), "entities of the server's own are not replaced");
  CHECK(list("path=/dav/NAS/halb") == 502 && has("abgebrochen"), "half an answer is no folder");
  CHECK(list("path=/dav/NAS/fort") == 502 && has("kein WebDAV"), "a redirect to another server is not followed");
  CHECK(list("path=/dav/NAS/heim") == 502 && has("https"), "a redirect to https");
  static const char *const broken[] = { "gesperrt.bin", "kaputt.bin", "kurz.bin", "abbruch.bin" };
  for(size_t i = 0; i < 4; i++) {
    char from[100], to[100];
    snprintf(from, sizeof(from), "/dav/NAS/%s", broken[i]);
    snprintf(to, sizeof(to), "/data/%s", broken[i]);
    CHECK(transfer("/api/v1/files/copy", from, "/data", NULL) == 200 && has("\"state\":\"failed\"") && !exists(to), "%s leaves nothing", broken[i]);
    if(!i) CHECK(has("gesperrt"), "locked, it says");
  }
  size_t len = 0;
  CHECK(transfer("/api/v1/files/copy", "/dav/NAS/ohne.bin", "/data", NULL) == 200 && has("\"state\":\"done\""), "a file without a size in the listing");
  free(read_file("/data/ohne.bin", &len));
  CHECK(len == 1234, "is whole (%zu)", len);
  CHECK(list("path=/dav/NAS") == 200, "a new connection after that");
  sleep(5);
  CHECK(list("path=/dav/NAS") == 200, "a connection the server has closed meanwhile");
  uint64_t t0 = ps5tm_mono_ms();
  CHECK(transfer("/api/v1/files/copy", "/dav/NAS/stumm.bin", "/data", NULL) == 200 && has("\"state\":\"failed\"") && !exists("/data/stumm.bin"), "a silent server");
  CHECK(ps5tm_mono_ms() - t0 < 12000, "ends in time (%llu ms)", (unsigned long long)(ps5tm_mono_ms() - t0));

  /* editing */
  CHECK(net("{\"action\":\"save\",\"kind\":\"ftp\",\"old\":\"NAS\",\"name\":\"NAS\",\"server\":\"%s\",\"user\":\"spieler\"}", g_srv) == 502 && has("fehlt das Kennwort"), "another kind does not get the password");
  CHECK(net("{\"action\":\"save\",\"kind\":\"dav\",\"old\":\"NAS\",\"name\":\"Keller\",\"server\":\"http://%s\",\"share\":\"/Spiele\",\"user\":\"spieler\",\"remember\":false}", g_srv) == 200 && has("/dav/Keller"), "renamed, password kept");
  ps5tm_smb_test_restart();
  CHECK(list("path=/dav/Keller") == 502 && has("smb_login") && has("fehlt das Kennwort"), "after a restart it is asked for");
  CHECK(net("{\"action\":\"remove\",\"name\":\"Keller\"}") == 200 && list("path=/dav/Keller") == 404, "removed");
}

int
main(int argc, char **argv) {
  if(argc < 3) return 2;
  const char *m = argv[1];
  g_srv = argv[2];
  g_verbose = getenv("DAV_TEST_VERBOSE") != NULL;
  if(system("mkdir -p '" FM_ROOT "/data'") != 0) return 2;
  if(!strcmp(m, "full")) full();
  else if(!strcmp(m, "style")) {
    CHECK(net(SAVE LOGIN ",\"share\":\"Spiele\",\"name\":\"S\"}", g_srv) == 200, "saving");
    reading("/dav/S");
    anywhere("/dav/S/gross.bin");
    CHECK(list("path=/dav/S/boese") == 200 && has("gut.txt") && !has("passwd") && !has("a/b"), "names that are none");
    CHECK(list("path=/dav/S/leer") == 200 && has("\"entries\":[]"), "an empty folder");
    CHECK(list("path=/dav/S/Ordner/tief") == 200 && has("\"total\":1,") && has("ende.txt"), "a folder with one file");
    CHECK(list("path=/dav/S/fehlt/tiefer") == 404, "a folder in one that is not there");
    CHECK(net(SAVE LOGIN ",\"name\":\"Oben\"}", g_srv) == 200 && list("path=/dav/Oben") == 200 && has("\"name\":\"Spiele\"") && has("\"total\":3,"), "the top folder");
  } else if(!strcmp(m, "login")) {
    CHECK(net(SAVE "}", g_srv) == 502 && has("smb_login") && has("keine G"), "a user is wanted");
    CHECK(net(SAVE ",\"user\":\"spieler\",\"password\":\"falsch\"}", g_srv) == 502 && has("Kennwort stimmt nicht"), "a wrong password");
    CHECK(net(SAVE LOGIN ",\"share\":\"Spiele\",\"name\":\"S\"}", g_srv) == 200, "with a user");
    reading("/dav/S");
  } else if(!strcmp(m, "guest")) CHECK(net(SAVE "}", g_srv) == 200, "without a user");
  else if(!strcmp(m, "ntlm")) CHECK(net(SAVE LOGIN "}", g_srv) == 502 && has("Basic und Digest"), "another kind of login");
  else if(!strcmp(m, "ssh") || !strncmp(m, "web", 3)) CHECK(net(SAVE "}", g_srv) == 502 && has("kein WebDAV-Server"), "another service");
  else if(!strcmp(m, "tls") || !strcmp(m, "https")) CHECK(net(SAVE "}", g_srv) == 502 && has("(https)"), "encrypted only");
  else if(!strcmp(m, "silent")) CHECK(net(SAVE "}", g_srv) == 502, "says nothing");
  else return 2;
  printf("%d ok, %d failed\n", g_ok, g_fail);
  return g_fail != 0;
}
