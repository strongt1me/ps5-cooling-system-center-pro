# PS5 Cooling & System Center – Pro v2.14.0

## Highlights
- **Kraken Mount 0.5.1 spielt PS4-Spiele:** PS4-Spielordner, -Abbilder und fake-signierte PS4-Spielpakete (`.pkg`) laufen ohne Installation – von der internen SSD, von USB und jetzt auch von der M.2-SSD.
- **PS4-Spiele von der M.2-SSD:** Ein PS4-Paket auf der M.2 startet jetzt, statt mit 0x80b2150f abzubrechen. Die Korrektur stammt aus diesem Projekt und steckt mit drei weiteren in Kraken Mount 0.5.1.
- **PS4Mount ist nicht mehr in der App.** Eine neue Karte übergibt alte PS4Mount-Spiele in einem Schritt an Kraken Mount.
- **PS4-Spiele für Kraken Mount kopieren und konvertieren**, auf jedes Laufwerk, im Browser und in der Vollbild-App.

## Neu
### Kraken Mount und PS4-Spiele
- Kraken Mount 0.4.5 → **0.5.1**: PS4-Spielordner und -Abbilder werden wie PS5-Spiele angemeldet, ein fake-signiertes PS4-Spielpaket ohne Installation. Update- und DLC-Pakete stehen im Reiter „Installieren“ der Weboberfläche von Kraken Mount. Die App zeigt solche Spiele im Reiter KrakenMount als „PS4-PKG“. Beim Start zeigt Kraken Mount sofort die Liste seines letzten Suchlaufs, und Homebrew mit einer PPSA- oder CUSA-Titel-ID darf wieder auf USB-Laufwerke und die M.2 schreiben.
- **Korrekturen aus diesem Projekt in Kraken Mount 0.5.1:** Liegt ein Paket außerhalb der Pfade, die die Konsole beim Start annimmt (die M.2 ist `/mnt/ext1`), trägt Kraken Mount seinen Einhängepunkt `/user/app/<Titel-ID>/app.pkg` ein (quer3q/kraken-mount#163). USB und interne SSD bleiben unverändert.
- Drei weitere Korrekturen aus diesem Projekt stecken ebenfalls in 0.5.1: Installierte PS4-Spiele ohne Metadaten-Dateien (Erweiterung, FW 13.60) bekommen Name und Bilder aus ihrem `app.pkg` (quer3q/kraken-mount#165), und unter Firmware 6.00 meldet Kraken Mount nicht mehr über InstallAll an, das auf 4.50 und 5.50 die App-Datenbank der Konsole als beschädigt markieren ließ (quer3q/kraken-mount#166). Vor dem Ruhemodus löst es jetzt auch PS4-Pakete auf USB-Laufwerken, die bisher eingehängt blieben, während ihr Laufwerk abgeschaltet wird (quer3q/kraken-mount#168); ein PS4-Spiel, das gerade von USB läuft, wird vorher beendet, wie PS5-Spiele von USB.
- **Kopieren und Konvertieren nach „B · Spielbar mit Kraken Mount“** geht jetzt auch für PS4-Spiele, auf jedes Laufwerk. Für ShadowMountPlus und als Sicherung kommt das Abbild eines PS4-Spiels (Ordner oder Abbild) weiter nur auf USB oder M.2.

### Alte PS4Mount-Spiele übergeben
- Der Reiter KrakenMount zeigt die Karte „Alte PS4Mount-Spiele“. „An Kraken Mount übergeben“ nimmt bei jedem Spiel die alte Anmeldung heraus und verschiebt Spiel, Updates und Zusatzinhalte auf demselben Laufwerk nach `Kraken-Games/<Name> [<Titel-ID>]/`; Kraken Mount meldet es danach neu an. Ohne Übergabe starten die alten Kacheln nach einem Neustart der Konsole nicht mehr. Vorher nennt ein Fenster die Spiele und was gelöscht wird (die alten Kacheln, Haltordner und Merkdateien von PS4Mount); die Pakete werden nur verschoben.

## Verbesserungen
- Vollbild-App, System → Konsole: Die Schalter „App-Aktualisierung“, „Anzeige per Mikrofon-Taste“ und „Spiel im Hintergrund pausieren“ zeigen sofort ihren echten Stand, auch wenn die App direkt im Reiter System geöffnet wurde.
- „Spiel im Hintergrund pausieren“ und „Anzeige per Mikrofon-Taste“ stehen jetzt unter System → „Weitere Einstellungen“.
- Die neueste AMPR EMU NG der App (0.5.3) kommt in ein fertiges Abbild mit Packs, über den Bearbeitungsauftrag von Dump Forge, und wird zur Kontrolle zurückgelesen.
- Dump Forge 0.6.3 → **0.6.4**. Ein Startprogramm `.bin` direkt im Spielordner bleibt beim Packen lose.
- Löschen sehr großer Ordner: Fenster und Auftragskarte zählen Dateien und Ordner, der Balken bewegt sich mit beiden, und das Zählen endet nach höchstens 60 s.
- Ein einzeln gesendetes Kraken Mount behält seine eigene Einstellungsdatei; die Kacheln der App in `homebrew` starten damit auch ohne ShadowMountPlus.
- Kopieren und Löschen von Ordnern mit sehr vielen Dateien lässt die Seite nicht mehr stehen: Das Zählen ist der erste Schritt des Auftrags und lässt sich abbrechen.
- Der Schalter für die Suche nach neuen Versionen steht jetzt unter System und heißt „Nach neuen PS5 Cooling & System Center Versionen suchen“.

## Fehlerbehebungen
- Der Reiter KrakenMount nennt die Laufwerke wie der Rest der App („Interne SSD“, usb0, usb1 …, „M.2-Erweiterung“), nicht mehr „USB 1“ für usb0.
- Wer den aus der Vollbild-App geöffneten Browser mit langem Druck auf O schließt, landet wieder in der Vollbild-App (nur wenn sie noch läuft), nicht auf dem Startbildschirm.
- Konvertieren mit „Original danach“: Scheiterte das Einsetzen der neuesten NG, nachdem Dump Forge die Bearbeitung angenommen hatte, konnte das Original gelöscht werden. Jetzt liest die App das Abbild nach und behält das Original, wenn es nicht sicher heil ist.
- Einfügen aus der Merkliste: Die Merkliste wird erst vergessen, wenn das Kopieren fertig ist, nicht mehr auch bei „nicht genug Platz“ oder Abbrechen beim Zählen.
- 16 Meldungen von Kraken Mount, der NG im Abbild und „O lang“ waren noch nicht übersetzt.
- Ein PS4-Spiel von Kraken Mount galt an einigen Stellen als installiertes Spiel. War Kraken Mount aus oder beschäftigt, hätte „Spiel löschen“ es von der Konsole deinstallieren lassen können; jetzt lehnt die App ab und nennt den Grund, wie bei jedem Kraken-Spiel.
- Vollbild-App: Ziel B sagt bei PS4-Spielen nicht mehr „nicht auf der M.2-Erweiterung“.
- Dateimanager im Browser: „Hier einfügen“ bleibt gesperrt, solange das eingefügte Kopieren läuft.
- Dateimanager, Verschieben auf demselben Laufwerk: Der Auftrag zählt den verschobenen Ordner nach dem Umbenennen nicht noch einmal (dieses Zählen hatte keine Frist und ließ sich nicht abbrechen).
- Dateimanager, Platzprüfung: Einträge, die auf demselben Laufwerk nur umbenannt werden, zählen nicht mehr zum gebrauchten Platz; ein großer Ordner lässt sich innerhalb eines Laufwerks verschieben, ohne „nicht genug Platz“.
- Löschen: Konnte beim Zählen ein Ordner nicht gelesen werden, nennt das Fenster die Zahlen als „mindestens“.
- Ein PS4-Spiel für ShadowMountPlus kopieren (Ziel A): nur noch auf USB oder M.2, nicht mehr in den Speicher der Konsole, dieselbe Regel wie beim Konvertieren (ein PS4-Titel von dort bringt die Konsole zum Absturz).
- Dateimanager im Browser: Nach einem gescheiterten oder abgebrochenen Einfügen bleibt die Merkliste und lässt sich wieder einfügen.
- Alte PS4Mount-Spiele, die bis zum Neustart der Konsole noch eingehängt sind, zeigen ohne ShadowMountPlus in der Bibliothek wieder ihre Marke.

## Hinweise
- **Aktualisieren:** „Jetzt aktualisieren“ in der App genügt (ab v2.8.0). Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden.
- **An der Konsole ausprobiert (Firmware 12.00):** PS4-Pakete von USB und von der M.2-SSD, ein PS4-Abbild von der internen SSD und von der M.2-SSD und ein PS4-Ordner von der internen SSD und von der M.2-SSD starteten und liefen (Testkopien); die Übergabe alter PS4Mount-Spiele samt Updates und Zusatzinhalten, mit der neuen Rückfrage davor (Abbrechen und Übergeben, im Browser und in der Vollbild-App); DLC eines übergebenen Spiels über den Reiter „Installieren“ von Kraken Mount installiert; Ruhemodus mit einem PS4-Paket auf USB sowie das USB-Laufwerk ohne Auswerfen abgezogen, im Leerlauf und während ein PS4-Spiel davon lief (ungeprüft ist nur ein Laufwerk, das länger als 300 s fehlt).
- Solange ShadowMountPlus läuft, durchsucht Kraken Mount nur die Ordner `Kraken-Games`.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.14.0.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Besonders:
- **quer3q** für Kraken Mount, AMPR EMU NG und Dump Forge,
- **gasb07** für PS4Mount, dessen PS4-Fake-Installation in Kraken Mount weiterlebt,
- **drakmor** für ShadowMountPlus,
- **BlackBearReloaded** für den ProsperoStore und ps5-homebrew-ui, auf dem die Vollbild-App aufbaut,
- **itsPLK** für den Payload Manager,
- **PSBrew** für MkPFS,
- **abcde6543** für PS5-NTFS-BROWSER,
- **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK.

Und den Testern, die Fehler melden, ihre Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.13.0...v2.14.0
