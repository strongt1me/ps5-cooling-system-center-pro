# PS5 Cooling & System Center – Pro v2.13.0

## Highlights
- **Neue Spiele erscheinen spätestens 5 Sekunden**, nachdem ShadowMountPlus sie angemeldet hat – im Browser und in der Vollbild-App, auch auf USB und M.2.
- **„Wird angemeldet“ über der Spieleliste:** Ein frisch kopierter Spielordner steht sofort da, und nach 2 Minuten ohne Anmeldung sagt die App das.
- **Die Vollbild-App fragt die App viel seltener:** etwa 42 Abfragen weniger pro Minute, solange sie offen ist.
- **Ein gerade erst angemeldetes Spiel löschen** geht jetzt immer den richtigen Weg (über ShadowMountPlus).

## Neu
### Spieleliste
- Alle 5 s wird eine kurze Änderungsmarke abgefragt (`GET /api/v1/library/stamp`); die ganze Liste kommt nur, wenn sie sich geändert hat. Vorher lud der Browser die Liste einmal pro Minute, die Vollbild-App alle 30 s.
- Ein in `homebrew` oder `etaHEN/games` kopierter Spielordner, den ShadowMountPlus noch nicht angemeldet hat, steht jetzt über der Liste („… wird von ShadowMountPlus angemeldet …“). Solange er wartet, wird die Marke alle 2 s abgefragt.
- Ist ein Ordner nach 2 Minuten noch nicht angemeldet, sagt der Hinweis das und fragt, ob das Kopieren noch läuft – sonst fehlen wohl Dateien. Die Vollbild-App meldet es einmal.

### Fehlersuche
- `GET /api/v1/diag/requests` zählt je Route und Absender, wie oft sie in der letzten Minute abgefragt wurde, und wo die App die Spieleliste neu lesen ließ. Nur im Speicher.

## Verbesserungen
- Vollbild-App: Alle Auftragskarten (Kopieren, Konvertieren, Abbild, Verschieben/Entpacken, Löschen) und die Warteschlange kommen jetzt mit einer Abfrage (`GET /api/v1/jobs/cards`) statt mit sechs – im Leerlauf alle 10 s, während eines Auftrags jede Sekunde.
- Vollbild-App: Die Liste der Hintergrundbilder wird nur gelesen, wenn sie sich geändert hat (neuer Zähler `backdrops_gen` in `GET /api/v1/status`), statt alle 5 s. Ein im Browser hochgeladenes Bild erscheint jetzt nach etwa einer Sekunde.
- „Rückgängig“ für Berechtigungen übersteht einen Neustart der App, und die Vollbild-App bietet es auch an, wenn die Kachel zwischendurch geschlossen war.
- Löscht die App ein Spiel von ShadowMountPlus, entfernt sie auch den passenden Eintrag von Kraken Mount; ein späteres Spiel mit derselben Titel-ID gilt so nicht mehr als Spiel von Kraken Mount.

## Fehlerbehebungen
- Jede Statusabfrage des Verschiebe-/Entpack-Auftrags ließ die Spieleliste und die Liste von ShadowMountPlus neu lesen, auch ohne laufenden Auftrag – mit offener Vollbild-App alle 10 s. Jetzt geschieht das einmal je beendetem Auftrag.
- Einige Sekunden nach der Anmeldung konnte der Löschplan ein neues Spiel „von der Konsole installiert“ nennen statt „ShadowMountPlus-Spiel“. Die App fragt ShadowMountPlus jetzt neu, sobald sich die App-Datenbank ändert; kennt es einen in den letzten 5 Minuten angemeldeten Titel noch nicht, heißt es „in ein paar Sekunden noch einmal“.
- Ein alter Rest im Zwischenspeicher von Kraken Mount sperrt das Löschen eines ShadowMountPlus-Spiels in `homebrew` nicht mehr.

## Hinweise
- **Aktualisieren:** „Jetzt aktualisieren“ in der App genügt (ab v2.8.0). Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden.
- **Richtigstellung zu v2.12.0:** „Neue Spiele nach etwa 2 Sekunden“ hieß: 2 s, nachdem ShadowMountPlus das Spiel angemeldet hat. Das Anmelden selbst braucht ShadowMountPlus eine Weile (in den Tests etwa 15–25 s nach dem Kopieren).
- **An der Konsole erprobt (Firmware 12.00)** mit einer Testkopie eines PS5-Spiels: Hinweis „wird angemeldet“ nach 0,03 s, die Karte gleich nach der Anmeldung, der 2-Minuten-Hinweis im Browser und in der Vollbild-App, Auftragskarten beim Kopieren und Löschen, ein Hintergrundbild nach etwa einer Sekunde gewechselt; mit offener Vollbild-App 84 statt etwa 126 Abfragen pro Minute.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.13.0.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die vollständige Liste steht in der App unter „Credits“ bzw. Profil → Danksagung. Besonders:
- **quer3q** für Kraken Mount, AMPR EMU NG und Dump Forge,
- **drakmor** für ShadowMountPlus,
- **BlackBearReloaded** für den ProsperoStore und ps5-homebrew-ui, auf dem die Vollbild-App aufbaut,
- **itsPLK** für den Payload Manager,
- **PSBrew** für MkPFS,
- **abcde6543** für PS5-NTFS-BROWSER,
- **gasb07** für PS4Mount,
- **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK.

Und an die Tester, die Fehler melden, Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.12.0...v2.13.0
