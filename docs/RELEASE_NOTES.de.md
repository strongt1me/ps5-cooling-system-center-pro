# PS5 Cooling & System Center – Pro v2.3.0

## Highlights
- **Weboberfläche von Kraken Mount mit einem Klick.** Der Reiter KrakenMount hat oben neben „Jetzt suchen“ den Knopf „Weboberfläche von Kraken Mount“, der die eigene Seite von Kraken Mount öffnet (Port 8097: Einstellungen, Suchordner, Spiele). In der Vollbild-App steht er im Dreieck-Menü von KrakenMount und öffnet die Seite im Browser der Konsole. Grau, solange Kraken Mount nicht läuft.
- **Die Medien-Kachel kommt wieder.** Wer nur die ELF sendet, bekommt einmal eine einfache Medien-Kachel. Wurde sie im Menü der PS5 gelöscht, legte die App sie nie wieder an – die Notiz `tile-auto` musste von Hand gelöscht werden. Jetzt merkt die App beim Start, dass die Kachel fehlt, und legt sie eine Minute später neu an.

## Fehlerbehebungen
- Der Satz, den der Payload-Store vor dem Laden seiner Liste zeigt, blieb in allen Sprachen deutsch; jetzt ist er übersetzt.

## Hinweise
- **An der Konsole:** Slim und Pro liefen diesen Stand. Der Knopf öffnet auf beiden die Seite von Kraken Mount (Port 8097 antwortet). Die Medien-Kachel an der Pro erprobt: angelegt, im Menü der PS5 gelöscht, ELF erneut gesendet – nach einer Minute wieder da. In der Vollbild-App öffnet der Menüpunkt die Weboberfläche von Kraken Mount ebenfalls im Browser der Konsole (an der Konsole erprobt).
- **Am PC geprüft:** 51 Host-Tests mit Lüfter-Simulation, 407 Tests der Vollbild-App.
- Die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein). Danach eine offene Webseite einmal neu laden.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.3.0.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung (Deutsch) |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Besonders **quer3q** für Kraken Mount, Dump Forge und AMPR EMU NG, **itsPLK** für den Payload Manager, **drakmor** für ShadowMountPlus, **abcde6543** für PS5-NTFS-BROWSER, **gasb07** für PS4Mount sowie **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.2.0...v2.3.0
