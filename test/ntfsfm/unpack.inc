/* What is in a ZIP or 7z, and unpacking it (fm_unpack.inc, 21.12.2026): on the console's side and from and onto the stick with NTFS. The
 * archives come from archives.py; the formats themselves are tested in test/archive. */
static int
unpack(const char *path, const char *dest, const char *more) {
  char body[1400];
  snprintf(body, sizeof(body), "{\"path\":\"%s\",\"dest\":\"%s\"%s}", path, dest, more);
  call("POST", "/api/v1/files/unpack", body);
  const int st = g_status;
  if(st == 200) wait_job();
  return st;
}

static int
holds(const char *rel, const char *want) {
  size_t n = 0;
  char *b = read_file(rel, &n);
  const int ok = b && n == strlen(want) && !memcmp(b, want, n);
  free(b);
  return ok;
}

static void
test_unpack(void) {
  char out[1024], cmd[900];
  snprintf(cmd, sizeof(cmd), "mv '%s/../arc' '%s/data/arc'", ROOT, ROOT);      /* made by archives.py */
  if(system(cmd) != 0) exit(2);
  /* 1. looking */
  callq("/api/v1/files/archive", "path=%2Fdata%2Farc%2FSammlung.zip");
  CHECK(g_status == 200 && has("\"files\":4") && has("\"folders\":3") && has("\"bytes\":16") && has("\"can_unpack\":true") && has("\"format\":\"zip\"")
        && has("\"dest\":\"/data/arc/Sammlung\"") && has("\"dest_exists\":false") && has("\"dest_error\":\"\"") && has("\"root\":\"\""), "look");
  CHECK(has("\"entries\":[{\"name\":\"Spiel/a.txt\",\"type\":\"file\",\"size\":4},{\"name\":\"Spiel/leer\",\"type\":\"dir\"},{\"name\":\"Spiel/tief/b.txt\""), "its entries, sorted by folder");
  callq("/api/v1/files/archive", "path=%2Fdata%2Farc%2Feins.zip&limit=1");
  CHECK(has("\"root\":\"Wurzel\"") && has("\"total\":2") && !has("y/z.txt"), "one folder holds everything; the limit");
  callq("/api/v1/files/archive", "path=%2Fdata%2Farc%2Fteile.7z.002");
  CHECK(g_status == 200 && has("\"format\":\"7z\"") && has("\"files\":3") && has("\"dest\":\"/data/arc/teile\"") && !has("\"parts\":1,"), "parts, from the second one");
  callq("/api/v1/files/archive", "path=%2Fdata%2Farc%2Fkein.zip");
  CHECK(g_status == 400 && has("kein ZIP- oder 7z-Archiv"), "not an archive");
  callq("/api/v1/files/archive", "path=%2Fdata%2Farc%2Fgibts.zip");
  CHECK(g_status == 404, "not there");
  callq("/api/v1/files/archive", "path=%2Fdata%2F..%2Fx.zip");
  CHECK(g_status == 400, "a path with ..");
  callq("/api/v1/files/archive", "path=%2Fdata%2Farc");
  CHECK(g_status == 400, "a folder");
  callq("/api/v1/files/archive", "path=%2Fdata%2Farc%2Fklein.7z&dest=%2Fntfs0%2Fneu%2Ftief");
  CHECK(g_status == 200 && has("\"dest\":\"/ntfs0/neu/tief\"") && has("\"dest_exists\":false") && has("\"dest_error\":\"\"") && !has("\"free_bytes\":0,"), "the room of another target");

  /* 2. unpacking into a new folder, one that is two levels deep */
  CHECK(unpack("/data/arc/Sammlung.zip", "/data/aus/neu", "") == 200 && has("\"state\":\"done\"") && has("\"files_done\":4") && has("\"files_total\":4") && has("\"bytes_done\":16"), "unpack");
  CHECK(holds("/data/aus/neu/Spiel/a.txt", "eins") && holds("/data/aus/neu/Spiel/tief/b.txt", "zwei") && holds("/data/aus/neu/c.txt", "drei") && holds("/data/aus/neu/Ünicode.txt", "vier")
        && exists("/data/aus/neu/Spiel/leer") && exists("/data/arc/Sammlung.zip"), "what came out");
  /* 3. again: the names are taken; each choice */
  put_file("/data/aus/neu/c.txt", "alt", 3);
  CHECK(unpack("/data/arc/Sammlung.zip", "/data/aus/neu", "") == 409 && has("\"code\":\"exists\"") && has("\"Spiel/a.txt\"") && has("\"c.txt\"") && holds("/data/aus/neu/c.txt", "alt"), "taken: asks");
  CHECK(unpack("/data/arc/Sammlung.zip", "/data/aus/neu", ",\"conflict\":\"skip\",\"delete_after\":true") == 200 && has("\"state\":\"done\"") && has("4 Einträge gab es im Ziel schon") && has("Das Archiv wurde nicht gelöscht")
        && holds("/data/aus/neu/c.txt", "alt") && exists("/data/arc/Sammlung.zip"), "skip: the archive stays");
  CHECK(unpack("/data/arc/Sammlung.zip", "/data/aus/neu", ",\"conflict\":\"keep\"") == 200 && holds("/data/aus/neu/c (2).txt", "drei") && holds("/data/aus/neu/Spiel/a (2).txt", "eins") && holds("/data/aus/neu/c.txt", "alt"), "keep both");
  CHECK(unpack("/data/arc/Sammlung.zip", "/data/aus/neu", ",\"conflict\":\"replace\"") == 200 && holds("/data/aus/neu/c.txt", "drei"), "replace");
  CHECK(unpack("/data/arc/Sammlung.zip", "/data/aus/neu", ",\"conflict\":\"weg\"") == 400, "an unknown choice");
  /* a folder where a file should go, a file where a folder should go, a link where a folder should go */
  put_file("/data/aus/quer/c.txt/drin", "x", 1);
  CHECK(unpack("/data/arc/Sammlung.zip", "/data/aus/quer", ",\"conflict\":\"replace\"") == 409 && has("ein Ordner"), "a folder is not replaced by a file");
  put_file("/data/aus/quer2/Spiel", "x", 1);
  CHECK(unpack("/data/arc/Sammlung.zip", "/data/aus/quer2", "") == 200 && has("\"state\":\"failed\"") && has("ist im Ziel kein Ordner") && exists("/data/aus/quer2/Spiel"), "a file in the way of a folder");
  snprintf(cmd, sizeof(cmd), "mkdir -p '%s/data/aus/quer3' '%s/data/fremd' && ln -s '%s/data/fremd' '%s/data/aus/quer3/Spiel'", ROOT, ROOT, ROOT, ROOT);
  if(system(cmd) != 0) exit(2);
  CHECK(unpack("/data/arc/Sammlung.zip", "/data/aus/quer3", "") == 200 && has("\"state\":\"failed\"") && !exists("/data/fremd/a.txt"), "nothing is written through a link");
  /* 4. names that differ only in case, links, delete afterwards */
  CHECK(unpack("/data/arc/zwei.zip", "/data/aus/zwei", "") == 200 && has("im Archiv wie eine andere") == !exists("/data/aus/zwei/D.txt"), "two names in one");
  /* a file with the name of a folder that comes after it in the archive ended the job before (review 22.12.2026) */
  CHECK(unpack("/data/arc/davor.zip", "/data/aus/davor", "") == 200 && has("\"state\":\"done\"") && has("2 Dateien heißen im Archiv wie eine andere"), "a file before the folder of its name: %.300s", g_body);
  CHECK(holds("/data/aus/davor/d (2)", "datei") && holds("/data/aus/davor/d/e.txt", "innen") && holds("/data/aus/davor/x/y", "zuerst") && holds("/data/aus/davor/x (2)", "danach"),
        "both are there, the file with a number");
  CHECK(unpack("/data/arc/link.zip", "/data/aus/link", ",\"delete_after\":true") == 200 && has("Eine Verknüpfung im Archiv wurde ausgelassen.") && holds("/data/aus/link/echt.txt", "ja") && !exists("/data/aus/link/verweis") && exists("/data/arc/link.zip"), "a link is left out");
  CHECK(unpack("/data/arc/weg.zip", "/data/aus/weg", ",\"delete_after\":true") == 200 && has("Das Archiv wurde gelöscht.") && holds("/data/aus/weg/w.txt", "weg") && !exists("/data/arc/weg.zip"), "the archive goes");
  CHECK(unpack("/data/arc/teile.7z.001", "/data/aus/teile", ",\"delete_after\":true") == 200 && holds("/data/aus/teile/o/a.txt", "Hallo aus 7z\n") && holds("/data/aus/teile/Grüße.txt", "uml\n")
        && !exists("/data/arc/teile.7z.001") && !exists("/data/arc/teile.7z.002"), "all parts go");
  /* 5. a broken one: the new folder goes again, one that was there keeps what is good */
  CHECK(unpack("/data/arc/teil-kaputt.zip", "/data/aus/k1/k2", "") == 200 && has("\"state\":\"failed\"") && has("beschädigt") && has("wieder entfernt") && !exists("/data/aus/k1"), "broken: the folder is gone");
  CHECK(unpack("/data/arc/teil-kaputt.zip", "/data/aus", ",\"delete_after\":true") == 200 && has("\"state\":\"failed\"") && has("liegt im Zielordner") && holds("/data/aus/gut.txt", "gut") && !exists("/data/aus/schlecht.txt")
        && exists("/data/arc/teil-kaputt.zip"), "broken: into a folder that was there");
  snprintf(cmd, sizeof(cmd), "find '%s/data/aus' -name '.ps5cc*' | grep -q .", ROOT);
  CHECK(system(cmd) != 0, "no half files are left");
  /* 6. refusals */
  CHECK(unpack("/data/arc/lang.zip", "/data/aus/lang", "") == 400 && has("zu lang") && !exists("/data/aus/lang"), "names too long");
  CHECK(unpack("/data/arc/klein.7z", "/", "") == 400, "not into the root");
  CHECK(unpack("/data/arc/klein.7z", "/data/aus/gut.txt", "") == 409 && has("ist kein Ordner"), "the target is a file");
  CHECK(unpack("/data/arc/kein.zip", "/data/aus/x", "") == 400 && !exists("/data/aus/x"), "no archive, no folder");
  /* 7. onto the stick and from it */
  CHECK(unpack("/data/arc/klein.7z", "/ntfs0/aus7z/tief", "") == 200 && has("\"state\":\"done\""), "onto NTFS");
  fetch("/api/v1/files/download", "path=%2Fntfs0%2Faus7z%2Ftief%2Fo%2Fa.txt", out, sizeof(out));
  CHECK(strstr(out, "\r\n\r\nHallo aus 7z\n"), "its file on NTFS: %s", out);
  callq("/api/v1/files/list", "path=%2Fntfs0%2Faus7z%2Ftief%2Fo");
  CHECK(has("\"name\":\"leer\""), "the empty folder too");
  CHECK(unpack("/data/arc/klein.7z", "/ntfs0/aus7z/tief", "") == 409 && has("\"code\":\"exists\""), "taken on NTFS");
  CHECK(unpack("/data/arc/klein.7z", "/ntfs0/aus7z/tief", ",\"conflict\":\"replace\"") == 409 && has("NTFS"), "nothing is replaced there");
  CHECK(unpack("/data/arc/klein.7z", "/ntfs0/aus7z/tief", ",\"conflict\":\"keep\"") == 200 && has("\"state\":\"done\""), "keep both there");
  fetch("/api/v1/files/download", "path=%2Fntfs0%2Faus7z%2Ftief%2Fo%2Fa%20(2).txt", out, sizeof(out));
  CHECK(strstr(out, "\r\n\r\nHallo aus 7z\n"), "the second one: %s", out);
  CHECK(unpack("/data/arc/gross.zip", "/ntfs0/passt-nicht", "") == 409 && has("nicht genug Platz"), "no room on the stick");
  CHECK(unpack("/data/arc/teil-kaputt.zip", "/ntfs0/kaputt", "") == 200 && has("\"state\":\"failed\""), "broken, onto NTFS");
  callq("/api/v1/files/list", "path=%2Fntfs0");
  CHECK(!has("\"kaputt\"") && has("\"aus7z\""), "its folder is gone again");
  CHECK(transfer("/api/v1/files/copy", "/data/arc/klein.7z", "/ntfs0/aus7z", NULL) == 200, "the archive onto the stick");
  CHECK(unpack("/ntfs0/aus7z/klein.7z", "/data/aus/von-ntfs", ",\"delete_after\":true") == 200 && holds("/data/aus/von-ntfs/b.txt", "b\n") && has("Das Archiv wurde gelöscht."), "from NTFS, and it goes there");
  callq("/api/v1/files/list", "path=%2Fntfs0%2Faus7z");
  CHECK(!has("klein.7z"), "it is gone there");
  /* 8. cancelled in the middle */
  call("POST", "/api/v1/files/unpack", "{\"path\":\"/data/arc/gross.zip\",\"dest\":\"/data/aus/gross\"}");
  CHECK(g_status == 200, "a large one starts");
  callq("/api/v1/files/archive", "path=%2Fdata%2Farc%2Fklein.7z");
  CHECK(g_status == 200, "looking goes on beside a job");
  call("POST", "/api/v1/files/unpack", "{\"path\":\"/data/arc/klein.7z\",\"dest\":\"/data/aus/zweiter\"}");
  CHECK(g_status == 409 || !ps5tm_filemgr_busy(), "one at a time");
  call("POST", "/api/v1/files/job/cancel", "{}");
  wait_job();
  CHECK(has("\"state\":\"cancelled\"") && has("wieder entfernt") && !exists("/data/aus/gross") && exists("/data/arc/gross.zip"), "cancelled: gone again");
}
