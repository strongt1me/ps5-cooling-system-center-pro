# PS5 Cooling & System Center – Pro v2.8.0

## Highlights
- **Aktualisieren aus der App:** Einmal am Tag fragt die App GitHub nach einer neuen Version und zeigt einen Hinweis – im Browser und in der Vollbild-App. „Jetzt aktualisieren“ lädt die App und nur die Kacheln, die schon auf der Konsole sind, prüft jede Datei und startet die neue Version. Ohne Klick wird nichts installiert.
- **Browser der Konsole:** Die O-Taste geht jetzt zurück (schließt Fenster, im Dateimanager einen Ordner hoch). Der Browser schließt nur noch bei langem Druck.
- **Die Vollbild-App holt den Browser ein:** Temperaturverlauf, Dump-Einstellungen je Spiel im Reiter Disc, weitere Einstellungen.
- **Am Auswerfen eines Laufwerks ist nichts geändert.**

## Neu
### Aktualisieren aus der App (Browser und Vollbild-App)
- Schalter **Nach neuen Versionen suchen** (ab Werk an; Browser: unter der Betriebsart, Vollbild-App: Kühlung → Einstellungen → Aktualisierung). **Jetzt suchen** fragt sofort.
- Gibt es eine neuere Release, zeigt der Browser einen Hinweis mit **Was ist neu?**, **Jetzt aktualisieren** und **Später** (ein Tag Ruhe). Die Vollbild-App fragt einmal mit einem Fenster, das die Dateien und ihre Größe nennt.
- **Jetzt aktualisieren** lädt die App-ELF und nur die Kacheln, die schon installiert sind (nur Vollbild, nur Browser oder beide). Jede Datei wird mit der SHA-256-Prüfsumme von GitHub verglichen; zu wenig Platz oder eine falsche Datei brechen ab, ohne etwas zu ersetzen.
- Zuerst werden die Kacheln ersetzt (die Vollbild-Kachel erst, wenn sie geschlossen ist), dann geht die neue ELF an den Lader auf Port 9021. Der Lader selbst wird nie ersetzt.
- Läuft ein Auftrag (Kopieren, Packen, Sichern …), beginnt die Aktualisierung nicht; beginnt einer während des Ladens, wartet die App auf ihn (bis zu 30 Minuten).
- **Wichtig:** Dies ist die erste Version mit dieser Funktion. v2.8.0 einmal von Hand installieren; ab dann kann sich die App selbst aktualisieren.

### Browser der Konsole: O-Taste
- Schließt, was zuletzt geöffnet wurde (Fenster, Infokasten, Menü, Aufgeklapptes, Suche), im Dateimanager geht sie Ordner für Ordner hoch.
- Ist nichts mehr offen, erscheint „Browser schließen?“; die O-Taste lange gedrückt schließt den Browser von überall.
- Nur im Browser der Konsole; Handy und PC sind unverändert.

### Vollbild-App
- **Kühlung → Verlauf:** der Langzeitverlauf wie die Browser-Karte (bis zu 24 Stunden, Höchstwerte, Lücken, wo die Konsole im Ruhemodus oder aus war).
- **Reiter Disc:** Jedes Spiel in der Dump-Warteschlange hat eigene Einstellungen (Entschlüsseln, FSELF, Backport, Aufteilung von PS4-Spiel und Update).
- **Einstellungen:** „Anzeige per Mikrofon-Taste“, „Lüfterwert erneut setzen“ und „Kühlleistung aufbewahren“ (Experte).
- Paket-Warteschlange „Alle entfernen“, gespeicherte Store-Payloads löschen, feinere Schritte beim Übertemperaturschutz.

## Verbesserungen
- **„Behalten je Spiel“ senken** (automatische Sicherungen): Beide Oberflächen sagen vorher, wie viele ältere Sicherungen wegfallen.
- **Namensvorlage beim Konvertieren:** `{title}` und `{source}` gehen wie `{titel}` und `{quelle}`.
- **Browser:** größere Klickflächen (Schließen-Knöpfe, Haken, Lüfter-Schieber, kompakte Spielkarten), Payload-Zeilen zeigen immer Größe und Datum, kompakte Karten passen am schmalen Handy wieder in eine Zeile.
- **Payload Manager 0.6.6:** Schlägt die Namensauflösung der Konsole fehl, fragt die App auch die an der Konsole eingestellten DNS-Server.
- **Schriften der Vollbild-App** mit stb_truetype 1.28 gebacken (volle Unterschneidung).
- Viele Darstellungs-Korrekturen in sieben Sprachen in Browser und Vollbild-App.

## Fehlerbehebungen
- **Abbilder direkt bearbeiten (AMPR EMU/Index in `.ffpkg`/`.ffpfs`):** Ein unterbrochenes Schreiben wird immer zurückgespielt, ein halb geschriebenes Abbild wird nie wieder eingehängt, ein gerade unlesbares Journal bleibt liegen statt umbenannt zu werden; zwei Abstürze mit kaputten Abbildern, gefunden per Fuzzing, sind behoben.
- **Automatisch sichern:** „Behalten je Spiel“ entfernt nur Sicherungen dieser Konsole und derselben Benutzer (vorher konnten Sicherungen einer anderen Konsole auf demselben Laufwerk wegfallen); ein während der Sicherung gestartetes Spiel verwirft sie nicht mehr.
- **Reiter Disc:** Dump löschen prüft, dass es noch derselbe Dump ist (ein anderer Stick mit gleichem Ordnernamen bleibt unberührt).
- **Dump auf USB:** Die Platzprüfung rechnet in ganzen Clustern des Ziels; ein Dump scheitert nicht mehr kurz vor dem Ende.
- **Power-Optionen:** „Ruhemodus“ nimmt den Weg über die Systemoberfläche nur, wenn der Ruhemodus sicher eingeschaltet ist.
- **Nachtmodus**, in der Vollbild-App gespeichert, behält jetzt die Zeitzone der Konsole.
- Paket teilen, zstd-/LZ4-Packen und ShadowMountPlus mit vielen Titeln (bis 4096) sind robuster.

## Hinweise
- **Auswerfen:** Das Auswerfen und die Auswerfen-Knöpfe sind unverändert.
- **An der Slim erprobt (Firmware 12.00):** Aktualisierung von 2.6.9 auf 2.7.0 samt beiden Kacheln; Abbrechen beim Laden; Ablehnung bei laufendem Auftrag; Warten auf einen während des Ladens begonnenen Auftrag; offene Vollbild-App (ihre Kachel wurde nach dem Schließen ersetzt). Dump Forge 0.6.2 baute ein FPKG (geprüft). O-Taste im Browser der Konsole, automatisch sichern und AMPR EMU NG direkt in ein `.ffpkg`.
- **Am PC:** 60 Host-Tests und 436 Tests der Vollbild-App grün; zwei Fuzzer für das Lesen und Bearbeiten von Abbildern.
- Die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus dieser Release neu kopieren (die Vollbild-App muss dafür geschlossen sein). Danach eine offene Webseite einmal neu laden.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.8.0.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Besonders:
- **drakmor** für ShadowMountPlus, über das die App USB-Laufwerke auswirft,
- **quer3q** für Kraken Mount, Dump Forge und AMPR EMU NG,
- **itsPLK** für den Payload Manager,
- **BlackBearReloaded** für ps5-homebrew-ui, auf dem die Vollbild-App aufbaut,
- **PSBrew** für MkPFS,
- **abcde6543** für PS5-NTFS-BROWSER,
- **gasb07** für PS4Mount,
- **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK.

Und an die Tester, die Fehler melden, ihre Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.7.0...v2.8.0
