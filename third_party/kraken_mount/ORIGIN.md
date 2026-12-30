# Kraken Mount

**Version:** v0.6.5 (30.12.2026; davor v0.6.4 vom 27.12.2026)
**Autor:** quer3q
**Quelle:** https://github.com/quer3q/kraken-mount (Tag `v0.6.5`)
**Lizenz:** GPL-3.0-or-later (Lizenztext und Hinweise zu Fremdbausteinen im Quellprojekt: `LICENSE`, `THIRD_PARTY_NOTICES`)
**Datei der Veröffentlichung:** `kraken-mount_v0.6.5.elf` (PS5-ELF, 8 308 576 Bytes), unverändert
**SHA-256:** `5584b31e0768d5ce2ff32e262fbc3610058c7a87521a5aadfdcb79f6719f7e98` (gleich `SHA256SUMS` der Veröffentlichung; am 30.12.2026 von der Veröffentlichung v0.6.5 geladen)

`tools/patch_kraken.py` greift an allen sechs Stellen (2/2/2/4/2/6, 28 Bytes; am 30.12.2026 an v0.6.5 geprüft). Bis v0.6.3 änderte `src/kraken.c`
(`patch_*`, für eine von GitHub geladene Fassung) genau dieselben Bytes. Seit 27.12.2026 lädt die App keine Fassung mehr von GitHub: Sie startet immer die
eingebettete, auch nach dem Aus- und Wiedereinschalten; `patch_*` in `src/kraken.c` und die Aktion `fetch` sind entfernt, neue Fassungen kommen mit einem Update der App.

## Eigener Bau vom 13. bis 14.12.2026 (beendet)

Vom 13. bis 14.12.2026 bettete die App einen eigenen Bau von v0.5.0 mit vier Korrekturen ein (PS4-Pakete von der M.2-SSD, Namen installierter
PS4-Spiele aus ihrem `app.pkg`, kein InstallAll unter Firmware 6.00, PS4-Pakete auf USB vor dem Ruhemodus lösen samt laufendem Spiel):
<https://github.com/quer3q/kraken-mount/pull/163>, <https://github.com/quer3q/kraken-mount/pull/165>, <https://github.com/quer3q/kraken-mount/pull/166>
und <https://github.com/quer3q/kraken-mount/pull/168>. quer3q hat sie am 14.12.2026 übernommen, v0.5.1 enthält alle; die Patches und die eigenen
Bauten sind entfernt (die Patches stehen in der git-Geschichte und in den Zweigen von <https://github.com/strongt1me/kraken-mount>).
Gebaut wurde damals in WSL (PS5-Payload-SDK v0.50, Rust 1.100.1 mit `-Z build-std`, SQLite 3.46.1, zweistufig wie `ps5/build.sh`; Zeilenenden unter
`ps5/` vorher auf LF setzen).

## Verwendung

Kraken Mount ist ein eigenes Programm (Rust), das Spiele aus Debug-FPKG-`.pkg`-Dateien und Spielordnern (roh, zstd oder LZ4) ohne
Installation auf dem Startbildschirm anmeldet und sie mit ampr-emu-ng startet. Der Reiter „KrakenMount“ der App (Spiele) startet es,
zeigt seine Spiele und bedient es über seine Schnittstelle auf Port 8097 (`src/kraken.c`).

Die fertige ELF wird als zlib-Blob eingebettet (`tools/gen_blob.py`, `gen/kraken_blob.c`) und bei „Kraken Mount starten“ an den
lokalen ELF-Lader (127.0.0.1:9021) gesendet. Bis 27.12.2026 lud die App eine neuere Fassung auf Knopfdruck von
`github.com/quer3q/kraken-mount/releases` (HTTPS, Prüfsumme aus `SHA256SUMS` der Veröffentlichung) nach
`/data/PS5-Cooling-Center/kraken/` und startete sie statt der eingebauten; seither startet sie nur die eingebaute.

Kraken Mount legt bei jedem Start eine Kachel (KRKN00001) für seine Seite an (`register.rs`, `ensure_tile`). Die App will keine: Vor dem
Start legt sie `/user/app/KRKN00001` als leere Datei an. Bis v0.3.1 ließ das Programm den Platz ohne seine Markierung
`/data/krakenmount/tile.ok` in Ruhe; ab v0.3.2 gibt es diese Regel nicht mehr, aber sein `create_dir_all(KRKN00001/sce_sys)` scheitert an der
Datei, und es entsteht keine Kachel (nur eine Zeile „not registered“ im Protokoll). Ein leerer Ordner an dieser Stelle wird vorher entfernt
(ab v0.3.2 würde das Programm ihn füllen und anmelden). Eine früher angelegte Kachel entfernt die App mit der Deinstallation der Konsole und
löscht die Markierung (`keep_tile_away` in `src/kraken.c`, `src/tilekeep.c`).

Aus dem Quellcode von Kraken Mount ist nichts in diese App übernommen; die ELF wird nur weitergegeben. Den Quellcode zu dieser Fassung
gibt es unter der oben genannten Adresse (Tag `v0.6.5`).

## Neu in v0.6.5 (30.12.2026, laut Veröffentlichung, `DESIGN.md` und Vergleich v0.6.4…v0.6.5, 11 Commits)

- **Ruhemodus** (`src/shutdown.rs`, `src/main.rs`, `src/cache.rs`, <https://github.com/quer3q/kraken-mount/issues/190>): Kraken Mount schreibt nichts mehr nach
  `/data`, während die Konsole einschläft; mit eingeschaltetem „Debug“ konnte sie dabei abstürzen. Ein unterbrochener Cache-Bau oder Suchlauf wird nach dem
  Aufwachen wiederholt. **Für diese App:** `rest.pid`, die beiden Ports und der Prozessname sind gleich geblieben (`kr_resting()` in `src/kraken.c`).
- **Kernelzugriffe nacheinander** (`ps5/compat.c`, `--wrap=kernel_copyin` u. a., PR 195): Mehrere Threads von Kraken Mount benutzten denselben Kanal gleichzeitig.
- **Installierte Spiele ausblenden** (`POST /api/hide`, `hide_installed`): Auf der eigenen Seite von Kraken Mount verschwindet ein installiertes Spiel mit „Hide“
  vom Startbildschirm aller Benutzer und aus der Bibliothek (`visible` in der `app.db` der Konsole, vorher eine geprüfte Kopie nach
  `/data/krakenmount/app.db.bak`). Neue Einstellung `hidden_installed`, neues Feld `hidden` an den Einträgen von `/api/state`. **Für diese App:** Sie ruft das
  nicht auf und lässt installierte Spiele wie bisher aus ihrer Liste; `appcfg.toml` behält die neuen Schlüssel, die App ändert dort nur ihre eigenen.
- **Dateien-Reiter:** Mit `files_installed` (ab Werk aus) zeigt er `/user/app`, nur zum Lesen, Kopieren und Auspacken.
- **Installationen** beginnen nicht mehr im Ruhemodus und nicht, bevor die Seite nach dem Aufwachen wieder offen ist (PR 200).
- **Modulnamen mit falscher Groß- und Kleinschreibung** werden auch auf der M.2-SSD (`/mnt/ext1`) richtiggestellt (PR 199).
- **Spiele mit langem Ordnerpfad** erkennt es nach seinem Neustart wieder; ein misslungenes Aufräumen nach dem Spielende wird wiederholt (PR 198).
- **Weniger Daten:** `GET /` mit `ETag` (304), `GET /api/state?nolog=1` ohne das Protokoll (PR 197), weniger Lesezugriffe beim Suchlauf (PR 201). Die App fragt
  `/api/state` wie bisher; die Antwort ist bis auf `hidden` gleich.
- AMPR EMU NG in der ELF bleibt 0.5.4.

## Neu in v0.6.4 (27.12.2026, laut Veröffentlichung, `DESIGN.md` und Vergleich v0.6.3…v0.6.4, 3 Commits)

- **PS4-Spiele ohne `CUSA` in der Titel-ID** (`scan::ps4`, `src/ps4fake.rs`): Kraken Mount erkennt sie an ihren Dateien (`PCAS`, `PLAS`, Homebrew mit eigener
  Kennung). Ein fake-signiertes Basis-`.pkg` mit solcher Kennung erscheint ohne Installation, wie bisher nur `CUSA`-Pakete. Hielt es ein solches Spiel vorher für
  ein PS5-Spiel, baut es dessen Cache einmal neu. Die Einträge von `/api/state` und `/api/install` tragen dafür `ps4`. **Für diese App:** Sie liest das Feld nicht;
  die Spieleliste bestimmt die Plattform weiter selbst.
- **Ruhemodus** (`src/web.rs`, `src/shutdown.rs`): Beim Eintritt schließt Kraken Mount seine beiden Ports (8097 und den für die Schnittstelle von
  ShadowMountPlus, in der Kopie der App 18097) und bindet sie rund 10 s nach dem Aufwachen wieder, 8097 zuerst. Solange steht seine Prozessnummer in
  `/data/krakenmount/rest.pid`; eine in dieser Zeit gestartete Kopie wartet bis zu 30 s auf die ruhende (`wait_rested`, `take_port`). **Für diese App
  (28.12.2026):** „Verbindung abgelehnt“ hieß bisher „ausgeschaltet“. `kr_resting()` in `src/kraken.c` liest die Datei und prüft, dass der Prozess lebt und
  `kraken-mount.elf` heißt. Dann gilt Kraken Mount als laufend und beschäftigt: Die App sendet keine zweite Kopie (Start mit der App und Schalter),
  benennt seine Ordner nicht um und schreibt seine Einstellungsdatei nicht; die zuletzt bekannte Spieleliste bleibt; „Einschalten“ und „Ausschalten“
  antworten mit einem Hinweis (409); die Seite zeigt „ruht (Ruhemodus)“ (neues Feld `resting` in `GET /api/v1/kraken`, `starting` ist dann auch gesetzt); der Wächter für
  NTFS-Laufwerke ändert in dieser Zeit und 20 s danach nichts. Die Entscheidungen stehen in `src/krakenboot.h` (`ps5tm_krakenboot_rest_pid`,
  `_alive`, `_lately`, `_keep_games`, `_start_verdict`, `_stop_verdict`, `_off_verdict`, `_foreign_ntfs`), Test `test/krakenboot`.
- **Suchlauf im Ruhemodus:** Er endet, bevor fehlende Spiele entfernt oder Abbilder gelöst werden (`shutdown::stopping()` zählt die geschlossenen Ports mit).
- **Installer der Konsole mit Zeitgrenze** (`src/install.rs`, `ps5/installer.c`): Ein Aufruf, der nie zurückkommt, blockiert Suchläufe, Installationen und
  Updates nicht mehr bis zum Neustart; „Cancel“ wirkt auch, solange eine Installation auf den Installer wartet; Zeit im Ruhemodus zählt nicht zu den 15 Minuten
  ohne Fortschritt. Die App nutzt seinen Installer nicht (eigener: `src/pkginstall.c`).
- Seine Seite gibt es auch auf Polnisch (quer3q/kraken-mount#194).
- Unverändert: Schnittstelle auf Port 8097, `install_bundled_ampr` und ampr-emu-ng 0.5.4, der Startcode (Firmware bis 14.42) und die sechs Stellen der
  App-Änderungen (2/2/2/4/2/6, 28 Bytes). Die Datei ist 8 242 880 statt 7 947 888 Bytes groß.

## Neu in v0.6.3 (25.12.2026, laut Veröffentlichung, `DESIGN.md` und Vergleich v0.6.2…v0.6.3, 2 Commits)

- **`fakelib` im Backport-Ordner und im Spiel gelten zusammen** (`merges_game_lib`, `compose_fakelib` in `src/cache.rs`): Bei gleichem Namen (Groß- und
  Kleinschreibung egal) gewinnt die Datei im Backport-Ordner. Vorher zählte nur der Backport-Ordner. `fakelib2` gilt weiter allein; bei installierten Spielen zählt
  nur der Backport-Ordner. Betroffene Spiele stellen ihre `fakelib` im Cache einmal neu zusammen. **Für diese App:** Marken und Details in der Spieleliste und das
  Fenster „AMPR & APR-EMU“ richten sich bei Spielen, die Kraken Mount selbst spielt, nach dessen Fassung (`ps5tm_kraken_merges_fakelib`).
- **Ausführungsrechte** (`fix_access`): `eboot.bin`, `.prx` und `.sprx` in Spielordnern und in Backport-Ordnern von Ordner- und installierten Spielen bekommen sie,
  wenn sie fehlen; ohne lehnt der Lader der Konsole ein Modul ab.
- Fehler `0x80B21121` im Klartext: Die Konsole braucht zum Installieren eine Netzwerkverbindung. Die App nennt es schon (`src/pkginstall.c`).
- Unverändert: Schnittstelle auf Port 8097, Zustandsfelder, `install_bundled_ampr` und ampr-emu-ng 0.5.4, der Startcode (Firmware bis 14.42) und die sechs Stellen
  der App-Änderungen (2/2/2/4/2/6).

## Neu in v0.6.2 (23.12.2026, laut Veröffentlichung, `DESIGN.md` und Vergleich v0.6.1…v0.6.2, 53 Dateien)

- **Firmware bis 14.42:** gebaut mit dem SDK v0.50 und dem Startcode aus dessen Entwicklungsstand (`ps5/Dockerfile`, Commit `dfcd88c`). `tools/check_sdk_firmware.py`
  findet in der ELF jeden Fall von 01.00 bis 14.22, dazu 14.23, 14.40 und 14.42. v0.6.1 endete bei 14.22.
- Seine Seite: Knopf „Rescan“ in der leeren Bibliothek, der Grund für ein gesperrtes „Play“ nennt das laufende Spiel, „Stop“ und der GitHub-Verweis stehen unter
  „Settings“ → „Maintenance“, die Texte liegen im Quellprojekt jetzt in `locales/`.
- Sein eigenes Update wartet bis zu einer Minute auf den laufenden Suchlauf (in der Kopie der App ohne Wirkung, ihre Update-Abfrage ist aus).
- Unverändert: Schnittstelle auf Port 8097, Zustandsfelder, `install_bundled_ampr` und ampr-emu-ng 0.5.4, die sechs Stellen der App-Änderungen (2/2/2/4/2/6).

## Neu in v0.6.1 (22.12.2026, laut Veröffentlichung, `DESIGN.md` und Vergleich v0.6.0…v0.6.1)

- **Homebrew, das beim Start von Kraken Mount schon lief** (`our_app0` in `src/launch.rs`, quer3q/kraken-mount#182 von strongt1me): Es übernimmt ein
  beschreibbares `/app0` nur noch, wenn darunter eine schreibgeschützte Einhängung liegt, also nur sein eigenes. Vorher hängte es beim Schließen das
  `/app0` des Systems aus, und die Konsole schaltete sich ab (CE-108262-9). Die App entfernt die Einträge ihrer eigenen Kacheln weiter
  (`own_tiles_keep` in `src/kraken.c`): für eine ältere Fassung, die noch läuft, geladen oder von Hand gesendet wurde.
- **Reiter „Install“:** Ein PS4-Spiel oder -Update mit fehlerhafter `param.sfo` (Titel-ID, Inhalts-ID, Version, `SERVICE_ID_ADDCONT_ADD_n`) wird
  abgelehnt, beim Einreihen und noch einmal beim Start (`ps4fake::install_refusal`, `sfo_check`): Die Installation kann die Konsole ausschalten. **Für diese App:**
  Ihr eigener Installer prüft seitdem dasselbe (`src/sfosafe.h`, `src/pkgparse.c`, `src/pkginstall.c`).
- Fehler `0x80B21104` im Klartext: Die Konsole verlangt die Paketgröße, ein Fünftel davon zusätzlich und 2 GB mehr. Die App nennt es ebenso (`describe_native`).
- Abbilder aus Werkzeugen auf Basis von MkPFS (`.ffpfs`, `.ffpfsc`) werden gelesen; ein beschädigtes exFAT- oder UFS2-Abbild mit sich überschneidenden
  Ordnern wird abgelehnt statt endlos gelesen.
- Mitgebracht wird jetzt ampr-emu-ng 0.5.4 (byte-gleich mit der Fassung der App). `install_bundled_ampr` und die Ablage der App sind unverändert, ebenso die
  Schnittstelle, die Zustandsfelder und die sechs Stellen der App-Änderungen (2/2/2/4/2/6).

## Neu in v0.6.0 (19.12.2026, laut Veröffentlichung, `DESIGN.md` und Vergleich v0.5.1…v0.6.0)

- **Netzwerk-Speicher** (`src/netfs`): SMB-, FTP- und NFS-Freigaben und ein gekoppeltes Dump Forge (FLINK, Kopplung mit sechsstelliger Zahl) im
  Reiter „Storage“ → „Network“ seiner Seite; ihre Dateien in „Files“, die Pakete eines gewählten Ordners in „Install“. Die Liste samt Kennwörtern
  liegt in `/data/krakenmount/network.json` (0600). `main.rs` startet dafür nur `netfs::store::start()` nach dem Webserver; die App nutzt das nicht.
- **NTFS-USB-Laufwerke** (`src/netfs/ntfs.rs`, `ps5/ntfs3g.c`, `vendor/ntfs-browser`): NTFS-3G liest und beschreibt sie; alle 5 s sucht es unter den
  nicht eingehängten `/dev/da*`, ein sauber geschlossenes Laufwerk hängt es beschreibbar ein. Eine Einstellung zum Abschalten gibt es nicht. Die App
  hat einen eigenen NTFS-Treiber im Dateimanager (`src/ntfsvol.c`); zwei Treiber auf einem Laufwerk können sein Dateisystem beschädigen. Deshalb
  schaltet die App das in ihrer Fassung ab (Änderung 6 unten), und neben einem selbst gesendeten Kraken Mount ab 0.6.0 gibt sie ihre NTFS-Laufwerke
  frei (`ntfs_foreign_look` in `src/kraken.c`, `ps5tm_ntfs_yield` in `src/ntfsvol.c`).
- Fast Start hängt auch PS4-Fake-Installationen sofort ein; ein offizielles Update zeigt in „Install“ eine Warnung (die Konsole lehnt es über einem
  fake-signierten Spiel ab, 0x80F00633). Ein Titel mit leerem fakelib bekommt jetzt `/data`, die Laufwerks-Aliasse, die Schriften und (nicht
  installiert) ein beschreibbares `/app0`. Nach dem Ende eines Titels räumt es den Rest seiner Sandbox weg (quer3q/kraken-mount#179, von strongt1me;
  die App räumt mit `src/sandboxrest.c` weiter selbst auf). `docs/ps4.md` erklärt PS4-Basis, Update und DLC.
- `install_bundled_ampr` und die Ablage des AMPR EMU NG der App (`/data/krakenmount/ampr/`) sind unverändert; mitgebracht wird weiter ampr-emu-ng
  0.5.3. Schnittstelle und Zustandsfelder, die die App liest, sind unverändert; `/api/state` hat bei `drives` neue Arten `net` und `ntfs` (Einhängepunkt
  `net://…` bzw. `ntfs://…`), die die App nur zum Benennen nach Pfad liest und nie findet.
- Die fünf bisherigen Stellen der App-Änderungen sind unverändert vorhanden (2/2/2/4/2).

## Neu in v0.5.1 (14.12.2026, laut Veröffentlichung und Vergleich v0.5.0…v0.5.1)

- Die vier Korrekturen des früheren eigenen Baus (#163, #165, #166, #168 samt Zusatz für ein laufendes PS4-Spiel von USB).
- **Schneller Start:** Kraken Mount speichert die Liste des letzten vollständigen Suchlaufs (`/data/krakenmount/last_pass.json`) und das Gelesene
  je Paket und Abbild (`/data/krakenmount/scan_memo.json`); beim nächsten Start zeigt die Bibliothek sie sofort und meldet bekannte Spiele gleich an.
  `/api/state` hat dafür das Feld `scan` (`phase`, `done`, `total`); die App liest es nicht.
- Homebrew mit einer PPSA- oder CUSA-Titel-ID darf wieder auf `/mnt/usbN` und `/mnt/extN` schreiben (Laufwerks-Aliasse beschreibbar).
- Seine Seite hat ein Symbol; Auswerfen über seine eigene Seite löst vorher PS4-Fake-Installationen auf dem Laufwerk (die App wirft über
  ShadowMountPlus aus und nutzt diese Schnittstelle nicht); ein Update über seine Seite wartet, solange eine Installation oder ein Dateiauftrag läuft.
- Mitgebracht wird weiter ampr-emu-ng 0.5.3. Die Ablage des AMPR EMU NG der App (`/data/krakenmount/ampr/`, `ampr.bundled`) ist unverändert.

## Neu in v0.5.0 (13.12.2026, laut Veröffentlichung, `DESIGN.md` und Vergleich v0.4.5…v0.5.0)

- **PS4-Spiele:** PS4-Spielordner und -Abbilder werden wie PS5-Spiele angemeldet. Ein fake-signiertes PS4-Spielpaket (`.pkg`, Basis) wird ohne
  Installation angemeldet („PS4 fake install“, Kind `ps4pkg`; portiert aus ps4mount von gasb07, GPL-3.0): Haltordner
  `/system_data/krakenmount/app/<TID>`, nullfs über `/user/app/<TID>`, Anmeldung über InstallAll in Fünfergruppen. Ein Titel, den ein anderes
  Werkzeug in der App-Datenbank hat, bleibt unangetastet. Update- und DLC-Pakete in den Suchordnern zeigt es im Reiter „Install“ seiner Seite
  (Karten mit `status:"package"`, `install_only:true`; die App blendet sie in ihrer Liste aus). Ein separates Update nutzt es für ein nur
  angemeldetes Spiel nicht, nur ein mit dem Spiel zusammengeführtes Paket.
- Neue Route `POST /api/uninstall/<TID>` (Deinstallieren auf der Karte eines installierten Spiels), Einstellungen `exclude`/`include` und
  `scan_depth` (Vorgabe 2; ein Laufwerksstamm eine Ebene weniger). Ein frisch installiertes FPKG bekommt den PlayGo-Stub wieder; entpackte
  Dateien sind ausführbar. Mitgebracht: ampr-emu-ng 0.5.3 (Format von `ampr.bundled` unverändert).
- An der Slim am 13.12.2026 mit 5 PS4-Spielen geprüft (3 von der internen SSD, 2 von USB): alle starteten und liefen, auch nach einem Neustart
  der Konsole. Mit dieser Fassung nahm die App PS4Mount heraus; alte PS4Mount-Spiele übergibt sie an Kraken Mount (`src/ps4old.c`).
- Die fünf Stellen der App-Änderungen (unten) sind unverändert vorhanden (22 Bytes).

## Neu in v0.4.5 (10.12.2026, laut Veröffentlichung, `DESIGN.md` und Vergleich v0.4.4…v0.4.5)

- **Prozessname:** Kraken Mount nennt seinen Prozess selbst `kraken-mount.elf` (`ps5/entry.c`, `thr_set_name`; die Fadennamen seiner Rust-Teile
  ändern ihn nicht mehr). Vorher hieß er wie jede lose gesendete Datei `payload.elf`. Die App beschriftet ihn deshalb nach dem Senden nicht mehr
  (`src/kraken.c`); sonst hätte sie das nächste neue `payload.elf` für ihn gehalten. Eine noch laufende ältere Fassung behält ihre Beschriftung.
- **Hängende Sandbox** (`src/launch.rs`): Läuft kein Prozess des Titels mehr und lassen sich nur noch Einhängungen von `/data`, Schriften oder
  Laufwerken nicht lösen, gilt die Sitzung als verwaist: Suche, Starten und Beenden gehen weiter, das Aushängen wird alle 5 s erneut versucht.
- Schnittstelle, Zustandsfelder, mitgebrachte Bausteine (ampr-emu-ng 0.5.1) und die vier Stellen der App-Änderungen sind unverändert (je 2×).

## Neu in v0.4.4 (02.12.2026, laut Veröffentlichung, `DESIGN.md` und Vergleich v0.4.3…v0.4.4)

- **Ausschalten und Ruhemodus** (`src/shutdown.rs`, Meldung #140): Ein Faden fragt alle 100 ms den Zustand der Konsole ab (Ereignis
  `SceSystemStateMgrInfo`). Beim Ausschalten gibt Kraken Mount alle Einhängungen frei (Spielordner, Abbilder), vor dem Ruhemodus beendet es Spiele
  von USB-Laufwerken (5 s), bricht einen Auftrag seines Reiters „Files“ ab und gibt die Einhängungen auf auswerfbaren Laufwerken frei. Vorher
  blieben sie eingehängt, und die Konsole konnte beim Ausschalten hängen. **Für diese App:** Die Power-Optionen der App schalten über das System aus
  (`sceSystemStateMgrTurnOff`, `EnterStandby`, `sceSystemServiceRequestPowerOff` in `src/power.c`), der Zustand wechselt also wie beim Ausschalten
  über das Menü, und Kraken Mount sieht ihn. Mit einem echten Ausschalten an der Konsole ist das noch nicht geprüft.
- **Reiter „Files“** (`src/files.rs`, neue Routen `/api/files*`): Laufwerke der Konsole durchsehen, Dateien umbenennen, verschieben, kopieren und
  löschen, Abbilder auspacken, `.pkg` installieren. Wie seine übrige Seite ohne Anmeldung, für jedes Gerät im Heimnetz (siehe `web_ui`). Solange ein
  solcher Auftrag läuft, lehnt `POST /api/quit` mit 409 ab („a file job is running“); die App nennt das beim Beenden. Von der App sonst nicht benutzt.
- **Suchregeln** (Einstellungen → Scan rules): ein Schalter je Ordner und Datei (`exclude`/`include`), Suchordner auf derselben Seite
  hinzufügen/entfernen, Schalter „Disable scanning“, neue Einstellung `scan_depth` (1 bis 5, ab Werk 2: wie viele Ordnerebenen unter einem Suchordner
  durchsucht werden; neue Routen `/api/scanpath`, `/api/scanning`). **Für diese App:** `POST /api/settings` übernimmt weiter nur die Schlüssel
  des Rumpfs; die App schickt nur `scanpath` und lässt die übrigen Einstellungen unberührt.
- **`web_ui = "loopback"`** (ab Werk `"all"`): Seine Seite auf Port 8097 antwortet dann nur noch dem Browser der Konsole und der Kachel. Die
  App spricht ihn über 127.0.0.1 an und bleibt davon unberührt; der Knopf „Weboberfläche von Kraken Mount“ der App öffnet die Seite dann nur noch im
  Browser der Konsole, nicht mehr am Handy oder PC. `POST /api/quit` nimmt weiter den Rumpf `shutdown` von jedem Gerät an.
- **Meldungen in 27 Sprachen** (nach der Sprache der Konsole); ein Herstellername kommt in den Texten nicht vor.
- **Kleinere ELF:** 5,9 statt 7,8 MB, seine Oberfläche liegt gzip-gepackt in der Datei.
- **Behoben:** Ein Spiel, dessen Aufbau oder Anmeldung scheitert, wird nach 10 Minuten erneut versucht; ein auf ein anderes Laufwerk verschobenes
  Spiel bleibt in der Liste, solange die Kopie geschrieben wird; seine Seite behält Reiter, Filter und Suche über ein Neuladen.
- `wait_ready` (`src/main.rs`) wartet nicht mehr auf kstuff (es prüft nur noch, ob es da ist), weiter aber auf das Ende von `shadowmountplus.elf`
  (Änderung 1 greift unverändert). Die Kachel KRKN00001 legt es weiter mit `create_dir_all(…/sce_sys)` an; die leere Datei der App hält sie fern.
- Die Schnittstelle, die die App benutzt (`/api/state` mit den gelesenen Feldern, `/api/settings`, `/api/rescan`, `/api/rebuild`, `/api/rebuild/<ID>`,
  `/api/playgo/<ID>`, `/api/delete/<ID>`, `/api/quit`), ist im Quelltext unverändert. Mitgeliefert weiter ampr-emu-ng 0.5.1.
- **Änderung 3 angepasst:** Der Befehl, der den Port 10101 setzt, schreibt in 0.4.4 an eine andere Stelle des Stapels (`0x60(%rsp)` statt
  `0x70(%rsp)`); das Muster nimmt seitdem jeden 8-Bit-Abstand, und der Bau bricht ab, wenn eine Fassung die Schnittstelle hat, der Befehl aber
  fehlt (siehe unten). Geprüft: je Stufe eine Stelle, beide im Rumpf von `serve_smp` vor dem Binden, an der Fassung 0.4.3 dasselbe Ergebnis wie
  vorher; `src/kraken.c` und `tools/patch_kraken.py` ändern dieselben Bytes.

## Neu in v0.4.3 (29.11.2026, laut Veröffentlichung, `DESIGN.md` und Vergleich v0.4.2…v0.4.3)

- **Reiter „Fan“** (`src/fan.rs`, Port von ShadowMountPlus `sm_fan.c`, Wunsch #138): setzt die Lüfterschwelle von `/dev/icc_fan` (Byte 5 des
  28-Byte-Blocks, Lesen `0xC01C8F08`, Schreiben `0xC01C8F07`), 50 bis 80 °C oder 91 (Werkswert), nur während ein Spiel läuft oder immer, je Spiel
  einstellbar (`fan_*` in `config.toml`, `GET /api/fan`). Ab Werk aus (`fan_on = false`); eingeschaltet liest es alle 15 s zurück und schreibt
  seinen Wert erneut, wenn er abweicht, und schreibt beim Beenden den Werkswert zurück (`/data/krakenmount/fan_stock`). **Für diese App:**
  Die App regelt dieselbe Schwelle (`src/fan.c`: liest alle 2 s zurück und holt ihren Wert zurück, wenn etwas anderes ihn verstellt hat).
  Mit eingeschaltetem Reiter würden beide abwechselnd schreiben, der Lüfter folgte keinem, und die App meldete jede Änderung als Eingriff
  der Konsole. Deshalb ändert die App ab dieser Fassung auch den Namen des Geräts (Änderung 4 unten): Der Reiter bleibt sichtbar, bewirkt
  aber nichts.
- **Installierte Spiele mit eigenem ampr-Emulator** (ein `libSceAmpr.sprx` in `fakelib/` oder `fakelib2/` ihres `app.pkg`): laufen immer über
  ampr-emu-ng, sonst kann die Konsole hängen (The Quarry). Der Schalter auf seiner Seite ist dann fest an (`ng_forced` in `GET /api/state`,
  `POST /api/ng/<ID>` mit `off` gibt 409). Von der App nicht benutzt.
- **Doppelte Abbilder werden nicht mehr eingehängt** (#137): Ein Abbild, dessen Titel schon eine bessere Quelle hat, steht als `duplicate`
  in der Liste, `path` nennt dann den Ort, an dem sein Ordner läge, `image` die Datei. Ein Abbild, dessen Einhängen scheitert, wird 10 Minuten
  lang (oder bis sich die Datei ändert) nicht erneut angehängt. **Für diese App:** Löschen eines Duplikats über Kraken Mount geht wie bisher
  (es nimmt den Pfad aus seiner Liste und löscht die Abbild-Datei), die Auswurf-Sperre zählt nur echte Einhängungen (`kraken_images_on`) und
  greift bei solchen Duplikaten nicht mehr.
- Homebrew bekommt die Schriften der Konsole auch ohne Überlagerung, Spiele keine. Die Route `POST /api/overlay/<ID>` gibt es nicht mehr
  (`overlay_off` setzen nur noch Starter über `/api/v1/games/fakelib`); die App hat sie nie benutzt.
- Die Schnittstelle, die die App benutzt (`/api/state`, `/api/settings`, `/api/rescan`, `/api/rebuild`, `/api/rebuild/<ID>`,
  `/api/playgo/<ID>`, `/api/delete/<ID>`, `/api/quit`), ist im Quelltext unverändert. Mitgeliefert weiter ampr-emu-ng 0.5.1.

## Neu in v0.4.2 (27.11.2026, laut Veröffentlichung, `DESIGN.md` und Vergleich v0.4.1…v0.4.2)

- **Spiel-Abbilder** (`src/image.rs`, `src/image/probe.rs`, Port von ShadowMountPlus `sm_image.c`/`sm_mount_device.c`, nur LVD): `.exfat`, `.ffpkg`
  (UFS), `.ffpfs` (PFS) und `.ffpfsc` (PFS-Behälter) direkt in einem Suchordner (oder eine Ebene tiefer) werden vorher mit den Lesern von PS5 Dump
  Forge geprüft (`ps5-dump-forge-pfs`, `ps5upload-fpkg`; ihre Lizenzhinweise stehen in den `THIRD_PARTY_NOTICES` von Kraken Mount), dann über
  `/dev/lvdctl` angehängt und **schreibgeschützt** auf `/mnt/krakenmount/[pfsc_]<Name>_<Prüfwert>` eingehängt. Das Spiel ist dann ein Ordner-Spiel:
  `path` in `GET /api/state` ist der Spielordner in diesem Einhängepunkt, das neue Feld `image` nennt die Abbild-Datei. `/data/krakenmount/images/<Name>`
  hält `<Einheit>\n<Abbild>`; eine spätere Kopie übernimmt eine noch lebende Einhängung. Freigegeben wird nur, was kein Spiel mehr nutzt, beim
  eigenen Aushängen eines Laufwerks (`POST /api/eject`, vor dem Auswerfen) und vor dem Löschen. **Für diese App:** Die App gibt Kraken Mount eigene
  Suchordner (`Kraken-Games`, bis 27.11.2026 `FPKG-Games`), in denen ShadowMountPlus nicht sucht; doppelt eingehängt wird ein Abbild also nur, wenn jemand die Suchordner ändert
  (dann meldet `mounters.c` den Titel wie bisher). Die Einhängung eines Abbilds nennt keinen Pfad des Laufwerks (sie kommt von `/dev/lvdN`) und
  bleibt auch nach dem Beenden von Kraken Mount stehen; das Auswerfen der App über ShadowMountPlus gibt sie nicht frei. Deshalb lehnt die App das
  Auswerfen ab, solange Kraken Mount ein Abbild des Laufwerks eingehängt hat (`kraken_images_on` in `src/usbeject.c`, über die Einhängetabelle und
  `/data/krakenmount/images`), und nennt den Weg über das Aushängen in Kraken Mount. Die Seite KrakenMount zeigt bei solchen Spielen „Abbild (exfat)“
  usw. und nennt beim Löschen die Abbild-Datei (Kraken Mount löscht die Datei, nachdem es die Einhängung freigegeben hat).
- **ampr-emu-ng je Ordner-Spiel abschaltbar** (`ampr_off`, auf seiner Seite; `POST /api/ng/<ID>` jetzt auch für ungepackte Ordner, solange
  `inject_ampr` an ist). Von der App nicht benutzt.
- **Suche läuft weiter, während ein Homebrew-Titel läuft** (eine Titel-ID, die nicht mit `CUSA`/`PPSA` beginnt): Ein Starter wie Playden bekommt neue
  Spiele, ohne geschlossen zu werden. Laufende Spiele halten die Suche weiter an (`paused`).
- **Schnittstelle von ShadowMountPlus:** `games/info` (ein Titel, für den Installer von RecompStore) und `games/fakelib` für einen Titel, der noch nicht
  in der Liste steht. Sie liegt in der Fassung dieser App weiter auf 18097 (Änderung 3).
- **Behoben:** Ein außerhalb von Kraken Mount deinstallierter Titel (anderes Programm, Löschen auf dem Startbildschirm) wird beim nächsten Durchlauf
  wieder angemeldet, nicht erst nach einem Neustart.
- Mitgeliefert weiter ampr-emu-ng 0.5.1.

## Neu in v0.4.1 (26.11.2026, laut Veröffentlichung, `DESIGN.md` und Vergleich v0.4.0…v0.4.1)

- **Schnittstelle von ShadowMountPlus auf `127.0.0.1:10101`** (`src/web.rs` `serve_smp`, Hinweis des Users 26.11.2026): Kraken Mount beantwortet dort
  einen Teil der API von ShadowMountPlus (`/api/v1/version`, `games`, `scan`, `manual/add|remove`, `games/uninstall`, `games/fakelib`; alles andere 404),
  damit Programme, die nur ShadowMountPlus kennen (Playden, RecompStore), es finden. Solange der Port belegt ist, bindet es alle 2 s neu. ShadowMountPlus
  bindet `0.0.0.0:10101`; Rust bindet mit `SO_REUSEADDR`, und auf einem BSD-Kern darf der genauere `127.0.0.1:10101` daneben gebunden werden und bekommt
  dann jede Verbindung an 127.0.0.1 – genau so spricht diese App mit ShadowMountPlus. Beide laufen hier absichtlich nebeneinander, deshalb verlegt die App
  diesen einen Port (Änderung 3 unten). Zusätzlich erkennt `src/smp.c` Kraken Mount auf dem Port (Antwort mit `kraken_mount_version`) und hält es nicht für
  ShadowMountPlus (für eine eigenständig gestartete Fassung).
- **Installierte Spiele über ampr-emu-ng** (Einstellung `ampr_installed`, ab Werk **aus**; je Spiel `ampr_installed_on/off`, `POST /api/ng/<ID>`): ein
  installiertes Debug-FPKG startet dann aus seiner `app.pkg`, ein installiertes Spiel aus dem Handel mit `/data/krakenmount/ampr/*` im `fakelib`. Ab Werk
  ändert sich an installierten Spielen nichts; die App zeigt sie weiter nicht im Reiter (`kind: "installed"`, jetzt auch für eine `.pkg`, die die
  eigene Installation der Konsole ist).
- **Spiel schließen** (`POST /api/close/<ID>`), Duplikate mit Größe (`POST /api/sizes/<ID>`), QR-Code der Adresse (`GET /api/qr`), neun Farbschemata,
  größere Schrift auf seiner Seite. Von der App nicht benutzt.
- Mitgeliefert weiter ampr-emu-ng 0.5.1, dlc_emu 0.3 und pgo_stub 0.6.

## Neu in v0.4.0 (25.11.2026, laut Veröffentlichung, `DESIGN.md` und Vergleich v0.3.2…v0.4.0)

- **Installierte Spiele in der Bibliothek:** Spiele, die auf der Konsole installiert sind (`/user/app` und der erweiterte Speicher), stehen jetzt
  auch in seiner Liste (`GET /api/state`, `kind: "installed"`, neue Felder `installed`, `installed_version`, `retail` je Spiel). Kraken Mount hängt sie
  nie ein, nimmt sie nie vom Startbildschirm und löscht sie nie (`/api/delete`, `/api/hide` lehnen ab: „an installed game: uninstall it from the
  console's menu“). Eine installierte Kopie gewinnt gegen dasselbe Spiel als FPKG oder Ordner (#121). **Die App lässt diese Einträge aus** ihrem Reiter
  KrakenMount, aus der Warnliste für doppelt angemeldete Titel und aus der Prüfung vor dem Löschen heraus (`kr_drop_installed` in `src/kraken.c`); die
  Seite Spiele der App zeigt sie ohnehin.
- **Backports für installierte Spiele:** Ein Backport in `backports/<TITLE_ID>*` (in den Suchordnern, sonst in `/data/homebrew` wie bei ShadowMountPlus)
  gilt jetzt auch für ein installiertes Spiel: Seine Bibliotheken kommen in den Fakelib-Überbau, seine übrigen Dateien werden bei jedem Start über
  NSFS-Umleitungen in das `/app0` des Spiels gelegt (Port von ShadowMountPlus 1.7 `sm_pkg_backport.c`, neu `src/launch/nsfs.rs`); die Installation
  selbst bleibt unverändert. Mit `ampr_installed` aus (Standard) läuft bei einem installierten Spiel die `libSceAmpr.sprx` des Systems.
  **Wichtig für diese App:** Weil die App Kraken Mount neben ShadowMountPlus laufen lässt (siehe „Änderung durch diese App“), könnten beide denselben
  Backport eines installierten Spiels anwenden. **An der Slim geprüft (25.11.2026, ASTRO's PLAYROOM, echt installiert, ShadowMountPlus
  1.7beta12 und Kraken Mount 0.4.0, Test-Backport `/data/homebrew/backports/PPSA01325` mit einer Textdatei):** Beide legen ihre NSFS-Umleitung
  auf dieselbe Datei an, ohne Fehler (ShadowMountPlus `[BKP][NSFS] … redirects=1`, Kraken Mount `backport redirects ACTIVE: 1 … before exec`);
  die Konsole nimmt die zweite Umleitung an. Das Spiel startet und läuft normal, es gibt keine Fehlermeldung und keinen doppelten
  Fakelib-Überbau (bei einem fremden unionfs auf `common/lib` weichen beide aus; laut Quelltext wertet ShellCore die Antwort von
  ShadowMountPlus ohnehin nicht aus). Beim Schließen geben beide ihre Umleitung mit dem Namensraum frei, der Kernel entfernt beide
  (`nsfs_unmount_rdct: remaining rdct …` zweimal); kein Absturz, kein Coredump. Auf der Pro gibt es kein echt installiertes Spiel
  (keine `/user/app/<ID>/app.pkg` außer YouTube), dort tritt der Fall nicht auf.
- **Installieren auf die Konsole:** Ein FPKG-Spiel lässt sich auf seiner Seite installieren (`/api/install`, Reiter „Install“ mit Patches und DLC; die
  Konsole lädt die Datei über `http://127.0.0.1:8097/pkg/…`). Solange eine Installation läuft oder wartet, lehnt `POST /api/quit` mit 409 ab („an install
  is running“); die App nennt das beim Ausschalten.
- **Neue Weboberfläche** (einklappbare Seitenleiste, helles und dunkles Design, drei Farbschemata, Sprachwahl; neue Einstellungen `ui_theme`,
  `ui_scheme`, `ui_sidebar_collapsed`, `ui_lang`, dazu `ampr_installed` und `install_delete_source`). Die Einstellungsdatei bleibt verträglich; die App
  schreibt sie weiter nur beim allerersten Start.
- **Titelmusik:** Kacheln behalten ihre Hintergrundmusik nach einem Spiel, und Kraken Mount stellt einen Ton wieder her, den das System später
  verliert (#124, #125; Dank an aTenb).
- **ampr-emu-ng v0.5.1** ist weiter eingebaut. Die Schnittstelle, die `src/kraken.c` benutzt (`version`, `scanpath`, `games` mit `title_id`,
  `title_name`, `path`, `kind`, `status`, `playgo`, `playgo_off`, `rebuild_queued`; `/api/rescan`, `/api/rebuild/<TID>`, `/api/rebuild-all`,
  `/api/playgo/<TID>`, `/api/delete/<TID>`, `/api/quit`), ist sonst unverändert; beide Ein-Byte-Eingriffe greifen unverändert (je 2 Stellen, an der
  ELF dieser Fassung mit `tools/patch_kraken.py` geprüft).

## Neu in v0.3.2 (24.11.2026, laut Veröffentlichung, `DESIGN.md` und Vergleich v0.3.1…v0.3.2)

- **Selbst-Update:** Bei jedem Start fragt das Programm `api.github.com/repos/quer3q/kraken-mount/releases/latest` (`src/update.rs`, ohne
  Einstellung, immer an); ist eine neuere Fassung da, bietet seine Seite „Update“ an (`/api/state` Feld `update`, `POST /api/self_update`): Es lädt
  `kraken-mount.elf` und sendet es an den ELF-Lader, die neue Kopie übernimmt Port 8097 und beendet die alte (#117). Neu ist auch eine
  `payloads.json` für den ps5-payload-manager. **Die App schaltet diese Abfrage ab** (siehe „Änderung durch diese App“): Die geladene Kopie wäre
  nicht geändert und würde auf das Ende von ShadowMountPlus warten.
- **Playden-Unterstützung (#105):** Ordner lassen sich vom Suchlauf ausnehmen (Einstellung `exclude`); ein Titel lässt sich vom Startbildschirm
  nehmen, während sein Ordner bleibt; `GET /api/state` sagt je Spiel `registered`, `mounted` und `source_present`; ein Schalter je Ordner-Spiel
  (`overlay_off`, `POST /api/overlay/<TID>`) schaltet den Fakelib-Überbau ab. Die Aufrufe folgen der `/api/v1`-Schnittstelle von ShadowMountPlus auf
  Port 8097. Die App nutzt davon nichts.
- **Absturzbericht (#100):** Ein Absturz eines Spiels wird mit Zeit und Prozess festgehalten (`crashes.json`, Feld `crash` je Spiel,
  `GET /api/report/<TID>`).
- **Neu aufbauen** bleibt gesperrt, bis der Neuaufbau fertig ist (#115; Feld `rebuild_queued` je Spiel). **Die App übernimmt das**: Browser und
  Vollbild-App sperren „Neu aufbauen“, solange `rebuild_queued` gilt oder das Spiel noch wartet (`pending`).
- **Weitere:** Bibliothek mit Suche, Spielen-Knopf und Laufwerksfilter (#116); Apps, die beim Beenden eine zweite ELF starten, laufen aus einer
  `.pkg`, und das Schließen eines Spiels hängt nicht mehr und schaltet die Konsole nicht mehr aus (#109; die Zwischenspeicher der `.pkg`-Spiele
  bauen sich dafür einmal neu auf); Homebrew sieht die Schriften der Konsole unter `/preinst/common/font` (#119); auf der Firmware 12 und neuer
  meldet sich die eigene Kachel wieder an, auch nachdem sie entfernt wurde (#120; siehe oben, die App hält sie fern); die Seite ist nach dem
  Ruhemodus wieder erreichbar (#110).
- **ampr-emu-ng v0.5.1 ist eingebaut** (vorher v0.5.0).
- Die Schnittstelle, die `src/kraken.c` benutzt (`version`, `scanpath`, `games` mit `title_id`, `title_name`, `path`, `kind`, `status`, `playgo`,
  `playgo_off`; `/api/rescan`, `/api/rebuild/<TID>`, `/api/rebuild-all`, `/api/playgo/<TID>`, `/api/delete/<TID>`, `/api/quit`), ist unverändert;
  der Ein-Byte-Eingriff (`shadowmountplus.elf`) greift unverändert (2 Stellen, `wait_ready` in `src/main.rs` gleich geblieben).

## Neu in v0.3.1 (20.11.2026, laut Veröffentlichung, `DESIGN.md` und Vergleich v0.3.0…v0.3.1)

- **Firmware 12 und neuer:** Spiele melden sich wieder am Startbildschirm an. Wo der Aufruf für ein einzelnes Spiel fehlt, bereitet jeder Suchlauf seine Spiele vor
  und meldet sie am Ende mit einem einzigen Aufruf (`sceAppInstUtilAppInstallAll`) an, mit einer Meldung für die ganze Gruppe (#95; Dank an Dang3rZone). Nicht, solange
  ein Spiel läuft: Dann werden die vorbereiteten Titel nach dem Spiel noch einmal vorbereitet und angemeldet.
- **PlayGo-Stub je Spiel abschaltbar:** Einstellung `playgo_off` (Liste von Titelnummern) und neu in der Schnittstelle `POST /api/playgo/<TID>` (Rumpf genau `on` oder
  `off`; 204, 404 für eine ungültige oder unbekannte Titelnummer, 400 sonst); die Spiele in `GET /api/state` tragen neu `playgo` (die `eboot.bin` lädt PlayGo, `null`
  wenn unbekannt oder `add_emulators` aus) und `playgo_off`. Resident Evil Village und einige andere bleiben mit dem Stub auf einem schwarzen Bildschirm (#84, #85, #87).
  **Die App zeigt den Schalter** je Spiel im Reiter „KrakenMount“ (Browser: Knopf „PlayGo-Stub ausschalten/einschalten“; Vollbild-App: Eintrag im Spielmenü), nur bei
  Spielen, die PlayGo laden oder bei denen er schon aus ist, und nur wenn die Antwort `playgo_off` enthält (ältere Fassungen kennen die Route nicht); die Aktion
  heißt `playgo` in `POST /api/v1/kraken` (`src/kraken.c`).
- **Scan:** Spiele in einem Ordner direkt in einem Suchordner werden jetzt auch gefunden (#83; ein Titel, der direkt in einem Suchordner liegt, wird nie von einer Kopie
  in einem Unterordner verdrängt).
- **Schnellere Anmeldung:** Dateien in `sce_sys` und im Appmeta-Ordner werden in 1-MiB-Stücken kopiert; ein Spiel anzumelden dauert etwa 21 statt 36 bis 44 Sekunden (#94).
- **Protokoll:** Jede Zeile in `kraken.log` beginnt mit der Uhrzeit; Zwischenspeicher-Bauten, Anmeldungen und langsame Suchläufe nennen ihre Dauer (#92).
- **Einstellungen:** Ein falscher Eintrag in einer Liste (`scanpath`, `playgo_off`) wird übersprungen, die anderen bleiben.
- **ampr-emu-ng v0.5.0 ist eingebaut** (vorher v0.4.1).
- Die übrige Schnittstelle (Port 8097; die Felder, die `src/kraken.c` liest: `version`, `scanpath`, `games` mit `title_id`, `title_name`, `path`, `kind`) ist unverändert; der
  Ein-Byte-Eingriff (`shadowmountplus.elf`) gilt unverändert (2 Stellen, an der ELF dieser Fassung geprüft).

## Neu in v0.3.0 (18.11.2026, laut Veröffentlichung, `DESIGN.md` und Vergleich v0.2.1…v0.3.0)

- **Spielstände:** Die eigene `libSceSaveData.native.sprx` aus dem `fakelib/` eines Spiels wird nicht mehr benutzt. Sie ersetzte das
  Spielstand-Modul der Konsole und ließ Spielstände verschwinden oder nicht laden (#68, #64; Dank an AstroBoot-Dev, #76, und an strongt1me für die Prüfung).
- **.pkg-Spiele bekommen immer ampr-emu-ng,** auch bei `inject_ampr` aus: Nur ampr-emu-ng liest ein Spiel aus der `.pkg`. Die Einstellung gilt
  nur noch für Ordner-Spiele (#73).
- **Mitgelieferte Emulatoren für DLC und PlayGo:** dlc_emu 0.3 und pgo_stub 0.6 von drakmor (dlc_emu GPL-3.0-or-later, pgo_stub GPL-3.0) stecken in der ELF.
  dlc_emu kommt in den `fakelib` eines Spiels mit `dlc_emu.ini`, pgo_stub bei einem Spiel, das PlayGo nutzt, jeweils nur, wenn das Spiel
  keine neuere Kopie mitbringt. Einstellung `add_emulators` (an); siehe `docs/dlcemu.md`, `docs/playgo.md` im Quellprojekt (#71). Deshalb ist
  die ELF von 3,8 auf 6,4 MB gewachsen.
- **Weitere:** Titelmusik beim Markieren eines Spiels auf dem Startbildschirm (#57); Spielnamen in der Sprache der Konsole; **jedes USB-Laufwerk
  hat auf der Seite von Kraken Mount einen Knopf zum Auswerfen** (neu in der Schnittstelle: `POST /api/eject` mit dem Laufwerkspfad im
  Rumpf, 409 bei laufendem Spiel; das Feld `ejectable` je Laufwerk in `GET /api/state`; die App benutzt beides nicht).
- **Scan:** Ein Spiel, das noch kopiert wird, bleibt außen vor, bis sich seine Dateien nicht mehr ändern (`stability_wait_seconds`, 10; bei
  0 aus). Ein Titel, dessen Quelle 5 Minuten fehlt (zum Beispiel ein abgezogenes Laufwerk), wird vom Startbildschirm genommen
  (`auto_remove_missing`, an; `auto_remove_delay_seconds`, 300); sein Zwischenspeicher bleibt, und er kommt mit der Quelle zurück. Nicht, solange ein Spiel läuft,
  nicht bei DLC in `/user/addcont/<TID>`, und nie ein von der Konsole selbst installiertes Spiel mit gleicher Titelnummer.
- **Beim ersten Start nach dem Wechsel** baut Kraken Mount den `fakelib` **jedes** Spiels einmal neu zusammen.
- Die übrige Schnittstelle (Port 8097; die Felder, die `src/kraken.c` liest: `version`, `scanpath`, `games` mit `title_id`, `title_name`, `path`, `kind`) ist unverändert; der
  Ein-Byte-Eingriff (`shadowmountplus.elf`) gilt unverändert (2 Stellen, an der ELF dieser Fassung geprüft; `wait_ready` in `src/main.rs` ist gleich geblieben).

## Neu in v0.2.1 (16.11.2026, laut Veröffentlichung)

- **Trophäen, Spielstand-Symbole und Hintergründe** kommen jetzt auch bei FPKG-Spielen an: Dateien, die nur im äußeren Behälter des Pakets
  liegen (`save_data.png`, `pic0`/`pic1`, `snd0.at9`, die Trophäendateien, die verschlüsselten `npbind.dat`/`nptitle.dat`), legt Kraken Mount
  jetzt auch in den Zwischenspeicher des Spiels. Das behebt die Meldung CE-107112-2 bei Spielen, deren Spielstand eigentlich funktionierte
  (#41, #48), fehlende Trophäen und fehlende Hintergründe (#51).
- **Dateizugriff:** Spiele und die Spielstand- und Trophäendienste der Konsole lesen Dateien unter ihrem eigenen Benutzer. Kraken Mount macht
  Zwischenspeicher, `.pkg`-Dateien samt Ordnern und Spielordner dafür lesbar (nur Rechte hinzufügen, nie entfernen). Vorher ließ eine mit
  eingeschränkten Rechten hochgeladene `.pkg` ampr-emu-ng in den LZ4-Modus zurückfallen, und das Spiel startete nicht (#36, #56).
- Beim ersten Start nach dem Wechsel baut Kraken Mount den Zwischenspeicher **jedes** Spiels einmal neu auf (dauert, braucht freien Platz).
- Die Schnittstelle (Port 8097) ist unverändert; der Ein-Byte-Eingriff (`shadowmountplus.elf`) gilt unverändert (2 Stellen).

## Neu in v0.2.0 (laut Veröffentlichung und DESIGN.md)

Alle FPKG-Dateien werden gelesen, auch solche mit Lücken (sparse); Oberfläche und Meldungen in 11 Sprachen; ampr-emu-ng v0.4.1 ist
eingebaut und wird beim Start auf Wunsch aktualisiert (`ampr_auto_update`, `GET /api/ampr`, `POST /api/ampr/update`); ein auf ein anderes
Laufwerk oder in einen anderen Ordner verschobenes Spiel wird neu verknüpft statt neu gebaut; neue Spiele melden sich auch dort an, wo nur
elfldr läuft (`/system_ex` wird bei EROFS einmal schreibbar eingehängt; Dank an strongt1me, #22); leichtere Oberfläche. Die Einstellung
`game_fakelib` gibt es nicht mehr (in `config.toml` ignoriert).

**Wichtig für diese App:** Kraken Mount wartet seit v0.2.0 nach dem Start (`wait_ready`, `src/main.rs`), bis kstuff geladen ist **und kein Prozess
`shadowmountplus.elf` mehr läuft**, bevor es irgendein Spiel anmeldet. Der Zustand steht als Feld `waiting` (`"kstuff"`, `"shadowmount"` oder
null) in `GET /api/state`. Läuft ShadowMountPlus dauerhaft, meldet Kraken Mount nichts an; die Seite KrakenMount zeigt es an. Ab v0.4.4 wartet
es nicht mehr auf kstuff (es prüft nur noch, ob es antwortet, und schreibt das ins Protokoll); `waiting` ist dann nur noch `"shadowmount"` oder null.

**Änderung durch diese App (modifizierte Kopie, GPL-3.0):** Die App betreibt Kraken Mount absichtlich neben ShadowMountPlus (getrennte Suchordner, wie
mit v0.0.1-beta). Deshalb ändert sie in der eingebetteten ELF beim Bau (`tools/patch_kraken.py`, `Makefile`; bis 27.12.2026 auch in einer von GitHub geladenen
Fassung beim Speichern, `patch_smp_wait`, `patch_self_update`, `patch_smp_port`, `patch_fan` und `patch_config` in `src/kraken.c`) zwei Zeichenketten, jede an einem Byte, ab v0.4.1
eine Portnummer, ab v0.4.3 den Namen eines Geräts (ein Byte), seit 12.12.2026 den Namen seiner Einstellungsdatei und ab v0.6.0 die Kennung von NTFS (ein Byte), jede Änderung an zwei Stellen (das Programm trägt sich für seine Selbstkopie zweimal in der Datei):

1. `shadowmountplus.elf` (die Konstante `SMP_PROCESS` in `src/main.rs`) wird zu `shadowmountplus.elX`: Kein Prozess hat diesen Namen, das Warten auf
   ShadowMountPlus endet sofort. Das Warten auf kstuff bleibt (bis v0.4.3; ab v0.4.4 wartet Kraken Mount selbst nicht mehr darauf).
2. Ab v0.3.2: `https://api.github.com/repos/quer3q/kraken-mount/releases/latest` (die Konstante `RELEASE_URL` in `src/update.rs`) wird zu
   `xttps://…`: Die HTTP-Bibliothek der Konsole lehnt das unbekannte Schema sofort ab, keine Anfrage verlässt die Konsole, das Programm findet keine
   neuere Fassung und bietet auf seiner Seite kein „Update“ an. Sonst käme über diesen Knopf eine ungeänderte Fassung, die die laufende ablöst und
   dann auf das Ende von ShadowMountPlus wartet. Neue Fassungen kommen mit einem Update der App (bis 27.12.2026 auch über einen Knopf der App, der alle Änderungen machte). Die Abfrage für
   ampr-emu-ng hat eine eigene Adresse und bleibt.
3. Ab v0.4.1: Der Port seiner Schnittstelle für Programme, die nur ShadowMountPlus kennen (`SMP_PORT` = 10101 in `src/web.rs`), wird 18097. Er steht
   als 16-Bit-Wert in einem Befehl vor dem Binden (`movw $0x2775, <d>(%rsp)`, Bytes `66 C7 44 24 <d> 75 27`, je Stufe einmal; `<d>` ist `70` bis
   v0.4.3 und `60` seit v0.4.4, deshalb wird jeder 8-Bit-Abstand genommen) und wird zu `66 C7 44 24 <d> B1 46`. Die Schnittstelle bleibt, aber auf
   einem Port, den niemand fragt; ShadowMountPlus bleibt für diese App auf 127.0.0.1:10101 erreichbar. Seine eigene Schnittstelle auf 8097 bleibt
   unverändert. Hat eine spätere Fassung die Schnittstelle (Protokolltext „ShadowMount+ API on“), aber diesen Befehl nicht, bricht der Bau ab
   (`tools/patch_kraken.py`); `src/smp.c` erkennt Kraken Mount auf 10101
   trotzdem.
   Achtung beim Prüfen: Seine Protokollzeile „ShadowMount+ API on 127.0.0.1:10101“ gibt die Konstante aus (`log!(… {SMP_PORT})`), nicht den Port
   des Bindens; sie nennt auch in der geänderten Fassung 10101. Ob ShadowMountPlus erreichbar bleibt, zeigt die App (kein `smp_port_kraken`).
4. Ab v0.4.3: `/dev/icc_fan` (die Konstante `DEVICE` in `src/fan.rs`) wird zu `/dev/icc_faX`: Dieses Gerät gibt es nicht, das Öffnen scheitert,
   Kraken Mount liest und schreibt den Lüfter nie (es protokolliert den Fehler, solange sein Reiter „Fan“ an ist). Den Lüfter regelt nur die App
   (siehe „Neu in v0.4.3“). Derselbe Text steht noch in der Beschreibung von `fan_on` (Kommentar in seiner `config.toml`) und ändert sich dort mit;
   in der Datei sind es deshalb zwei Stellen je Stufe, vier insgesamt.
5. Ab 12.12.2026 (jede Fassung): `/data/krakenmount/config.toml` wird zu `/data/krakenmount/appcfg.toml` (`tools/patch_kraken.py`; bis 27.12.2026 auch `patch_config` in `src/kraken.c`). Die
   Fassung der App liest ihre Einstellungen (Suchordner Kraken-Games) damit aus einer eigenen Datei; ein einzeln gesendetes Kraken Mount liest weiter
   `config.toml`, das die App mit Kraken-Games, `homebrew` und `etaHEN/games` füllt (`split_config`), und hängt so auch die Kacheln der App ein. Vorher
   las es die Liste der App und durchsuchte `homebrew` nicht. Eine Fassung ohne diesen Text bricht den Bau ab (bis 27.12.2026 verwarf die App auch eine so von GitHub geladene).
6. Ab v0.6.0: Die Kennung `NTFS    ` (8 Bytes, als Zahl in einem Befehl `movabs`) wird zu `NTFS   X` (`tools/patch_kraken.py`; bis 27.12.2026 auch `patch_ntfs` in `src/kraken.c`), an drei Stellen
   je Stufe: `part_is_ntfs` und die Prüfung des ersten Sektors in `scan_mbr` (`vendor/ntfs-browser/part.c`) und `ntfs_boot_sector_is_ntfs` in NTFS-3G.
   Kraken Mount erkennt dann kein NTFS-Laufwerk, öffnet keines mit NTFS-3G und liest je Einstecken nur einmal die Partitionstabelle; NTFS-Sticks
   bleiben beim Dateimanager der App. Mount-Pfade `ntfs://` und der Rest seines Speicher-Reiters bleiben. Hat eine Fassung NTFS (`ntfs://`), aber diese
   Kennung nicht, bricht der Bau ab (bis 27.12.2026 verwarf die App auch eine so von GitHub geladene und ersetzte ein so gestartetes Programm durch die eingebaute).

Gleiche Länge, sonst bleibt die ELF unverändert. Die Datei `kraken-mount_v0.6.5.elf` in diesem Ordner ist die unveränderte Veröffentlichung (SHA-256
oben, wird eingebettet); die geänderte entsteht erst im Bau (`gen/kraken-mount-patched.elf`, nicht im Repository). Der Quelltext der Änderungen sind die vier Werte
`SMP_PROCESS` (`src/main.rs`), `RELEASE_URL` (`src/update.rs`), `SMP_PORT` (`src/web.rs`) und `DEVICE` (`src/fan.rs`) im Quellprojekt, Tag `v0.6.5`,
dazu der Pfad der Einstellungsdatei (`config.toml`, siehe DESIGN.md des Quellprojekts) und die NTFS-Kennung in `vendor/ntfs-browser/part.c` und in
NTFS-3G (`bootsect.c`, siehe `THIRD_PARTY_NOTICES` des Quellprojekts).

## Hinweise des Autors

Kraken Mount ist keine Beta mehr (die Readme von v0.3.2 nennt keine; vorher „experimentell“). Für große, anspruchsvolle Spiele
empfiehlt der Autor das zstd-Paketformat: Es läuft besser als FPKG. Einstellungen stehen in `/data/krakenmount/config.toml`, das
Protokoll in `/data/krakenmount/kraken.log`; Probleme bitte mit dessen Zeilen beim Autor melden.
