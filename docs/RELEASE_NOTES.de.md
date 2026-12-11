# PS5 Cooling & System Center – Pro v2.12.0

## Highlights
- **Ein vom PC hochgeladener Payload steht sofort in der Liste** – kein Neuladen der Seite mehr.
- **Ziehen und Ablegen:** ELF-Dateien lassen sich am PC direkt auf „Gespeicherte Payloads“ ziehen.
- **Rückgängig für Berechtigungen** im Dateimanager.
- **Neue Spiele stehen nach etwa 2 Sekunden in der Spieleliste** statt nach bis zu 15.

## Neu
### Payloads
- Nach „Vom PC importieren“ steht der neue Payload sofort in der Liste. Vorher erschien er erst nach einem Neuladen der Seite. Das gilt auch für Payloads, die über Dateimanager, FTP oder den Payload-Store in den Ordner kommen, und für die Vollbild-App.
- Am PC lassen sich `.elf`-Dateien auf „Gespeicherte Payloads“ ziehen – wie „Vom PC importieren“ (mit Rückfrage, bevor eine gleichnamige Datei ersetzt wird).

### Dateimanager: Berechtigungen rückgängig machen
- Die App merkt sich die alten Rechte der letzten Änderung – den Eintrag selbst und bei „Auch für alles darin“ jede Datei und jeden Ordner darin (bis 50.000 Einträge).
- Browser: Nach dem Ändern bleibt das Fenster mit dem Ergebnis und **„Rückgängig: zurück auf …“** offen; beim nächsten Öffnen der Berechtigungen desselben Eintrags steht der Knopf dort wieder. Vollbild-App: **„Rückgängig“** oben im Menü „Berechtigungen“.
- Zurückgesetzt wird nur derselbe Eintrag: Wurde er inzwischen verschoben, gelöscht oder liegt auf einem anderen Laufwerk, lehnt die App ab. Ein Neustart der App vergisst die gemerkten Rechte.

### Spieleliste
- Ein Spiel, das ShadowMountPlus nach dem Kopieren über Dateimanager oder FTP anmeldet, erscheint jetzt nach etwa 2 Sekunden statt nach bis zu 15. Die App schaut dafür nur auf einen kleinen Änderungszähler der App-Datenbank der Konsole und liest die Liste neu, sobald er sich ändert.

## Hinweise
- **Aktualisieren:** „Jetzt aktualisieren“ in der App genügt (ab v2.8.0). Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden.
- **An der Konsole erprobt (Firmware 12.00):** Ein im PC-Browser abgelegter Payload stand nach 1,2 s in der Liste; die Rechte eines Testordners mit Unterordnern wurden geändert und exakt zurückgesetzt; ohne Änderung liest die App die Spieleliste weiter nur alle 15 s neu.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.12.0.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
Nutzer haben die sofort aktuelle Payload-Liste, das Ablegen von Payloads und „Rückgängig“ für Berechtigungen vorgeschlagen – danke!
An alle, deren Arbeit in der App steckt oder sie möglich macht – die vollständige Liste steht in der App unter „Credits“ bzw. Profil → Danksagung. Besonders:
- **quer3q** für Kraken Mount, AMPR EMU NG und Dump Forge,
- **drakmor** für ShadowMountPlus,
- **BlackBearReloaded** für den ProsperoStore und ps5-homebrew-ui, auf dem die Vollbild-App aufbaut,
- **itsPLK** für den Payload Manager,
- **PSBrew** für MkPFS,
- **abcde6543** für PS5-NTFS-BROWSER,
- **gasb07** für PS4Mount,
- **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK.

Und an die Tester, die Fehler melden, Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.11.0...v2.12.0
