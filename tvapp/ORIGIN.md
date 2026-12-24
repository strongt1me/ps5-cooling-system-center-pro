# Herkunft von `tvapp/`

Die Vollbild-App für die Konsole (die Kachel von „PS5 Cooling & System Center - Pro“) ist aus
**ps5-homebrew-ui** von BlackBearReloaded gebaut, GPL-3.0-or-later (`LICENSE` hier).

| | |
| --- | --- |
| Original | `github.com/blackbearreloaded/ps5-homebrew-ui` (nicht mehr erreichbar) |
| Verwendete Kopie | <https://github.com/JMUtechnologies/ps5-homebrew-ui>, erhaltene Quellkopie; laut deren `PRESERVATION.md` Stand des Original-Commits `dbf8286661224c7d8b01fdea62052251eec43eca`, Quelltext, Lizenzen und Hinweise unverändert |
| OpenGL-SDK | ps5-opengl 1.0.2 (BlackBearReloaded, GPL-3.0), Archiv `ps5-opengl-sdk-1.0.2.tar.gz` von <https://github.com/JMUtechnologies/ps5-opengl/releases/tag/v1.0.2>, SHA-256 `30d8e51dd062739b629346102be5932728ba714bc50b1bdcdf08306c8843d9a4` – gleich dem im Kit festgeschriebenen Wert (`tools/fetch-opengl-sdk.sh`); Manifest `0d432edc9d648d6e0cccb4d5eb3db8484f10ba4b075b5ccf23edda3251b66360`. Wird von `make deps`/`make opengl` nach `.deps/` geladen und geprüft, liegt nicht im Repository |
| Übernommen am | 27.10.2026 |

## Entfernt

- Alle 21 Beispiel-Designs (`src/concepts/*.cpp` außer `registry.cpp`) und die Komponenten-Galerie (`src/concepts/components/`), dazu ihre Tests (`tests/unit/<design>_test.cpp`) und die Galerie-Fälle in `tests/unit/components_*_test.cpp`
- `docs/media` (erzeugte Bilder), `assets/audio/music` (Musik des Originals), die Startbildschirm-Grafiken des Originals (`sce_sys/pic0.dds`, `pic1.dds`, `snd0.at9`, Quellbilder)
- Die Kachelbilder der Beispiel-App: `sce_sys/icon0.png` ist das Symbol unserer Kachel (`starter/sce_sys/icon0.png`)

`src/demo/` (die erfundenen Beispieltitel) bleibt nur, weil `app::Context` sie erwartet; die App rendert ihre Cover nicht mehr.

## Geändert

- `src/app/shell.cpp`: Die Shell behält weder L1/R1 noch das Touchpad, zeigt kein Banner und kein Info-Fenster – es gibt nur ein Design, und das nutzt L1/R1 (Bereich wechseln) und das Touchpad (Seitenleiste) selbst.
- `src/main.cpp`: keine Cover der Beispieltitel; die HTTP-Datenquelle wird vor der Shell gestartet (steht eine Bildfolge an, `tour_pending()`, stattdessen die erfundenen Daten; 19.11.2026); das Hauptprogramm lädt die Texturen der Cover, der Hintergründe und des Bildes im Dateimanager hoch (27.10. bis 20.12.2026).
- `tools/bake-fonts.sh`: Inter, Montserrat und DejaVu Sans Mono mit dem Zeichensatz `european` (Umlaute, ß, „ “, –, °) in einem 2048er-Atlas; die Schriften liegen neu gebacken in `assets/fonts`.
- `Makefile`: Ziel `payload` (bindet die App-ELF ein, `PAYLOAD_ELF`, Standard `../PS5_Cooling_Center.elf`), Suchpfad `build/gen`.
- `src/ui/components/form.cpp`, `form.hpp`: Die Beschreibung der fokussierten Zeile nimmt eine zweite Zeile, wenn eine nicht reicht (`FormRow::description_lines`, beim Zeichnen vermessen; 01.12.2026); `Form::scroll_offset()` und `Form::restore_scroll()` (22.12.2026).
- `src/core/input.cpp`: Der Stick gibt in `InputTracker::update` nur noch eine Richtung, solange die letzte Abtastung der App gehörte (`usable_`); ein gehaltener Stick navigiert nicht weiter, während das System-Overlay die Eingabe abfängt (22.12.2026).
- `src/gfx/font.cpp`, `font.hpp`: Textfilter als Haken für die Übersetzung – jeder Text, den ein `Font` misst, kürzt, setzt oder umbricht, läuft vorher durch `TextFilter` (`set_text_filter`, `text_filter_generation`, `filter_text`; `RawText` schaltet ihn für schon umgeschriebene Stücke ab; die eigentliche Arbeit liegt in `measure_raw`, `fit_raw`, `layout_raw`, `wrap_raw`). Zeichen ohne Glyphe: geschützte und schmale Leerzeichen werden als Leerzeichen gezeichnet, U+2212 als „-“, U+2060 nimmt keinen Platz (02.11. bis 21.12.2026).
- `src/gfx/gl_batch.cpp`, `gl_batch.hpp`: `GlBatch::replace_texture` gibt einer mit `create_texture` angelegten Textur neue Pixel beliebiger Größe, ihr Name bleibt (29.10.2026).
- `src/ui/fonts.hpp`: `upper()` übersetzt den Text erst (`gfx::filter_text`) und setzt ihn dann in Großbuchstaben – nicht mehr nur ASCII, sondern auch Latin-1 (ß bleibt), Latin Extended-A, Griechisch und Kyrillisch (`capital_of`, `capitals`; 21. bis 29.11.2026).
- `src/ui/components/badge.cpp`: `Avatar::initials_of` bildet die Initialen mit `capitals()` und macht damit nicht mehr nur ASCII-Buchstaben groß (29.11.2026).
- `src/ui/components/chart.cpp`, `chart.hpp`: Die Skala von `BarChart` und `LineChart` reicht mindestens bis `AxisStyle::include_low`/`include_high` (27.10.2026); ein NaN-Wert im `LineChart` ist eine fehlende Messung – Linie, Füllung und Punkte setzen dort aus, die Skala lässt ihn aus, die Anzeige am Cursor zeigt „–“ (`missing_`, `missing()`; 08.12.2026).
- `src/ui/components/component.cpp`, `component.hpp`: `fit_label`/`fit_body` kürzen den übersetzten Text (`gfx::filter_text`, `gfx::RawText`) und entfernen dabei ganze UTF-8-Zeichen – vorher blieb ein einzelnes Startbyte stehen und wurde als „?“ gezeichnet (02.11.2026); neu `fit_body_middle`, das in der Mitte kürzt, Anfang und Ende bleiben (08.12.2026); die Schnittstelle wird durch Halbieren gesucht statt Zeichen für Zeichen, mit gleichem Ergebnis (22.12.2026, Test `ACutLineIsTheLongestThatFits`).
- `src/ui/components/data_common.cpp`: `fit_number` entfernt beim Kürzen ganze UTF-8-Zeichen (02.11.2026).
- `src/ui/components/detail_list.cpp`, `detail_list.hpp`: `DetailItem::middle` – ein einzeiliger Wert (Pfad, Dateiname) wird mit `fit_body_middle` in der Mitte gekürzt (08.12.2026).
- `src/ui/components/dialog.cpp`, `dialog.hpp`: Ankreuzfelder zwischen Text und Knöpfen (`DialogCheck`, `DialogContent::checks`, abzufragen über `Dialog::checks()` und `check_focus()`; Maße `DialogStyle::check_*`), gedämpfte Hinweiszeilen darunter (`DialogContent::note`) und `DialogStyle::body_cut`, das jede Textzeile einzeilig hält und kürzt statt umzubrechen (21.12.2026).
- `src/ui/components/list.cpp`, `list.hpp`: feste Wertspalte und gemeinsame Marken-Spalte (`ListStyle::value_width`, `badge_column`; 29.10.2026); eine Abschnittsüberschrift erhält nie den Fokus (`set_focus`), auf Wunsch mit Haarlinie (`ListStyle::header_rule`; 30.10.2026); zweite, getönte Marke je Zeile (`ListItem::chip`, `chip_color`; 17.11.2026); die Zeilen erscheinen gestaffelt ab der ersten sichtbaren statt ab dem Listenanfang (08.12.2026); `ListView::set_bounds(bounds, snap)` – mit `snap = false` gleiten Hervorhebung und Bildlauf weiter (22.12.2026).
- `src/ui/components/loading_screen.cpp`, `loading_screen.hpp`: Der Zwischenspeicher der umbrochenen Tipps merkt sich `gfx::text_filter_generation()` und bricht nach einem Wechsel des Textfilters neu um (`TipCache::text_generation`; 02.11.2026).
- `src/ui/components/menu.cpp`, `menu.hpp`: Ein Menü, das höher ist als seine Grenzen, rollt darin, hält den fokussierten Eintrag sichtbar und zeigt eine Positionsmarke (`scroll_`, `view_height()`, `scroll_offset()`, `row_rect()`); der Fokus beginnt auf dem ersten Eintrag, der weder gesperrt noch zerstörend ist (`first_choice()`; 22.12.2026).
- `src/ui/components/overlay.cpp`: Die Hilfsfunktionen `wrap` und `ellipsize` brechen den übersetzten Text um (`gfx::filter_text`, `gfx::RawText`) und entfernen beim Kürzen ganze UTF-8-Zeichen (02.11.2026).
- `src/ui/components/progress.cpp`, `progress.hpp`: `ProgressBarStyle::percent_space` schreibt die Prozentzahl mit Leerzeichen („64 %“; 08.12.2026).
- `src/ui/components/sheet.cpp`, `sheet.hpp`: `SheetStyle::edge_inset` – bei `margin` 0 halten Titel und Inhalt eines seitlichen Sheets an der Bildschirmkante diesen zusätzlichen Abstand, die Fläche selbst nicht (24.11.2026).
- `src/ui/components/tabs.cpp`, `tabs.hpp`: `TabBarStyle::whole_only` – eine abgeschnittene Reiter-Reihe zeichnet nur die ganz sichtbaren Reiter und den aktiven (24.11.2026); die Trennstriche verborgener Reiter entfallen mit (08.12.2026).
- `src/ui/components/text_view.cpp`, `text_view.hpp`: `wrap_into` bricht den übersetzten Text um (`gfx::filter_text`, `gfx::RawText`), `cut_to` entfernt ganze UTF-8-Zeichen, und das zwischengespeicherte Layout wird nach einem Wechsel des Textfilters neu gebaut (`Key::text_generation`; 02.11.2026).
- `host/snapshot_main.cpp`: Die PC-Vorschau lädt die Hintergründe und lädt Cover, Hintergründe und das Bild des Dateimanagers als Texturen hoch, wie das Hauptprogramm (27.10. bis 20.12.2026).
- `tooling/native/native_app_builder.cpp`, `sce_module_writer.cpp`, `sce_module_writer.hpp`: neue Option `--heap <bytes>` – die Größe des Prozess-Heaps ist einstellbar, die Vorgabe bleibt 256 MiB (17.12.2026).
- `sce_sys/param.json`: Kennung und Angaben unserer Kachel (27./28.10.2026).
- `tools/build.sh`: `titleId` und `contentId` in `param.json` dürfen mit vier beliebigen Großbuchstaben beginnen (`[A-Z]{4}\d{5}`), nicht nur mit dem Präfix des Kits (28.10.2026); `-fmacro-prefix-map=$root=.`, damit `__FILE__` keinen Pfad des Baurechners in die Programmdatei trägt (18.11.2026).
- `tools/console-tour.py`, `tools/deploy.sh`: dieselbe gelockerte Prüfung der Kennung (`[A-Z]{4}\d{5}`; 28.10.2026).
- `tools/fetch-opengl-sdk.sh`: lädt das Archiv von der erhaltenen Kopie `JMUtechnologies/ps5-opengl` statt vom nicht mehr vorhandenen Original; Version und SHA-256 unverändert (31.10.2026).
- `tools/lint.sh`: gelockerte Prüfung von `titleId`/`contentId` (28.10.2026); eigene Dateien mit der Kopfzeile `ps5cc - …` werden auf den Urhebervermerk des App-Autors statt auf den des Kits geprüft, und `git diff --check -- .` prüft nur diesen Baum (31.10.2026).
- `tools/run_clang_tidy.sh`: Fehlt `build/gen/ps5cc_payload.inc` (kein Bau), bekommt die Analyse der C-Quellen eine Ersatzdatei aus einem temporären Ordner, damit `payload_blob.c` ohne Bau geprüft werden kann (31.10.2026).
- `docs/components/data.md`, `lists.md`, `navigation.md`, `overlays.md` und die Tests des Kits (`tests/unit/components_data_test.cpp`, `components_forms_test.cpp`, `components_indicators_test.cpp`, `components_list_test.cpp`, `components_navigation_test.cpp`, `components_overlays_test.cpp`, `font_test.cpp`, `input_test.cpp`): für die geänderten Bausteine nachgezogen und um Fälle ergänzt.
- `THIRD_PARTY_NOTICES.md`: Fassungen der Schriften und Werkzeuge genannt (stb_truetype v1.28, stb_image_write v1.19, zlib 1.4, SDK v0.52, GoogleTest 1.18.0), Abschnitt zu stb_image ergänzt (bis 08.12.2026).
- `tests/unit/concepts_test.cpp`: verlangt mindestens ein Design statt zwei; `tests/unit/sources.txt`: `src/ps5cc/*.cpp` statt der Galerie, dazu `src/third_party/cjson/cJSON.c` und `src/third_party/stb/image.c`.

## Neu (eigener Code, GPL-3.0-or-later)

- `src/concepts/ps5cc.cpp` – die Oberfläche: Kühlung, Spiele, Aufträge, Menü, Lade- und Fehlerbildschirm
- `src/ps5cc/data.hpp`, `src/ps5cc/mock_source.cpp` – Datenmodell, erfundene Daten für die PC-Vorschau und die Tests
- `src/platform/ps5/http_source.*` – HTTP zur App auf 127.0.0.1:8086 in einem eigenen Faden (1 MiB Stack); startet die App über den ELF-Loader (127.0.0.1:9021), wenn sie nicht läuft
- `src/platform/ps5/payload_blob.c` – die App-ELF in der Kachel (`.incbin`)
- `src/third_party/cjson/` – cJSON 1.7.19 (MIT), dieselbe Fassung wie in `src/third_party/` der App
- `src/ps5cc/covers.*` – Spiel-Cover: der HTTP-Faden lädt sie einzeln (`/api/v1/library/cover`, das Spiel im Fokus zuerst), dekodiert und verkleinert sie auf 160×160; das Hauptprogramm macht daraus höchstens zwei Texturen je Bild (höchstens 400 Cover, etwa 40 MiB)
- `src/third_party/stb/stb_image.inc`, `image.c`, `image.h` – stb_image v2.30 (Public Domain oder MIT), unverändert vom stb-Commit in `src/third_party/stb/UPSTREAM`, nur PNG und JPEG (seit 27.10.2026 für die Entwicklerbilder der Payloads) und ohne stdio; Git-Blob `9eedabed…53272ec`, SHA-256 `594c2fe3…e4200b3` (vollständig in `THIRD_PARTY_NOTICES.md`) **Nicht auf stb_image 2.34 gehoben (geprüft 26.11.2026, stb-Commit `6b5799ba`):** Die neue Fassung entschlüsselt progressive JPEGs falsch (92 von 101 progressiven Bildern der App weichen ab, bis 235 von 255 je Farbwert gegenüber libjpeg, die Fassung hier höchstens 3; `docs/images/header.jpg` wird mit „bad huffman code“ abgelehnt). PNG und Baseline-JPEG sind gleich. Vor einem späteren Wechsel denselben Vergleich wiederholen (alle JPEGs der App mit beiden Fassungen und mit libjpeg).

- `tools/setup-native-dependencies.sh` – **Payload-SDK v0.52 statt v0.42** (v0.45 seit 27.10.2026, v0.50 seit 20.11.2026, v0.52 seit 23.12.2026, jeweils wie die übrige App; v0.52 kennt jede
  Firmware von 1.00 bis 14.40): `ps5-payload-sdk.zip` der Veröffentlichung v0.52 von github.com/EchoStretch/sdk (Abspaltung von ps5-payload-dev/sdk), 8 839 116 Bytes, SHA-256
  `a34ae58be4eba89114845d43d833dc03357615b9aeeb7453b9c82d99b77f0873` (die Prüfsumme, die GitHub für die Datei angibt;
  das Kit hatte v0.42 mit `8cfbc7cd5811e719eb4f0c47eea668d3dc7b40bc8ab11c4a5031d40c23ec02da`, v0.45 `5fac6409…1a2c`, v0.50 `2993a69e…7bb2`). Ein zwischengespeichertes SDK
  anderer Fassung wird ersetzt (Markierung `.deps/native/ps5-payload-sdk/.pinned-sha256`). Den neueren Startcode, mit dem die App seit 24.12.2026 gebaut wird (Firmware 14.42), braucht die
  Kachel nicht: Sie ist ein Titel und hat diesen Startcode nicht.
- Werkzeug-Abhängigkeiten am 08.12.2026 nachgezogen (nur PC-Werkzeuge, nichts davon steckt in der Kachel): **zlib 1.4** statt 1.3.2 in `tools/setup-native-dependencies.sh` (nur das Packwerkzeug `ps5-native-tool` entpackt damit; 1.4 behebt mehrere Sicherheitslücken, `inflate` meldet ein exakt volles Ausgabefeld jetzt richtig als `Z_STREAM_END`), **GoogleTest 1.18.0** statt 1.17.0 in `tools/setup-test-dependencies.sh`, **stb_truetype 1.28** und **stb_image_write 1.19** (vorher 1.26/1.16) in `third_party/stb/` vom stb-Commit `6b5799ba` (Schriften-Backer und PC-Vorschau). stb_image in der Kachel bleibt bei 2.30 (siehe oben). Danach `assets/fonts` neu gebacken (Inter jetzt mit Klassen-Unterschneidung aus GPOS, 27 634/30 609 Paare) und `third_party/fonts/Montserrat-Medium.ttf` auf Montserrat 7.222 gehoben (github.com/JulietaUla/Montserrat, Tag v7.222, SHA-256 `7ce96811…ff879cbc`, Lizenztext unverändert).

## Bauen

```bash
make deps                                   # einmal: Payload-SDK, zlib, Testbibliothek
make init TITLE_ID=FAKE86921 APP_NAME="PS5 Cooling & System Center - Pro"
USE_CCACHE=0 make app PAYLOAD_ELF=../PS5_Cooling_Center.elf   # Ordner in dist/FAKE86921
tools/host-snapshots.sh build/snapshots ps5cc                 # Vorschau am PC, Bilder in build/snapshots
make test-unit
```

Nicht mit `-j`: zlib und `libc.prx` kamen sich beim parallelen Bau in die Quere.
