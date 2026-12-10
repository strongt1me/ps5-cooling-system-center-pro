# PS5 Cooling & System Center – Pro v2.10.2

## Highlights
- **Vor dem Aktualisieren sehen, was neu ist:** „Jetzt aktualisieren“ nennt zuerst die Highlights der neuen Version.
- **Eine neue Version meldet die Konsole einmal** links oben – auch wenn die App nicht offen ist.
- **Vollbild-App:** „Jetzt aktualisieren“ ist auch der erste Eintrag im Options-Menü, von jeder Seite aus erreichbar.

## Neu
- Die Rückfrage von „Jetzt aktualisieren“ zeigt zuerst „Neu in v…“ mit den Punkten unter „Highlights“ des Release-Textes auf GitHub – in der Weboberfläche und in der Vollbild-App; deutsch, in den anderen Sprachen englisch.
- Findet die tägliche Suche eine neue Version, meldet die Konsole sie einmal links oben. Hat die offene App sie schon gezeigt, kommt keine Meldung.
- Jede Suche schreibt eine Zeile ins Protokoll, mit ihrem Anlass (täglich, beim Öffnen, Knopf).
- Vollbild-App: „Jetzt aktualisieren“ steht oben im Options-Menü, die Seitenleiste ist dafür nicht mehr nötig; im Kopf steht neben der neuen Version „(Options-Taste)“.

## Verbesserungen
- Der Hinweis zu „Nach neuen Versionen suchen“ nennt die Suche beim Öffnen und die Meldung der Konsole, jetzt auch übersetzt.
- Neue Bildschirmfotos im Handbuch (7 Sprachen) und in der README, mit der neuen Kühlungsseite und der aktuellen Version.

## Hinweise
- **Aktualisieren:** Ab v2.8.0 genügt „Jetzt aktualisieren“ in der App (bis v2.10.0 steht der Knopf im Hinweis ganz oben auf der Seite). Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden.
- **An der Konsole erprobt (Firmware 12.00):** Mit einer Testfassung, die sich als v2.10.0 ausgab, fand die tägliche Suche v2.10.1, die Konsole meldete sie einmal, und „Jetzt aktualisieren“ stand oben im Options-Menü der Vollbild-App. Die Konsole liest die Highlights aus dem Release-Text auf GitHub richtig (deutsch und englisch). An der Slim erschien beim Aktualisieren von v2.10.1 auf v2.10.2 „Neu in v2.10.2“.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.10.2.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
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

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.10.1...v2.10.2
