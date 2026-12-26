# PS5 Cooling & System Center – Pro v2.17.6

## Highlights
- **Unvollständige PS4-Pakete erkennt die App vor der Installation** und nennt, wie viel fehlt.
- **Beim Kopieren von einem FTP-Server** fehlen keine Ordner mehr, ohne dass es gemeldet wird.

## Fehlerbehebungen
- **Unvollständige PS4-Pakete:** Wurde eine PS4-Paketdatei (Spiel oder Update) noch kopiert oder brach das Kopieren ab, sah sie für die App wie ein ganzes Paket aus, und die Installation scheiterte erst an der Konsole. Die App vergleicht jetzt die Dateigröße mit der Angabe im Paket selbst, installiert ein unvollständiges nicht und nennt, wie viel fehlt. Das gilt auch für geteilte Pakete und für Pakete, die vom Browser kommen. PS5-Pakete und Zusatzinhalte prüft sie so nicht.
- **Ordner von einem FTP-Server kopieren:** Konnte der Server einen Unterordner nicht öffnen, hielt ihn der Dateimanager für leer und meldete die Kopie als fertig, obwohl der Inhalt fehlte. Jetzt bricht der Auftrag vor dem Kopieren ab und nennt den Grund. Die Meldung erscheint auch, wenn du so einen Ordner öffnest oder seine Größe wissen willst. Wirklich leere Ordner gehen weiter wie bisher.
- **Vollbild-App, Packen mit LZ4 oder zstd:** Fehlte einem Spiel der AMPR-Index, stand in der Zeile „Plan“ die Aufforderung, ihn zuerst zu bauen. Das Packen baut ihn selbst, und das sagt die Zeile jetzt auch.

## Hinweise
- **Aktualisieren:** „Jetzt aktualisieren“ in der App genügt (ab v2.8.0). Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden.
- **An einer PS5 Slim ausprobiert (Firmware 12.00):** Ein absichtlich gekürztes PS4-Paket wurde abgelehnt, auf der Konsole liegend und vom PC gesendet, vollständige Pakete nicht. Ein Ordner, den ein öffentlicher FTP-Server nicht öffnet, wurde gemeldet; normale und leere Ordner wurden wie bisher kopiert.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.17.6.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Für diese Fassung besonders [phantomptr](https://github.com/phantomptr): PS5Upload 14.0.7 gab den Anstoß zu beiden Prüfungen.

Und den Testern, die Fehler melden, ihre Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.17.5...v2.17.6
