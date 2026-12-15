---
name: upstream-update
description: Prüft täglich (oder auf Zuruf), ob die Fremdbausteine der PS5-App neuere Fassungen haben (ShadowMountPlus, ampr_emu, AMPR EMU NG, pgo_stub, dlc_emu, Kraken Mount, Dump Forge, Payload Manager, SDK, MkPFS, zstd, libdeflate, LZ4, cJSON …), liest, was neu ist, und arbeitet es in Code, Handbuch (7 Sprachen), FAQ, CHANGELOG und Hinweise ein. Zu benutzen bei „aktualisiere die App“, „gibt es Updates für shadowmountplus/kraken/…“, „Fremdbausteine prüfen“ und für die tägliche Prüfung.
---

# Fremdbausteine prüfen und einarbeiten

Antworten und Doku-Texte auf Deutsch, Commit-Nachrichten englisch. Arbeitsordner ist der Projektordner `PS5_Temperature_Manager_src`.

## Eiserne Regeln des Projekts

- **Nichts ohne neues „Ja“ des Users:** kein `git commit`/`push`/Tag/Release, kein Senden an die Konsole (ELF 9021, eboot.bin FTP 2121). Alles andere (lesen, ändern, bauen, testen am Host) darf direkt geschehen; am Ende fragen „sende die ELF und eboot.bin an die PS5?“ bzw. „committen/veröffentlichen?“.
- **Der Name „Sony“ kommt in Oberfläche, Meldungen, Wörterbüchern, Handbuch, FAQ, README und Doku nicht vor** (neutral: „offizielle Server“, „offiziell signiert“). Ausnahmen nur: Dateinamen im Quelltext, Zertifikatsname im Vertrauensanker.
- **Lizenzen:** GPL-Quellen dürfen übernommen werden (Quelle und Fassung in `third_party/<x>/ORIGIN.md` und `THIRD_PARTY_NOTICES.md` nennen). Quellen ohne Lizenz (PS5 Game Compressor) und V-10s exFAT2AMPR (Zusatzbedingung „Made by V-10“) nur als Wissen, nie als Code.
- Keine Fremddateien der Konsole (Systembibliotheken, Firmware, Fakelibs) ins Projekt oder nach GitHub.
- Vorschau vor Gestaltungsänderungen: erst Screenshot zeigen, erst nach „Ja“ bauen.
- SMP-Schnittstelle (Port 10101) nie ohne Absprache anfassen; `POST /api/v1/debug-log` ist die Ausnahme (nur lesend).
- Die Nutzlast der App: **keine harte 10-MB-Grenze** (am 11.11.2026 an der Pro belegt: ELF mit 12, 16 und 25 MB wurden geladen und liefen; der Oktober-Fehler bei 10,5 MB hatte eine andere, nie isolierte Ursache). Neue eingebettete Dateien trotzdem sparsam; wächst die ELF deutlich, nach dem Senden prüfen, ob Port 8086 antwortet.
- Windows-Bau: `bash tools/build-windows.sh` (LLVM 21, **SDK 0.50** (jede Firmware 1.00 bis 14.22; seit 20.11.2026, davor 0.45) – Vorgabe des Users: nur noch damit bauen, auch die Vollbild-App und die Browser-Kachel); Kacheln: `bash tools/make_starter.sh PS5_Cooling_Center.elf` (WSL) baut **beide**: `starter/out/FAKE86921` (Vollbild-App, `tvapp/`) und `starter/out/FAKE86922` (Browser-Kachel, `starter/browser/`). Senden-Skripte (ELF per Socket und Kachel-Ordner per FTP) **in getrennten Aufrufen**, sonst blockt der Virenschutz.
- **Kacheln an der Konsole:** jede Kachel trägt eine eigene Kopie der App-ELF; nach einem Bau immer **beide** Ordner nach `/data/homebrew/FAKE86921` und `/data/homebrew/FAKE86922` kopieren (nur nach „Ja“). Dafür gibt es `tools/deploy.sh`: erst `bash tools/deploy.sh <52|94> --nur-elf --elf PS5_Cooling_Center.elf`, dann in einem **eigenen** Aufruf `bash tools/deploy.sh <52|94> --nur-kacheln` (vergleicht die Größen; Ende 3 = Vollbild-App offen). Die Vollbild-App muss dafür geschlossen sein, sonst lehnt FTP ihre `eboot.bin` ab (550). `tvapp/sce_sys/param.json` nicht anfassen (Medien-Bereich: Kategorie 65536, Badge 2, Seitentabellen höchstens 128 MiB – mehr startet nicht, CE-100022-5).

## Ablauf

1. **Prüfen:** `python tools/upstream_check.py --json` (Liste der Bausteine: `tools/upstream.json`; „NEU“ = auf GitHub neuer als `current`). Nichts neu → eine Zeile „alles aktuell“ ausgeben und enden (kein Bau, keine Datei anfassen).
2. **Je neuem Baustein** die Zeile `how`/`where` aus der Ausgabe lesen und:
   - Release-Notizen lesen (`notes`), bei Quellprojekten den Unterschied: `gh api repos/<repo>/compare/<alt>...<neu>` (Dateiliste, dann `patch` der Dateien, die die App betreffen).
   - Entscheiden, was die App berührt. Faustregel: Dateiformate, Pfade, Schnittstellen und Regeln übernehmen; Dinge, die die App selbst anders löst (Webserver, Protokolldatei, Dämon), nicht.
   - Einarbeiten: Code, dann Handbuch und FAQ in `tools/i18n/docs/docs_src.<xx>.json` (alle sieben Sprachen: de, en, es, fr, it, ru, sv), danach `python -X utf8 tools/i18n/docs_build.py app` (schreibt `web/handbuch*.html` und `web/faq*.html` neu – diese nie von Hand ändern), `docs/HANDBUCH.md`, bei Bedarf FAQ, `third_party/<x>/ORIGIN.md`, `THIRD_PARTY_NOTICES.md`, `docs/ENTWICKLUNG.md`, `CHANGELOG.md` (Abschnitt „Unveröffentlicht“, Unterabschnitt „Fremdbausteine“).
   - JSON-Quellen nach jeder Änderung mit `python -c "import json,glob;[json.load(open(f,encoding='utf-8')) for f in glob.glob('tools/i18n/docs/docs_src.*.json')]"` prüfen. Bei Python-Patches mit `\n`: im Heredoc `chr(92)+'n'` benutzen, nicht `'\\n'` (wird zerlegt).
3. **Bauen:** `bash tools/build-windows.sh` — es muss ohne Fehler und Warnungen durchlaufen (`-Werror`). **Danach immer `bash tools/make_starter.sh`**, sobald sich die ELF geändert hat (also bei jeder eingearbeiteten Änderung), damit beide Kacheln die neue ELF enthalten; prüfen, dass `starter/out/FAKE86921/eboot.bin` und `starter/out/FAKE86922/eboot.bin` neu sind (Zeitstempel). Schlägt der Kachel-Bau fehl (WSL, ps5-opengl-SDK nicht ladbar), das im Bericht sagen und die ELF trotzdem als fertig melden. Hat der Baustein Oberflächen-Folgen für die Vollbild-App (z. B. ein neues Feld in einer Antwort, die `tvapp/src/platform/ps5/http_source.cpp` liest), dort nachziehen und `USE_CCACHE=0 make test-unit` im WSL-Baum `~/ps5cc-tvapp` laufen lassen.
4. **Stand eintragen:** `current` in `tools/upstream.json` auf die eingearbeitete Fassung setzen (nur für Bausteine, die wirklich fertig eingearbeitet sind).
5. **Bericht (kurz, deutsch):** je Baustein „alt → neu, was geändert, was nicht übernommen und warum“; ob beide Kacheln neu gebaut sind (Größen der beiden `eboot.bin`); offene Punkte; die Frage „ELF senden und beide Kacheln auf die PS5 kopieren?“ bzw. „committen/veröffentlichen?“.

## Einarbeiten je Baustein (Kurzfassung, Einzelheiten in `tools/upstream.json`)

- **ShadowMountPlus (drakmor):** Release-ZIP + Quell-ZIP liegen oft vom User in `Downloads`; sonst Quellcode des Tags per `gh`. Prüfen: README (Backport/fakelib/emulators), `docs/api.md`, `include/sm_api_protocol.h`, `src/sm_path_utils.c`, `config.ini.example`. App-Stellen: `src/smp.c`, `src/library.c` (`ps5tm_backport_dir`, `overlay_backports`), `src/amprlib.c` (`probe_backport`, `al_emus_t`), Handbuch AMPR-/Backport-Kapitel. Die ELF selbst sendet man nur auf ausdrücklichen Wunsch an die Konsole.
- **ampr_emu / pgo_stub / dlc_emu (drakmor):** Anhänge laden, SELF-Kopf `4F 15 3D 1D` und Kennung (`[AMPR_EMU]`, `playgo_stub.dat`, `dlc_emu`) prüfen, ablegen als `<lib>.sprx-<version>-<variante>`, `tools/gen_emu_blob.py` baut sie gepackt ein. Handbuch: Versionstabelle im AMPR-/PlayGo-Kapitel.
- **Payload Manager (itsPLK):** Regeln für `src/paystore.c` / `payloads.c` (Versionsvergleich, Prozessregel).
- **Dump Forge (quer3q):** in die ELF eingebettet, **seit 14.12.2026 als eigener Bau** (v0.6.4 + PS4-Schreiber mit Trophäen, Zweig `ps4-pkg-trophies` von strongt1me/ps5-dump-forge, `third_party/dump_forge/ORIGIN.md`). Eine neue Fassung von quer3q: den Zweig auf sie neu aufsetzen (Konflikte lösen, Tests, pushen), dann `bash tools/build-dumpforge-own.sh` (baut in WSL aus dem Fork, nimmt den Herstellernamen heraus, packt, nennt die noch falschen Angaben in Makefile/ORIGIN.md/THIRD_PARTY_NOTICES.md). **Nie `tools/pack-dumpforge.sh`** – das setzt die Veröffentlichung ohne PS4-Paket ein. Sonst wie bisher (`DF_ZST` im Makefile); `tools/patch_dumpforge.py` nimmt den Namen des Konsolenherstellers aus seinen Texten (Regel „kein Sony im Programm“; braucht die Python-Module zopfli und zstandard, `PYTHON=…` für die Packskript; ändert auch die gepackte Selbstkopie des Programms; stoppt mit dem Text, wenn eine neue Fassung eine unbekannte Wendung hat: Regeln dort ergänzen); Schnittstelle und Stufen laut `tools/upstream.json` abgleichen. DLC nur mit Lizenz baut die App bis zur Fassung mit dem Fix quer3q/ps5-dump-forge#86 aus einem Hilfsordner (`dlc_df_old()` in `src/gameconvert.c`, Schwelle „älter als 0.6.2“) – bei jeder neuen Fassung prüfen, ob #86 enthalten ist, und die Schwelle darauf setzen.
- **Kraken Mount (quer3q):** eingebettet mit eigenen Patches (u. a. Port 18097 statt 10101, Selbst-Update und Fan-Reiter aus); Einzelheiten und Prüfschritte in `tools/upstream.json`.
- **MkPFS (PSBrew):** `src/conv_pfs.c`/`conv_exfat.c` bleiben formatgleich; Änderungen an Block-/Inode-Layout, Schwellen (5 %-Regel) oder Verifizierung nachziehen; Hinweise zu Kompressoren (ISA-L-Fehler #132) in die Doku.
- **libdeflate / LZ4 / cJSON:** Dateien tauschen, Makefile-Liste unverändert; LZ4 nur mit Absprache (die APR-EMU liest dessen Format).
- **SDK (ps5-payload-dev):** nur mit Absprache; alte Fassung sichern, `tools/check_sdk_firmware.py` muss Firmware 1.00 bis 14.22 bestätigen (`FW_NEED` im Makefile).

## Tägliche Ausführung

Die geplante Aufgabe `ps5-upstream-update` startet diesen Skill einmal am Tag. Sie darf prüfen, einarbeiten, die ELF **und beide Kacheln** bauen und berichten — und endet dort. Committen, Senden, Kopieren auf die Konsole und Veröffentlichen bleibt dem User vorbehalten.
