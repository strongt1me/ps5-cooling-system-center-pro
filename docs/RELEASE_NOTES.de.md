# PS5 Cooling & System Center – Pro v2.17.1

## Highlights
- **APR-EMU und PlayGo lassen sich bei Spielordnern mit Backport-Ordner wieder einbauen.** Bisher lehnte die App das ab.
- **Passt zu ShadowMountPlus 1.7beta14a**, das eine neue Regel für Backport-Ordner hat.

## Verbesserungen
- **ShadowMountPlus 1.7beta14a:** Ab 1.7beta14 gelten die `fakelib` im Backport-Ordner und die `fakelib` des Spiels zusammen; bei gleichem Namen gewinnt die Datei im Backport-Ordner. Bisher zählte nur der Backport-Ordner. Die Marken und Details in der Spieleliste, das Fenster „AMPR & APR-EMU“ (Browser und Vollbild-App) und die Prüfung gepackter Spiele richten sich nach der laufenden Fassung.
- **Update-Suche, wenn GitHub bremst:** GitHub nimmt von einem Internetanschluss höchstens 60 Anfragen je Stunde an, alle Geräte zusammen. Danach stand in der App nur „http_status 403“. Jetzt sagt sie, dass GitHub die Anfragen gerade begrenzt und man es später noch einmal versuchen soll. Dasselbe gilt beim Laden neuer Fassungen von Kraken Mount und Dump Forge.

## Fehlerbehebungen
- **Spielordner mit Backport-Ordner:** Lag neben einem Spielordner ein Backport-Ordner mit `fakelib`, ließ sich die APR-EMU- oder PlayGo-Datei nicht ändern. Jetzt kommt sie in den Backport-Ordner, wie im Handbuch beschrieben.
- **AMPR-Index bei Spielordnern mit Backport-Ordner:** Der Index nannte die Dateien des Backport-Ordners nicht. Lag eine Spieldatei nur dort, endete das Spiel gleich nach dem Start. Jetzt stehen diese Dateien mit im Index, und beim Packen in LZ4- oder zstd-Pakete bleiben sie lose. Wer einen solchen Spielordner hat: den AMPR-Index einmal neu bauen.
- **Mit LZ4 gepackte Spiele, die gleich beim Start enden:** Die App legt beim LZ4-Packen jetzt AMPR EMU NG ein statt `0.4.2.1 test-pack`. Mit der älteren Datei startete ein Testspiel gepackt nicht, mit AMPR EMU NG lief es aus denselben Paketen. Liegt schon eine Datei im Spiel, die Pakete liest, bleibt sie; im Backport-Ordner wurde sie bisher immer ersetzt.
- **Marke „Backport“ in der Spieleliste:** Ihr Hinweis blieb in den anderen Sprachen deutsch, wenn die Dateien aus einem Backport-Ordner kamen.

## Hinweise
- **Aktualisieren:** „Jetzt aktualisieren“ in der App genügt (ab v2.8.0). Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden.
- **An einer PS5 Slim ausprobiert (Firmware 12.00, ShadowMountPlus 1.7beta12):** eine APR-EMU-Datei bei einem PS5-Spielordner mit Backport-Ordner einbauen und entfernen, und das Spiel damit starten. Der AMPR-Index: Mit einer Spieldatei, die nur im Backport-Ordner liegt, endete das Spiel mit dem alten Index gleich nach dem Start und lief mit dem neuen wieder. Packen mit LZ4 (mit und ohne Backport-Ordner) und mit zstd, danach Start aus den Paketen mit AMPR EMU NG. Mehrere Spielstände in einem Vorgang: zwei Spiele zusammen gesichert, zurückgespielt und ausgelesen. Der Dateimanager an einem echten FTP-Server (dem der Konsole selbst): Ordner und Dateien lesen, auf die Konsole kopieren, Schreiben wird abgelehnt.
- **Ein schon gepacktes Spiel (LZ4) endet gleich beim Start?** Dann unter „APR-EMU im Spiel“ AMPR EMU NG einbauen; die Pakete können bleiben.
- **Nicht an einer Konsole ausprobiert:** die neue Regel von ShadowMountPlus ab 1.7beta14 und die Meldung zur Grenze von GitHub (beides nur am PC geprüft), und jede Firmware ab 14.00 – wer eine solche Konsole hat, hilft mit einer kurzen Rückmeldung sehr.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.17.1.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Für diese Fassung besonders **drakmor** für ShadowMountPlus.

Und den Testern, die Fehler melden, ihre Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.17.0...v2.17.1
