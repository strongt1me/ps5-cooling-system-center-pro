# PS5 Cooling & System Center – Pro v2.17.3

## Highlights
- **Dumps von PS4-Spielen: zwei Fehler mit Trophäen-Dateien behoben.** Ein Paket, das ein anderes Programm aus so einem Dump baut, startete unter Umständen nicht („Die Daten sind beschädigt“).

## Fehlerbehebungen
- **PS4-Spiele mit mehreren Trophäen-Listen:** Der Dump legte immer eine Datei `trophy00.trp` dazu, auch wenn das Spiel eigene Dateien ab `trophy01.trp` hat. Das ist eine Datei zu viel. Jetzt kommt sie nur noch dazu, wenn das Spiel selbst keine Trophäen-Datei hat.
- **Verschlüsselte Dateien aus PS4-Paketen:** Der Dump schrieb auch Einträge, die im Paket verschlüsselt sind und die als Datei niemand lesen kann. Beim Dump von Spiel und Update zusammen konnte so eine unlesbare Trophäen-Datei des Updates die lesbare des Spiels ersetzen. Solche Einträge bleiben jetzt weg, und das Protokoll des Dumps nennt sie.

## Hinweise
- **Aktualisieren:** „Jetzt aktualisieren“ in der App genügt (ab v2.8.0). Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden.
- **Wen es betrifft:** nur Dumps von PS4-Spielen. Das eingebaute Dump Forge hat die überzählige Trophäen-Datei beim Paketbau schon weggelassen. Startet ein Paket nicht, das ein anderes Programm aus einem älteren Dump gebaut hat, das Spiel neu dumpen.
- **An einer PS5 Slim ausprobiert (Firmware 12.00):** ein PS4-Spiel zusammen mit seinem Update gedumpt. Die drei verschlüsselten Einträge blieben weg; Trophäen-Datei, `npbind.dat`, `nptitle.dat` und `param.sfo` im Dump waren lesbar.
- **Nur am PC geprüft:** Spiele mit mehreren Trophäen-Listen und Updates mit verschlüsselter Trophäen-Datei. Beides war auf der Konsole nicht installiert.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.17.3.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Für diese Fassung besonders **phantomptr** (ps5upload) und **Casaca87**, die beide Ursachen gefunden und beschrieben haben.

Und den Testern, die Fehler melden, ihre Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.17.2...v2.17.3
