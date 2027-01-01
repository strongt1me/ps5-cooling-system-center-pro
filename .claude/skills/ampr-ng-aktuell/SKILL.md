---
name: ampr-ng-aktuell
description: Sucht die neuesten Fassungen von AMPR EMU NG, Dump Forge und Kraken Mount und arbeitet sie in die PS5-App ein. Die NG kommt in die App (eingebettete Fassungen), in den eigenen Bau von Dump Forge (dessen mitgebrachte Laufzeit) und zu Kraken Mount (über die App). Zu benutzen bei „neue AMPR EMU NG“, „NG x.y.z einarbeiten“, „neue Dump Forge Version“, „neue Kraken Mount Version“, „welche NG nutzt Dump Forge / Kraken“, „alles auf die neueste NG bringen“, und von der täglichen Prüfung (upstream-update) aus.
---

# AMPR EMU NG, Dump Forge und Kraken Mount aktuell halten

Antworten und Doku-Texte deutsch, Commit-Nachrichten englisch. Arbeitsordner: `PS5_Temperature_Manager_src`.
Die eisernen Regeln aus `.claude/skills/upstream-update/SKILL.md` gelten auch hier. Vor allem: Nichts committen, pushen oder
an eine Konsole senden ohne neues „Ja“ des Users. Kein „Sony“ in Texten. Keine Spielenamen in CHANGELOG, Notizen und PRs.

## Wo die NG überall steckt

| Stelle | Woher | Wie aktualisieren |
|---|---|---|
| App: zwei eingebettete Fassungen (die zwei neuesten, je normal + debug) | `third_party/ampr_emu/libSceAmpr.sprx-<v>-ng[-debug]`, `tools/gen_emu_blob.py` | Schritt 2 |
| Dump Forge: die Laufzeit, die es in Abbilder und Ordner mit Packs legt | seit 01.01.2027 die Veröffentlichung von quer3q, `vendor/ampr-emu-ng/` | mit der nächsten Veröffentlichung (Skill `upstream-update`); bis dahin setzt `cv_ng_upgrade` die neuere ein. Schritt 3 nur, wenn wieder ein eigener Bau gebraucht wird |
| Abbilder, die Dump Forge schreibt | `cv_ng_upgrade` in `src/gameconvert.c` setzt danach die neueste NG der App ein, wenn Dump Forge eine ältere mitbringt | nichts zu tun: wirkt von selbst |
| Kraken Mount: bringt selbst eine NG mit (0.6.5: 0.5.4, gleich der App; frühere Fassungen eine ältere) | `seed_ampr` in `src/kraken.c` legt vor jedem Start die neueste NG der App nach `/data/krakenmount/ampr` (`src/krakenampr.h`: nie über eine eigene oder neuere) | nichts zu tun, solange `check` „ja (seed_ampr)“ zeigt; ein schon laufendes Kraken Mount nimmt sie erst nach seinem Neustart |

Ein neues Kraken Mount oder ein neues Dump Forge selbst arbeitet der Skill `upstream-update` ein (Einträge `kraken-mount` und
`dump-forge` in `tools/upstream.json`). Danach hier weitermachen, damit beide die neueste NG bekommen.

## Ablauf

1. **Prüfen (liest nur):**
   ```
   python -X utf8 tools/dumpforge_ng.py check --fork '\\wsl.localhost\Ubuntu-26.04\home\<name>\df070'
   ```
   Die Prüfung zeigt die NG der App, die NG im eingebetteten Dump Forge (aus dem zstd-Rahmen gelesen), die NG im Zweig, Kraken Mount
   und seine eigene NG. Darunter steht die Liste „zu tun“. Exit 0 = alles aktuell: eine Zeile berichten und enden.
   Fehlt das Python-Modul `zstandard`, mit `python -m pip install --user zstandard zopfli` nachinstallieren.

2. **Neue NG in die App** (wenn „AMPR EMU NG … in die App einarbeiten“ in der Liste steht):
   - `gh release download v<x.y.z> -R quer3q/ampr-emu-ng` in einen neuen, leeren Ordner. Mit `SHA256SUMS` vergleichen. SELF-Kopf
     `4F 15 3D 1D` und die Kennung `ampr-emu-ng <x.y.z>` prüfen.
   - Ablegen als `third_party/ampr_emu/libSceAmpr.sprx-<x.y.z>-ng` und `-ng-debug`. Die älteste der bisher zwei Fassungen fliegt
     raus (Regel „die zwei neuesten“).
   - Release-Notizen und `gh api repos/quer3q/ampr-emu-ng/compare/v<alt>...v<neu>` lesen. Haben sich `rt/index_view.rs` oder
     `rt/index_memory.rs` geändert, dann `src/indexlimit.c/.h` anpassen, sonst nur die Fassungsliste.
   - Ersetzungsliste:
     - READMEs ×7, `web/index.html` und die 6 Wörterbücher in `web/lang/`
     - `tools/i18n/docs/docs_src.*.json` ×7, danach `python -X utf8 tools/i18n/docs_build.py app`
     - `docs/HANDBUCH.md`, `docs/API.md`, `THIRD_PARTY_NOTICES.md`, `third_party/ampr_emu/ORIGIN.md`
     - Quelltext: `src/amprng.c`, `src/amprindex.c`, `src/amprlib.c` (SHA-256 der früher mitgelieferten Dateien ergänzen),
       `src/indexlimit.c/.h`, `src/ps5tm.h`
     - Vollbild: `tvapp/src/ps5cc/mock_source.cpp`, `game_extras`; `web/app.js`
     - `tools/upstream.json` (`current` des Eintrags `ampr-emu-ng`)
   - Vollbild-Tests im WSL-Baum laufen lassen, wenn `tvapp/` geändert ist.

3. **Neue NG in einen eigenen Dump-Forge-Bau** (seit 01.01.2027 nicht nötig: die App enthält die Veröffentlichung; nur wenn wieder ein eigener Bau gebraucht wird, dann den Zweig zuerst auf die neueste Veröffentlichung setzen):
   - Im WSL-Klon des Zweigs (`~/df070`, sonst neu klonen: `git clone --branch ps4-pkg-trophies-073 https://github.com/strongt1me/ps5-dump-forge.git ~/df070`):
     ```
     python3 "/mnt/c/…/PS5_Temperature_Manager_src/tools/dumpforge_ng.py" swap --fork ~/df070
     ```
     Das Werkzeug lädt die neueste NG und prüft Prüfsumme, SELF-Kopf und Kennung. Es baut das Quellarchiv aus dem Tag (Klon in
     `~/ng-src`) und ändert diese Stellen:
     - `crates/ps5-dump-forge-lz4/src/runtime.rs`: `NG_VERSION`, `ZSTD_SHA256`, Größe. Ältere Veröffentlichungen bleiben per SHA-256
       erkannt.
     - `vendor/ps5upload-fpkg/src/ampr_pack/ng.rs` (`NG_RELEASES`), mit neuem Vendor-Patch und Zeile in `vendor/README.md`.
     - `vendor/ampr-emu-ng/README.md`, `README.md`, `THIRD-PARTY-NOTICES.md`, `AGENTS.md`.

     Mit `--version v<x.y.z>` setzt es eine bestimmte Fassung ein. Eine ältere als die vorhandene nur mit `--force`.
   - Von Hand:
     - Den Absatz `TODO(ng-notes)` in `vendor/ampr-emu-ng/README.md` schreiben: was sich seit der alten Fassung geändert hat, aus
       Release-Notizen und Diff; Paketformate, Indexspeicher, Abhängigkeiten; keine Spielenamen.
     - Die Zeilen ansehen, die das Werkzeug unter „Von Hand ansehen“ nennt.
   - Prüfen, in WSL mit `source ~/.cargo/env` und `RUSTUP_TOOLCHAIN=1.100.0`:
     ```
     cargo fmt --all
     cargo test -q -p ps5-dump-forge-lz4 -p ps5upload-fpkg -p ps5-dump-forge-core -p ps5-dump-forge-server -p ps5-dump-forge-cli
     ```
   - Lokal committen (englisch, Trailer wie im Projekt, `-c user.email=279990554+strongt1me@users.noreply.github.com`). Der Bau
     nimmt nur Committetes. Pushen des Zweigs nur nach „Ja“.
   - Bauen und einbetten (Git Bash im Projekt):
     ```
     FORGE_OWN_DIR=/home/<name>/forge-own-070 WSLENV=FORGE_OWN_DIR bash tools/build-dumpforge-own.sh --repo /home/<name>/df070
     ```
     Beide Pfade als WSL-Pfade ausschreiben: In Git Bash zeigen `~` und `$HOME` auf den Windows-Ordner. Der Bau ersetzt den Rahmen in `third_party/dump_forge/` und nimmt mit
     `tools/patch_dumpforge.py` den Herstellernamen heraus. Danach nennt er die Angaben, die noch nicht stimmen: in `Makefile`,
     `third_party/dump_forge/ORIGIN.md` (Bau-SHA, nach Patch, Rahmengröße) und `THIRD_PARTY_NOTICES.md`.
     `tools/pack-dumpforge.sh` setzt wieder die Veröffentlichung ein (seit v0.7.4 mit Trophäen-Einträgen).
   - `python -X utf8 tools/dumpforge_ng.py check` muss jetzt die neue NG im Dump Forge der App zeigen.
   - Texte, die die NG von Dump Forge nennen, nachziehen:
     - der Kommentar über `cv_ng_upgrade` in `src/gameconvert.c`
     - `docs/HANDBUCH.md` (Absatz „Neueste NG ins Abbild“) und dieselbe Stelle in `tools/i18n/docs/docs_src.*.json` ×7, danach
       `docs_build.py app`
     - `third_party/dump_forge/ORIGIN.md`, `THIRD_PARTY_NOTICES.md`, `tools/upstream.json` (Text `how` von `dump-forge`)
     - `CHANGELOG.md`

4. **Bauen und prüfen:**
   - Vor dem Bau: `python ~/.claude/skills/ps5-payload-verweise/scripts/pruefe_verweise.py "<Projektordner>"` (0 FEHLER; die eine Stelle „PRÜFEN“ in `src/platform.c` ist bekannt und richtig).
   - `bash tools/build-windows.sh`, danach `bash tools/make_starter.sh` (beide Kacheln).
   - Host-Tests laufen lassen.

5. **Bericht (deutsch):**
   - je Stelle „alt → neu“; was übernommen wurde und was nicht.
   - Getestet und ungetestet getrennt.
   - Der Zweig ist lokal committet und nicht gepusht.
   - Eine Freigabefrage: an die Slim senden und dort mit einer Testkopie ein Abbild mit Packs prüfen. Danach erst committen und
     pushen (App-Repo und Fork-Zweig).

## Konsolentest (nur nach „Ja“, nur an der Slim, nur mit Testkopie)

- **Dump Forge:** ein Abbild mit Packs aus einer Testkopie (`PPSA99995`–`PPSA99998`). Danach `GET /api/v1/ampr-emu` und die
  Indexprüfung der Testkopie: `fakelib/libSceAmpr.sprx` im Abbild nennt die neue NG. `cv_ng_upgrade` hat nichts mehr zu tun, wenn
  Dump Forge schon die neueste mitbringt.
- **Kraken Mount:** Nach dem Senden Kraken Mount über die App neu starten (`/api/v1/kraken` stop und start). Im App-Protokoll
  steht „AMPR EMU NG <x.y.z> in den Ordner von Kraken Mount gelegt.“
- **Aufräumen:** Testkopie und Test-Sicherungen über die App löschen.

## Fallen

- Der WSL-Ordner `~/forge-own` gehört seit dem 16.12.2026 teils root. Deshalb mit `FORGE_OWN_DIR=/home/<name>/forge-own-070 WSLENV=FORGE_OWN_DIR` bauen.
- npm kommt in WSL über corepack, das macht `tools/lib/dumpforge-own-wsl.sh` selbst. Rust braucht `rust-src` und `rustfmt` für die
  Toolchain 1.100.0.
- Das Bauskript nicht ändern, während es läuft.
- Schlägt `patch_dumpforge.py` bei einer neuen Wendung fehl: Regel in `RULES`/`PLAIN` ergänzen (gleiche Länge bei `PLAIN`).
