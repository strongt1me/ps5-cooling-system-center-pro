# libsmb2

- **Autor:** Ronnie Sahlberg und Mitwirkende, <https://github.com/sahlberg/libsmb2>
- **Fassung:** 6.1.0, Commit `d67e213a5c4e7e4969fd81f0b95e4ca5831fbba1`
- **Bezogen über:** BFpilot 5.0 (`third_party/libsmb2`), mit dessen Ergänzungen; `BFPILOT_CHANGES.md` nennt sie (`BFPILOT_SOURCE.json` und die dort
  genannten Prüfprogramme gehören zu BFpilot und liegen hier nicht)
- **Lizenz:** LGPL-2.1-or-later, siehe `COPYING` und `LICENCE-LGPL-2.1.txt`. Einzelne Dateien in `lib/` haben eigene Vermerke: AES (gemeinfrei),
  SHA und HMAC (RFC 4634), MD4 und MD5 (jeweils am Dateianfang)
- **Übernommen:** `lib/` (die Quelldateien aus `lib/Makefile.am`), `include/` und `ps5/config.h`. Nicht übernommen: Kerberos (`krb5-wrapper`), Beispiele,
  Werkzeuge, andere Plattformen
- **Eigene Änderungen (24.12.2026):** zwei Fehler bei Freigaben, für die der Server Verschlüsselung verlangt, gefunden mit Samba 4.23.6 (`test/smb`):
  `lib/pdu.c` und `lib/socket.c`: Verlangt der Server auch Signaturen, wurden verschlüsselte Anfragen zusätzlich signiert und an entschlüsselten Antworten
  eine Signatur geprüft, die sie nicht tragen; jede Antwort galt als falsch. `lib/libsmb2.c`: Bei SMB 3.0 und 3.0.2 fehlten die Schlüssel, wenn erst die
  Freigabe Verschlüsselung verlangt; der Server legte auf
- **Gebaut:** eigene Regel im `Makefile` (`gen/smb2/*.o`), ohne `HAVE_LIBKRB5` (Anmeldung mit NTLMv2, als Gast oder ohne Namen). Der ganze Quelltext der
  App liegt offen, jeder kann sie mit einer geänderten libsmb2 neu bauen (`docs/ENTWICKLUNG.md`)
- **Benutzt von:** `src/smbvol.c`, nur zum Lesen: Freigaben auflisten, Ordner lesen, Dateien öffnen und lesen
