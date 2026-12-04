# PS5 Cooling & System Center – Pro v2.5.2

## Highlights
- **USB-Laufwerke bekommen ohne eigenen Schalter keinen Befehl mehr:** Die Temperaturabfrage an USB-Laufwerke (seit v2.4.0) hängt jetzt an der neuen Zusatzabfrage **„USB-Laufwerkstemperatur“** (System → Zusatzabfragen, im Browser und in der Vollbild-App). Sie ist nach dem Update aus. „Voll“, die Diagnose-Knöpfe und ein importiertes Profil schalten sie nicht ein.

## Verbesserungen
### Auswerfen
- **Anlass:** Ein Tester mit Firmware 4.03 meldet seit v2.4.0 Abstürze beim Auswerfen einer USB-SSD; ein USB-Stick lässt sich auswerfen. Die Ursache ist nicht belegt. Die Temperaturabfrage ist der einzige neue Zugriff auf ein USB-Gerät seit v2.3.2. Bis v2.5.1 ging sie mit „Laufwerkstelemetrie“ hinaus, und die schalteten „Preset Voll“, „Diagnose 10 Min.“ und ein importiertes Profil mit ein.
- Ohne den neuen Schalter sendet die App an kein USB-Laufwerk einen Befehl, wie vor v2.4.0. Auf der Karte „Laufwerkstelemetrie“ steht dann, dass die Abfrage aus ist. Die Temperatur der M.2-Erweiterung bleibt bei „Laufwerkstelemetrie“.
- Der Disc-Beobachter fragt das Disc-Laufwerk nicht, solange ein USB-Laufwerk ausgeworfen wird und eine Minute danach.
- Die Suche nach NTFS-Laufwerken öffnet eine von der Konsole ausgeworfene Platte nicht, bis sie abgezogen oder neu angemeldet ist.
- Das Protokoll nennt vor jedem Auswerfen, wie oft die App USB-Laufwerke nach der Temperatur gefragt hat und wann zuletzt.

## Hinweise
- **Wer die Temperatur von USB-Laufwerken weiter sehen will,** schaltet „Laufwerkstelemetrie“ und „USB-Laufwerkstemperatur“ ein. Stürzt die Konsole beim Auswerfen ab, den neuen Schalter aus lassen.
- **An der Slim erprobt (FW 12.00, ShadowMountPlus lief):** Ohne den Schalter bekam kein USB-Laufwerk einen Befehl. Mit dem Schalter meldete eine USB-SSD 44 °C; danach wurde sie ausgeworfen, ohne Absturz. Auf Firmware 4.03 ist diese Fassung nicht erprobt.
- Die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (dafür muss die Vollbild-App geschlossen sein). Eine offene Webseite danach einmal neu laden.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.5.2.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung (Deutsch) |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Besonders **drakmor** für ShadowMountPlus, über das die App USB-Laufwerke auswirft, **quer3q** für Kraken Mount, Dump Forge und AMPR EMU NG, **abcde6543** für PS5-NTFS-BROWSER, **gasb07** für PS4Mount, **itsPLK** für den Payload Manager sowie **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK. Und an die Tester, die Abstürze melden.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.5.1...v2.5.2
