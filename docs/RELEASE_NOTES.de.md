# PS5 Cooling & System Center – Pro v2.17.5

## Highlights
- **PS4-Spiele mit unsignierten Programmdateien starten nach dem Konvertieren:** Die App signiert diese Dateien jetzt selbst, wenn sie ein PS4-Paket oder ein Abbild baut.
- **Kraken Mount 0.6.3** und **LZ4 1.12.0** sind eingebaut.

## Fehlerbehebungen
- **PS4-Spiele konvertieren:** Manche PS4-Dumps enthalten einfache, unsignierte Programmdateien. Sie kamen bisher unverändert ins PS4-Paket und in die Abbilder, und das Spiel endete beim Start mit CE-100008-9. Jetzt werden sie wie bei PS5-Spielen fake-signiert, auch der ältere Dateityp `0xFE00`. Das Fenster nennt die Dateien vor dem Start, und der Spielordner bleibt, wie er ist.
- **Kopien in einem Dump bleiben außen vor:** Ein signierter Dump hebt die unsignierten Originale im Ordner `decrypted` auf. Konvertieren und Packen melden und signieren diese Kopien nicht mehr, und ins PS4-Paket kommen sie nicht.

## Verbesserungen
- **Kraken Mount 0.6.3 (quer3q):** Hat ein Spiel einen Backport-Ordner mit `fakelib`, gelten dessen Dateien jetzt zusammen mit denen in der `fakelib` des Spiels; bei gleichem Namen gewinnt der Backport-Ordner. Vorher zählte nur der Backport-Ordner. Fehlende Ausführungsrechte an Programmdateien setzt es selbst.
- **Fenster „APR-EMU im Spiel“:** Bei Spielen, die Kraken Mount selbst spielt, nennt es jetzt dessen eigene AMPR EMU NG, die Kraken Mount beim Start einlegt.
- **LZ4 1.12.0:** Packen mit Stufe 9 ist rund ein Viertel schneller (am PC gemessen), die Pakete bleiben praktisch gleich groß. Vorhandene Pakete lassen sich weiter lesen und entpacken.

## Hinweise
- **Aktualisieren:** „Jetzt aktualisieren“ in der App genügt (ab v2.8.0). Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden.
- **Kraken Mount:** Läuft Kraken Mount beim Aktualisieren der App schon, bleibt seine alte Fassung aktiv. In der App beenden und neu starten, dann läuft 0.6.3.
- **An einer PS5 Slim ausprobiert (Firmware 12.00):** PS4-Spiele mit unsignierten Programmdateien als Abbild und als Paket, Kraken Mount 0.6.3 und ein PS5-Spiel, mit LZ4 1.12.0 gepackt, gestartet und wieder entpackt.
- **LZ4-Pakete und APR-EMU 0.4.2.1:** Mit der automatischen Auswahl kann ein Spiel mit dieser Fassung gleich beim Start enden, mit älteren Paketen genauso. Mit AMPR EMU NG, die die App einlegt, wenn ein Spiel noch keine passende APR-EMU hat, läuft es mit denselben Paketen.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.17.5.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Für diese Fassung besonders [quer3q](https://github.com/quer3q) für Kraken Mount 0.6.3 und Dump Forge sowie [Yann Collet](https://github.com/Cyan4973) für LZ4 1.12.0.

Und den Testern, die Fehler melden, ihre Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.17.4...v2.17.5
