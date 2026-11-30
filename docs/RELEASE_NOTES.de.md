# PS5 Cooling & System Center – Pro v2.1.0

## Highlights
- **DLC als eigene Pakete.** Beim Konvertieren ins Format FPKG listet das Fenster die DLC, die die `dlc_emu.ini` des Spiels nennt (mit Daten oder nur die Lizenz), ab Werk ist keins gewählt. Für jedes angehakte baut Dump Forge 0.6.1 ein eigenes `<Content-ID>.pkg` neben das Paket des Spiels, sobald dieses fertig und geprüft ist – zum Installieren unter „Pakete“. Ein gescheitertes DLC-Paket ändert nichts am Paket des Spiels, und „Original danach“ lässt das Original dann liegen. Für Kraken Mount sind sie nicht nötig. Browser und Vollbild.
- **Warteschlange beim Hochladen im Dateimanager (Browser).** Jede Auswahl wird ein Eintrag: Dateien, ein Ordner oder mehrere hineingezogene Ordner. Die Einträge laufen nacheinander, jeder mit eigenem Ziel; wartende lassen sich entfernen, der laufende oder alle abbrechen; oben Gesamtfortschritt, Tempo und Restzeit. Was es am Ziel schon gibt, wird übersprungen, ohne gesendet zu werden, und auf eine belegte Konsole wird gewartet, statt den Eintrag scheitern zu lassen.
- **Kraken Mount 0.4.3 und Dump Forge 0.6.1** eingebaut. Den neuen Reiter „Fan“ von Kraken Mount schaltet die App in ihrer Kopie ab, damit er nicht gegen ihre Lüfterregelung arbeitet.

## Neu
- Payload-Profile: Ein Payload direkt nach elfldr scheitert nicht mehr, weil der Lader gerade neu startet – die App versucht es bis zu 5 s lang erneut (wie der Payload Manager 0.6.4).
- FAQ: „Welches Profil passt zu meinem Spiel?“ in allen sieben Sprachen. `tools/cooling_thresholds.py` prüft die Schwellen der Profilvorschläge an echten Sitzungen.

## Fehlerbehebungen
Eine Gesamtprüfung der App (sieben unabhängige Prüfungen, Lüfter-Simulation, REA-Prüfung der Programme, Live-Abfragen an beiden Konsolen), danach eine zweite Runde über alles Geänderte:
- **Lüfter:** Der Start der App während eines Spiels oder das Loslassen des Wächters schickt den Lüfter nicht mehr für rund 20 s auf volle Drehzahl (Simulation: 37 % statt 99 %, 57 % statt 92 %). Die Automatik beginnt mit dem Wert der Konsole. Was der Wächter selbst schreibt, gilt nicht mehr als „die Konsole hat die Einstellung geändert“, und ein Schreibfehler steht einmal im Protokoll statt alle 5 s.
- **Kernel-Log-Seite:** Zeilen konnten ohne Lücken-Hinweis fehlen, wenn die letzte Abfrage in einer sich wiederholenden Meldung endete. Die App selbst schreibt nicht mehr alle 5 s drei Zeilen ins Kernel-Log, und „Wer hält das Laufwerk?“ füllt es auf Firmware 12.00 nicht mehr mit Ablehnungen.
- **Hochladen:** Die nächste Datei der Warteschlange bekommt kein „Es wird gerade schon eine Datei hochgeladen“ mehr; NTFS-Ordner mit angepasstem Namen werden richtig befüllt; eine Datei an der Stelle eines Ordners stoppt den Eintrag mit Grund; das Fenster „Namen schon vorhanden“ wartet, bis kein anderes Fenster offen ist; leere Dateien zeigen 0 B.
- **Konvertieren / DLC:** Dump Forge wird sauber beendet, wenn ein DLC-Auftrag hängt; Abbild-Spiele zählen ihre DLC-Größe; FAT32 prüft das Paket des Spiels allein; ein eigenes Dump Forge älter als 0.6.1 wird für DLC abgelehnt; die DLC-Liste wird genau so gelesen wie von Dump Forge.
- **Pakete:** Ein Installationsfehler, den die App nicht kennt, sagt das jetzt, und das Protokoll nennt „Versuch 1 von 3“ nur noch, wenn wirklich ein weiterer folgt.
- **Vollbild:** Warnungen der Prüfung vor dem Konvertieren dürfen vier Zeilen haben und enden gekürzt mit „…“.

## Hinweise
- **An der Konsole:** Die Slim lief mit diesem Stand (mit der Versionsnummer von 2.0.0): Alle Seiten öffnen ohne Fehler, das Kernel-Log bekommt keine Zeilen der App mehr alle 5 s, „Wer hält das Laufwerk?“ flutet es nicht mehr, und Hochladen, die neue Upload-Prüfung und die Antwort für einen vorhandenen Ordner funktionieren auf dem echten Laufwerk. Kein Spiel der Testkonsole hat DLC in seiner `dlc_emu.ini`; das Bauen von DLC-Paketen ist deshalb nur am PC geprüft.
- **Am PC geprüft:** 51 Host-Tests mit der Lüfter-Simulation (neu: Kernel-Log-Leser), 406 Tests der Vollbild-App, die Warteschlange beim Hochladen in 15 Szenarien gegen Test-Server, drei Runden unabhängiger Prüfung.
- Die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein). Danach eine offene Webseite einmal neu laden.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.1.0.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die vollständige Liste steht in der App unter „Credits“ bzw. Profil → Danke. Besonders **quer3q** für Kraken Mount, Dump Forge (samt DLC-Paketen) und AMPR EMU NG, **drakmor** für ShadowMountPlus, **abcde6543** für PS5-NTFS-BROWSER, **gasb07** für PS4Mount, **itsPLK** für den Payload Manager und den Payload-Spiegel sowie **John Törnblom** und allen Beteiligten am PS5-Payload-SDK.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.0.0...v2.1.0
