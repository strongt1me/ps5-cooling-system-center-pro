# PS5 Cooling & System Center – Pro v2.15.1

## Highlights
- **Von der Disc, aus dem Store oder als Paket installierte Spiele lassen sich wieder löschen:** Die Konsole deinstalliert sie wie mit ihrem eigenen „Löschen“.

## Fehlerbehebungen
- **Von der Disc, aus dem Store oder als Paket installierte Spiele:** ShadowMountPlus führt sie seit 1.7-beta4 mit in seiner Liste, und der Lösch-Plan hielt sie für seine Spiele. Auf der internen SSD lehnte er ab („an einem Ort, an dem die App nichts löscht“), auf der M.2-Erweiterung hätte er nur die Datei `app.pkg` gelöscht, statt die Konsole deinstallieren zu lassen. Jetzt deinstalliert die Konsole sie wie im eigenen Menü „Löschen“, samt Updates und Zusatzinhalten; die Spielstände bleiben. Abbilder von ShadowMountPlus und Spiele von Kraken Mount werden gelöscht wie bisher.

## Hinweise
- **Aktualisieren:** „Jetzt aktualisieren“ in der App genügt (ab v2.8.0). Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden.
- **An der Konsole ausprobiert (Firmware 12.00):** Der Lösch-Plan nannte vier installierte Spiele „deinstalliert über die Konsole“, ein Abbild von ShadowMountPlus und ein Spiel von Kraken Mount blieben wie bisher; ein PS4-Disc-Spiel auf der internen SSD und ein auf der M.2-Erweiterung installiertes Testspiel wurden so deinstalliert, ohne Reste; die Spielstände blieben unverändert.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.15.1.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Besonders:
- **quer3q** für Kraken Mount, AMPR EMU NG und Dump Forge,
- **ItsBlurf** für BFpilot, das Vorbild für den Browser über den ganzen Fernseher, und **owendswang** für die Idee,
- **drakmor** für ShadowMountPlus,
- **BlackBearReloaded** für den ProsperoStore und ps5-homebrew-ui, auf dem die Vollbild-App aufbaut,
- **itsPLK** für den Payload Manager,
- **PSBrew** für MkPFS,
- **abcde6543** für PS5-NTFS-BROWSER,
- **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK.

Und den Testern, die Fehler melden, ihre Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.15.0...v2.15.1
