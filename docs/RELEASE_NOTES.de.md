# PS5 Cooling & System Center – Pro v2.17.0

## Highlights
- **Vorbereitet für neuere Firmware:** Die App, ihre Kacheln und ihr Dump Forge kennen jetzt jede Firmware von 1.00 bis 14.40. Ausprobiert ist weiter nur 12.00.
- **Neue Fassungen von Kraken Mount (0.6.2) und Dump Forge (0.7.2).**
- **Payloads beenden klappt auch bei Programmen, die sich umbenennen**, und die App sagt ehrlich, wenn eines hängt.

## Neu
### Firmware
- **Firmware 14.23 und 14.40:** App und Kacheln sind mit dem PS5-Payload-SDK v0.52 gebaut. Ein Programm startet nur auf einer Firmware, die der Startcode seines SDK kennt.
- **Dump Forge ab Firmware 14.00:** Das eingebaute Dump Forge war noch mit einem älteren SDK gebaut, dessen Startcode bei 13.60 endet. Auf neuerer Firmware konnte es deshalb nicht starten, und mit ihm kein Auftrag, der es braucht. Es ist jetzt ebenfalls mit v0.52 gebaut.

### Payloads
- **Umbenannte Payloads stehen in der Liste** und lassen sich beenden. Bisher zeigte die Seite nur Programme, deren Name auf `.elf` endet. Programme des Systems und Spiele bleiben draußen.

### Fremdbausteine
- **Kraken Mount 0.6.2** startet auf jeder Firmware bis 14.42. Seine eigene Seite nennt bei gesperrtem Start das laufende Spiel und hat in der leeren Bibliothek den Knopf „Rescan“; „Stop“ steht jetzt unter „Settings“ → „Maintenance“.
- **Dump Forge 0.7.2** (eigener Bau mit den Trophäen-Einträgen im PS4-Paket). Auf seiner eigenen Seite gibt es jetzt „Edit and retry“ in der Warteschlange, und es arbeitet ein PS4-Update ein, das als Ordner vorliegt.
- **ShadowMountPlus 1.7beta13b** ist gegengelesen: Es setzt fehlende Ausführungsrechte in Spielordnern auf der internen SSD und der M.2-SSD jetzt selbst. Das steht auch im Handbuch.

## Verbesserungen
- **Spielstände im Browser:** „Aktualisieren“ und links daneben „Zur Übersicht“ stehen jetzt in der Zeile der Reiter statt in einer eigenen Zeile darunter.

## Fehlerbehebungen
- **Hängendes Payload:** Hält die Konsole ein abgestürztes Programm fest, meldete die App trotzdem „beendet“. Jetzt sagt sie, dass erst ein Neustart der Konsole es beendet.
- **Payload-Liste, Versionsnummern:** Ein Buchstabe hinter einer Vorabfassung zählt jetzt als neuer (1.7beta13b nach 1.7beta13); bisher wäre dieses Update nicht angeboten worden. ShadowMountPlus 1.7beta13b trägt auf GitHub versehentlich die Marke „1.17beta13b“; die App liest sie richtig.

## Hinweise
- **Aktualisieren:** „Jetzt aktualisieren“ in der App genügt (ab v2.8.0). Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden.
- **An einer PS5 Slim ausprobiert (Firmware 12.00):** beide Kacheln, die neue Knopfzeile der Spielstand-Seite, das Beenden eines umbenannten Payloads, Kraken Mount 0.6.2 mit gestarteten Spielen, mit Dump Forge 0.7.2 gebaute Pakete: ein PS5-Paket und PS4-Pakete in den Stufen „Ausgewogen“ und „Kleinste“ (aus 5,0 GB wurden je rund 1,63 GB; beide starteten über Kraken Mount ohne Trophäen-Fehler).
- **Nicht ausprobiert:** jede Firmware ab 14.00 – wer eine solche Konsole hat, hilft mit einer kurzen Rückmeldung sehr. Die Meldung zum hängenden Payload und die Versionsnummern der Payload-Liste sind nur am PC geprüft, ShadowMountPlus 1.7beta13b ist nur gelesen.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.17.0.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Für diese Fassung besonders:
- **EchoStretch** für das PS5-Payload-SDK v0.52, **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK, auf dem es aufbaut,
- **quer3q** für Kraken Mount, Dump Forge und AMPR EMU NG,
- **drakmor** für ShadowMountPlus,
- **itsPLK** für den Payload Manager.

Und den Testern, die Fehler melden, ihre Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.16.0...v2.17.0
