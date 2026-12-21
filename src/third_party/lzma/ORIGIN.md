# LZMA SDK (7-Zip)

- **Autor:** Igor Pavlov, <https://www.7-zip.org/sdk.html>
- **Fassung:** 26.03 (`7zVersion.h`), Ordner `C` von <https://github.com/ip7z/7zip>, Commit `0766b733fe3e06dd2a7f9a3cfbf2108ac73abd17`
- **Bezogen über:** BFpilot 5.0 (`third_party/wfm-7zip-helper/C`), dort aus owendswang/wfm-7zip-helper
- **Lizenz:** gemeinfrei (public domain), siehe `lzma.txt` und den Vermerk am Anfang jeder Datei
- **Änderungen:** keine; übernommen sind nur die 32 Quelldateien, die zum Lesen von 7z gebraucht werden, dazu `lzma.txt`
- **Gebaut:** eigene Regel im `Makefile` (`gen/lzma/*.o`), mit `Z7_PPMD_SUPPORT`
- **Benutzt von:** `src/arcstream.c` (LZMA, LZMA2, PPMd7, Delta, x86- und weitere Filter) und `src/archive.c` (Verzeichnis eines 7z). Nicht
  übernommen: RAR (andere Lizenz) und die Verschlüsselung.
