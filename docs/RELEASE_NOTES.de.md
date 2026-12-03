# PS5 Cooling & System Center – Pro v2.5.1

## Highlights
- **Startprofil nach 5 s statt 25 s:** Das Payload-Profil, das als Startprofil markiert ist, läuft jetzt etwa 5 Sekunden nach dem Start der App (vorher 25 Sekunden). Wer damit einen Spiel-Patch startet und danach das Spiel, muss nicht mehr warten. Braucht ein Profil eine längere Wartezeit, mit „Pause einfügen“ eine Pause an seinen Anfang setzen.

## Hinweise
- **An der Slim erprobt (FW 12.00):** ein Startprofil nur mit einer Pause von 1 Sekunde (es sendet keinen Payload). Die Weboberfläche lief, und 5,0 s danach begann das Startprofil.
- Die 25 s waren eine Vorsicht, die nie gemessen wurde. Kraken Mount startet seit 17.11.2026 ebenfalls 5 s nach der App, ohne Probleme; der Payload-Lader nimmt eine Datei nach der anderen, und die App versucht es erneut, wenn er beschäftigt ist.
- Das Auswerfen ist gegenüber v2.5.0 unverändert.
- Die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (dafür muss die Vollbild-App geschlossen sein). Eine offene Webseite danach einmal neu laden.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.5.1.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung (Deutsch) |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Besonders **itsPLK** für den Payload Manager, dessen Idee von Profilen mit Pausen und einem Startprofil die App nutzt, **drakmor** für ShadowMountPlus, **quer3q** für Kraken Mount, Dump Forge und AMPR EMU NG, **abcde6543** für PS5-NTFS-BROWSER, **gasb07** für PS4Mount sowie **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.5.0...v2.5.1
