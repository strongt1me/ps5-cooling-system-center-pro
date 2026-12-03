# PS5 Cooling & System Center – Pro v2.5.0

## Highlights
- **Auswerfen ohne ShadowMountPlus:** Läuft kein ShadowMountPlus, wirft die App ein USB-Laufwerk jetzt selbst aus. Sie prüft dasselbe wie ShadowMountPlus 1.7beta12 (kein laufendes Spiel ist auf dem Laufwerk installiert, kein Spielwechsel läuft, keine andere Partition derselben Platte ist eingehängt, das Laufwerk wird direkt vor der Bitte noch einmal geprüft). Dann schickt sie der Konsole dieselbe Bitte wie „Sicher entfernen“ im Menü der Konsole. Dieser Teil ist der Code von ShadowMountPlus (GPL-3.0). Bisher lehnte die App das Auswerfen ohne ShadowMountPlus ab 1.7beta10 ab.
- **Ruhe um das Auswerfen:** Ein Tester meldete mit 2.4.0 auf Firmware 4.03 einen Absturz kurz nach dem Auswerfen. Die wahrscheinlichste Ursache ist die Laufwerkstemperatur, die mit 2.4.0 kam. Jetzt bekommt kein Laufwerk einen Temperaturbefehl, solange irgendein USB-Laufwerk ausgeworfen wird, und eine Minute danach. Das Auswerfen wartet außerdem ein paar Sekunden nach einer Temperaturabfrage, und Kraken Mount durchsucht während des Auswerfens keine Laufwerke.

## Verbesserungen
- Ein Laufwerk, das auf eine Temperaturabfrage nicht rechtzeitig antwortet, bleibt 30 Minuten in Ruhe (vorher eine Minute), mit einer Zeile im Protokoll.
- Kraken Mount 0.4.4 hört vor dem Auswerfen mit der Suche auf und beginnt eine Minute danach wieder (sofort, wenn das Auswerfen abgelehnt wird). Ein Absturz dazwischen lässt die Suche nicht aus: Der nächste Start der App schaltet sie wieder ein. Wer die Suche in Kraken Mount selbst ausgeschaltet hat, bei dem bleibt sie aus.
- Ein Ordner des Laufwerks, der als unionfs-Schicht eingehängt ist, zählt jetzt als „in Benutzung“.
- „Auswerfen nicht möglich“ erscheint nur noch, wenn ShadowMountPlus läuft, aber älter als 1.7beta10 ist oder nicht antwortet. Dann ShadowMountPlus aktualisieren oder beenden: Ohne ShadowMountPlus wirft die App selbst aus.
- Kraken Mount beenden, während eine Kachel der App offen ist: Die Meldung nennt jetzt die Kachel und wie man Kraken Mount am Handy oder PC beendet, statt „Ein Spiel läuft“.
- Lehnt die Systemoberfläche das Ausschalten ab, steht das im Protokoll, bevor die App die Konsole direkt ausschaltet (wie beim Ruhemodus).
- Übersetzungen: Die neuen Meldungen der Power-Optionen sind ganze Sätze in sechs Sprachen; die Meldungen des Übertemperaturschutzes und einige Zeilen des Dateimanagers sind nachgetragen.
- Handbuch und FAQ (sieben Sprachen), API-Beschreibung und Lizenzhinweise beschreiben das Auswerfen ohne ShadowMountPlus.

## Hinweise
- **An der Slim erprobt (FW 12.00):** ShadowMountPlus beendet, dann einen 62-GB-USB-Stick mit der App ausgeworfen. Die Konsole nahm die Bitte an und hängte den Stick in einer halben Sekunde aus; das Kernel-Log zeigt den eigenen Aushängeweg der Konsole. Kein Absturz, keine Laufwerksfehler. Die Suche von Kraken Mount war während des Auswerfens aus und ging danach von selbst wieder an. ShadowMountPlus wurde danach wieder gestartet.
- **Firmware 4.03 – bestätigt:** Der Tester, der den Absturz gemeldet hatte, sagt, dass das Auswerfen mit v2.5.0 wieder funktioniert. Auf Firmware 12.00 ließ sich der Absturz nie nachstellen; die Maßnahmen für ruhige Laufwerke zielen auf die wahrscheinlichste Ursache (ein Temperaturbefehl an das Laufwerk kurz vor dem Auswerfen).
- **Abgelehnt statt umgangen:** Die App wirft nicht selbst aus, wenn ein ShadowMountPlus läuft, das nicht auswerfen kann (älter als 1.7beta10) oder nicht antwortet, denn dessen Suche beobachtet die Laufwerke. Sie lehnt auch ab, solange unter `/mnt/shadowmnt` noch Abbilder eines beendeten ShadowMountPlus eingehängt sind. Dann ShadowMountPlus wieder starten und dort auswerfen oder die Konsole neu starten.
- **Am PC geprüft:** Host-Tests für das Auswerfen (133 Prüfungen), die Laufwerkstemperatur (137) und das Laufwerks-Tor (39); 409 Tests der Vollbild-App; die Firmware-Importprüfung findet jeden Import in allen lesbaren Firmwares von 1.00 bis 12.70.
- Die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (dafür muss die Vollbild-App geschlossen sein). Eine offene Webseite danach einmal neu laden.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.5.0.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung (Deutsch) |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Besonders **drakmor** für ShadowMountPlus, dessen Auswerf-Code die App jetzt nutzt, wenn ShadowMountPlus nicht läuft, **quer3q** für Kraken Mount, Dump Forge und AMPR EMU NG, **itsPLK** für den Payload Manager, **abcde6543** für PS5-NTFS-BROWSER, **gasb07** für PS4Mount sowie **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.4.1...v2.5.0
