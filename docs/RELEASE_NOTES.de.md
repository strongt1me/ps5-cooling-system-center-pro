# PS5 Cooling & System Center – Pro v2.17.9

## Highlights
- **Dump Forge 0.7.4** ist eingebaut: PS4-Pakete behalten alles, was das Spiel zum Starten braucht.
- **DLC nur mit Lizenzschlüssel** werden zu Paketen, die die Konsole installiert.
- **Installierte DLC erkennt die App sofort:** Eine DLC-Installation wartet am Ende nicht mehr anderthalb Minuten.

## Änderungen
- **Dump Forge 0.7.4:** Es schreibt die Trophäen eines PS4-Pakets jetzt selbst; die App braucht dafür keinen eigenen Bau mehr.
- **Ein DLC installieren, das schon da ist:** Die App sagt es, bevor sie anfängt. Sie überschreibt nichts; zum Neuinstallieren das DLC erst an der Konsole löschen.
- **Fehler 0x80B2116C beim Installieren eines DLC** hat jetzt eine eigene Erklärung.
- **DLC, deren Daten im Spielordner fehlen:** Der Hinweis dazu steht in der Sprache der App.

## Fehlerbehebungen
- **PS4-Pakete:** Sie behielten nur einen der PlayGo-Abschnitte des Spiels, und manche Spiele blieben bei 99 % stehen. Das Paket für so ein Spiel neu bauen.
- **DLC nur mit Lizenzschlüssel:** Ihre Pakete hatten ein leeres Abbild, und ein Spiel konnte daran abstürzen. Diese Pakete neu bauen. Sind die alten schon installiert, sie vorher an der Konsole löschen.
- **DLC-Installation:** Jede endete nach rund 90 Sekunden mit dem Hinweis, das DLC stehe noch nicht in der Liste der Konsole, obwohl es da war.

## Hinweise
- **Aktualisieren:** „Jetzt aktualisieren“ in der App genügt (ab v2.8.0). Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden.
- **An einer PS5 Slim ausprobiert (Firmware 12.00):** Ein PS4-Spiel mit 88 PlayGo-Abschnitten behält alle, lässt sich installieren und startet; ein PS5-Spiel wurde als Paket mit fünf Arten von DLC gebaut, alle sind installiert, und das Spiel startet damit.
- **Noch nicht ausprobiert:** ob ein Spiel den Inhalt eines DLC freischaltet, das nur einen Lizenzschlüssel hat (die DLC im Test waren erfunden), und ein PS4-Spiel, das vorher bei 99 % stehen blieb.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.17.9.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Für diese Fassung besonders [quer3q](https://github.com/quer3q) für Dump Forge.

Und den Testern, die Fehler melden, ihre Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.17.8...v2.17.9
