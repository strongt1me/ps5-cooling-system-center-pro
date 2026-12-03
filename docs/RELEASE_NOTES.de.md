# PS5 Cooling & System Center – Pro v2.4.0

## Highlights
- **Übertemperaturschutz (neu, ab Werk aus):** Die App kann die Konsole ausschalten, wenn sie zu heiß wird. Schnelle Regel: Der heißeste Sensor bleibt 15 Sekunden auf oder über 95 °C (Lüfter ausgefallen oder blockiert). Langsame Regel: 5 Minuten auf oder über 85 °C, während der Lüfter schon mit mindestens 90 % läuft (Staub, kein Luftweg). Grenzen und Zeiten sind einstellbar. Zehn Sekunden vorher erscheinen eine Meldung auf dem Fernseher und ein roter Balken in beiden Oberflächen; kühlt die Konsole vorher ab, folgt eine Entwarnung. Nach einer Abschaltung meldet der nächste Start, dass der Schutz gegriffen hat.
- **Temperatur der Laufwerke:** Die Laufwerkstelemetrie (System → Zusatzabfragen) zeigt die Temperatur von USB-Laufwerken (SCSI LOG SENSE, sonst SMART) und den eigenen Sensor der M.2-Erweiterung. Gefragt wird nur, solange die Seite offen ist, immer nur ein Befehl auf einmal und nie während oder kurz nach einem Auswerfen.
- **Kraken Mount 0.4.4:** Es gibt seine Einhängungen beim Ausschalten selbst frei und beendet vor dem Ruhemodus Spiele von USB-Laufwerken (vorher konnte die Konsole beim Ausschalten hängen). Neu sind dort außerdem ein Reiter „Files“, Suchregeln je Ordner und Meldungen in 27 Sprachen. Die Änderung der App, die Kraken Mount vom Port von ShadowMountPlus fernhält, ist an die neue Fassung angepasst.
- **Kachel von Kraken Mount und Dump Forge wieder da:** Wer Kraken Mount oder Dump Forge selbst startete, bekam keine Kachel, weil die App deren Platz dauerhaft besetzt hielt. Jetzt hält sie ihn nur, solange sie das Programm selbst startet.

## Neu
- **Hinweis, wenn Kraken Mount den Port von ShadowMountPlus belegt:** Läuft eine Fassung ohne die Änderung der App (z. B. eine 0.4.4, die noch die App 2.3.2 geladen hat, oder eine von Hand gesendete), sagen beide Oberflächen auf der Seite KrakenMount: „Kraken Mount antwortet auf dem Port von ShadowMountPlus … aus- und wieder einschalten“.
- **Dump Forge ohne den Namen des Konsolenherstellers:** Die eingebettete Fassung 0.6.1 ist so geändert, dass Weboberfläche und Meldungen „offiziell“ sagen; ihre gepackte Selbstkopie ebenso. Nur das Wurzelzertifikat zur Prüfung des offiziellen Update-Servers trägt den Namen weiter, eine Änderung bräche die Prüfung.

## Verbesserungen
- **Vollbild-App, Extras-Fenster eines Spiels:** zeigt bei einem gepackten Spiel die letzte Prüfung und Hinweise zum Start, bei einem nicht gepackten den Grund. Ein laufender Auftrag lässt sich direkt unter der Überschrift abbrechen, und ein langer Ergebnissatz läuft über bis zu vier Zeilen statt abgeschnitten zu werden.
- **Payload Manager 0.6.5:** Die neuen Kategorien der Store-Liste („Spiele“, „Dateien & Spielstände“, „Überwachung & Fehlersuche“) sind in beiden Oberflächen übersetzt.
- **Lüfterkurve:** `GET /api/v1/fan/curve` zeigt die Kurve mit dem Ziel und dem Profil, die die Regelung wirklich benutzt (Spielregel, Nachtziel).
- **Weboberfläche:** Eine geänderte Bind-Adresse gilt sofort.
- **Dokumente:** README, Handbuch, FAQ und LIESMICH sagen in allen sieben Sprachen ausdrücklich, wann ShadowMountPlus und Kraken Mount nebeneinander laufen dürfen: Nur wenn Kraken Mount in der App eingeschaltet ist, nicht als separat gesendeter Payload.
- libdeflate 1.27 (schneller beim Packen, gleiche Ausgabe).

## Fehlerbehebungen
- Kraken Mount 0.4.4 hätte mit dem alten Muster die Verbindungen der App an ShadowMountPlus bekommen; die Änderung am Port nimmt jetzt jede Fassung, und der Bau bricht ab, wenn sie fehlt.
- Kommt auf dem Port von ShadowMountPlus gar keine Antwort, gilt das nicht mehr als „ShadowMountPlus ist zurück“. Vorher meldete das Protokoll es auch auf einer Konsole ohne ShadowMountPlus, und während einer Suche von Kraken Mount hätte die App ihm Aufträge schicken können.
- Kraken Mount lässt sich nicht beenden, solange ein Auftrag seines Reiters „Files“ läuft; die Meldung der App sagt das jetzt.
- Anfragen mit `Transfer-Encoding` werden mit 411 abgelehnt; das Setzen des Ziels meldet 409, wenn die Betriebsart gerade wechselte; der Konfigurationsimport übernimmt nur gültige IPv4-Adressen.
- Dateimanager, Spielzeit, PS4Mount und Spielstände: Löschen bricht beim Auswerfen ab, eine abgebrochene Spielstand-Sicherung heißt „abgebrochen“, PS4-Titel sperren die Stapelanmeldung, Daten im Vollbild-Extras-Fenster stehen in der richtigen Zeitzone.
- Übersetzungen: neue Meldungen in sechs Sprachen; „vor 5 Sek.“, „gerade geladen“, „schon vorhanden“; das Datum der letzten Schutzabschaltung in der gewählten Sprache.

## Hinweise
- **Nach dem Update Kraken Mount einmal aus- und wieder einschalten, falls es läuft:** Eine Kraken Mount 0.4.4, die mit v2.3.2 geladen wurde, belegt sonst weiter den Port von ShadowMountPlus. Die Seite KrakenMount weist darauf hin.
- **An der Slim erprobt:** Kraken Mount 0.4.4 läuft mit der Änderung der App (Port 10101 frei, 24 Spiele), bei der mit v2.3.2 geladenen Fassung meldete die App den belegten Port, nach dem Aus- und Einschalten nicht mehr. Laufwerkstemperatur: eine USB-SSD meldet 45 °C über SMART (unter Last 48 °C), ein Stick meldet keine und wird danach 30 Minuten nicht mehr gefragt, die M.2 meldet 56 °C im Leerlauf und bis 63 °C beim Dauerschreiben; das Kernel-Log bleibt ruhig. Dump Forge ohne Herstellernamen: ein FPKG-Auftrag (1,67 GB → 786 MB) mit bestandener gründlicher Prüfung, die Selbstkopie wurde gespeichert.
- **Nicht erprobt:** das wirkliche Ausschalten durch den Übertemperaturschutz (in der Lüftersimulation mit elf Läufen geprüft); ein echtes Ausschalten oder ein Ruhemodus mit Kraken Mount 0.4.4; ein USB-Erweiterungsspeicher (`/mnt/ext0`); die Laufwerkstemperatur und das Extras-Fenster der Vollbild-App auf einem Fernseher.
- **Seite von Kraken Mount (Port 8097):** ohne Passwort, wie bisher. Wer sie aus dem Heimnetz fernhalten will, stellt in ihren Einstellungen `web_ui = "loopback"` ein; der Knopf „Weboberfläche von Kraken Mount“ öffnet sie dann nur noch im Browser der Konsole.
- Eine Datei `ps5-dump-forge-0.6.1-ps5.elf` aus der Veröffentlichung von Dump Forge in einem Ordner der App hat eine andere Prüfsumme und wird nicht benutzt; eine neuere Fassung, die man auf Knopfdruck lädt, bleibt unverändert.
- **Am PC geprüft:** 55 Host-Tests mit Lüfter-Simulation und 409 Tests der Vollbild-App.
- Die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein). Danach eine offene Webseite einmal neu laden.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.4.0.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung (Deutsch) |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Besonders **quer3q** für Kraken Mount, Dump Forge und AMPR EMU NG, **itsPLK** für den Payload Manager, **drakmor** für ShadowMountPlus, **phantomptr** für ps5upload (der Weg zur Temperatur eines USB-Laufwerks), **abcde6543** für PS5-NTFS-BROWSER, **gasb07** für PS4Mount sowie **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.3.2...v2.4.0
