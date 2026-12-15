# Dump Forge

**Version:** v0.6.4 (12.12.2026; davor v0.6.3 vom 09.12.2026, v0.6.2 vom 05.12.2026, v0.6.1 vom 29.11.2026)
**Autor:** quer3q
**Quelle:** https://github.com/quer3q/ps5-dump-forge (Tag `v0.6.4`, Commit `fa201d26d61104e0b26b0905adb28e35d91269d1`)
**Lizenz:** GPL-3.0-or-later (Lizenztext im Quellprojekt)

> **Seit 14.12.2026 ein eigener Bau, nicht die Veröffentlichung** (Abschnitt „Eigener Bau: PS4-Pakete mit Trophäen“ unten): v0.6.4 plus die PS4-Weiche
> (Zweig `ps4-pkg-trophies` von strongt1me/ps5-dump-forge, ab Tag `v0.6.4`, Stand Commit `d705f2b`). Eingebettet ist `ps5-dump-forge-0.6.4-ps5.elf` aus diesem Bau, 21 155 016 Bytes,
> SHA-256 des Baus `332c2c5a66db62b9958af149c0906134211d224d95315f881cb04061b3b41728`, nach `tools/patch_dumpforge.py` `f6a36a6f891075e75070235274fd49a3ede2f0911c7e97ee2230ae695a6bcb7d`
> (steht in der `.sha256`), zstd-Rahmen 9 093 073 Bytes (neu gebaut 15.12.2026 nach der Prüfrunde: PS4-Erkennung zuerst über `param.json`, Vorprüfung der Ausgabe, Trophäen-Dateien in jeder Schreibweise, Ablehnungstext für Updates). Die Angaben zur Veröffentlichung darunter gelten für deren Datei. **`tools/pack-dumpforge.sh` nicht laufen lassen,
> solange keine Veröffentlichung die Weiche enthält:** es lädt die offizielle Datei und ersetzt den Bau, das Format „PS4-PKG (mit Trophäen)“ ginge dann nicht mehr.
**Datei:** `ps5-dump-forge-0.6.4-ps5.elf` (PS5-ELF, 20 581 568 Bytes), aus der Veröffentlichung, **in seinen Texten geändert: der Name des Konsolenherstellers
steht nicht mehr darin** (seit 03.12.2026, siehe „Änderung an der Kopie“ unten; gleiche Länge, jede andere Stelle bleibt, `tools/patch_dumpforge.py`). Seit dem 21.11.2026 **in der App eingebettet**, als zstd-Rahmen
`ps5-dump-forge-0.6.4-ps5.elf.zst` (Stufe 19, 8 839 126 Bytes, mit der Größe im Rahmenkopf und der XXH64-Prüfsumme des Rahmens) in diesem Ordner; die ELF selbst liegt nicht im Quellbaum.
**SHA-256:** der **geänderten** entpackten ELF `028f5f9a5a4ddda02cbdbb3c823b14a3f8b0c702a81575249fe3f1f9c0e08c68` (steht in `ps5-dump-forge-0.6.4-ps5.elf.sha256`; die App vergleicht das entpackte Programm und
Dateien in ihren Ordnern damit); die der **Veröffentlichung** (`SHA256SUMS`, festgelegt in `tools/fetch-dumpforge.sh`, Eingabe von `tools/pack-dumpforge.sh`): `033ae5e174f536ca416ab74c3bd0142d80bcc275fe9f128eaaf5c0a166795883`

## Verwendung

Dump Forge ist ein eigenes Programm (Rust), das unter anderem ein **Debug-FPKG** (`.pkg`) aus einem PS5-Spielordner oder einem Abbild
schreibt (Kompressionsstufen `fast`, `balanced`, `smallest`, `stored`). Die App benutzt es als Motor des Konvertierformats „FPKG
(Debug-.pkg)“ (Browser-App und Vollbild-App):

- **In der App eingebettet (seit 21.11.2026, Wunsch des Users: wer nur die ELF benutzt, soll nichts laden müssen):** `tools/pack-dumpforge.sh` lädt die Datei über
  `tools/fetch-dumpforge.sh` (feste SHA-256), packt sie mit `zstd -19` (0.6.4 und 0.6.3: 19,6 MiB auf 8,4 MiB; 0.6.2: 18,5 MiB auf 8,4 MiB; 0.6.1: 18,1 MiB auf 8,2 MiB; zlib hätte bei 0.5.6 10,2 statt 8,0 MiB ergeben) und prüft den Rahmen durch Entpacken gegen die SHA-256;
  `tools/gen_zstd_blob.py` legt den Rahmen unverändert in `gen/dumpforge_blob.c` (`Makefile`, `DF_ZST`), die ELF der App wächst um rund 8 MiB. Die App entpackt ihn bei
  jedem Auftrag im Speicher (`ZSTD_decompress`), vergleicht Größe, ELF-Kennung und SHA-256 und sendet die Datei von dort an den ELF-Lader (`src/dumpforge.c`, `unpack_built_in`);
  auf die Konsole wird nichts geschrieben. Die Kacheln tragen keine eigene Kopie mehr (`tools/make_starter.sh`); ihr Ordner `dumpforge/` wird nur noch gelesen, falls ein älterer
  Bau ihn gefüllt hat.
- **Eine neuere Fassung hat Vorrang:** „Neue Fassung von GitHub laden“ (Browser, im Konvertieren-Fenster; vorher „Dump Forge laden“, das mit dem Einbau nicht mehr erschien; `POST /api/v1/dumpforge {"action":"fetch"}`) holt die neueste Veröffentlichung nur auf Knopfdruck von GitHub (HTTPS, die
  Prüfsumme wird mit `SHA256SUMS` der Veröffentlichung verglichen) nach `/data/PS5-Cooling-Center/dumpforge/`; wer sie selbst laden will, legt `ps5-dump-forge-<Version>-ps5.elf` in diesen
  Ordner. Es zählt die höchste Version aus der eingebauten Datei, dem Ordner der App und den Ordnern der Kacheln; bei gleicher Version geht eine Datei im Ordner der App vor der eingebauten,
  eine Datei ohne Version im Namen ist älter als die eingebaute. `GET /api/v1/dumpforge` nennt die Quelle (`source`: `built_in` oder `folder`).
- Für einen Auftrag sendet die App die ELF an den lokalen ELF-Lader (127.0.0.1:9021), schickt `POST /api/start_job` an Dump Forge
  (Port 8095), fragt `GET /api/jobs` nach Fortschritt und Stufen (scan, preflight, check, plan, compress, write, verify, finalize),
  bricht mit `POST /api/cancel_job` ab und beendet das Programm danach mit `POST /api/quit` (`src/dumpforge.c`, `src/gameconvert.c`).
- Dump Forge legt bei jedem Start eine Kachel `PDFG00001` an (`crates/ps5-dump-forge-server/src/tile.rs`). Die App will keine: Vor dem Start legt sie
  `/user/app/PDFG00001` als leere Datei an, die Dump Forge in Ruhe lässt („is not a folder“); eine früher angelegte Kachel entfernt sie mit der Deinstallation
  der Konsole und löscht die Besitzer-Datei `/data/dumpforge/tile-PDFG00001.owner` (`src/tilekeep.c`).
- Seit 0.5.6 (16.11.2026, Vergleich `v0.5.5...v0.5.6`): bringt ampr-emu-ng v0.4.1 mit (vorher v0.3.4), behält beim Umwandeln eines `.pkg` die nur im Container verschlüsselt liegenden `nptitle.dat` und `npbind.dat` (Trophäen meldeten sich bei einem kleinen Teil der Pakete nicht an), schreibt Packs mit mehr als 32 Teilen auf eine gekoppelte PS5 (beide Seiten brauchen 0.5.6) und zeigt unter Linux jede eingehängte Platte als Wurzel. Die Schnittstelle, die die App benutzt (`/api/start_job`, `/api/jobs`, `/api/cancel_job`, `/api/quit`), hat sich im Vergleich nicht geändert.
- Seit 0.5.7 (22.11.2026, Vergleich `v0.5.6...v0.5.7`): liest ein `ampr_emu.index`, dessen Slot-Tabelle an einer 8-Byte-Grenze beginnt (vorher nur an einer 16-Byte-Grenze; der eigene Index mancher Pakete, etwa Crisis Core, galt als beschädigt und wurde beim Umwandeln neu geschrieben, jetzt bleibt er, wenn er genau die Dateien der Ausgabe nennt), nennt im Auftragsprotokoll den Grund eines beschädigten Index, liest ein `.ffpfsc`-Abbild, dessen Datei am letzten Datenbyte endet statt am Ende des letzten 64-KiB-Blocks, und bringt in der Kommandozeile den Befehl `edit` sowie eine statische arm64-Fassung mit. Die Schnittstelle, die die App benutzt, die Stufen, die Kraken-Stufen und die Namensgrenze haben sich im Vergleich nicht geändert; die mitgebrachte ampr-emu-ng bleibt v0.4.1. Die App selbst musste nichts nachziehen: ihr eigener AMPR-Index (`src/amprindex.c`) liegt an einer 16-Byte-Grenze, `src/fsign.c` prüft die Lage der Slot-Tabelle nicht, und die eigenen PFS-Abbilder (`src/conv_pfs.c`) enden immer am Blockende.
- Seit 0.6.0 (26.11.2026, Vergleich `v0.5.7...v0.6.0`, 300 Dateien): neue Oberfläche auf seiner eigenen Seite (Seitenleiste; „Build“ vereint Konvertieren und Packen, mit einer Schätzung der Größe aus einer Stichprobe des Spiels; Warteschlange mit einem Balken je Stufe, Tempo und Restzeit; Übertragen mit zwei Fenstern; Lesezeichen; Dateien auf einem gespeicherten SMB-, FTP- oder NFS-Server löschen, umbenennen, verschieben), „Metadaten online wiederherstellen“ (holt `sce_sys` eines Spiels vom offiziellen Update-Server, geprüft gegen dessen Zertifikat und die SHA-256 des Pakets; die App benutzt es nicht), jede Veröffentlichung als einzelne Datei je System (die PS5-Datei heißt weiter `ps5-dump-forge-<Version>-ps5.elf`, `SHA256SUMS` wie bisher: „Neue Fassung von GitHub laden“ der App geht unverändert). Behoben: Pakete ab etwa 400 GB (#72; bis etwa 1,4 TB), ein in zstd- oder LZ4-Packs gepacktes Spiel wird für ein FPKG von selbst ausgepackt (#73; die App verlangt das Auspacken weiter ausdrücklich, das wird weiter angenommen), „Can't reach Dump Forge“ bei großen Ordnern (#74), langsames Lesen einer `.pkg` von einer Festplatte (#71, etwa 7-mal weniger Lesezugriffe; Dank im Projekt an strongt1me für die Eingrenzung in #71 und #74). Was die App betrifft:
  - **Die Laufzeit ampr_emu ist nicht mehr dabei.** Dump Forge bringt nur noch ampr-emu-ng mit, jetzt **v0.5.1** (vorher v0.4.1), und lehnt `lz4_runtime: "ampr_emu"` beim Packen in seiner Vorprüfung ab („LZ4 packs get the ampr-emu-ng runtime (ng): ampr_emu is no longer bundled“, `crates/ps5-dump-forge-core/src/lz4.rs`). Die App bietet die Wahl „Laufzeit im Spiel“ (AMPR EMU NG / APR-EMU Original) deshalb in beiden Oberflächen nicht mehr an, schickt immer `ng` und weist `"pack_runtime":"ampr_emu"` selbst mit einem Satz ab (`src/cvpack.c`, `src/dumpforge.c`; eine alte Seite oder ein alter Eintrag der Warteschlange erfährt so den Grund).
  - **In eine `.pkg` kommt keine AMPR-Laufzeit mehr:** `fakelib/libSceAmpr.sprx` wird beim FPKG immer weggelassen („a .pkg carries no AMPR runtime, the console's loader provides it“); bis 0.5.7 blieb sie drin. Kraken Mount gibt einem `.pkg`-Spiel ohnehin immer ampr-emu-ng.
  - **Neues Feld `replace_ampr_emu`** (Vorgabe wahr): Bei einer Umwandlung ohne Packen in ein Abbild ersetzt Dump Forge eine ampr_emu-Fassung des Spiels durch ampr-emu-ng. Die Aufträge der App berührt das nicht (FPKG: Laufzeit weggelassen; Abbild mit Packs: immer ampr-emu-ng), sie schickt das Feld nicht.
  - **Fortschritt je Stufe:** `progress` in `GET /api/jobs` trägt neben den Zahlen des ganzen Auftrags (`done`, `total`, unverändert) jetzt `stage_done`, `stage_total`, `bytes_per_s` und `stage_started_ms` (`jobs.rs`, `Ctx::progress`), und der Messlauf von zstd zählt jede Datei einmal statt zweimal. Die App nimmt `stage_done`/`stage_total` für die Balken „Vermessen“ und „Schreiben“ eines Abbilds mit Packs (vorher Schätzungen aus den Auftragszahlen, `src/fpkgprogress.h`: `ps5tm_fpkgprog_stage`; ohne die Felder gelten die Schätzungen weiter); das FPKG rechnet weiter mit den Auftragszahlen, deren Aufbau gleich geblieben ist (`package.rs`).
  - **Unverändert** (im Quelltext verglichen): die Routen (`/api/session`, `/api/start_job`, `/api/jobs`, `/api/cancel_job`, `/api/quit` mit `if_idle`), die Felder der Auftragsliste, die Stufen (scan, preflight, check, plan, compress, write, measure, verify, finalize), die Kraken-Stufen, die Namensgrenze von 63 Bytes, die Kachel `PDFG00001` samt Besitzer-Datei, das Format der zstd-Pakete (`docs/zstd.md` byte-gleich, im Schreiber nur Kommentare und die Zählung) und das Fake-Signieren (`fself.rs`, `sdk.rs`: nur Kommentare; `src/fsign.c` bleibt).
- Seit 0.6.1 (29.11.2026, Vergleich `v0.6.0...v0.6.1`, 56 Dateien): **DLC-Pakete** (#83: beim Ziel FPKG auf Wunsch je DLC aus `dlc_emu.ini` ein eigenes `.pkg`; neues Feld `dlc` in `start_job`, eine Liste von Content-IDs, Vorgabe leer), **installierte Spiele als Quelle** (#78: `/user/app` erscheint auf seiner eigenen Seite nur lesend, Ziel dann `/data/homebrew`; geschrieben wird dort nie, auch das Bereitstellen neben einem installierten Spiel lehnt es ab), `.ffpfsc` anderer Werkzeuge (#79: PFS-Inodes mit -1 in unbenutzten Plätzen, etwa vom GameCompressor) werden gelesen, Protokollzeilen zur AMPR-Laufzeit heißen bei ungepackten Spielen `AMPR:` statt `LZ4:`. Was die App betrifft: nichts. Sie schickt das Feld `dlc` nicht (dann entsteht wie bisher das Paket des Spiels); die Routen, die Felder der Auftragsliste, die Stufen, die Kraken-Stufen, die Namensgrenze von 63 Bytes und `progress` (`done`/`total`, `stage_done`/`stage_total`) sind im Quelltext unverändert; das Format der zstd-Pakete (`docs/zstd.md`) und das Fake-Signieren (`fself.rs`, `sdk.rs`) sind nicht berührt. Der eigene Leser der App (`src/imgread.c`) liest von einem `.ffpfsc` nur das erste Inode und prüft die Plätze, um die es in #79 geht, nicht. Die mitgebrachte ampr-emu-ng bleibt v0.5.1.
- Seit 0.6.4 (12.12.2026, Vergleich `v0.6.3...v0.6.4`): Metadaten aus einer Datei oder Adresse wiederherstellen (#88, #100), Standard-Ausgabeordner (#106), Spiele mit vielen leeren Dateien
  bauen wieder ein `.pkg` (#105, Patch 0029), `versionFileUri` bleibt im Paket (#113, Patch 0031), größere Metadaten-Stücke (256 MiB, #103), Warnungen sagen „not met“ (#110). Für die App wichtig:
  **(1)** Das PS5-Programm nennt seinen Prozess jetzt selbst `ps5-dump-forge.elf` (`ps5/entry.c`, `thr_set_name`); die App gibt ihm deshalb ab 0.6.4 keinen Namen mehr in der Payload-Liste
  (`src/dumpforge.c`, wie bei Kraken Mount ab 0.4.5: ein Namensauftrag nähme sonst das nächste neue „payload.elf“). **(2)** Eine ausführbare `.bin` direkt im Spielordner (Uncharted
  `tllr-boot.bin`, Kennung ELF/PS4-SELF/PS5-SELF) kommt nie mehr in zstd- oder LZ4-Packs (#103, Fix von strongt1me in #107, `fself.rs root_launcher`); die eigenen Packer der App
  folgen dem (`lzc_root_launcher` in `src/lz4cfg.c`, `src/zstdpack.c`, `src/lz4pack_write.inc`, `src/lz4pack_read.inc`). **(3)** Die mitgebrachte ampr-emu-ng bleibt v0.5.1; die App setzt
  danach ihre neueste (zurzeit 0.5.3) mit dem Bearbeitungsauftrag von Dump Forge ins fertige Abbild (`cv_ng_upgrade` in `src/gameconvert.c`, `ps5tm_dumpforge_job_start_put`; Dump Forge
  lässt eine gleich alte oder neuere NG stehen). Schnittstelle (`/api/start_job`, `/api/jobs`, `/api/cancel_job`, `/api/quit`), Stufen, Kraken-Stufen, Namensgrenze und `progress` unverändert.
- Seit 19.11.2026 schickt die App auch Aufträge, die ein Abbild mit gepacktem Spiel schreiben: `format` `exfat` oder `ffpkg` mit `lz4: "pack"` (`lz4_level` 0 oder 3 bis 12, `lz4_runtime` `ng`; `ampr_emu` nur bis Dump Forge 0.5.7) oder `zstd_pack: true` (`zstd_level` 1 bis 22), ohne `kraken_level`; Dump Forge misst und schreibt im Strom, ohne Zwischenordner (Stufen scan, preflight, measure, write, verify, finalize). Das verlangt Dump Forge 0.5.6 oder neuer (`src/dumpforge.c`, `ps5tm_dumpforge_lacks_image_pack`; `src/gameconvert.c`).
- Das Programm ist bis auf die oben genannten Texte unverändert; aus seinem Quelltext ist nichts in diese App übernommen.

## Eigener Bau: PS4-Pakete mit Trophäen (14.12.2026)

Ein PS4-Spiel aus einem Dump-Ordner oder Abbild meldet bei jedem Start „Trophy registration failed“ (0x80551618): Die Konsole meldet die Trophäen eines
PS4-Spiels nur aus den Container-Einträgen `trophy/trophyNN.trp` eines Pakets an. Dump Forge v0.6.4 verlangte für `format` `pkg` eine `param.json` (PS5) und
rief den mitgebrachten PS4-Schreiber von ps5upload nie auf; dieser hatte in der vendorten Fassung (13.1.18) die Trophäen-Einträge noch nicht.

- Änderungen (Zweig `ps4-pkg-trophies`, für einen PR an quer3q/ps5-dump-forge gedacht): `crates/ps5-dump-forge-core/src/ps4_package.rs` (neu; ein Auftrag `pkg`
  mit einem PS4-Spiel als Quelle, erkannt an der Titel-ID der `sce_sys/param.json` und ohne eine solche an `sce_sys/param.sfo` mit einer CUSA-Content-ID (Prüfrunde
  15.12.2026: ein PS5-Spiel mit veralteter `param.sfo` bleibt ein PS5-Paket), geht an `ps4_pkg_write`, Stufen scan, preflight (auch die Ausgabe: schon da, Endung,
  im Quellordner), write, verify, finalize, jede Datei zurückgelesen), die Weiche in `convert.rs`, `dlc::sfo_content_id`, das Feld `"ps4_pkg": true` in `GET /api/session`, Vendor-Patch
  `vendor/patches/0032-ps4-trophy-entries.patch` (der PS4-Schreiber mit den Trophäen-Einträgen 0x1400 ff. wie in ps5upload 13.1.38, `ps4_trophy.rs` mit
  dessen Tests) und `0033-ps4-trophy-case.patch` (15.12.2026: Trophäen-Dateien in jeder Schreibweise werden zum Eintrag, ein Update wird ohne
  den Rat zum Zusammenführen abgelehnt), README.
- Bau: WSL (Ubuntu-26.04) statt Docker, mit der Umgebung des Docker-Abbilds: PS5-Payload-SDK v0.43, Rust 1.100.0 mit `rust-src` und dem Patch aus
  `ps5/prepare-rust-std.py`, LLVM 19 vorn im Pfad, `ps5/build.sh --inside` mit Pfaden statt `/work` (Linker-Hülle), zweistufig (Selbstkopie), Weboberfläche
  mit `npm ci` + `npm run build:http`.
- Geprüft: Host-Tests (core 2 neue, ps5upload-fpkg 191); `ps5-dump-forge convert <PS4-Abbild> --to pkg` am PC ergab ein Paket, das **byte-gleich** mit dem
  Paket aus ps5upload 13.1.38 (`ps4_pkg_build`) ist, das an der Slim die Trophäen anmeldete (14.12.2026, Kraken Mount 0.5.1).
- Rückweg: Sobald eine Veröffentlichung die Weiche enthält, wieder die offizielle Datei mit `tools/pack-dumpforge.sh` einbetten und diesen Abschnitt streichen.

## Änderung an der Kopie (03.12.2026)

Wunsch des Users: In der App steht der Name des Konsolenherstellers in keinem Text. Dump Forge 0.6.1 nennt ihn in seinen Texten zu „Metadaten online wiederherstellen“ (die Metadaten eines
Spiels kommen vom offiziellen Update-Server), und zwar in der Weboberfläche (11 Sprachen) und in Hilfe und Meldungen der Kommandozeile; die Weboberfläche erreicht man nur über
127.0.0.1:8095 während eines Auftrags, die App benutzt die Funktion nicht. `tools/patch_dumpforge.py` ändert nur diese Stellen, die Datei behält ihre Länge und keine Stelle rückt:

- **Wörterbücher der Weboberfläche:** 11 gzip-Ströme (eine je Sprache; auf sie zeigt die Tabelle des Programms). Jeder Strom wird entpackt, die Wendung durch „offiziell“ in der Sprache ersetzt
  (deutsch: Genitiv des Namens + „Update-Server“ → „vom offiziellen Update-Server“), mit zopfli neu gepackt und mit dem Feld FNAME des gzip-Kopfs (RFC 1952, ein Name beliebiger Länge, von jedem Leser überlesen)
  auf genau die alte Länge aufgefüllt.
- **Die gepackte Selbstkopie:** Das Programm trägt eine Kopie von sich (ein zstd-Rahmen bei Offset 13 673 253: Stufe 22, 4 787 249 Bytes, entpackt 14 175 424 Bytes). Es schreibt sie nach
  `/data/dumpforge/ps5-dump-forge.elf` für seine Kachel auf dem Startbildschirm (die die App nie anlegt). Sie hat dieselben Wörterbücher und Texte; `tools/patch_dumpforge.py` entpackt sie, ändert sie wie das Programm,
  packt sie mit zstd Stufe 22 neu (derselbe Aufruf ergibt für den alten Inhalt genau die alte Länge) und füllt das kürzere Ergebnis (12 109 Bytes weniger) mit einem überspringbaren zstd-Rahmen auf die alte Länge auf,
  den jeder Entpacker überspringt. Vor dem Rahmen steht eine Kopfzeile (`PDFGSELF`, entpackte Größe, gepackte Größe, 32 Bytes SHA-256 der entpackten Kopie); Dump Forge vergleicht die entpackte Kopie mit dieser Summe,
  darum trägt der Patch die Summe der geänderten Kopie ein (die Größen bleiben). **Warum nicht in Ruhe lassen:** Die Wörterbücher stehen im Rahmen als rohe Blöcke (zstd kopiert, was es nicht verkleinern kann), mit einem 3-Byte-Kopf alle 128 KB dazwischen; die gzip-Ströme
  darin sehen darum wie eine zweite, „beschädigte“ Kopie der Wörterbücher aus (Prüfsumme falsch, nichts zeigt darauf). Die erste Fassung des Werkzeugs hielt sie dafür und ersetzte sie an Ort und Stelle; das zerstörte
  den Rahmen: Dump Forge meldete beim ersten Start an der Slim `self copy …: failed: decompressing: Destination buffer is too small` (03.12.2026; der Auftrag selbst lief). Behoben im Werkzeug. Mit dem reparierten Rahmen, aber noch der alten Summe, meldete der zweite Start `self copy …: failed: SHA-256 mismatch`; auch das ist behoben (Summe erneuert, `--check` prüft sie).
- **Kommandozeile (10 Stellen, ab 0.6.2 12):** Hilfetext und Meldungen sind Rust-Textstücke fester Länge; jedes wird durch einen gleich langen Text ersetzt (der Name mit Genitiv → „online“ und Ähnliches).
- **Neu mit 0.6.2 (05.12.2026):** Die Werkbank „Restore metadata“ (Vergleich der `sce_sys`-Dateien eines Spiels mit den offiziellen) und der Hinweis zur Stufe „Smallest“ nennen den
  Namen in allen 11 Sprachen, je rund zehnmal; die Regeln in `tools/patch_dumpforge.py` ersetzen ihn durch „offiziell“ in der Sprache. Dazu zwei Namen im Code: der Schlüssel `onSony`
  eines Wörterbucheintrags und das Feld `sony` einer Metadaten-Datei im JSON, das das Programm an seine Seite schickt. Beide werden überall gleich umbenannt (`onSrvr`, `srvr`): in
  jedem gzip-Strom (Seite und Wörterbücher) und das Feld auch im Programm, ein gleich langes Textstück der Serde-Feldnamen (`\0sony\0` → `\0srvr\0`), damit Seite und Programm
  weiter zusammenpassen. Die Selbstkopie liegt bei 0.6.2 bei Offset 13 986 313.
- **0.6.3 (09.12.2026):** keine neue Wendung; die vorhandenen Regeln fanden 12 Wörterbücher und 13 Textstücke, `--check` findet außer dem Zertifikat keine Stelle. Die Selbstkopie liegt bei Offset 14 069 353, ihre Summe ist erneuert.
- **0.6.4 (12.12.2026):** keine neue Wendung (12 Wörterbücher, 13 Textstücke, `--check` sauber). Die Selbstkopie liegt bei Offset 14 071 783, ihre Summe ist erneuert. `pack-dumpforge.sh` lief mit dem Python
  von Windows für den Änderungsschritt (in WSL fehlt das Modul zstandard) und `zstd` aus WSL für den Rahmen.
- **Nicht geändert:** der Name im Zertifikat des Vertrauensankers („Sony Computer Entertainment Inc.“ im DER-Wurzelzertifikat, gegen das Dump Forge den offiziellen Update-Server prüft; kein Text,
  eine Änderung bräche die Prüfung). `tools/patch_dumpforge.py --check` listet jede andere Stelle des Wortes und endet mit Fehler, wenn eine bleibt; derselbe Aufruf läuft in der Prüfung
  der Schritte (`.github/workflows/tests.yml`) gegen den eingebetteten Rahmen.
- **Folgen:** `tools/pack-dumpforge.sh` lädt die Veröffentlichung weiter über die festgelegte Prüfsumme, ändert sie und legt die geänderte Datei in den Rahmen; deren Summe steht in der `.sha256`.
  Eine Datei `ps5-dump-forge-0.6.4-ps5.elf` aus der Veröffentlichung in einem Ordner der App oder einer Kachel hat eine andere Summe als das eingebettete Programm und wird mit einer Zeile
  im Protokoll (`dumpforge_file`) nicht benutzt; es gilt das eingebettete. Eine **neuere** Fassung („Neue Fassung von GitHub laden“) bleibt unverändert, ihre Weboberfläche nennt den Namen
  wieder; bei einer neuen Fassung, die die App einbetten soll, `tools/patch_dumpforge.py` prüfen (stoppt mit dem Text, wenn eine Wendung fehlt).

## Hinweise des Autors (aus `ps5-dump-forge convert --help`)

- Der Name der Ausgabe darf ohne Endung höchstens 63 Bytes haben.
- `balanced` und `smallest` machen das Paket etwa 2,6 % kleiner, brauchen aber etwa das 6- und 9-fache der Zeit, alle Kerne rechnen
  durchgehend; `stored` komprimiert nichts (viel größeres Paket), für eine Konsole, die ein komprimiertes nicht startet.
- Mit `--full-verify` wird jedes Byte der Ausgabe noch einmal gelesen; sonst prüft es den Aufbau, kleine Dateien ganz und vom Rest eine Stichprobe.
