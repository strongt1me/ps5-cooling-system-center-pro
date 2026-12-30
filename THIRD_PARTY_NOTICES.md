# Fremde Bestandteile

> **This file is in German.** The acknowledgements in English are in the [README](README.md#credits-and-acknowledgements).

PS5 Cooling & System Center - Pro steht unter der GNU GPL, Version 3 oder später
(siehe [LICENSE](LICENSE)). Diese Teile stammen aus anderen Projekten; ihre
Lizenzen sind mit der GPL-3.0 verträglich und gelten für die jeweiligen
Dateien weiter. Den Dank an die Urheber und eine verständliche Beschreibung
ihrer Beiträge gibt es in der [README](README.de.md#credits-und-danksagung).

## Öffentlich bekannte Schlüssel

Die App selbst enthält keinen Schlüssel für Pakete mehr (der öffentlich bekannte Schlüssel aus LibOrbisPkg kam mit PS4Mount und ging mit ihm
am 13.12.2026). Das eingebettete **Dump Forge** bringt, wie sein Projekt, das öffentlich bekannte Schlüsselmaterial mit, mit dem
alle FPKG-Werkzeuge selbst gebaute Test-Pakete schreiben (öffentliche RSA-Moduli und feste Formatkonstanten aus LibProsperoPKG,
`vendor/ps5upload-fpkg/src/keys.rs`); einen privaten Schlüssel der Konsole enthält es nicht.

## Übernommener oder portierter Code

| Bestandteil | Wo | Lizenz | Herkunft |
|---|---|---|---|
| **MkPFS** (RenanGBarreto, rdmrocha und Mitwirkende, PSBrew) — exFAT-Schreiber, PFS-/PFSC-Aufbau, exFAT-Großschreibtabelle, nach C übertragen | `src/conv_exfat.c`, `src/conv_pfs.c`, `src/conv_exfat_upcase.inc` | GPL-3.0 | <https://github.com/PSBrew/MkPFS>, Stand Commit `78eda0a` |
| **UFS2Tool** v4.1 (SvenGDK) — dessen Aufbau eines UFS2-Abbilds (Superblock, Zylindergruppen, Inodes, Verzeichniseinträge, Wiederherstellungsblock; `newfs -D` mit den Parametern, die ShadowMountPlus empfiehlt) als Vorlage für einen eigenen UFS2/ffpkg-Schreiber nach C übertragen; nichts davon wird mitgeliefert oder verteilt, nur die Formatkenntnis daraus portiert | `src/conv_ufs2.c` | BSD-2-Clause | <https://github.com/SvenGDK/UFS2Tool> |
| **ps5upload** (phantomptr) — Profilfunktion (lokalen Anzeigenamen lesen und ändern, Profilbild-Dateien einsetzen) nach C übertragen; Format, Größen und Vorlage der Profilbild-Dateien im Browser-Teil; dazu das Verfahren der Laufwerkstemperatur (SCSI-Befehl LOG SENSE, Seite 0x0D, über die CAM-Durchreichung; ps5upload folgt darin `drive_sensors.c` von Elf Arsenal, ebenfalls GPL-3.0-or-later) — in `src/drivetemp.c` neu geschrieben: eigener Weg über `/dev/xpt0` und das Durchreichgerät, dazu die ATA-SMART-Abfrage (SAT) als zweiter Weg, Zwischenspeicher und die Anmeldung am Laufwerks-Tor | `src/profile.c`, Profilbild-Teil von `web/app.js`, `src/drivetemp.c` | GPL-3.0 (README und LICENSE des Projekts; GitHub erkennt die Datei nicht automatisch) | <https://github.com/phantomptr/ps5upload> |
| **ps5-pkg-manager** 1.5.1 (itsPLK) — Aufbau der PS4-/PS5-Pakete (Kopf, Tabelle, `param.json`/`param.sfo`, Bild), seit 1.5.1 dazu die Erkennung der Rückportier-Patches (Kopf `LIH`, Inhaltsmarken `0x40100000`) und das Lesen der SDK-Version des Programms, das Teile-Format `PS5MPKG1` und der Ordnerplan der Suche; für das Installieren der Ablauf (die Konsole liest das Paket von einem kleinen Server auf der eigenen Adresse, ein eigener Prozess ruft die Installationsbibliothek AppInstUtil auf und fragt den Stand ab, die Wiederholung bei kurzzeitigen Fehlern) und der Aufbau der Strukturen, die diesem Aufruf übergeben werden. Die Programme `pkgparse.c`, `pkgscan.c`, `pkgsplit.c`, `pkgstream.c`, `pkginstall.c` und das Hilfsprogramm `helper/pkginst_helper.c` sind eigener Code nach diesem Wissen und nach dem öffentlich beschriebenen Paketformat; nichts davon ist eingebettet oder mitgeliefert (das Hilfsprogramm ist unser eigenes und steckt als Bytefolge in der App) | `src/pkgparse.c`, `src/pkgscan.c`, `src/pkgsplit.c`, `src/pkgstream.c`, `src/pkginstall.c`, `src/helper/pkginst_helper.c` | GPL-3.0 | <https://github.com/itsPLK/ps5-pkg-manager>, Version 1.5.1 |
| **webhb** 0.4.1 (slopmaster33, aus ps5-app-dumper von EchoStretch gelöst) — der QR-Encoder in `src/qr.c` (Byte-Modus, Stufe M, Version 1 bis 6) ist daraus übernommen, GPL-3.0-or-later wie diese App; geändert nur der Name der Funktion und der Kopf. | `src/qr.c` | GPL-3.0-or-later | Das Projektarchiv von webhb ist nicht öffentlich (geprüft am 28.11.2026); Fassung, Adresse und SHA-256 der Veröffentlichung stehen in `webhb.lock` von <https://github.com/EchoStretch/ps5-app-dumper> |
| **ps5-app-dumper** 2.10 (EchoStretch, slopmaster33) — Grundlage des Dumpens im Reiter „Disc“: übernommen und für die App neu geschrieben sind das Entschlüsseln der SELF/SPRX-Dateien eines Dumps (`decrypt.c`; Kernel-Teil und Firmware-Tabelle wie im Original, mit dem Self-Pager von idlesauce aus `ps5-self-pager`, dessen SELF-Strukturen Cryptogenics PS5-SELF-Decrypter folgen), das Schreiben als FSELF (`elf2fself.c`), das Senken der SDK-Version (die Tabellen und Regeln aus `ps4_backport.c`/`ps5_backport.c`); nach seinem Vorbild neu geschrieben sind der Ablauf eines Dumps samt DLC (`ps5_dumper.c`, `dump_job.c`, `dump_store.c`, `app_scan.c`), die Marken der Spieleliste und die Suche nach Dumps, die Warteschlange, die `sce_sys`-Dateien aus `app.pkg`/`ac.pkg` (`unpkg_ps5()`) und das Entpacken des PFS-Abbilds eines PS4-Spiels (`unpfs()`; die PS4-Aufteilung nach der Idee von ps4-app-dumper, Alazif, Scene-Collective) | `src/dump_self.c`, `src/dump_fself.c`, `src/dump_backport.c`, `src/dump_job.c`, `src/dump_lib.c`, `src/dump_queue.c`, `src/dump_unpkg.c`, `src/dump_ps4.c` | GPL-3.0-or-later | <https://github.com/EchoStretch/ps5-app-dumper>, Version 2.10 |
| **libdeflate** 1.27 (Eric Biggers, Google LLC) — zlib-Kompression und -Dekompression sowie CRC-32, unverändert bis auf eine ergänzte Datei: `lib/crc32.c` (der Einstieg `libdeflate_crc32()`, eigen geschrieben nach dem Muster von `adler32.c`; die Tabellen und Routinen darunter sind libdeflates; siehe `README.PS5TM` dort) | `src/third_party/libdeflate/` | MIT (`COPYING` dort) | <https://github.com/ebiggers/libdeflate>, Tag `v1.27` |
| **PS5-NTFS-BROWSER** v1.4.0 (abcde6543) — der NTFS-Treiber zum Lesen und Schreiben (`ntfs.c`, `ntfs_write.c`, Blockgerät `bdev.c`, Partitionstabellen `part.c`, UTF-16 `utf.c` mit ihren Kopfdateien), geändert nur um Prüfungen gegen beschädigte oder präparierte Sticks (23.11.2026), einen Schreib-Cache für die Verwaltungsdaten, die Behandlung des Journals und der Schreibreihenfolge (24.11.2026, teils aus den Pull Requests #16, #17, #21 und #22 an das Projekt) und die Korrekturen der Durchsicht vom 26.11.2026 (alles in `ORIGIN.md` einzeln genannt); die Anbindung an den Dateimanager (`src/ntfsvol.c`, `src/fm_ntfs.inc`) ist eigener Code, Webserver, Oberfläche und Auftragsliste des Originals sind nicht übernommen | `src/third_party/ntfsb/` (Herkunft und SHA-256 in `ORIGIN.md`) | GPL-3.0-or-later (README des Projekts, Lizenztext GPL-3.0) | <https://github.com/abcde6543/PS5-NTFS-BROWSER>, Fassung v1.4.0, Commit `1ca8e2d` |
| **OffAct** v0.4.2 (John Törnblom) — die Registrierungsschlüssel der Konten (Platz 1 bis 16), die Formel der Konto-ID und der Ablauf der Aktivierung (Konto-ID, Typ `np`, Kennzeichen 4098; der Name wird nicht geschrieben) nach C übertragen; `master` hat seit dieser Fassung keinen weiteren Commit (geprüft am 04.11.2026). Das fertig gebaute `OffAct.elf` wird nicht mitgeliefert | `src/account.c` | GPL-3.0-or-later | <https://github.com/ps5-payload-dev/offact> |
| **ampr_emu** (drakmor) — das Format des AMPR-Index (`AMPRIDX3`) und die Bauregeln aus `build_ampr_index.py`, nach C übertragen | `src/amprindex.c` | GPL-3.0-or-later | <https://github.com/drakmor/ampr_emu> |
| **ShadowMountPlus** 1.7beta12 (drakmor) — das Auswerfen eines USB-Laufwerks ohne laufendes ShadowMountPlus (03.12.2026): `src/sm_usb.c` (die IPMI-Anfrage an den Dienst `SceAutoMounterIpc`: Konfiguration, Methoden 0x30015/0x30013/0x30025, Prüfung der Einhängung, Abbau der Verbindung) weitgehend unverändert übernommen, nur Namen, Protokoll und das Feld „gefragt“ geändert; aus `src/sm_api_service.c` (`run_usb_eject_job`, `check_usb_eject_mount`, `usb_disk_source_length`, `usb_eject_block_reason`) die Prüfungen und die Bestätigung nach dem Auswerfen in C nachgebaut, wobei die Einhängetabelle statt seines eigenen Verzeichnisses gefragt wird; seit 04.12.2026 auch seine Prüfung der Einhängung per `statfs` (`sm_usb_check_mount`) beim Verlangen und beim Warten, die zweite Prüfrunde vor der Anfrage und der Abbruch bei Ruhemodus oder Abschalten (die Zustände und Ereignisflaggen aus `src/sm_shellcore_flags.c`) | `src/usbipmi.c` (GPL-3.0), Teil „ohne ShadowMountPlus“ in `src/usbeject.c` | GPL-3.0 | <https://github.com/drakmor/ShadowMountPlus>, Fassung 1.7beta12 |
| **BearSSL** 0.6 (Thomas Pornin) — TLS-Client der Downloads der App (Payload-Store, eine neuere Fassung von AMPR EMU NG; `src/upd_http.c`), unverändert (nur `src/` und `inc/` des Archivs) | `src/third_party/bearssl/` | MIT (`LICENSE.txt` dort) | <https://bearssl.org/>, Archiv `bearssl-0.6.tar.gz` |
| **cJSON** 1.7.19 (Dave Gamble und Mitwirkende) | `src/third_party/cJSON*` | MIT | <https://github.com/DaveGamble/cJSON> |
| **Monocypher** (Loup Vaillant und Mitwirkende) — Ed25519-Prüfung der Signatur des Emulator-Katalogs, unverändert, aus dem Quellarchiv des ProsperoStore 1.000.122 | `src/third_party/monocypher/` | BSD-2-Clause oder CC0-1.0 (`LICENCE.md` dort) | <https://monocypher.org/> |
| **miniz** 3.0.2 (Rich Geldreich und Mitwirkende) — nur das Entpacken von Deflate (`tinfl`), unverändert, aus dem Quellarchiv des ProsperoStore 1.000.122 | `src/third_party/miniz/` | MIT (`LICENSE` dort) | <https://github.com/richgel999/miniz> |
| **LZMA SDK** 26.03 (Igor Pavlov, 7-Zip) — Entpacker für 7z (LZMA, LZMA2, PPMd, Filter) und das Lesen des 7z-Verzeichnisses, 32 Dateien unverändert, bezogen über BFpilot 5.0 und owendswang/wfm-7zip-helper; RAR ist nicht enthalten (`ORIGIN.md` dort) | `src/third_party/lzma/` | gemeinfrei (`lzma.txt` dort) | <https://www.7-zip.org/sdk.html> |
| **libsmb2** 6.1.0, Commit d67e213a (Ronnie Sahlberg und Mitwirkende) — SMB 2 und 3 für die Netzwerkfreigaben im Dateimanager, bezogen über BFpilot 5.0 (ItsBlurf) mit dessen Ergänzungen (`BFPILOT_CHANGES.md` dort) und zwei eigenen Korrekturen für verschlüsselte Freigaben (`ORIGIN.md` dort); Austausch durch eine eigene Fassung: `docs/ENTWICKLUNG.md`, Abschnitt „libsmb2 austauschen“ | `src/third_party/libsmb2/` | LGPL-2.1-or-later (`COPYING`, `LICENCE-LGPL-2.1.txt` dort) | <https://github.com/sahlberg/libsmb2> |
| **PS5-Payload-SDK** v0.52 (John Törnblom und Mitwirkende; Fassung 0.52 aus der Abspaltung von EchoStretch, `crt1.o` aus ps5-payload-dev/sdk, Commit dfcd88c5) — Werkzeugkette und Laufzeit, mit der jedes ELF gebaut wird (die App, beide Kacheln, die Hilfsprogramme); damit kennt sie jede Firmware von 1.00 bis 14.42, der Bau prüft diese Fälle und lehnt ein älteres SDK ab | nicht im Quellbaum; `PS5_PAYLOAD_SDK/` beim Bauen | GPLv3+ (Kopfdateien unter `include/freebsd`: BSD) | <https://github.com/ps5-payload-dev/sdk>, <https://github.com/EchoStretch/sdk> |

## Eingebettete Fassungen, einzelne übernommene Dateien, Vorbilder und Schnittstellen (bei jedem Eintrag steht, was genau übernommen ist)

- **ProsperoStore** 1.000.122 (BlackBearReloaded, GPL-3.0-or-later; Katalog <https://prosperostore.net>, Spiegel <https://darkxex.github.io/ps5-homebrew-catalog/>): Vorbild des Bereichs „Emulatoren“. Übernommen sind die Katalog-Adressen, die zwei öffentlichen Ed25519-Schlüssel, die erlaubten Download-Hosts und die Regeln für Signatur, Prüfsummen und Archiv; der Code (`src/emucat.c`, `src/emuzip.c`, `src/emustore.c`) ist in C neu geschrieben. Die angebotenen Emulatoren stammen von ihren jeweiligen Entwicklern und werden nicht mitgeliefert.
- **np-fake-signin** 1.3 (earthonion): Die fertige ELF (117 KiB, Port 9021) ist unverändert eingebettet und wird nur auf Wunsch an den lokalen ELF-Lader geschickt; kein Quelltext ist übernommen, eine Lizenz nennt das Projekt nicht (siehe `third_party/np_fake_signin/ORIGIN.md`). Die Datei liegt nicht im Repository (`.gitignore` schließt `*.elf` aus); wer die App baut, legt sie selbst nach `third_party/np_fake_signin/np-fake-signin_v1.3.elf`.
- **ampr_emu** (drakmor, GPL-3.0-or-later): Drei Bauten der APR-EMU-Dateien (`libSceAmpr.sprx`, Fassung 0.4.2.1,
  GPL-3.0-or-later, siehe `third_party/ampr_emu/ORIGIN.md`) sind gepackt in die App eingebettet; sie
  kommen nur auf Wunsch in den Ordner `/data/PS5-Cooling-Center/AMPR_EMU` oder in ein Spiel
  (`src/amprlib.c`). Quelltext der Programme: das Projekt unten. Bauarten (`test-pack`,
  `test-nopack`, `test-debug-pack`) nach <https://github.com/drakmor/ampr_emu>.
- **AMPR EMU NG** (quer3q, GPL-3.0-or-later, Projekt `ampr-emu-ng`): Je zwei Bauten der zwei neuesten Veröffentlichungen, 0.5.4 (vom 17.12.2026) und
  0.5.3 (vom 10.12.2026) (`libSceAmpr.sprx`, `libSceAmpr-debug.sprx`, SHA-256 aus der `SHA256SUMS` der Veröffentlichung,
  siehe `third_party/ampr_emu/ORIGIN.md`) sind wie die anderen gepackt eingebettet, als `libSceAmpr.sprx-0.5.4-ng`,
  `libSceAmpr.sprx-0.5.3-ng` und je `-ng-debug`. Die App erkennt die Bauten dieser Weiterentwicklung von ampr_emu an ihrer Kennung und lädt auf Wunsch
  die Dateien einer neueren Veröffentlichung von <https://github.com/quer3q/ampr-emu-ng> in den Ordner
  `/data/PS5-Cooling-Center/AMPR_EMU` (`src/amprng.c`). Quelltext: das Projekt.
- **pgo_stub** (drakmor, GPL-3.0): Zwei Bauten des PlayGo-Stubs (`libScePlayGo.sprx`, Fassung 0.6, mit und ohne
  Protokoll, siehe `third_party/playgo/ORIGIN.md`) sind gepackt in die App eingebettet; sie kommen nur auf Wunsch in den
  Ordner `/data/PS5-Cooling-Center/PlayGo` oder in ein Spiel (`src/amprlib.c`). Quelltext der Programme:
  <https://github.com/drakmor/pgo_stub>.
- **dlc_emu** (drakmor, GPL-3.0-or-later): Drei Bauten der DLC-Module (`libSceAppContent.sprx`, `libSceGameUpdate.sprx`,
  `libSceNpEntitlementAccess.sprx`, Fassung 0.3, „log“, siehe `third_party/dlc_emu/ORIGIN.md`) sind gepackt in die App
  eingebettet; sie kommen nur in ein Spiel, dessen Ordner eine `dlc_emu.ini` enthält (`src/plugins.c`). Quelltext der Programme:
  <https://github.com/drakmor/dlc_emu>.
- **ps5-homebrew-ui** und **ps5-native-app-boilerplate** (BlackBearReloaded, GPL-3.0-or-later) mit **ps5-opengl 1.0.2**: Seit dem
  27.10.2026 ist die Kachel (`FAKE86921`) eine Vollbild-App mit Controller-Bedienung (`tvapp/`), gebaut auf dem Oberflächen-Baukasten
  ps5-homebrew-ui (Zeichnen, Bedienelemente, Schriften, Klänge, Bauweg mit `libc.prx`-Shim aus der Boilerplate). Die Originale sind
  nicht mehr auf GitHub; verwendet wird die erhaltene Kopie `JMUtechnologies/ps5-homebrew-ui`, das OpenGL-SDK wird beim Bauen geladen und
  gegen die im Baukasten fest eingetragene SHA-256-Prüfsumme geprüft. Die Vollbild-App enthält dazu **stb_image** v2.30 (Sean Barrett,
  gemeinfrei oder MIT; unverändert, nur PNG und JPEG, für Cover und Entwicklerbilder; nicht auf 2.34 gehoben, weil diese Fassung
  progressive JPEGs falsch entschlüsselt) und **cJSON** 1.7.19 (MIT, dieselbe Fassung wie in der App). Herkunft, Änderungen und
  Prüfsummen: `tvapp/ORIGIN.md`, die Lizenzen der Schriften und übrigen Teile (stb_truetype, stb_vorbis und weitere):
  `tvapp/THIRD_PARTY_NOTICES.md`.
  Für die zweite Kachel, die Browser-Kachel (`FAKE86922`, `starter/browser/`), sind aus ps5-native-app-boilerplate das Linker-Skript
  (`starter/browser/title/title.ld`), die Symboltabelle (`title/symbols.map`) und `sce_module/libc.prx` (Kompatibilitäts-Stubs und
  Startcode, kein fremder Systemcode, siehe `sce_module/NOTICE.txt`) übernommen; der Bauweg (freistehendes Programm, `ps5-native-tool`,
  Signatur) folgt dem Projekt.
- **ps-disc-detect** (GPL-3.0-or-later; „disc detect“, Archiv `ps-disc-detect-main.zip`, vom User am 21.10.2026 bereitgestellt): Vorbild und Wissen für den Reiter „Disc“ (`src/disc.c`): der Weg zum Laufwerk (`/dev/xpt0`, CAMIOCOMMAND mit GET CONFIGURATION, READ DISC STRUCTURE, SET STREAMING), die Profilnummern, wo die Titelkennung liegt (`SYSTEM.CNF`, `PARAM.SFO`, `param.json`), das Lesen von `/dev/cd0` in 128-KiB-Stücken, das Benennen nach Redump und das Schema der Redump-Datenbank. Der Code ist neu geschrieben (kein CD-Abbild, kein IRD, keine eingebettete Liste); die MD5- und SHA-1-Rechnungen sind eigene Fassungen der veröffentlichten Verfahren.
- **PS4FFPFSC** 0.2.9 (GPL-3.0-or-later): Vorbild für das, was ein PS4-Spielordner für ein Abbild braucht (`eboot.bin` und `param.sfo`
  mit passender Titel-ID, das Update über dem Grundspiel, eine `sce_sys/param.json` aus der `param.sfo`, eine falsche SHA-1-Fußzeile in
  `npbind.dat` berichtigt; nach `dump_source.py`, `sfo.py`, `npbind.py`, `pipeline.py`), neu geschrieben in C (`src/dump_image.c`,
  genutzt beim Konvertieren von PS4-Spielordnern); kein Quelltext übernommen.
- **Transmission für die PS5** (GPL-3.0-or-later): Vorbild für zwei Sicherungen beim Auswerfen: die Frage über die Prozesstabelle
  (`sysctl kern.proc.filedesc`), wer Dateien auf einem Laufwerk offen hat (`src/driveholders.c`, eine eigene Fassung), und die Marke eines
  Auswerfens, das nicht zurückkam (`src/ejectmark.c`).
- **Kraken Mount** (quer3q, GPL-3.0-or-later, Version 0.6.5 vom 30.12.2026, <https://github.com/quer3q/kraken-mount>, Tag `v0.6.5`):
  die veröffentlichte `kraken-mount.elf` (8 308 576 Bytes, SHA-256 `5584b31e0768d5ce2ff32e262fbc3610058c7a87521a5aadfdcb79f6719f7e98`, gleich der
  `SHA256SUMS` der Veröffentlichung), unverändert abgelegt als `third_party/kraken_mount/kraken-mount_v0.6.5.elf`. Vom 13. bis 14.12.2026 war ein eigener
  Bau von v0.5.0 mit vier Korrekturen eingebettet (<https://github.com/quer3q/kraken-mount/pull/163>, <https://github.com/quer3q/kraken-mount/pull/165>,
  <https://github.com/quer3q/kraken-mount/pull/166>, <https://github.com/quer3q/kraken-mount/pull/168>); v0.5.1 enthält sie alle.
  Eingebettet wird die Veröffentlichung mit den unten genannten Änderungen als zlib-Blob (`tools/patch_kraken.py`,
  `tools/gen_blob.py`) und bei „Kraken Mount starten“ an den ELF-Lader gesendet; die App bedient es über seine Schnittstelle auf
  Port 8097 (`src/kraken.c`). **Geänderte Kopie:** Die eingebettete ELF trägt sechs Änderungen, jede an zwei Stellen (der Name des Lüfter-Geräts an vier, die NTFS-Kennung an sechs): die Zeichenkette `shadowmountplus.elf` (Prozessname, auf den Kraken Mount seit v0.2.0 beim Start wartet, ein Byte), damit es neben ShadowMountPlus arbeitet, ab v0.3.2 die Adresse seiner eigenen Update-Abfrage (`https://` wird `xttps://`, ein Byte), damit seine Seite keine ungeänderte Fassung lädt, die auf ShadowMountPlus wartet, ab v0.4.1 der Port seiner Schnittstelle für Programme, die nur ShadowMountPlus kennen (10101 wird 18097, sonst bekäme es die Verbindungen der App an ShadowMountPlus), ab v0.4.3 der Name des Lüfter-Geräts (`/dev/icc_fan` wird `/dev/icc_faX`, ein Byte; auch in der Beschreibung seiner Einstellung `fan_on`), damit sein Reiter „Fan“ nicht gegen die Lüfterregelung der App schreibt, und seit dem 12.12.2026 der Name seiner Einstellungsdatei (`/data/krakenmount/config.toml` wird `/data/krakenmount/appcfg.toml`, gleiche Länge), damit eine von Hand gesendete Kopie ihre eigene `config.toml` behält, und ab v0.6.0 die Kennung von NTFS (`NTFS    ` wird `NTFS   X`, ein Byte), damit es keine NTFS-Laufwerke einhängt, auf die der Dateimanager der App mit seinem eigenen Treiber schreibt (`tools/patch_kraken.py`, `src/kraken.c`, siehe `third_party/kraken_mount/ORIGIN.md`); Quelltext des Projekts: <https://github.com/quer3q/kraken-mount> (Tag `v0.6.5`). Aus seinem Quelltext ist nichts übernommen
  (er ist in Rust geschrieben); der Quelltext dieser Fassung steht unter der genannten Adresse. Den PS4-Teil von 0.5.0 (PS4-Spielpakete ohne
  Installation, „PS4 fake install“) hat Kraken Mount aus ps4mount von gasb07 portiert (GPL-3.0, <https://github.com/gasb07/ps4mount>); die App selbst
  enthält PS4Mount nicht mehr (bis v2.13 war es als Reiter „PS4 PKG von USB“ eingebaut). Die ELF enthält ihrerseits ampr-emu-ng 0.5.4 (quer3q), dlc_emu 0.3 und
  pgo_stub 0.6 von drakmor (dlc_emu GPL-3.0-or-later, pgo_stub GPL-3.0; Quelltext: <https://github.com/drakmor/dlc_emu/tree/0.3>, <https://github.com/drakmor/pgo_stub/tree/0.6>)
  sowie die Fremdbausteine, die Kraken Mount in seiner Datei `THIRD_PARTY_NOTICES` nennt (unter anderem SQLite, gemeinfrei, ab v0.4.2 die Abbild-Leser aus Dump Forge und ab v0.6.0 die Netzwerk-Bausteine ps5-dump-forge-smb, -ftp, -nfs und -flink, GPL-3.0-or-later, den Plattenzugriff von PS5-NTFS-BROWSER (abcde6543, GPL-3.0) und libntfs-3g (Tuxera und die Mitwirkenden von NTFS-3G, GPL-2.0-or-later, dort unter GPL-3.0 genutzt; Quelltext: <https://github.com/tuxera/ntfs-3g>)). Seit 27.12.2026 lädt die
  App keine neuere Veröffentlichung mehr von dort: Sie startet nur die eingebettete.
- **Dump Forge** (quer3q, GPL-3.0-or-later, Version 0.7.3 als eigener Bau, siehe unten; <https://github.com/quer3q/ps5-dump-forge>, Tag `v0.7.3`): Motor des
  Konvertierformats „FPKG (Debug-.pkg)“ und des Packens beim Konvertieren in exFAT/ffpkg. Die zuletzt eingebettete Veröffentlichung, das PS5-Programm `ps5-dump-forge-0.6.4-ps5.elf` (20 581 568 Bytes, SHA-256
  `033ae5e174f536ca416ab74c3bd0142d80bcc275fe9f128eaaf5c0a166795883`, gleich der `SHA256SUMS` der Veröffentlichung) ist seit dem 21.11.2026 in der App
  eingebettet, seit dem 03.12.2026 **mit geänderten Texten** (der Name des Konsolenherstellers steht in keinem Text der Weboberfläche und der Kommandozeile mehr, gleiche Länge,
  `tools/patch_dumpforge.py`; SHA-256 der geänderten Datei `028f5f9a5a4ddda02cbdbb3c823b14a3f8b0c702a81575249fe3f1f9c0e08c68`), als zstd-Rahmen (Stufe 19, 8 839 126 Bytes: `third_party/dump_forge/ps5-dump-forge-0.6.4-ps5.elf.zst`, `tools/gen_zstd_blob.py`,
  `tools/pack-dumpforge.sh`). Die App entpackt es für jeden Auftrag im Speicher, vergleicht Größe und SHA-256, startet es über den ELF-Lader und gibt ihm die
  Aufträge über seine Schnittstelle (Port 8095; `src/dumpforge.c`, `src/gameconvert.c`); seit 27.12.2026 nutzt die App nur noch
  diese eingebaute Fassung und lädt keine mehr von GitHub. Aus seinem Quelltext (Rust) ist nichts übernommen:
  Es bleibt ein eigenes Programm (die geänderte Kopie ist ein Werk unter derselben Lizenz, GPL-3.0-or-later), das mit der App nur zusammen ausgeliefert wird; der Quelltext der Fassung steht unter der genannten Adresse (GPL-3.0-or-later).
  **Seit dem 14.12.2026 ist eingebettet ein eigener Bau**, seit dem 28.12.2026 von v0.7.3 mit den Trophäen-Einträgen für PS4-Pakete (Zweig `ps4-pkg-trophies-073` von
  <https://github.com/strongt1me/ps5-dump-forge>, ab Tag `v0.7.3`, Commit `b41afc2`; AMPR EMU NG 0.5.4 wie in der Veröffentlichung, GPL-3.0-or-later, Quellarchiv im Zweig unter `vendor/ampr-emu-ng/`; 21 974 896 Bytes, nach `tools/patch_dumpforge.py` SHA-256
  `db17e81402dea14c33e698e3c49119a9f87d715761fef7bc59cc5f5f0833e78f`, zstd-Rahmen 9 461 449 Bytes); sein Quelltext steht in diesem Zweig (GPL-3.0-or-later).
  Vorher v0.7.2 (Zweig `ps4-pkg-trophies-072`, mit zwei Korrekturen des Hauptzweigs zu unsignierten PS4-Programmdateien, die v0.7.3 enthält), v0.7.1 (Zweig `ps4-pkg-trophies-071`), v0.7.0 (Zweig `ps4-pkg-trophies-070`) und v0.6.4 mit der Weiche für PS4-Pakete (Zweig `ps4-pkg-trophies`).
  Herkunft: `third_party/dump_forge/ORIGIN.md`.
- **PatchDL** (Knutwurst, GPL-3.0) – <https://github.com/knutwurst/ps5-patchdl>. Aus 0.3.0 stammen die eigene Namensauflösung
  (`src/upd_dns.c`, aus `patchdl_dns.c`), der HTTPS-Abruf (`src/upd_http.c`) und die Stammzertifikate (`src/upd_ca.h`); der
  Payload-Store benutzt sie. Die Spiel-Updates, für die mehr aus PatchDL portiert war, sind seit dem 29.10.2026 entfernt.
  Einzelheiten: `third_party/patchdl/ORIGIN.md`.
- **exFAT2AMPR** (V-10, „Made by V-10“, GPL-3.0-or-later mit Zusatzbedingungen): Anregung und Wissen für die Liste, die „Automatisch“
  lose lässt, für den Mitschnitt zur Profil-Erzeugung (`src/trace.c`, ein C-Nachbau von `ampr_pack_profile.py`, Gegenprobe mit
  dem Python-Werkzeug) und für die Prüfsummen-Tabelle der Spiel-Plugins; seit 1.104 (gelesen am 18.10.2026) auch für das Beiseitelegen
  doppelter Abbilder (`src/dupimg.c`; in exFAT2AMPR seit 1.95), die Startprüfung gepackter Spiele, das Ablehnen von Verknüpfungen vor dem Packen und die Zeitschätzung je
  LZ4-Stufe (deren Startwerte sind die von exFAT2AMPR). Kein Quelltext von V-10 ist übernommen.
  <https://github.com/exFAT2AMPR/exfat2ampr>.
- **ampr_emu, LZ4-Pakete** (drakmor, GPL-3.0-or-later): Format und Regeln der LZ4-Pakete (AMPRPAK4, AMPRDAT3, AMPRCRC1, die TOML-Profile) sind ein
  C-Nachbau von `tools/ampr_pack.py` und `ampr_pack_format.py` (`src/lz4pack.c`, `src/lz4cfg.c`); gelesen am 12.10.2026 in
  <https://github.com/drakmor/ampr_emu> (`docs/ASSET_PACKS.md`). Gegenprobe in beide Richtungen mit dessen Python-Werkzeug.
- **Getestete LZ4-Profile** (danthespal, GPL-3.0, veröffentlicht mit MkPFS.CSharp): `astrobot.toml`, `ufc6-PPSA23566.toml`,
  `insomniac.toml` und `unity.toml` sind unverändert eingebettet (`third_party/lz4_profiles/`, `gen/lz4prof_blob.c`), übernommen aus
  PS5 LZ4 Compression 1.5.0 samt dessen Liste `index.json` (zwei Anzeigenamen eingedeutscht). Herkunft und Prüfsummen:
  `third_party/lz4_profiles/ORIGIN.md`. <https://github.com/danthespal/MkPFS.CSharp>
- **PS5 LZ4 Compression** 1.4.3–1.5.0 (theghostonline / Husam Osman, GPL-3.0-or-later): Vorbild für die Dateien, die immer lose
  bleiben (PlayGo-Marker, leere Dateien, die Startdateien von Ghost of Yōtei, gefunden von edu-ruiz-), für die Rechte 0777 aller
  geschriebenen Spieldateien (SIGBUS/CE-108255-1, gemeldet von OmgWhatIsThisss), für die Reparatur beim Prüfen der Pakete und für
  die Auswahl eines getesteten Profils nach Titel-ID, Name oder Engine (`src/lz4cfg.c`, `src/lz4pack_read.inc`, `src/amprlib.c`,
  `src/imgjob_lz4.inc`); nachgebaut, kein Quelltext übernommen. <https://github.com/theghostonline/PS5-LZ4-Compression> (seit Oktober 2026 nicht mehr erreichbar; Konto und Projekt wurden gelöscht oder umbenannt)
- **SQLite** 3.54.1 (D. Richard Hipp und Mitarbeiter, gemeinfrei): `src/third_party/sqlite3/` (`sqlite3.c`, `sqlite3.h`, die Gesamtquelle unverändert), gebaut nur
  für den Eintrag eines eingespielten Spielstands in `savedata.db` (`src/savedb.c`: ohne Erweiterungen, ohne WAL, ein Faden). Gelesen wird die Datenbank sonst
  weiter mit dem eigenen Leser `sqlite_ro.c`.
- **Garlic SaveMgr** (earthonion u. a., verglichen von 1.15-beta23 bis v2.0.12; bis zum 21.12.2026 ohne Lizenzangabe, seitdem GPL-3.0, <https://github.com/earthonion/garlic-savemgr>): Vorbild und Wissen für das Übertragen von
  Spielständen, **kein Quelltext ist übernommen**: wie die Konsole ein Spielstand-Abbild einhängt (`libSceFsInternalForVsh`, Schlüssel über `/dev/pfsmgr`), wie ein neues
  angelegt wird (`sceFsUfsAllocateSaveData`, `sceFsCreatePprPfsSaveDataImage`), welche Felder im `param.sfo` den Besitzer tragen, der Aufbau der Zeile in `savedata.db` und
  das Format der Beschreibung `chives.json` (so dass ZIP-Dateien beider Werkzeuge in beide Richtungen taugen). Die ZIP-Dateien, der Leser und Schreiber, die Prüfung,
  der Ablauf und die Sicherungen davor sind eigener Code (`savezip.c`, `savesfo.c`, `chives.c`, `savemnt.c`, `savexport.c`, `saveimport.c`, `savedb.c`).
  Aus dem Vergleich mit v2.0.12 (28.12.2026) stammen als Regeln: `chives.json` höchstens 8 KiB groß, die Namen, die neben den Dateien eines Spielstands
  liegen können und nie hineingehören (`PS5IMAGE`, `PS5KEY`, `PS5PARAM`, `PS5PARAM_SIZE`, `chives.dat`), und die Rechte einer Datei, zu der die ZIP-Datei
  nichts sagt (für alle offen; Besitzer 0 für `sce_sys` und `memory.dat`, sonst 1).
- **LZ4** 1.12.0 (Yann Collet, BSD-2-Clause): `src/third_party/lz4/` (`lz4.c`, `lz4hc.c`), unverändert (seit 25.12.2026; vorher 1.11.1, 1.11.0 und 1.10.0). Die
  APR-EMU entpackt mit ihrer eigenen Fassung (1.10.0); das Blockformat ist gleich, `test/lz4cross` prüft beide Richtungen. Lizenztext:
  `src/third_party/lz4/LICENSE`.
- **zstd** 1.6.0 (Meta Platforms / Yann Collet, BSD-3-Clause, auch GPLv2 möglich; hier unter der BSD-Lizenz): `src/third_party/zstd/`
  (Kompressor und Dekompressor der Bibliothek ohne Mehrfädigkeit und ohne Assembler-Entpacker, unverändert), für die zstd-Pakete
  (`src/zstdpack.c`). Lizenztext: `src/third_party/zstd/LICENSE`. Herkunft: <https://github.com/facebook/zstd>, Archiv-Prüfsumme in
  `src/third_party/zstd/README.PS5TM`.
- **zstd-Pakete von AMPR EMU NG** (quer3q, GPL-3.0-or-later): Aufbau von `ampr_zstd.index` (AMPRZPK1) und `ampr_zstd-NNN.pak` (AMPRZDT1) nach
  `docs/zstd-format.md` von ampr-emu-ng und `docs/zstd.md` von ps5-dump-forge (Fassung 0.5.3, gelesen am 06.11.2026); nachgebaut
  in C (`src/zstdpack.c`), kein Quelltext übernommen. <https://github.com/quer3q/ampr-emu-ng>, <https://github.com/quer3q/ps5-dump-forge>
- **Fake-Signieren unsignierter Programmdateien** (quer3q, ps5-dump-forge 0.5.4, GPL-3.0-or-later, `crates/ps5-dump-forge-core/src/fself.rs`, gelesen am
  07.11.2026; und `tools/make_fself.py` von ampr-emu-ng, GPL-3.0-or-later, nur zum Vergleich in den Tests, nicht im Projekt): Aufbau der FSELF-Datei und
  Erkennung der Programmdateien; nachgebaut in C (`src/fsign.c`), kein Quelltext übernommen.
  <https://github.com/quer3q/ps5-dump-forge>, <https://github.com/quer3q/ampr-emu-ng>
- **PS5 Dump & Image Converter** (eigenes Projekt des Autors, Modul `shadowmount_generation.py` und der
  fakelib-Manager): Vorbild für die Ablage der APR-EMU-Datei (`fakelib` statt `fakelib2`, Sicherung der
  Spieldatei als `.orig`, Erkennung eines früheren Emulators an `[AMPR_EMU]`) und für die Suchreihenfolge von
  ShadowMountPlus 1.7beta7 (Backport-Ordner vor Spiel, auch mit Namenszusatz).
- **ShadowMountPlus** (drakmor, GPL-3.0): Seine Web-Schnittstelle liefert Format
  und Speicherort der Spiele und übernimmt Verschieben und Entpacken
  (`src/smp.c`, `src/gamemove.c`); seine README nennt die Parameter für
  `.ffpkg`-Abbilder (`src/conv_ufs2.c`). Abgeglichen bis 1.7beta13 (22.12.2026: dort nur ShellCore-Tabellen für Firmware 14.00 bis 14.42 und Entwicklerkonsolen, Übersetzungen und eine neu gegliederte Readme; Schnittstelle, `config.ini` und Pfadregeln unverändert gegenüber 1.7beta12) (Auftragsstatus
  `operation=install`, Backport-Ordner `/data/homebrew/backports`; seit 1.7beta10 Aus- und Einhängen einzelner Spiele und
  Auswerfen von USB-Laufwerken, `src/smpremount.c`, `src/usbeject.c`; seit 1.7beta12 die `config.ini` mit Abschnitten,
  `src/smpcfg.c`; das Auswerfen ohne ShadowMountPlus ist aus seinem Quelltext portiert, siehe oben). <https://github.com/drakmor/ShadowMountPlus>
- **exFAT Image Builder** (kerrdec97): zeigt, mit welchen UFS2Tool-Parametern ein
  `.ffpkg` für ShadowMountPlus gebaut wird (`-b 65536 -f 65536 -m 0 -S 512 -i 262144`);
  nur Wissen, nichts davon übernommen (`src/conv_ufs2.c`).
  <https://github.com/kerrdec97/ps5-exfat-builder>
- **ps5-unified-autoloader** (itsPLK): der Weg, den Browser der Konsole über
  `sceShellUIUtilLaunchByUri("pshomeui:navigateToHome…")` zu schließen
  (`src/library.c`). <https://github.com/itsPLK/ps5-unified-autoloader>
- **ps5-payload-dev/websrv** (John Törnblom): der Startweg über
  `sceSystemServiceLaunchApp` (`src/library.c`).
  <https://github.com/ps5-payload-dev/websrv>
- **Payload Manager** (itsPLK, GPL-3.0, Projekt `ps5-payload-manager`): die Regel, welche Prozesse als Payload gelten
  und beendet werden dürfen (`src/procmgr.c`), und das Vorbild für den Aufbau der
  Seite „Payloads“; seit 19.10.2026 (Fassung 0.6.3) auch für „Payloads herunterladen“
  (`src/paystore.c`, eigener Code): die Adresse der Liste, ihr Format, die Regeln für
  Versionsvergleich, Kennung und Prüfsumme. Jede Veröffentlichung legt eine `payload-manager.json` in diesem Format bei
  (`tools/make_payload_json.py`). <https://github.com/itsPLK/ps5-payload-manager>
- **ps5-payloads-mirror** (itsPLK): die Liste `payloads_v2.json`, die „Payloads
  herunterladen“ zur Laufzeit von <https://itsplk.github.io/ps5-payloads-mirror/> lädt,
  samt den dort gespiegelten Dateien. Nichts davon ist Teil der App; die Payloads gehören
  ihren jeweiligen Autoren und stehen unter deren Lizenzen.
- **Wurzelzertifikate für GitHub** (ISRG Root X1/X2, USERTrust ECC/RSA; öffentlich, aus
  dem CA-Paket von Debian): `src/upd_ca.h`, Satz `UPD_WEB_*`, erzeugt von `tools/mk_upd_ta.py`.
- **BFpilot** 0.5.2 (ItsBlurf und Mitwirkende, MIT): Vorbild für das Vollbild im Browser der Konsole (`src/webfull.c`) – wie die Skripte
  des Menüs im Speicher gefunden werden und die Muster für Breite, Höhe und Höchstmaße einer Karte; der Code ist neu geschrieben, die Muster
  stammen von dort. Die Quadrat-Taste, die in derselben Seite umschaltet, und das Zurückstellen nach dem Öffnen sind eigene Arbeit.
  Außerdem Vorbild für Lesezeichen bei den Orten, „Pfad eingeben“, „Neue Textdatei“, die Bildansicht mit Zoom und Drehen, das
  Herunterladen einer Auswahl, „Ergebnisse“, „Größte Dateien“, das Öffnen von Payloads, Paketen und NTFS-Abbildern und das
  Entpacken von Archiven im Dateimanager (20. und 21.12.2026; nur die Funktionen, der Code ist neu geschrieben).
  <https://github.com/ItsBlurf/BFpilot>. Die Idee eines Browsers im Vollbild stammt von owendswang
  (<https://github.com/owendswang/ps5-web-browser-fullscreen>). Lizenztext von BFpilot:

  ```text
  MIT License

  Copyright (c) 2024 ItsBlurf / BFpilot contributors

  Permission is hereby granted, free of charge, to any person obtaining a copy
  of this software and associated documentation files (the "Software"), to deal
  in the Software without restriction, including without limitation the rights
  to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
  copies of the Software, and to permit persons to whom the Software is
  furnished to do so, subject to the following conditions:

  The above copyright notice and this permission notice shall be included in all
  copies or substantial portions of the Software.

  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
  IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
  FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
  AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
  LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
  OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
  SOFTWARE.
  ```

- **ps-game-state-lib** (StonedModder, MIT): die Muster im Kernelprotokoll, an
  denen sich das laufende Spiel erkennen lässt (`src/gamestate.c`). Der Code ist
  eigen; es wurden nur diese Muster übernommen.
  <https://github.com/StonedModder/ps-game-state-lib>
- **ps5-hwinfo** (drakmor, GPL-3.0): Fakten, keine Zeilen Code — Reihenfolge der
  Stromschienen, Bedeutung der Leerlauf-Schiene des Prozessors und die Art, die
  Taktwerte zu lesen (`src/telemetry.c`, `src/platform.c`).
  <https://github.com/drakmor/ps5-hwinfo>
- **etaHEN** und **onionHEN** (aydencharles, GPL-3.0): Wissen über Systemaufrufe,
  Messwerte und die Abfrage der Bildrate über `/dev/dce`, nachgelesen in deren
  Quelltext und Dokumentation (`src/platform.c`, `src/sysinfo.c`,
  `src/clocks.c`, `src/telemetry.c`, `src/chanlog.c`, `src/dualsense.c`).
  <https://github.com/etaHEN/etaHEN>, <https://github.com/aydencharles/onionHEN>
- **PS5 Game Compressor** (Juma Sayeh, getestet von Osama Abualia, Version 1.1.1;
  der Quelltext trägt keine Lizenz, deshalb ist **nichts davon übernommen**):
  Ideen, die hier neu geschrieben sind — die Prüfung des SDK auf die
  Firmware-13.60-Unterstützung beim Bau (`tools/check_sdk_firmware.py`), das
  vollständige Zurücklesen und Prüfen von Sicherungen mit Prüfsummen
  (`src/checkfile.c`, `src/gamecopy.c`, `src/gameconvert.c`,
  `src/conv_pfs.c`), das Zurücksetzen der Ruhemodus-Uhr bei langen Vorgängen
  (`src/powerguard.c`; die Aufrufe selbst stammen aus dem SDK und wurden vorher
  mit einem Testprogramm an der Konsole geprüft), gleichzeitiges Lesen und
  Schreiben nur zwischen verschiedenen Laufwerken (`src/iopolicy.c`), Nullen
  statt Dateilöcher im Container und die 5-%-Regel für komprimierte Blöcke
  (`src/conv_pfs.c`).
- **Elf Arsenal**: die Form der Aufrufe zur Kachel-Installation (Aufbau der
  Parameter von `sceAppInstUtilAppInstallPkg`), `src/tile.c`.
- **BackPork** (BestPig, GPL-3.0): das Prinzip der Ersatzbibliotheken, das die
  Spieleseite nur erkennt und anzeigt (`src/library.c`).
  <https://github.com/BestPig/BackPork>
- **Linux, Treiber `hid-playstation`** (GPL-2.0): Dokumentation des Statusbytes
  des DualSense für den Akkustand (`src/dualsense.c`).

## Zur Laufzeit gebraucht, nicht enthalten

- **elfldr** (ps5-payload-dev): der Payload-Lader auf Port 9021, über den das
  Programm und auch die Seite „Payloads“ Dateien starten.
  <https://github.com/ps5-payload-dev/elfldr>
- **kstuff**: Voraussetzung für den Zugriff auf den Lüfter-Controller.
- **ShadowMountPlus**: optional, siehe oben.
