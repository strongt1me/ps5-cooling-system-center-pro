# PS5 Cooling & System Center – Pro v2.5.3

## Highlights
- **Kein Auswerfen, solange ein laufendes Spiel das Laufwerk eingehängt hat:** Hat ShadowMountPlus ein USB-Laufwerk in die Sandbox eines laufenden Spiels eingehängt (das tut es bei Spielen mit Fakelib oder Backport), wirft die App es nicht mehr aus. Sie nennt das Spiel: erst beenden, dann auswerfen.
- **USB-Laufwerke bekommen ohne eigenen Schalter keinen Befehl:** Die Temperaturabfrage an USB-Laufwerke hängt an der Zusatzabfrage **„USB-Laufwerkstemperatur“** (System → Zusatzabfragen, im Browser und in der Vollbild-App). Sie ist nach dem Update aus.

## Verbesserungen
### Auswerfen
- **Anlass:** Ein Tester mit Firmware 4.03 meldete seit v2.4.0 Abstürze beim Auswerfen eines USB-Laufwerks. Sein Protokoll zeigt ein Auswerfen, das die Konsole nicht überstand. Nur dabei lief ein Spiel, und nur dabei hatte ShadowMountPlus 1.7beta12 das Laufwerk in der Sandbox dieses Spiels eingehängt. Weder ShadowMountPlus noch die App prüften das. Dasselbe Laufwerk ließ sich wenige Stunden später ohne laufendes Spiel auswerfen.
- Die App hält das Auswerfen in diesem Zustand jetzt zurück, mit und ohne ShadowMountPlus, bevor irgendwer gebeten wird, das Laufwerk zu trennen: „Das laufende Spiel oder Programm … hat dieses Laufwerk eingehängt (…). Erst beenden, dann auswerfen.“ Die eigenen Programme der Konsole und die beiden Kacheln der App halten nie etwas zurück.
- **Ausgeworfen wird über ShadowMountPlus.** Nur wenn ShadowMountPlus nicht läuft, wirft die App selbst aus, und dann Schritt für Schritt so, wie ShadowMountPlus 1.7beta12 es macht: dieselbe Prüfung der Einhängung, dessen Prüfungen zweimal (beim Verlangen und unmittelbar vor der Anfrage an die Konsole) und kein Auswerfen, während die Konsole in den Ruhemodus geht oder abschaltet.
- Ohne den neuen Schalter „USB-Laufwerkstemperatur“ sendet die App an kein USB-Laufwerk einen Befehl, wie vor v2.4.0. „Voll“, die Diagnose-Knöpfe und ein importiertes Profil schalten ihn nicht ein. Die Temperatur der M.2-Erweiterung bleibt bei „Laufwerkstelemetrie“.
- Der Disc-Beobachter fragt das Disc-Laufwerk nicht, solange ein USB-Laufwerk ausgeworfen wird und eine Minute danach.
- Die Suche nach NTFS-Laufwerken öffnet eine von der Konsole ausgeworfene Platte nicht, bis sie abgezogen oder neu angemeldet ist.
- Das Protokoll nennt vor jedem Auswerfen, wie oft die App USB-Laufwerke nach der Temperatur gefragt hat und wann zuletzt.

## Hinweise
- **Vom Tester erprobt (Firmware 4.03, ShadowMountPlus 1.7beta12) mit einer Testfassung:** Das Auswerfen geht wieder, mit USB-Stick und USB-SSD, an den vorderen und den hinteren Anschlüssen.
- **Nicht bewiesen:** dass die Einhängung in der Spiel-Sandbox die Ursache des Absturzes ist. Ein Fall in einem Protokoll beweist das nicht.
- **Ebenfalls vom Tester erprobt (Firmware 4.03), nach der Veröffentlichung gemeldet:** Das Auswerfen ohne ShadowMountPlus geht, mit einer USB-SSD hinten und einem USB-Stick vorn. An Firmware 12.00 ist dieser Weg nicht erprobt.
- **Kein Laufwerk auswerfen, auf das ein anderes Programm noch schreibt.** Die App lehnt ab, wenn sie eine offene Datei auf dem Laufwerk sieht, und nennt das Programm.
- v2.5.2 stand am 04.12.2026 wenige Stunden online und wurde zurückgezogen. Ihr Inhalt steckt in dieser Version.
- Die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (dafür muss die Vollbild-App geschlossen sein). Eine offene Webseite danach einmal neu laden.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.5.3.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung (Deutsch) |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Besonders **drakmor** für ShadowMountPlus, über das die App USB-Laufwerke auswirft, **quer3q** für Kraken Mount, Dump Forge und AMPR EMU NG, **abcde6543** für PS5-NTFS-BROWSER, **gasb07** für PS4Mount, **itsPLK** für den Payload Manager sowie **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK. Und an die Tester, die Abstürze melden, ihre Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.5.1...v2.5.3
