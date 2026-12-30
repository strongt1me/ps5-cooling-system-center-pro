/* Host test of FTP servers in the file manager (21.12.2026): the real src/filemgr.c, src/smbvol.c and src/ftpvol.c against server.py (run.sh).
 *   test <full|short|unix|dos|login|ssh|busy|silent|tls|nodata> <host:port> */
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

static const char g_fs[] = "ftp", *g_time = "\"mtime\":1700000000";
#include "fm_nettest.inc"

#define SAVE "{\"action\":\"save\",\"kind\":\"ftp\",\"server\":\"%s\""
#define LOGIN ",\"user\":\"spieler\",\"password\":\"" PW "\""

/* Folders that can be entered but not listed (26.12.2026): never an empty one. */
static void
unlisted(const char *at) {
  char q[200];
  snprintf(q, sizeof(q), "path=%s/zu550", at);
  CHECK(list(q) == 502 && has("erlaubt diesem Benutzer"), "550 on the listing is no empty folder (%d): %.200s", g_status, g_body);
  snprintf(q, sizeof(q), "path=%s/zu226", at);
  CHECK(list(q) == 502 && has("erlaubt diesem Benutzer"), "nor is \"226 (but failed to open directory)\" (%d): %.200s", g_status, g_body);
  snprintf(q, sizeof(q), "path=%s/stumm550", at);
  CHECK(list(q) == 502, "nor a 550 that gives no reason (%d): %.200s", g_status, g_body);
  snprintf(q, sizeof(q), "path=%s/leer450", at);
  CHECK(list(q) == 200 && has("\"total\":0,"), "\"450 No files found\" is an empty one (%d): %.200s", g_status, g_body);
  snprintf(q, sizeof(q), "path=%s", at);
  CHECK(list(q) == 200, "and the connection goes on");
  snprintf(q, sizeof(q), "%s/tuecke", at);
  CHECK(transfer("/api/v1/files/copy", q, "/data", NULL) == 200 && has("\"state\":\"failed\"") && has("tuecke") && has("erlaubt diesem Benutzer") && !exists("/data/tuecke"),
        "a copy with such a folder in it is not done, and says why: %.400s", g_body);
  snprintf(q, sizeof(q), "path=%s/tuecke", at);
  callq("/api/v1/files/size", q);
  CHECK(g_status != 200 && has("erlaubt diesem Benutzer"), "nor is its size told without that folder (%d): %.200s", g_status, g_body);
}

static void
full(void) {
  char q[400];
  static char buf[8 << 20];
  struct stat st;
  const char *file = PS5TM_SMB_FILE;
  /* the window */
  CHECK(net("{\"action\":\"save\",\"kind\":\"ftp\",\"server\":\"\"}") == 400 && has("smb_bad_address") && has("Adresse des Servers"), "no address");
  CHECK(net(SAVE "}", "nas:99999") == 400, "no such port");
  CHECK(net(SAVE ",\"share\":\"../x\"}", g_srv) == 400 && has("smb_bad_folder"), "no way up by the start folder");
  CHECK(net("{\"action\":\"shares\",\"kind\":\"ftp\",\"server\":\"%s\"}", g_srv) == 400, "there are no shares to look for");
  CHECK(net("{\"action\":\"save\",\"kind\":\"gopher\",\"server\":\"%s\"}", g_srv) == 400, "an unknown kind");
  CHECK(net(SAVE "}", "127.0.0.1:1") == 502 && has("antwortet nicht"), "nothing listens there");
  CHECK(net(SAVE "}", "gibt-es-nicht.invalid") == 502 && has("nicht bekannt"), "an unknown name");
  CHECK(net(SAVE ",\"user\":\"spieler\",\"password\":\"falsch\"}", g_srv) == 502 && has("smb_login") && has("Kennwort stimmt nicht"), "a wrong password");
  CHECK(net(SAVE ",\"user\":\"spieler\"}", g_srv) == 502 && has("smb_login") && has("fehlt das Kennwort"), "no password at all");
  CHECK(net(SAVE ",\"user\":\"spieler\",\"password\":\"a\\r\\nDELE x\"}", g_srv) == 400, "a line end in the password is no command");
  CHECK(net(SAVE ",\"user\":\"zu\",\"password\":\"egal\"}", g_srv) == 502 && has("Benutzerkonto"), "a locked account");
  CHECK(net(SAVE ",\"share\":\"Spiele/fehlt\"}", g_srv) == 502 && has("Startordner gibt es"), "a start folder that is not there");
  callq(NET, "");
  CHECK(g_status == 200 && has("\"connections\":[]"), "nothing was saved so far");
  CHECK(net(SAVE ",\"share\":\"\\\\Spiele\\\\\",\"name\":\"NAS\",\"remember\":true" LOGIN "}", g_srv) == 200 && has("\"path\":\"/ftp/NAS\"") && !has("geheim"), "saving");
  CHECK(stat(file, &st) == 0 && (st.st_mode & 0777) == 0600 && file_has(file, PW) && file_has(file, "\"kind\""), "the file");
  callq(NET, "");
  CHECK(has("\"kind\":\"ftp\"") && has("\"share\":\"/Spiele\"") && has("\"has_password\":true") && !has("geheim"), "the list of connections");
  callq("/api/v1/files/places", "");
  CHECK(has("NAS (FTP · /Spiele)") && has("\"path\":\"/ftp/NAS\"") && has("\"fs\":\"ftp\"") && has("Vom Server wird nur gelesen"), "the place");
  CHECK(net("{\"action\":\"save\",\"server\":\"%s\",\"share\":\"x\",\"name\":\"nas\"}", "127.0.0.1:1") == 502, "a share does not work there");
  CHECK(net("{\"action\":\"save\",\"kind\":\"ftp\",\"server\":\"ftp://%s/Spiele/Ordner\",\"name\":\"nas\"}", g_srv) == 409 && has("smb_name_taken"), "the name is taken");
  CHECK(net("{\"action\":\"save\",\"kind\":\"ftp\",\"server\":\"ftp://%s/Spiele/Ordner\"}", g_srv) == 200 && has("/ftp/127.0.0.1\""), "anonymous; ftp:// with a folder");
  CHECK(list("path=/ftp/127.0.0.1") == 200 && has("\"name\":\"tief\"") && has("Übung"), "it begins in that folder");
  CHECK(list("path=/ftp/127.0.0.1/tief") == 200 && has("ende.txt"), "and goes on from there");
  CHECK(net(SAVE ",\"name\":\"Oben\"}", g_srv) == 200 && list("path=/ftp/Oben") == 200 && has("\"name\":\"Spiele\"") && list("path=/ftp/Oben/Spiele/Ordner") == 200, "the top folder");
  callq("/api/v1/files/places", "");
  CHECK(has("\"label\":\"Oben (FTP)\""), "its label");

  reading("/ftp/NAS");
  refusals("/ftp/NAS");
  CHECK(list("path=/ftp/nas/Ordner") == 200, "the name in another case");
  CHECK(list("path=/ftp") == 404 && list("path=/ftp/Fremd") == 404 && list("path=/smb/NAS") == 404 && has("gibt es nicht (mehr)"), "no such place");
  CHECK(list("path=/ftp/NAS/../../data") == 400, "no way out by ..");
  CHECK(list("path=/ftp/NAS/Ordner%0D%0ADELE%20notiz.txt") != 200, "a line end in a path is no command");
  CHECK(list("path=/ftp/NAS/notiz.txt") != 200, "a file is no folder");
  CHECK(list("path=/ftp/NAS") == 200 && has("\"parent\":\"\"") && !has("\"system\":true"), "above it are the places");
  CHECK(transfer("/api/v1/files/copy", "/ftp/NAS/verweis", "/data", NULL) != 200 || !exists("/data/verweis"), "a link is not copied");

  /* a part of a file, as a browser asks for it (Range) and as the viewer reads */
  snprintf(q, sizeof(q), "path=/ftp/NAS/Ordner");
  callq("/api/v1/files/size", q);
  CHECK(g_status == 200 && has("\"files\":2") && has("\"bytes\":10"), "the size of a folder");
  call("POST", "/api/v1/files/search", "{\"path\":\"/ftp/NAS\",\"q\":\"ende\"}");
  wait_for("/api/v1/files/search");
  CHECK(has("/ftp/NAS/Ordner/tief") && has("ende.txt"), "the search finds");
  call("POST", "/api/v1/files/largest", "{\"path\":\"/ftp/NAS\"}");
  wait_for("/api/v1/files/largest");
  CHECK(has("gross.bin") && has("5255225"), "the largest files");
  call("POST", "/api/v1/files/download/prepare", "{\"paths\":[\"/ftp/NAS/Ordner\",\"/ftp/NAS/notiz.txt\"]}");
  CHECK(g_status == 200 && has("\"id\":\""), "a TAR of a selection");
  char *id = strstr(g_body, "\"id\":\"");
  if(id) {
    snprintf(q, sizeof(q), "id=%.16s", id + 6);
    size_t n = fetch("/api/v1/files/download", q, buf, sizeof(buf));
    CHECK(n > 4096 && memmem(buf, n, "Hallo Netz", 10) && memmem(buf, n, "Ordner/tief/ende.txt", 20), "the TAR holds the files (%zu)", n);
  }

  /* reading at any place, and over again */
  ps5tm_smbses_t *s = NULL;
  ps5tm_smbfile_t *f = NULL;
  const char *rest = "";
  uint64_t size = 0;
  CHECK(ps5tm_smb_open("/ftp/NAS/gross.bin", &s, &rest) == 0 && ps5tm_smb_fopen(s, rest, &f, &size) == 0 && size == 5255225, "opened by hand");
  static const uint64_t at[] = { 0, 4096, 5000000, 100, 5255224, 5255225, 2097152, 2097152 };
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

  /* a server in trouble */
  CHECK(list("path=/ftp/NAS/verboten") == 502 && has("erlaubt diesem Benutzer"), "access denied");
  CHECK(list("path=/ftp/NAS") == 200, "and the connection goes on");
  unlisted("/ftp/NAS");
  CHECK(list("path=/ftp/NAS/riesig") == 502 && has("zu viele Eintr"), "a folder with too many entries");
  CHECK(list("path=/ftp/NAS/boese") == 200 && has("gut.txt") && !has("passwd") && !has("a/b") && has("\"total\":1,"), "names that are none are left out");
  CHECK(transfer("/api/v1/files/copy", "/ftp/NAS/gesperrt.bin", "/data", NULL) == 200 && has("\"state\":\"failed\"") && has("gesperrt") && !exists("/data/gesperrt.bin"), "a locked file");
  CHECK(transfer("/api/v1/files/copy", "/ftp/NAS/kaputt.bin", "/data", NULL) == 200 && has("\"state\":\"failed\"") && !exists("/data/kaputt.bin"), "a read error leaves nothing");
  CHECK(transfer("/api/v1/files/copy", "/ftp/NAS/kurz.bin", "/data", NULL) == 200 && has("\"state\":\"failed\"") && !exists("/data/kurz.bin"), "a file that ends too early is not a whole one");
  CHECK(transfer("/api/v1/files/copy", "/ftp/NAS/abbruch.bin", "/data", NULL) == 200 && has("\"state\":\"failed\"") && has("abgebrochen") && !exists("/data/abbruch.bin"), "the connection breaks");
  CHECK(list("path=/ftp/NAS") == 200, "a new connection after that");
  /* a listing that is wrong about a file's size (review 22.12.2026): never an empty or a cut file that counts as done */
  CHECK(transfer("/api/v1/files/copy", "/ftp/NAS/null.bin", "/data", NULL) == 200 && has("\"state\":\"failed\"") && has("mehr Daten") && !exists("/data/null.bin"),
        "a file listed as empty that is not: %.300s", g_body);
  CHECK(list("path=/ftp/NAS") == 200, "the connection goes on after it");
  CHECK(transfer("/api/v1/files/copy", "/ftp/NAS/mehr.bin", "/data", NULL) == 200 && has("\"state\":\"failed\"") && has("mehr Daten") && !exists("/data/mehr.bin"),
        "a file longer than its listing is not cut and called whole: %.300s", g_body);
  CHECK(transfer("/api/v1/files/copy", "/ftp/NAS/genau.bin", "/data", NULL) == 200 && has("\"state\":\"done\""), "SIZE puts a listing right: %.300s", g_body);
  {
    struct stat gs;
    CHECK(stat(FM_ROOT "/data/genau.bin", &gs) == 0 && gs.st_size == 1048576, "and the copy has what the server sent");
  }
  /* one name the server stumbles over (501) does not switch MLST and SIZE off for the files after it (review 22.12.2026) */
  CHECK(transfer("/api/v1/files/copy", "/ftp/NAS/leer/wort.bin", "/data", NULL) == 200 && has("\"state\":\"done\""), "a name the server stumbles over: %.300s", g_body);
  unlink(FM_ROOT "/data/genau.bin");
  CHECK(transfer("/api/v1/files/copy", "/ftp/NAS/genau.bin", "/data", NULL) == 200 && has("\"state\":\"done\""), "and SIZE is still asked after it: %.300s", g_body);
  callq("/api/v1/files/download", "path=/ftp/NAS/null.bin");
  CHECK(g_status == 502 && has("smb_failed") && has("mehr Daten"), "a server in trouble is not \"no such file\" (%d)", g_status);
  callq("/api/v1/files/view", "path=/ftp/NAS/gesperrt.bin");
  CHECK(g_status == 502 && has("gesperrt"), "a file the server does not hand out is not \"no text file\" (%d)", g_status);
  sleep(5);
  CHECK(list("path=/ftp/NAS") == 200, "a connection that was idle");
  uint64_t t0 = ps5tm_mono_ms();
  CHECK(transfer("/api/v1/files/copy", "/ftp/NAS/stumm.bin", "/data", NULL) == 200 && has("\"state\":\"failed\"") && !exists("/data/stumm.bin"), "a silent server");
  CHECK(ps5tm_mono_ms() - t0 < 12000, "ends in time (%llu ms)", (unsigned long long)(ps5tm_mono_ms() - t0));

  /* editing: the password stays for the same server, user and kind only */
  CHECK(net("{\"action\":\"save\",\"old\":\"NAS\",\"name\":\"NAS\",\"server\":\"%s\",\"share\":\"Spiele\",\"user\":\"spieler\"}", g_srv) == 502 && has("fehlt das Kennwort"), "another kind does not get the password");
  CHECK(net("{\"action\":\"save\",\"kind\":\"ftp\",\"old\":\"NAS\",\"name\":\"Keller\",\"server\":\"%s\",\"share\":\"/Spiele\",\"user\":\"spieler\",\"remember\":false}", g_srv) == 200 && has("/ftp/Keller"), "renamed, password kept");
  CHECK(!file_has(file, "geheim") && list("path=/ftp/Keller") == 200 && list("path=/ftp/NAS") == 404, "no longer remembered: gone from the file");
  ps5tm_smb_test_restart();
  CHECK(list("path=/ftp/Keller") == 502 && has("smb_login") && has("fehlt das Kennwort"), "after a restart it is asked for");
  CHECK(list("path=/ftp/Oben") == 200, "anonymous needs none");
  CHECK(net("{\"action\":\"remove\",\"name\":\"Keller\"}") == 200 && list("path=/ftp/Keller") == 404, "removed");

  /* the file of a version that knew only shares, and of one that knows more */
  FILE *w = fopen(file, "wb");
  fputs("{\"v\":1,\"connections\":[{\"name\":\"alt\",\"server\":\"a\",\"share\":\"b\"},{\"kind\":\"neu\",\"name\":\"n\",\"server\":\"a\",\"share\":\"b\"},{\"kind\":\"ftp\",\"name\":\"x\",\"server\":\"a\",\"share\":\"/../b\"},{\"kind\":\"ftp\",\"name\":\"f\",\"server\":\"a\"}]}", w);
  fclose(w);
  ps5tm_smb_test_restart();
  callq(NET, "");
  CHECK(has("\"kind\":\"smb\",\"name\":\"alt\"") && has("\"kind\":\"ftp\",\"name\":\"f\"") && !has("\"name\":\"n\"") && !has("\"name\":\"x\""), "old and unknown entries");
}

int
main(int argc, char **argv) {
  if(argc < 3) return 2;
  const char *m = argv[1];
  g_srv = argv[2];
  g_verbose = getenv("FTP_TEST_VERBOSE") != NULL;
  if(system("mkdir -p '" FM_ROOT "/data'") != 0) return 2;
  if(!strcmp(m, "full")) full();
  else if(!strcmp(m, "short") || !strcmp(m, "unix") || !strcmp(m, "dos")) {
    if(m[0] == 'u') g_time = "\"mtime\":1699920000";      /* "Nov 14  2023" is all it says */
    if(m[0] == 'd') g_time = "\"mtime\":1699999980";      /* and Windows gives no seconds */
    CHECK(net(SAVE ",\"share\":\"Spiele\",\"name\":\"S\"}", g_srv) == 200, "saving, anonymous");
    reading("/ftp/S");
    CHECK(list("path=/ftp/S/boese") == 200 && has("gut.txt") && !has("passwd") && !has("a/b"), "names that are none");
    if(m[0] == 'u') CHECK(has("\"truncated\":true"), "a line that says nothing to the app is counted as left out");
    if(m[0] == 'u') CHECK(list("path=/ftp/S") == 200 && has("\"truncated\":false"), "the sum above the list is no such line");
    unlisted("/ftp/S");
    CHECK(list("path=/ftp/S/fehlt/tiefer") == 404, "a folder in one that is not there");
    ps5tm_smbses_t *s = NULL;
    ps5tm_smbfile_t *f = NULL;
    const char *rest = "";
    uint64_t size = 0;
    unsigned char b[100];
    CHECK(ps5tm_smb_open("/ftp/S/gross.bin", &s, &rest) == 0 && ps5tm_smb_fopen(s, rest, &f, &size) == 0, "opened by hand");
    for(uint64_t at = 3000000; f && at < 5000000; at = at == 3000000 ? 1000 : at == 1000 ? 4000000 : 5000000)
      CHECK(ps5tm_smb_pread(f, b, sizeof(b), at) == 100 && b[0] == (unsigned char)(at * 131 + (at >> 9)), "reading at %llu", (unsigned long long)at);
    ps5tm_smb_fclose(f);
    ps5tm_smb_close(s);
  } else if(!strcmp(m, "login")) {
    CHECK(net(SAVE "}", g_srv) == 502 && has("smb_login") && has("keine G"), "no anonymous here");
    CHECK(net(SAVE LOGIN ",\"share\":\"Spiele\",\"name\":\"S\"}", g_srv) == 200, "with a user");
    refusals("/ftp/S");
  } else if(!strcmp(m, "ssh")) CHECK(net(SAVE "}", g_srv) == 502 && has("kein FTP-Server"), "another service");
  else if(!strcmp(m, "busy")) CHECK(net(SAVE "}", g_srv) == 502 && has("Zu viele Verbindungen"), "too many visitors");
  else if(!strcmp(m, "silent")) CHECK(net(SAVE "}", g_srv) == 502, "says nothing");
  else if(!strcmp(m, "tls")) CHECK(net(SAVE "}", g_srv) == 502 && has("FTPS"), "encrypted only");
  else if(!strcmp(m, "nodata")) CHECK(net(SAVE "}", g_srv) == 502 && has("Firewall"), "no data connection");
  else return 2;
  printf("%d ok, %d failed\n", g_ok, g_fail);
  return g_fail != 0;
}
