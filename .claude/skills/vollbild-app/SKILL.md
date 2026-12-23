---
name: vollbild-app
description: Neue Funktionen der PS5-App in der Vollbild-App (Kachel FAKE86921, tvapp/ auf ps5-homebrew-ui) bauen – jede Funktion kommt in beide Oberflächen (Browser web/ und Vollbild tvapp/), ohne nachzufragen. Zu benutzen bei jeder neuen Funktion, Seite, Anzeige oder Einstellung („bau …“, „füge … hinzu“, „ich hätte gern …“), bei „Vollbild“, „Kachel“, „tvapp“, „Controller-Bedienung“ und bei Fehlern in der Vollbild-App.
---

# Vollbild-App bauen

Antworten auf Deutsch, Commit-Nachrichten englisch. Arbeitsordner `PS5_Temperature_Manager_src`.

## Grundsatz: beide Oberflächen können dasselbe

Vorgabe des Users vom 27.10.2026: **Alles, was die Browser-App kann, soll auch die Vollbild-App können.** Jede neue Funktion daher in beide Oberflächen bauen:

- **Browser-Oberfläche** (`web/app.js`, `web/index.html`, Sprachdateien `web/lang/*.json`): am Handy/PC und über die Browser-Kachel FAKE86922.
- **Vollbild-App** (`tvapp/`): auf dem Fernseher mit Controller, Kachel FAKE86921.

Nicht mehr „Browser oder Vollbild?“ fragen. Nur nachfragen, wenn etwas mit dem Controller wirklich nicht geht (z. B. Dateien vom PC hochladen) – dann eine Vollbild-Variante vorschlagen (Hinweis/QR-Code auf die Browser-Seite, Bildschirmtastatur des Kits für kurze Eingaben).

**Nichts doppelt bestätigen** (Vorgabe des Users, gilt für die ganze App, Browser und Vollbild): Power-Optionen, Payload beenden, Auftrag abbrechen, Deaktivieren/Aktivieren, Leeren … passieren sofort beim Wählen – kein Schalter, kein zweiter Druck, kein „Wirklich?“/„Trotzdem?“. Ein `confirm`-Kennwort holt die Oberfläche still aus dem Plan; einen Dialog gibt es nur bei einer Ablehnung. Warnungen (z. B. Ruckler bei ffpfsc) bleiben sichtbar, ohne Zusatzschritt.

**Ausnahme: jedes Löschen fragt zuerst und nennt, was weggeht** (Vorgabe des Users vom 06.11.2026, erst für den Dateimanager, dann für alle Löschvorgänge): Dateien und Ordner, Spiele, Sicherungen, Spielstände, Payload-Dateien und -Profile, Disc-Abbilder, Dumps, Hintergrundbilder, Verlauf, Spielzeit-Verlauf, Kernel-Log-Dateien. Browser: `askDelete({title, lead, items, notes, warn})` in `web/app.js` (Dateimanager `fmAskDelete` und Spiele/Sicherungen `dlOpen` haben eigene Fenster mit dem Plan der Konsole). Vollbild: `DeleteAsk` aus `tvapp/src/ps5cc/delete_ask.hpp` (ein `ui::Dialog`, „Abbrechen“ hat den Fokus, `handle()` ist nur beim zweiten Knopf wahr); jede Seite besitzt eine, gibt ihr den Eingang solange sie offen ist (`modal()`) und zeichnet sie in `draw_overlay`. **Jedes neue Löschen muss auch fragen**, in beiden Oberflächen, mit Name und Art; kein △-Kurzbefehl am Löschen-Knopf. Was nichts löscht (Beenden, Abbrechen, Power, Entfernen aus einer Warteschlange) fragt weiter nicht. Texte in Vollbild-Dialogen in kurze Zeilen setzen (die Übersetzung schlägt je gezeichneter Zeile nach, ein umbrochener Satz bleibt deutsch).

## Aufbau

- `tvapp/` ist eine erhaltene Kopie von **ps5-homebrew-ui** (BlackBearReloaded, GPL-3.0-or-later) mit **ps5-opengl 1.0.2** (SHA-256 im Kit fest eingetragen, `tvapp/ORIGIN.md`). Die Regeln des Kits stehen in `tvapp/AGENTS.md` – lesen und befolgen (Bausteine aus `src/ui/components/` statt Eigenbau, `update()` ändert, `draw()` ist `const`, 1920×1080, Sicherheitsrand, Töne, `tour()` als Bildquelle).
- Unsere Oberfläche: Design `tvapp/src/concepts/ps5cc.cpp` (Reiter Kühlung, Spiele, Aufträge), Seiten `tvapp/src/ps5cc/*_page.cpp` (Einstellungen, Payloads, Protokoll; Vertrag in `pages.hpp`), Daten `tvapp/src/ps5cc/data.hpp`.
- **Daten kommen immer von der App über HTTP** (`tvapp/src/platform/ps5/http_source.cpp`, 127.0.0.1:8086, eigener Faden mit 1 MiB Stack, nie im Bild-Takt). Erst in `docs/API.md` die Route nachsehen; fehlt sie, zuerst in der App (`src/api.c`) bauen. Abfragen nur, solange die Seite offen ist (`watch(...)`).
- Am PC liefert `tvapp/src/ps5cc/mock_source.cpp` erfundene, realistische Daten – für jede neue Anzeige mitpflegen.
- Bilder (Cover, Entwickler-Bilder): über den Cover-Dienst `tvapp/src/ps5cc/covers.*` (Schlüssel, URL, höchstens 2 Texturen je Bild, PNG/JPEG über stb_image ohne stdio).
- Spielstart aus der Vollbild-App immer mit `after_exit` (die Kachel ist selbst ein Titel; die App startet das Spiel erst nach dem Ende der Kachel).
- Texte: deutsch, Umlaute über den Zeichensatz „european“ (`make fonts`), nie „Sony“, „Power-Optionen“ nie „Strom-Knöpfe“.
- **Übersetzung:** Die Vollbild-App schlägt jeden gezeichneten Text im Wörterbuch nach. Texte, die es auch im Browser gibt, stehen in `web/lang/<xx>.json`; Texte, die nur die Vollbild-App hat, in `tvapp/assets/lang/<xx>.json` (je en, es, fr, it, ru, sv; ein Schlüssel nie in beiden). Zahlen und Namen im Satz als `{0}`, `{1}`. Ein Satz, der aus zwei Hälften zusammengesetzt wird, bleibt deutsch: ganze Sätze bilden, mehrere mit „ · “ trennen. Französisch: geschütztes Leerzeichen vor `:` `;` und in « ». Danach `python -X utf8 tools/i18n/check_lang.py <xx>` für alle sechs (0 Fehler).
- **Namen statt Kennungen:** Wo ein Spiel gemeint ist, den Spielnamen zeigen, nicht nur die Titel-ID (Wunsch des Users vom 22.12.2026). Nennt die App in einer Meldung nur die Kennung, setzt die Oberfläche den Namen ein.

## Ablauf

1. Nur fragen, wenn etwas mit dem Controller wirklich nicht geht (oben). Bei Gestaltung erst Vorschau zeigen, erst nach „Ja“ auf die Konsole.
2. Ändern im Repo (`tvapp/`). Der WSL-Baum `~/ps5cc-tvapp` (Ubuntu-26.04) ist nur zum Bauen; `tools/tvapp-build.sh` gleicht ihn ab. **Nie etwas aus dem WSL-Baum ins Repo zurückkopieren** (auch keine von `make format` geänderten Dateien): Er kann einen älteren Stand haben. Formatieren heißt: den Unterschied von `clang-format` ansehen und im Repo von Hand nachziehen.
3. Vorschau: im WSL-Baum `USE_CCACHE=0 tools/host-snapshots.sh build/snapshots ps5cc`, für neue Zustände `tour()`-Schritte mit Bildnamen ergänzen, **jedes Bild ansehen** (Überlauf, abgeschnittene Texte, Umlaute), dem User die wichtigsten mit SendUserFile zeigen.
4. Tests: `USE_CCACHE=0 make test-unit` im WSL-Baum, alle grün; neue Hilfsfunktionen bekommen Tests (ohne OpenGL). Dazu `tools/run_clang_tidy.sh` (keine Warnung) und die Formatprüfung (kein Unterschied zu `clang-format`); `make lint` endet im WSL-Baum mit 2, weil er kein Git hat – das ist kein Fund.
5. Bauen: vorher `python ~/.claude/skills/ps5-payload-verweise/scripts/pruefe_verweise.py "<Projektordner>"` (0 FEHLER; die eine Stelle „PRÜFEN“ in `src/platform.c` ist bekannt und richtig). Dann die App-ELF `bash tools/build-windows.sh`, dann `bash tools/make_starter.sh` – baut beide Kacheln (`starter/out/FAKE86921` Vollbild, `starter/out/FAKE86922` Browser). Hat sich `src/` oder `web/` geändert, sind die alte ELF und beide Kacheln veraltet: immer beides neu bauen.
6. Auf die Konsole nur nach „Ja“, und **nur an die Slim (Kurzname 52); an die Pro wird nie gesendet.** Vorher prüfen (nur lesen): kein Spiel läuft, kein Titel startet, kein Auftrag und keine Paketinstallation läuft. Zuerst `bash tools/deploy.sh 52 --nur-elf --elf PS5_Cooling_Center.elf` (Port 9021), dann in einem **getrennten** Aufruf `bash tools/deploy.sh 52 --nur-kacheln`: Das kopiert beide Kachel-Ordner per FTP nach `/data/homebrew/FAKE86921/` und `FAKE86922/` und vergleicht die Größen der `eboot.bin`. **Die Vollbild-App muss geschlossen sein**, sonst lehnt FTP die `eboot.bin` ab (550; das Skript endet dann mit 3). Tests an der Konsole nur mit Testkopien (`PPSA99995`–`PPSA99998`, `CUSA99998`) und eigenen Test-Ordnern.
7. CHANGELOG („Unveröffentlicht“, Abschnitt der Vollbild-App), bei neuen Routen `docs/API.md`; committen nur nach „commit das“.

## Fallen, die schon Zeit gekostet haben

- `tvapp/sce_sys/param.json` nicht anfassen: Medien-Bereich = Kategorie 65536 + Badge 2 ohne `gameIntent`, **Seitentabellen höchstens 134217728 (128 MiB)** – mit 256 MiB startet die Kachel nicht (CE-100022-5, Kernel-Log „cpuPageTableSize … max 134217728“).
- Listen/Details nie bei jeder Status-Aktualisierung neu befüllen (`set_items` startet die Einblend-Animation neu → Flackern): nur, wenn sich der Inhalt ändert (Schlüssel vergleichen).
- Werte in Detail-Listen einzeilig (`max_lines = 1`), sonst Pendeln zwischen mit/ohne Scrollbalken.
- Die eigene Kachel und die Browser-Kachel nie in der Spieleliste zeigen, nie als „Im Spiel“.
- Ein Kernel-Log-Fehler beim Start steht im Kernel-Log der App (`GET /api/v1/klog`) – zuerst dort nachsehen, nicht raten.
- `ui::ListView` kennt nur hoch und runter, keinen Seitensprung (L1/R1 wechseln die Seite der App). Eine Liste, die sehr lang werden kann (alle Spiele einer Sicherung), zeigt deshalb erst die ersten Einträge und eine Zeile „Alle … zeigen“.
- Zeilen einer Liste tragen einfache Zahlen als Kennung (`tag`). Jede Art von Zeile bekommt einen eigenen Bereich; die Bereiche dürfen sich auch bei vielen Einträgen nicht überschneiden. Den Index aus einer Kennung immer gegen die jetzigen Daten prüfen: `absorb()` tauscht sie aus, während ein Menü oder Dialog offen ist.
- `ui::Menu` setzt den Fokus nie auf einen gesperrten Eintrag; ein Test, der „erster Eintrag“ erwartet, muss das beachten.
- Große Strukturen nie auf den Stack eines Fadens legen (Fäden der App haben 256–512 KB): `calloc`/`static` in C, `std::vector`/`std::unique_ptr` in C++.
