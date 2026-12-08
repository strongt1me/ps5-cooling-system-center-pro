# PS5 Cooling & System Center – Pro v2.7.0

## Highlights
- **Spielstände automatisch sichern:** Auf Wunsch sichert die App die Spielstände eines Spiels von selbst, sobald es beendet ist – aber nur, wenn sie sich geändert haben.
- **Nur die neuesten behalten:** „Behalten je Spiel“ (0 bis 100, ab Werk 10) räumt ältere automatische Sicherungen eines Spiels selbst weg. Von Hand angelegte Sicherungen bleiben immer.
- **ProsperoEden-Spielstände:** Ist der Emulator ProsperoEden auf der Konsole, lassen sich seine Spielstände sichern, prüfen und zurückspielen wie die anderen.
- **Am Auswerfen eines Laufwerks ist nichts geändert.**

## Neu
### Automatisch sichern (Spielstände)
- Browser: Karte „Automatisch sichern“. Vollbild-App: Zeile „Nach dem Spielende sichern“ über den Sicherungen (X-Taste schaltet, Quadrat-Taste öffnet Ziel und „Je Spiel“). Ab Werk aus.
- Beim Start eines Spiels merkt sich die App den Stand seiner Spielstände (Name, Größe und Zeit jeder Datei; gelesen wird nichts). 20 Sekunden nach dem Ende vergleicht sie neu und sichert nur die Benutzer, deren Spielstände sich geändert haben.
- Es ist dieselbe Sicherung wie von Hand: zurückgelesen und mit SHA-256 geprüft, in der Liste mit der Marke „automatisch“, Ordner `<Zeit>_auto_<Titel-ID>`.
- Ziel: eines der Laufwerke der Liste, auch die interne SSD. Fehlt es beim Spielende, sagen es Verlauf und Karte.
- Läuft gerade ein anderer Vorgang, versucht die App es alle 30 Sekunden wieder (höchstens zehn Minuten, bis zu acht wartende Spiele). Wird die App in dieser Zeit neu gestartet (etwa durch eine neue ELF), holt sie die Sicherung nach.
- Apps wie YouTube werden nicht beobachtet.

### ProsperoEden-Spielstände
- Erscheinen als eigener Eintrag „ProsperoEden“ in der Gruppe „ProsperoEden-Spiele“, sobald der Emulator auf der Konsole ist (als `PPSA99008` oder `PPSA99016`).
- Sichern, Prüfen, Zurückspielen (mit Sicherung des Stands davor) und automatisch Sichern gehen wie bei den anderen Spielen.
- Es sind gewöhnliche Dateien: Löschen, „Als ZIP“ und Einspielen gibt es dafür nicht, das geht im Dateimanager.

## Verbesserungen
- Die Liste zeigt die 100 neuesten Sicherungen (vorher 40). Die App liest die Prüfliste jeder Sicherung nur noch einmal, die Seite lädt dadurch auch mit vielen Sicherungen schnell.

## Fehlerbehebungen
- **Übersetzungen:** 224 Texte je Sprache (Meldungen zu AMPR-Index, APR-EMU und „direkt ins Abbild“) aus v2.6.0 standen im Wörterbuch an der falschen Stelle und blieben deshalb deutsch. Sie sind jetzt übersetzt.
- Ein fehlendes internes Ziel heißt im Auswahlfeld „Interne SSD“ wie überall sonst.

## Hinweise
- **Auswerfen:** Das Auswerfen und die Auswerfen-Knöpfe sind unverändert.
- **An der Slim erprobt (Firmware 12.00):** Automatisch sichern mit einem PS5-Spiel: ohne Änderung „nicht geändert“, nach dem Ende die Sicherung (geprüft), „Behalten je Spiel“ 1 räumt die ältere weg, andere Sicherungen bleiben.
- **An der Pro erprobt:** ProsperoEden erkannt, von Hand und automatisch gesichert und geprüft, zurückgespielt – auch in einen fehlenden Spielordner. Die neuen Ordner bekommen dieselben Rechte und denselben Eigentümer wie die des Emulators, die Dateien sind byte-gleich. Dass der Emulator danach im Spiel speichert, ist nicht ausprobiert.
- **Am PC:** neue Prüfung `test/saveauto` mit 108 Prüfungen (läuft auch auf GitHub), die übrigen Spielstand-Prüfungen weiter grün.
- Die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus dieser Release neu kopieren (die Vollbild-App muss dafür geschlossen sein). Danach eine offene Webseite einmal neu laden.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.7.0.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Besonders:
- **earthonion** für Garlic SaveMgr, dessen Funktionen die Idee zum automatischen Sichern und zu den ProsperoEden-Spielständen gaben (übernommen sind nur die Ideen, kein Code),
- **drakmor** für ShadowMountPlus, über das die App USB-Laufwerke auswirft,
- **quer3q** für Kraken Mount, Dump Forge und AMPR EMU NG,
- **PSBrew** für MkPFS,
- **abcde6543** für PS5-NTFS-BROWSER,
- **gasb07** für PS4Mount,
- **itsPLK** für den Payload Manager,
- **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK.

Und an die Tester, die Fehler melden, ihre Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.6.0...v2.7.0
