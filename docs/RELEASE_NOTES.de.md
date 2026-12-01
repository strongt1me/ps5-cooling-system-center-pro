# PS5 Cooling & System Center – Pro v2.3.1

## Highlights
- **Ein Release der Fehlerbehebungen.** Die ganze App, Browser und Vollbild, ging durch eine weitere Prüfrunde: Durchsicht des Codes, Binäranalyse, Fuzzing, statische Analyse und ein Rundgang durch beide Oberflächen in allen sieben Sprachen. Die Befunde wurden danach an beiden Konsolen nachgestellt. Rund 70 Punkte sind behoben; Neues zu lernen gibt es nicht.
- **Packen mit einem „Getesteten Profil“ geht wieder.** Der Plan für ein eingebautes Profil – die Vorgabe – kam nie an: Die App lehnte die Anfrage ab, und die Vollbild-App zeigte für immer „Wird berechnet …“.
- **PS4Mount lässt Spiele auf einem Erweiterungsspeicher in Ruhe.** PS4-Spiele, die auf einem Erweiterungsspeicher installiert sind (`/mnt/ext0`, `/mnt/ext1`), galten nicht als installiert; PS4Mount konnte so ein Spiel als eigenes anmelden und später entfernen. Beides ist jetzt gesperrt.
- **„Fake-Anmeldung zurücksetzen“ setzt sie wirklich zurück.** Bei jedem Zurücksetzen blieben sechs Einträge stehen, und ein Benutzer auf Platz 2 bis 16 blieb „angemeldet“. Das Zurücksetzen leert jetzt auch die Einträge des eigenen Platzes und stellt die Kennzeichen des Offline-Kontos wieder her.

## Fehlerbehebungen
### Vollbild-App
- **Keine abgeschnittenen Texte mehr:** Die Beschreibung der fokussierten Zeile (Einstellungen, Pläne der Spielwerkzeuge, Extras) nimmt eine zweite Zeile, wenn eine nicht reicht, ebenso die Zustandszeile des Reiters KrakenMount und die Ziel-Zeile des Disc-Reiters. „Meistgespielt“ zeigt die Spitzentemperatur vor dem Datum. Beschriftungen, die auf Französisch, Englisch, Spanisch, Italienisch, Schwedisch oder Russisch abgeschnitten waren, haben kürzere Fassungen.
- Der Fokus bleibt in „Bereits geladen“, „Dateien“ und im Disc-Reiter am Eintrag, wenn darüber eine Zeile dazukommt oder verschwindet (die Quadrat-Taste traf sonst den Nachbarn).
- Menüs tun, was beim Öffnen dastand (Warteschlange starten oder stoppen, Laufwerk ein oder aus, Kraken Mount starten oder beenden); „Payload hinzufügen“ nimmt die Datei, deren Name im Menü stand.
- Die Prüfung auf ein neues AMPR EMU NG (bis drei Minuten) hält Temperaturen und Bedienung nicht mehr an.
- Entpacken mit dem alten Schalter „Abbild danach löschen“ fragt vor dem Löschen; „Neu einlesen“ bei Spielständen und Sicherungen liest wirklich neu; das Kernel-Log läuft weiter, wenn die App bei offener Kachel neu gestartet wurde.
- Disc → Dump-Einstellungen: Ohne Ziel steht „— Ziel wählen —“ da (vorher stand das erste Laufwerk da und nichts wurde gespeichert).
- Das Offline-Konto wird wie im Browser über den Platz des Benutzers aktiviert; zwei Benutzer gleichen Namens zeigen ihren Platz.
- Ein abgebrochener Dump heißt „ABGEBROCHEN“, ein liegengebliebener „UNFERTIG“; Store-Kategorien tragen die Namen der Browser-App und sind in allen Sprachen übersetzt.

### Installieren ohne Netzwerk
- Bestätigt ist eine Installation nur durch das eigene Wort der Konsole. Alles andere endet als „fertig, nicht bestätigt“ mit einem Hinweis, statt als „bestätigt“, nur weil der Titel schon in der Liste der Konsole steht.
- Führt die Konsole die Aufgabe eine Minute nach dem Aufruf nicht mehr und steht nichts in der Liste, ist das sofort ein Fehler und kein Warten bis zur Frist.

### Spielstände
- Sichern und Auslesen legen keine Ordner mehr unter dem Einhängepunkt eines abgezogenen Laufwerks an (also auf der Systempartition); Prüfen, Zurückspielen, Einspielen und das Löschen einer ZIP-Datei lesen einen Stick nur noch über die Laufwerkssperre.
- Löschen mit Sicherungsziel scheiterte bei einem Titel, dessen Ordner keine Datei enthalten; er wird jetzt ohne Sicherung gelöscht, mit Hinweis. Mehr als 400 Titel auf einmal werden abgelehnt statt stillschweigend gekürzt.

### Spiele, Packen, Kühlung
- **ShadowMountPlus-Spiele nach einer Uhrumstellung:** Über die App eingehängte Spiele wurden vergessen, wenn die Uhr der Konsole gestellt und die App neu gestartet wurde; sie blieben eingehängt, und spätere Starts trafen auf „Device busy“.
- Der AMPR-Index wird in einem Abbild mit LZ4- oder zstd-Paketen nicht neu aufgebaut (das Spiel fand danach seine Dateien nicht mehr).
- Die Medien-Kachel gilt erst als angelegt, wenn sie wirklich da ist.
- Kühlleistung: Eine Woche aus der Zukunft (die Uhr lief kurz vor) schluckte jeden späteren Messwert.
- Ein beschädigter Index von zstd-Paketen konnte in der Fehlermeldung zu undefiniertem Verhalten führen (Fund des Fuzzings).
- PS4Mount nimmt eine Update- oder Zusatzinhalt-Wahl nur an, solange es läuft; eine zu lange Ordnerliste wird abgelehnt statt abgeschnitten.
- Kleinere Punkte: wahrheitsgemäße Texte nach einem abgebrochenen Dump und bei „Dump Forge beendet“, das zehnte Disc-Abbild gleichen Namens überschreibt das erste nicht mehr, eine halb geschriebene Verlaufszeile wird zurückgenommen, der Name eines eingebauten Profilbilds wird übersetzt.

## Hinweise
- **An der Konsole:** Slim und Pro liefen diesen Stand. Dort erprobt: Fake-Anmeldung zurücksetzen auf Platz 1 und Platz 2 (Slim), eine Uhrumstellung mit gehaltenem Spiel (Pro), die Vollbild-Kachel am Fernseher (Slim), die Installation eines PS4-Pakets von 1,8 GB ohne Netzwerk (Slim) und an der Pro der Packplan mit getestetem Profil, PS4Mount-Wahl bei „aus“, eine zu lange Ordnerliste und das Prüfen einer Sicherung.
- **Nicht an einer Konsole erprobt:** die Sperre für PS4-Spiele auf einem Erweiterungsspeicher und die Ablehnung des AMPR-Index in einem Abbild mit Paketen.
- **Mehrere Benutzer und die Fake-Anmeldung:** np-fake-signin schreibt immer auch in die Einträge von Platz 1, egal wer angemeldet ist. Nach dem Schreiben oder Zurücksetzen als anderer Benutzer die Fake-Anmeldung des Benutzers auf Platz 1 neu schreiben.
- **Am PC geprüft:** 51 Host-Tests mit Lüfter-Simulation, 409 Tests der Vollbild-App, 16 Fuzzer, statische Analyse aller Quelldateien und die Browser-Oberfläche in allen sieben Sprachen ohne Skriptfehler.
- Die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein). Danach eine offene Webseite einmal neu laden.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.3.1.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung (Deutsch) |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Besonders **quer3q** für Kraken Mount, Dump Forge und AMPR EMU NG, **itsPLK** für den Payload Manager, **drakmor** für ShadowMountPlus, **abcde6543** für PS5-NTFS-BROWSER, **gasb07** für PS4Mount sowie **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.3.0...v2.3.1
