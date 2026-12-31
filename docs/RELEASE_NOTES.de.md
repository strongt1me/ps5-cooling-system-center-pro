# PS5 Cooling & System Center – Pro v2.17.8

## Highlights
- **Die Benutzer-ID steht bei den Spielständen beim Benutzer:** So heißt sein Ordner auf der Konsole; wer von Hand sichert, kennt damit den Pfad. Eine Idee von peppi01.
- **Kraken Mount 0.6.5** ist eingebaut: Während die Konsole einschläft, schreibt es nichts mehr auf das Laufwerk. Vorher konnte sie dabei abstürzen.
- **Das ganze Programm wurde durchgesehen:** viele Korrekturen beim Konvertieren, Dumpen, im Dateimanager, bei Payloads, Updates und Spielständen.

## Neu
- **Benutzer-ID:** Unter „Spielstände“ zeigen „Jetzt sichern“, „Zurückspielen“ und „Andere Konsole“ bei jedem Benutzer seine Benutzer-ID, auch bei der Auswahl des Benutzers für eine ZIP-Datei, im Browser und in der Vollbild-App. Im Browser zeigen „Zurückspielen“ und „Andere Konsole“ jetzt auch das Bild des Benutzers. Die Spielstände liegen in `/user/home/<Benutzer-ID>`; das Handbuch erklärt den Pfad in allen sieben Sprachen.
- **Spielstände von einer anderen Konsole einspielen:** Einzelne Spiele benutzen den Spielstand eines anderen Titels. Die App liest jetzt die eigene Titel-ID des Spiels aus dem Spielstand und trägt sie in die Spielstand-Datenbank der Konsole ein.
- **Sicherungen vor dem Zurückspielen** haben eine eigene Liste mit bis zu 100 Einträgen und verdrängen keine von Hand angelegten mehr. Die Vollbild-App zeigt alle.
- **Kraken Mount:** Ein Suchlauf oder Cache-Bau, den der Ruhemodus unterbrochen hat, läuft nach dem Aufwachen noch einmal.

## Änderungen
- **Texteditor im Browser:** Schließen mit ungespeicherten Änderungen fragt nach.
- **Von Hand ersetzte Payloads:** Die App fragt, bevor ein Update sie überschreibt.
- **Update der App:** Es wartet jetzt auch auf die Warteschlangen zum Konvertieren und für Pakete.
- **Nachtmodus:** Er richtet sich nach der Zeitzone der Konsole, samt Sommerzeit.

## Fehlerbehebungen
- **Profilbild:** Nach dem Übernehmen eines Bildes konnte neben dem Namen das Häkchen eines offiziell geprüften Profils stehen. Zum Entfernen das Bild noch einmal übernehmen und die PS5 neu starten.
- **Dumpen:** Ein halb gelöschter alter Dump konnte als fertiger in der Liste stehen, wenn die App im falschen Moment endete. Und die Meldung nach dem Stoppen sagte, der alte Dump bleibe, obwohl er schon gelöscht war.
- **Original nach dem Konvertieren oder Verschieben:** Es wird erst gelöscht, wenn das Ergebnis sicher auf dem Laufwerk steht, auch bei einem Stromausfall in diesem Moment.
- **Packen (LZ4 und zstd):** Reste eines abgebrochenen Laufs zählen nicht mehr als belegter Platz.
- **Spiel oder Sicherung löschen:** Bricht es ab, bleibt kein halbes Spiel zurück, das noch wie ein ganzes aussieht.
- **Dateimanager:** Beim Verschieben und Ersetzen über zwei Wege zum selben Ordner (zum Beispiel `/data` und `/user/data`) konnten beide Dateien verloren gehen; die App erkennt sie jetzt als dieselbe. Gespeicherte Kennwörter der Netzwerk-Verbindungen gibt sie nicht mehr heraus.
- **FTP- und WebDAV-Server:** Einträge, die die App nicht lesen kann, werden gezählt und genannt, statt still zu fehlen.
- **Payload-Profile** folgen nach einem Payload-Update dem neuen Dateinamen; vorher meldeten sie „nicht gestartet“.
- **Falsches Datum an der Konsole:** Scheitert eine sichere Verbindung daran, sagt die App das jetzt.
- **Nach dem Ruhemodus** stehen im Protokoll keine unmöglichen CPU-Werte mehr.

## Hinweise
- **Aktualisieren:** „Jetzt aktualisieren“ in der App genügt (ab v2.8.0). Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden. Läuft Kraken Mount, es einmal aus- und wieder einschalten, damit die neue Fassung startet.
- **An einer PS5 Slim ausprobiert (Firmware 12.00):** Die App und Kraken Mount 0.6.5 laufen dort, auch nach dem Ruhemodus, und die Vollbild-App wurde durchgesehen.
- **Noch nicht an einer Konsole ausprobiert:** das Einspielen eines Spielstands, der zu einem anderen Titel gehört (nur am PC geprüft, es gab keinen solchen Spielstand), und wie die Benutzer-ID und das entfernte Häkchen am Fernseher aussehen.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.17.8.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Für diese Fassung besonders peppi01 für die Idee mit der Benutzer-ID, [quer3q](https://github.com/quer3q) für Kraken Mount, [earthonion](https://github.com/earthonion) für Garlic SaveMgr und [phantomptr](https://github.com/phantomptr) für ps5upload, deren Änderungslisten zu zwei der Korrekturen geführt haben.

Und den Testern, die Fehler melden, ihre Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.17.7...v2.17.8
