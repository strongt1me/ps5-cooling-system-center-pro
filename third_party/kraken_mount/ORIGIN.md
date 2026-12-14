# Kraken Mount

**Version:** v0.5.0 (13.12.2026)
**Autor:** quer3q
**Quelle:** https://github.com/quer3q/kraken-mount (Tag `v0.5.0`, Tag-Objekt `0fd3d589ab2cd34b8b8b8451e93ec066dae7fefe`)
**Lizenz:** GPL-3.0-or-later (Lizenztext und Hinweise zu Fremdbausteinen im Quellprojekt: `LICENSE`, `THIRD_PARTY_NOTICES`)
**Datei der Veröffentlichung:** `kraken-mount_v0.5.0.elf` (PS5-ELF, 6 308 616 Bytes), unverändert
**SHA-256:** `bc01e55c2f4dc7c65a3a2f4a1abadce2fb2695db836348766af551e2d1409482` (gleich `SHA256SUMS` der Veröffentlichung; am 13.12.2026 mit `gh release download v0.5.0` geladen, ELF-Kopf und Kennung `kraken-mount/0.5.0` geprüft)
**Eingebettet seit 14.12.2026:** `kraken-mount_v0.5.0-fixes.elf`, ein **eigener Bau** von v0.5.0 mit vier Quelltext-Änderungen (PS4-Pakete von der M.2-SSD, Namen installierter PS4-Spiele aus ihrem `app.pkg`, kein InstallAll unter Firmware 6.00, PS4-Pakete auf USB vor dem Ruhemodus lösen, mit Zusatz für laufende Spiele; siehe „Eigener Bau mit vier Fixes“ unten), 6 276 416 Bytes, SHA-256 `d5a7b3ae63e7863e2dd0c7d9264febf7cedc545f094d39dba86ec9c98d11ab58` (steht in `SHA256SUMS`, gegen die der Bau prüft). Vom 13. bis 14.12.2026 war es `kraken-mount_v0.5.0-m2fix.elf` (nur der M.2-Fix, 6 276 400 Bytes, SHA-256 `6657be29…7988ab`); die Datei bleibt als Rückweg im Ordner.

## Eigener Bau mit vier Fixes (14.12.2026)

Derselbe Bau wie unten beim M.2-Fix (gleiche Werkzeuge und Schritte), Quelltext Tag `v0.5.0` plus fünf Commits (vier Fixes, der vierte mit einem Zusatz) im Zweig `app-build-0.5.0` (lokal, aus den
Zweigen von <https://github.com/strongt1me/kraken-mount>), als Patches in `patches/`:

1. `0001` – **PS4-Pakete von der M.2-SSD** (`src/ps4fake.rs`), <https://github.com/quer3q/kraken-mount/pull/163>, Einzelheiten unten.
2. `0002` – **Namen installierter PS4-Spiele aus ihrem `app.pkg`** (`src/installed.rs`, `src/web.rs`), <https://github.com/quer3q/kraken-mount/pull/165>
   (Issue #160): Auf der Erweiterung installierte PS4-Spiele (FW 13.60) hatten weder `param.json` noch eines der beiden appmeta-`param.sfo`; die Liste
   zeigte nur die CUSA-Nummer und kein Bild. Danach liest Kraken Mount Name und Version aus dem unverschlüsselten `param.sfo` im `app.pkg` der Installation
   (`scan::cnt_file`, die `TITLE_ID` muss passen), `/icon` und `/pic` die Bilder ebenso.
3. `0003` – **Kein InstallAll unter Firmware 6.00** (`src/register.rs`, `src/main.rs`), <https://github.com/quer3q/kraken-mount/pull/166> (Issue #162):
   Auf 4.50 und 5.50 ließ `sceAppInstUtilAppInstallAll` die Konsole ihre ganze App-Datenbank prüfen und als beschädigt markieren (ps4mount #11/#13).
   Unter 6.00 (`kernel_get_fw_version`, einmal gelesen und als `register: firmware <x.yy>` protokolliert) meldet Kraken Mount jeden Titel einzeln über
   `sceAppInstUtilAppInstallTitleDir` an; `install_all` lehnt dort ab. Ab 6.00 unverändert.
4. `0004` – **PS4-Pakete auf USB vor dem Ruhemodus lösen** (`src/ps4fake.rs`, `src/shutdown.rs`), <https://github.com/quer3q/kraken-mount/pull/168>
   (bezieht sich auf #162): v0.5.0 löste im Ruhemodus die PS5-Einhängungen und Abbilder auf USB-Laufwerken und `/mnt/ext0`, ließ aber jede
   PS4-Fake-Installation unter `/user/app/<TID>` eingehängt, deren Verweis dann auf ein ausgeschaltetes Laufwerk zeigt (ps4mount warnt, dass das die
   Systemsoftware beschädigen kann, und rät „Stop (before rest mode)“). Jetzt ruft der Ruhemodus auch `ps4fake::release_all` auf, gefiltert auf Pakete,
   deren Verweis auf ein auswerfbares Laufwerk zeigt (`storage::on_ejectable`, Abbilder werden verfolgt). Pakete auf der internen SSD und der M.2
   bleiben eingehängt; nach dem Aufwachen hängt der nächste Suchlauf sie wieder ein. Beenden und Ausschalten lösen wie bisher alle.
5. `0005` – **Zusatz zu 0004: laufendes PS4-Spiel von USB** (`src/storage.rs`, `src/launch.rs`, `src/ps4fake.rs`, `src/shutdown.rs`, eigene Prüfung
   vom 14.12.2026, nachgereicht in <https://github.com/quer3q/kraken-mount/pull/168> und mit übernommen): Mit 0004 allein blieb ein PS4-Spiel, das beim Ruhemodus von USB lief, eingehängt – `storage::usb_backed` sah nur
   `/system_ex/app/<TID>` und die Paket-Quelle des Caches, `launch::prepare_sleep` beendete es also nicht, es blieb in `running`, und
   `release_all` lässt laufende Titel aus. Jetzt folgt `usb_backed` auch dem Verweis unserer PS4-Fake-Installationen (`ps4fake::package`),
   der Rückfall von `prepare_sleep` sieht auch `/user/app/<TID>`, und der Ruhemodus wiederholt das Lösen jede Sekunde bis `SLEEP_EXIT_TIMEOUT`
   (5 s), weil ein eben beendetes Spiel noch in `running` stehen kann und das System sein PFS kurz hält (`pfs_free`).

Alle fünf Patches ließen sich ohne Konflikt auf v0.5.0 anwenden; Bau ohne Warnungen; `tools/patch_kraken.py` greift an allen fünf Stellen der App (2/2/2/4/2).
Die ELF meldet sich weiter als `kraken-mount/0.5.0` (deshalb bleibt `KR_EMBEDDED_VERSION` „0.5.0“). Geprüft an der Slim (FW 12.00, 14.12.2026):
Ruhemodus mit einem PS4-Paket auf USB (auch mit laufendem Spiel), USB-Laufwerk ohne Auswerfen abgezogen, im Leerlauf und während ein PS4-Spiel davon
lief – alles bestanden. Ungeprüft ist nur ein Laufwerk, das länger als 300 s (`auto_remove_delay_seconds`) fehlt. Fix 0003 greift erst unter
Firmware 6.00 und lässt sich hier nicht prüfen (keine solche Konsole), Fix 0002 nur mit einem auf der Erweiterung installierten PS4-Spiel.

**Stand beim Projekt:** quer3q hat #163, #165, #166 und #168 (samt 0005) am 14.12.2026 übernommen; eine Veröffentlichung danach gibt es noch nicht.

**Zurück zur Veröffentlichung:** Enthält eine Veröffentlichung alle vier Fixes, die offizielle ELF einbetten (Makefile `KRAKEN_ELF`, `SHA256SUMS`) und
`patches/`, diesen Abschnitt und die eigenen Bauten entfernen; enthält sie nur einen Teil, die übrigen Patches auf ihren Quelltext anwenden und neu bauen.

## Eigener Bau mit M.2-Fix (13.12.2026)

**Warum:** Ein fake-installiertes PS4-Spielpaket von der M.2-SSD (`/mnt/ext1`) startete mit v0.5.0 nicht (0x80b2150f, PlayGo `invalid content_uri : ""`).
Kraken Mount schreibt den Pfad des Pakets als content_uri in `app.json` und in die PlayGo-Datenbank (`d0.pdb`). Die Startprüfung der Konsole
(SceShellCore, FW 12.00) nimmt nur die Anfänge `/mnt/usb`, `/mnt/disc/`, `/user/`, `/host` und `/mnt/ext0/ps5` an; `/mnt/ext1` gehört nicht dazu.

**Änderung** (`src/ps4fake.rs`, 15 Zeilen, plus 3 Zeilen `DESIGN.md`; als Patch in `patches/0001-Launch-PS4-fake-installs-from-the-M.2-drive.patch`):
Beginnt der Paketpfad mit keinem dieser Anfänge, nennen `app.json` und `d0.pdb` den Einhängepunkt `/user/app/<TID>/app.pkg` (dort legt das nullfs des
Haltordners die Verknüpfung `app.pkg` ab). Die Verknüpfung zeigt weiter auf das echte Paket; Pfade von USB und interner SSD bleiben, wie sie waren.

**Quelltext:** Tag `v0.5.0` (Commit `ffc7dfb`) plus Commit `e6514bf` im Zweig `ps4-m2-content-uri` von <https://github.com/strongt1me/kraken-mount>;
eingereicht als <https://github.com/quer3q/kraken-mount/pull/163> (am 14.12.2026 übernommen). Die Patch-Datei hier ist derselbe Commit. Lizenz unverändert GPL-3.0-or-later.

**Bau** (WSL Ubuntu 26.04, nicht das Docker-Abbild des Projekts, deshalb nicht bytegleich mit einem Bau aus `ps5/build.sh`): PS5-Payload-SDK v0.50
(clang/lld 21.1.8), Rust 1.100.1 mit `-Z build-std` (wie `rust-toolchain.toml` und `ps5/build.sh` des Projekts), SQLite-Amalgamation 3.46.1
(SHA-256 der ZIP `77823cb1…dbbe5784`), mitgelieferte Bausteine gegen ihre `SHA256SUMS` geprüft; zweistufig wie `ps5/build.sh` (Stufe 1, dann Stufe 2
mit `self-copy`). Vorher die Zeilenenden der Dateien unter `ps5/` auf LF setzen (aus einem Windows-Checkout scheitert sonst das Binden an
`syscalls.link`). Zum Vergleich ergab der gleiche Bau ohne die Änderung ebenfalls 6 276 400 Bytes.

**Geprüft an der Slim (FW 12.00, 13.12.2026, ShadowMountPlus aus):** eine Testkopie von Tetris (CUSA00775, fake-signiertes Basispaket) in
`/mnt/ext1/homebrew`: vorher 0x80b2150f, mit dem Bau `app.json` → `/user/app/CUSA00775/app.pkg`, Start gelungen (Spielstand-Dienst geladen, als laufend
gemeldet, kein Startfehler im Kernel-Log). Dieselbe Spiel-Kopie von USB behielt danach ihren `/mnt/usb0/…`-Pfad und startet wie vorher.
`tools/patch_kraken.py` greift an diesem Bau wie an der Veröffentlichung (alle fünf Änderungen der App).

**Zurück zur Veröffentlichung:** Sobald eine Veröffentlichung von Kraken Mount den Fix enthält, die offizielle ELF wieder einbetten (Makefile
`KRAKEN_ELF`, `SHA256SUMS`) und diesen Abschnitt, `patches/` und `kraken-mount_v0.5.0-m2fix.elf` entfernen.

## Verwendung

Kraken Mount ist ein eigenes Programm (Rust), das Spiele aus Debug-FPKG-`.pkg`-Dateien und Spielordnern (roh, zstd oder LZ4) ohne
Installation auf dem Startbildschirm anmeldet und sie mit ampr-emu-ng startet. Der Reiter „KrakenMount“ der App (Spiele) startet es,
zeigt seine Spiele und bedient es über seine Schnittstelle auf Port 8097 (`src/kraken.c`).

Die fertige ELF wird als zlib-Blob eingebettet (`tools/gen_blob.py`, `gen/kraken_blob.c`) und bei „Kraken Mount starten“ an den
lokalen ELF-Lader (127.0.0.1:9021) gesendet. Eine neuere Fassung lädt die App nur auf Knopfdruck von
`github.com/quer3q/kraken-mount/releases` (HTTPS, Prüfsumme aus `SHA256SUMS` der Veröffentlichung) nach
`/data/PS5-Cooling-Center/kraken/`; sie wird dann statt der eingebauten gestartet.

Kraken Mount legt bei jedem Start eine Kachel (KRKN00001) für seine Seite an (`register.rs`, `ensure_tile`). Die App will keine: Vor dem
Start legt sie `/user/app/KRKN00001` als leere Datei an. Bis v0.3.1 ließ das Programm den Platz ohne seine Markierung
`/data/krakenmount/tile.ok` in Ruhe; ab v0.3.2 gibt es diese Regel nicht mehr, aber sein `create_dir_all(KRKN00001/sce_sys)` scheitert an der
Datei, und es entsteht keine Kachel (nur eine Zeile „not registered“ im Protokoll). Ein leerer Ordner an dieser Stelle wird vorher entfernt
(ab v0.3.2 würde das Programm ihn füllen und anmelden). Eine früher angelegte Kachel entfernt die App mit der Deinstallation der Konsole und
löscht die Markierung (`keep_tile_away` in `src/kraken.c`, `src/tilekeep.c`).

Aus dem Quellcode von Kraken Mount ist nichts in diese App übernommen; die ELF wird nur weitergegeben. Den Quellcode zu dieser Fassung
gibt es unter der oben genannten Adresse (Tag `v0.5.0`), die Änderung des eigenen Baus als Patch in `patches/` und im genannten Zweig.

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
mit v0.0.1-beta). Deshalb ändert sie in der eingebetteten ELF beim Bau (`tools/patch_kraken.py`, `Makefile`) und in einer von GitHub geladenen
Fassung beim Speichern (`patch_smp_wait`, `patch_self_update`, `patch_smp_port` und `patch_fan`, `src/kraken.c`) zwei Zeichenketten, jede an einem Byte, ab v0.4.1
eine Portnummer und ab v0.4.3 den Namen eines Geräts (ein Byte), jede Änderung an zwei Stellen (das Programm trägt sich für seine Selbstkopie zweimal in der Datei):

1. `shadowmountplus.elf` (die Konstante `SMP_PROCESS` in `src/main.rs`) wird zu `shadowmountplus.elX`: Kein Prozess hat diesen Namen, das Warten auf
   ShadowMountPlus endet sofort. Das Warten auf kstuff bleibt (bis v0.4.3; ab v0.4.4 wartet Kraken Mount selbst nicht mehr darauf).
2. Ab v0.3.2: `https://api.github.com/repos/quer3q/kraken-mount/releases/latest` (die Konstante `RELEASE_URL` in `src/update.rs`) wird zu
   `xttps://…`: Die HTTP-Bibliothek der Konsole lehnt das unbekannte Schema sofort ab, keine Anfrage verlässt die Konsole, das Programm findet keine
   neuere Fassung und bietet auf seiner Seite kein „Update“ an. Sonst käme über diesen Knopf eine ungeänderte Fassung, die die laufende ablöst und
   dann auf das Ende von ShadowMountPlus wartet. Neue Fassungen kommen über den Knopf der App, der alle Änderungen macht. Die Abfrage für
   ampr-emu-ng hat eine eigene Adresse und bleibt.
3. Ab v0.4.1: Der Port seiner Schnittstelle für Programme, die nur ShadowMountPlus kennen (`SMP_PORT` = 10101 in `src/web.rs`), wird 18097. Er steht
   als 16-Bit-Wert in einem Befehl vor dem Binden (`movw $0x2775, <d>(%rsp)`, Bytes `66 C7 44 24 <d> 75 27`, je Stufe einmal; `<d>` ist `70` bis
   v0.4.3 und `60` seit v0.4.4, deshalb wird jeder 8-Bit-Abstand genommen) und wird zu `66 C7 44 24 <d> B1 46`. Die Schnittstelle bleibt, aber auf
   einem Port, den niemand fragt; ShadowMountPlus bleibt für diese App auf 127.0.0.1:10101 erreichbar. Seine eigene Schnittstelle auf 8097 bleibt
   unverändert. Hat eine spätere Fassung die Schnittstelle (Protokolltext „ShadowMount+ API on“), aber diesen Befehl nicht, bricht der Bau ab
   (`tools/patch_kraken.py`); eine von GitHub geladene Fassung meldet dann 0 Stellen (`kraken_patch`), und `src/smp.c` erkennt Kraken Mount auf 10101
   trotzdem.
   Achtung beim Prüfen: Seine Protokollzeile „ShadowMount+ API on 127.0.0.1:10101“ gibt die Konstante aus (`log!(… {SMP_PORT})`), nicht den Port
   des Bindens; sie nennt auch in der geänderten Fassung 10101. Ob ShadowMountPlus erreichbar bleibt, zeigt die App (kein `smp_port_kraken`).
4. Ab v0.4.3: `/dev/icc_fan` (die Konstante `DEVICE` in `src/fan.rs`) wird zu `/dev/icc_faX`: Dieses Gerät gibt es nicht, das Öffnen scheitert,
   Kraken Mount liest und schreibt den Lüfter nie (es protokolliert den Fehler, solange sein Reiter „Fan“ an ist). Den Lüfter regelt nur die App
   (siehe „Neu in v0.4.3“). Derselbe Text steht noch in der Beschreibung von `fan_on` (Kommentar in seiner `config.toml`) und ändert sich dort mit;
   in der Datei sind es deshalb zwei Stellen je Stufe, vier insgesamt.
5. Ab 12.12.2026 (jede Fassung): `/data/krakenmount/config.toml` wird zu `/data/krakenmount/appcfg.toml` (`patch_config` in `src/kraken.c`). Die
   Fassung der App liest ihre Einstellungen (Suchordner Kraken-Games) damit aus einer eigenen Datei; ein einzeln gesendetes Kraken Mount liest weiter
   `config.toml`, das die App mit Kraken-Games, `homebrew` und `etaHEN/games` füllt (`split_config`), und hängt so auch die Kacheln der App ein. Vorher
   las es die Liste der App und durchsuchte `homebrew` nicht. Eine Fassung ohne diesen Text bricht den Bau ab; eine so von GitHub geladene verwirft die App.

Gleiche Länge, sonst bleibt die ELF unverändert. Die Datei `kraken-mount_v0.5.0.elf` in diesem Ordner ist die unveränderte Veröffentlichung (SHA-256
oben), `kraken-mount_v0.5.0-fixes.elf` der eigene Bau mit den vier Fixes und dem Zusatz 0005 (wird eingebettet), `kraken-mount_v0.5.0-m2fix.elf` der Bau davor nur mit dem M.2-Fix; die geänderte entsteht erst im Bau (`gen/kraken-mount-patched.elf`, nicht im Repository). Der Quelltext der Änderungen sind die vier Werte
`SMP_PROCESS` (`src/main.rs`), `RELEASE_URL` (`src/update.rs`), `SMP_PORT` (`src/web.rs`) und `DEVICE` (`src/fan.rs`) im Quellprojekt, Tag `v0.5.0`,
dazu der Pfad der Einstellungsdatei (`config.toml`, siehe DESIGN.md des Quellprojekts).

## Hinweise des Autors

Kraken Mount ist keine Beta mehr (die Readme von v0.3.2 nennt keine; vorher „experimentell“). Für große, anspruchsvolle Spiele
empfiehlt der Autor das zstd-Paketformat: Es läuft besser als FPKG. Einstellungen stehen in `/data/krakenmount/config.toml`, das
Protokoll in `/data/krakenmount/kraken.log`; Probleme bitte mit dessen Zeilen beim Autor melden.
