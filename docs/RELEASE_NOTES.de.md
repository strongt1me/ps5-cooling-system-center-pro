# PS5 Cooling & System Center – Pro v2.9.0

## Highlights
- **Neuer Bereich „Emulatoren“** (Browser und Vollbild-App): die Emulatoren aus dem Katalog des ProsperoStore laden, starten, aktualisieren und löschen. ShadowMountPlus legt die Kachel auf dem Startbildschirm an.
- **Downloads beginnen viel schneller** in Netzen, die öffentliche DNS-Server sperren: Ein 1-MB-Download dauerte vorher 10,6 s und dauert jetzt 1,5 s.
- **Dump Forge 0.6.3.**
- **Am Auswerfen eines Laufwerks ist nichts geändert.**

## Neu
### Emulatoren (Browser und Vollbild-App)
- Die Liste kommt aus dem Katalog des [ProsperoStore](https://prosperostore.net) (Kategorie „emulators“). Der Katalog ist signiert, jeder Download wird mit SHA-256-Prüfsumme und Größe verglichen.
- Speicherort wählbar: interne SSD, M.2 oder USB (Ordner `homebrew`). Ein abgebrochener Download wird dort fortgesetzt, wo er stand.
- Starten über die Kachel oder auf der Seite. **Löschen** fragt zuerst; Kachel und Ordner gehen weg, samt Spielen und Spielständen in diesem Ordner.
- **Aktualisieren** behält deine eigenen Dateien im Emulator-Ordner (Spiele, Spielstände). Die alte Fassung bleibt bis zum nächsten Update liegen.
- Ein Laufwerk, von dem ein Emulator läuft oder auf das gerade einer geladen wird, wird nicht ausgeworfen.
- Vollbild-App: L2 / R2 blättern die Liste seitenweise.
- **ShadowMountPlus ist nötig.** Die Emulatoren gehören ihren Entwicklern; die App lädt nur, was im Katalog steht.

## Verbesserungen
- **Downloads:** Die App fragt alle DNS-Server gleichzeitig statt nacheinander (Emulatoren, Payload-Store, App-Update, Entwicklerbilder).
- **Pakete installieren:** 22 weitere Fehlercodes erscheinen im Klartext.
- **Vollbild-App:** Meldungen werden nicht mehr abgeschnitten (bis zu zehn Zeilen, bis zu 15 Sekunden), zum Beispiel warum ein Laufwerk nicht ausgeworfen wird.
- **Dump Forge 0.6.3:** Pakete enthalten `fakelib/libScePlayGo.sprx` wieder (0.6.2 ließ sie weg, manche Pakete starteten dann nicht; ob sie mit 0.6.3 starten, ist noch an keiner Konsole bestätigt), und eine `.bin` direkt im Spielordner wird wie die `eboot.bin` fake-signiert. Das eigene Fake-Signieren der App macht das auch.
- **Handbuch:** ein Abschnitt zum Betrieb zusammen mit etaHEN (nur ein Programm soll den Lüfter führen).

## Fehlerbehebungen
- **Medien-Kachel:** Wird sie nicht angelegt, weil ein anderer Titel noch auf die Anmeldung wartet, sagt die Meldung das jetzt in einer Zeile, mit der Titel-ID.
- Die Start-Meldungen zu Lüftersteuerung, Port und Kachel passen in eine Zeile, sodass die Mitteilungsliste der Konsole sie ganz zeigt.

## Hinweise
- **Auswerfen:** Das Auswerfen und die Auswerfen-Knöpfe sind unverändert.
- **Aktualisieren:** Ab v2.8.0 genügt „Jetzt aktualisieren“ in der App. Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden.
- **An der Konsole erprobt (Firmware 12.00):** Laden, Starten, Aktualisieren und Löschen eines Emulators, auch ein Update mit eigenen Dateien und ein abgebrochenes Update (die Dateien blieben); der Stick wird nicht ausgeworfen, während ein Emulator von ihm läuft; Dump Forge 0.6.3 hat ein FPKG gebaut.
- **Nur am PC erprobt:** dass ein Ordner mit einem anderen Programm unberührt bleibt, und der Hinweis auf Dateien, die sich nach einem Update nicht übernehmen ließen.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.9.0.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die vollständige Liste steht in der App unter „Credits“ bzw. Profil → Danksagung. Besonders:
- **BlackBearReloaded** für den ProsperoStore, dessen Katalog und Regeln der Bereich „Emulatoren“ folgt, und für ps5-homebrew-ui, auf dem die Vollbild-App aufbaut,
- die **Entwickler der Emulatoren**,
- **drakmor** für ShadowMountPlus,
- **quer3q** für Kraken Mount, Dump Forge und AMPR EMU NG,
- **itsPLK** für den Payload Manager,
- **PSBrew** für MkPFS,
- **abcde6543** für PS5-NTFS-BROWSER,
- **gasb07** für PS4Mount,
- **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK.

Und an die Tester, die Fehler melden, Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.8.0...v2.9.0
