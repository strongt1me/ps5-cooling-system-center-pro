# PS5 Cooling & System Center – Pro v2.17.4

## Highlights
- **Von einem Nutzer auf Firmware 14.23 und 14.42 getestet:** App, Vollbild-Kachel, Sensoren und Weboberfläche starten auf beiden.

## Fehlerbehebungen
- **Protokoll in einer Zeitzone:** Die ersten Zeilen jedes Starts standen in `app.log` in UTC, der Rest in Ortszeit; dazwischen schien eine Stunde zu fehlen. Jetzt steht das ganze Protokoll in Ortszeit.
- **Verständliche Meldung nach dem Start:** Schließt der Absender nach dem Start die Verbindung, was normal ist, stand im Protokoll „Fehler 32: Broken pipe“. Jetzt steht dort, dass die Verbindung geschlossen und das normal ist.

## Hinweise
- **Aktualisieren:** „Jetzt aktualisieren“ in der App genügt (ab v2.8.0). Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden.
- **An einer PS5 Slim ausprobiert (Firmware 12.00):** beide Korrekturen, im Protokoll der Konsole.
- **Auf 14.23 und 14.42 nicht getestet:** Spiele, Dumpen, Kraken Mount und die Kühlung unter Last. Die beiden Testläufe waren kurz.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.17.4.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Für diese Fassung besonders [xXBneutzerNameXx](https://github.com/xXBneutzerNameXx) (PS5-Cleanup, im Forum da_Chris86) für den Test der App auf Firmware 14.23 und 14.42 und die Protokolle, aus denen beide Korrekturen entstanden sind.

Und den Testern, die Fehler melden, ihre Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.17.3...v2.17.4
