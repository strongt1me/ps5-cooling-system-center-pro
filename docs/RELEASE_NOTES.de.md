# PS5 Cooling & System Center – Pro v2.17.2

## Highlights
- **Netzwerkfreigaben, die Verschlüsselung verlangen, lassen sich jetzt öffnen.** Bei manchen Servern meldete der Dateimanager bisher nur, die Verbindung sei abgebrochen.
- **Kennt Firmware 14.42.** Bisher ging es von 1.00 bis 14.40.

## Verbesserungen
- **Firmware 14.42:** Die App, ihre Hilfsprogramme und das eingebaute Dump Forge sind mit dem neuesten Startcode des PS5-Payload-SDK gebaut, der diese Firmware kennt. Auf einer Firmware, die er nicht kennt, startet ein Programm gar nicht. Kraken Mount kannte 14.42 schon. Der Startcode behebt außerdem drei Fehler des SDK (zwei mögliche Speicherüberläufe und Reste beim Schließen von Bibliotheken).

## Fehlerbehebungen
- **Verschlüsselte Netzwerkfreigaben (SMB) im Dateimanager:** Verlangt eine Freigabe Verschlüsselung, ließ sie sich in zwei Fällen nicht öffnen: wenn der Server zusätzlich Signaturen verlangt, und immer bei SMB 3.0 und 3.0.2. Freigaben ohne Verschlüsselung waren nicht betroffen.

## Hinweise
- **Aktualisieren:** „Jetzt aktualisieren“ in der App genügt (ab v2.8.0). Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden.
- **An einer PS5 Slim ausprobiert (Firmware 12.00):** eine verschlüsselte Freigabe eines PCs mit Windows 11, der auch Signaturen verlangt (SMB 3.1.1): öffnen, Ordner lesen und 311 Dateien (167 MB) kopieren; alle Kopien waren gleich den Originalen. Verschwand die Freigabe mitten im Kopieren, endete der Auftrag mit einer klaren Meldung und ohne halbe Datei.
- **An einer PS5 Slim und einer PS5 Pro ausprobiert (Firmware 12.00), mit dem neuen Startcode:** die App, Start und Ende eines PS5-Spiels und ein Paket, das Dump Forge baut. An der Pro auch das Pausieren eines Spiels im Hintergrund, an der Slim ein Paket installieren, das Spiel daraus starten und es wieder deinstallieren.
- **ShadowMountPlus 1.7beta14a, nach v2.17.1 an der PS5 Slim ausprobiert:** Die `fakelib` des Spiels und die im Backport-Ordner gelten zusammen; bei gleichem Namen gewinnt der Backport-Ordner. Die App zeigt es richtig an.
- **Verschlüsselte Freigaben mit SMB 3.0, 3.0.2 und 3.1.1, an der PS5 Slim gegen Samba ausprobiert**, den Server der meisten NAS-Geräte: Ein Testprogramm mit dem Code des Dateimanagers hat sich angemeldet, Ordner gelesen und Dateien kopiert, alle Kopien waren gleich.
- **Entschlüsseln beim Dumpen geht weiter nur bis Firmware 14.23.** Die Adresse, die es auf 14.40 und 14.42 braucht, ist noch nicht bekannt; die App lässt den Schritt dort weg.
- **Nicht an einer Konsole ausprobiert:** ein echtes NAS und jede Firmware ab 14.00, auch 14.42 (am PC nimmt der Startcode sie an) – wer eines davon hat, hilft mit einer kurzen Rückmeldung sehr.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.17.2.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Für diese Fassung besonders **Ronnie Sahlberg** und den Mitwirkenden von libsmb2, und dem Team von **Samba**, dessen Server die Fehler gezeigt hat, sowie **John Törnblom** und **EchoStretch** für das SDK.

Und den Testern, die Fehler melden, ihre Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.17.1...v2.17.2
