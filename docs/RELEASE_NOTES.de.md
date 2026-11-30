# PS5 Cooling & System Center – Pro v2.2.0

## Highlights
- **Pakete installieren ohne Netzwerkverbindung.** Ohne Netzwerk liest der Installer der Konsole nicht von `127.0.0.1`, und eine Installation scheiterte mit `0x80B21121`. Jetzt bekommt die Konsole ein Paket, das eine ganze Datei auf einem Laufwerk ist, über seinen Pfad und liest es selbst. Den Fortschritt zeigen die Benachrichtigungen der PS5; die App wartet auf das Ende und bestätigt das Ergebnis in der Liste der Konsole. Browser und Vollbild.
- **DLC nur mit Lizenz mit Dump Forge 0.6.1.** Ein DLC nur mit Lizenz eines Spiels mit Symbolbild war ausgegraut, weil Dump Forge 0.6.1 das Symbolbild des Spiels mit einpackt und das Paket dann verwirft (der Fix quer3q/ps5-dump-forge#86 ist noch nicht veröffentlicht). Jetzt baut die App ein solches DLC aus einem kleinen Hilfsordner, der nur die `dlc_emu.ini` und `param.json` des Spiels enthält, und entfernt ihn danach.
- **Zwei Gesamtprüfungen von Vollbild- und Browser-App**, alle Befunde behoben – darunter ein leerer 24-h-Verlauf nach dem Ausschalten, ein Kopier-Abbruch, der eine fremde Datei löschen konnte, und ein Dump, der sich nach einem Absturz nie löschen ließ.

## Neu
- **Langzeitverlauf:** Wo die Konsole aus war, setzt die Linie ab, eine gestrichelte Linie markiert die Lücke, und die Zeitangabe sagt „mit einer Lücke“.
- **Payload-Liste:** Kraken Mount und Dump Forge erscheinen mit Namen und Fassung statt als „payload.elf“.
- **Dump ersetzen:** Der alte Dump bleibt beiseite, bis der neue fertig ist, und kommt zurück, wenn der neue scheitert oder abgebrochen wird.

## Fehlerbehebungen
- **Verlauf:** 24-h-Verlauf, Kühlleistung und Spielzeit werden erst aufs Laufwerk geschrieben, dann ersetzt (eine kurz nach dem Speichern ausgeschaltete Konsole kam mit leerem Verlauf zurück). Uhrumstellungen nach dem Start bringen die Reihenfolge nicht mehr durcheinander.
- **Installieren ohne Netzwerk:** Ein verlorener Installationshelfer wird ersetzt; „spielbar“ ohne Zahlen, eine Aufgabe, die die Konsole nicht mehr nennt, und die Frist beenden das Warten richtig. Ein Ende, das die App nicht bestätigen kann, heißt „fertig, nicht bestätigt“ und bittet, das Laufwerk erst nach der Benachrichtigung der PS5 zu entfernen. Die Warteschlange bietet dafür kein „Abbrechen“.
- **Dateimanager:** Eine Kopie entsteht unter einem Zwischennamen und bekommt erst am Ende ihren Namen; ein Abbruch fasst eine gleichnamige Datei, die jemand anderes angelegt hat, nicht mehr an. Das Vollbild behält die Ablage, bis der Einfügen-Auftrag wirklich läuft.
- **Dumps:** Ein nach einem Absturz „läuft noch“ gebliebener Dump lässt sich löschen, und ein dafür beiseitegelegter kommt zurück; Löschen wird abgelehnt, solange ein Dump läuft (der Knopf ist dann ausgeblendet) oder sein Spiel läuft. Bei abgezogenem Stick entstehen keine Dump-Ordner mehr auf der Systempartition.
- **Konvertieren:** „Original danach: löschen“ löscht nie ein Original, dessen Verknüpfungen das Abbild oder Paket auslässt – auch mit mehr als vier Spielen in der Warteschlange.
- **Spielstände:** Löschen nur mit dem Sicherungslaufwerk, das die Frage genannt hat; ein geändertes Laufwerk fragt neu.
- **Spiele von Kraken Mount** (aus einer `.pkg` oder dem Ordner Kraken-Games) bekommen die Begründung von Kraken Mount statt „nicht bekannt“ oder „in einen Ordner entpacken“.
- **Browser:** Nach einer Rückfrage bekommt der Knopf, der sie geöffnet hat, den Fokus zurück; die Dateiwähler sind mit Tab erreichbar und mit Enter zu öffnen; der Installationshinweis verlangt kein Netzwerk mehr.
- **Vollbild:** Das angehaltene Protokoll bleibt auf seiner Zeile; lange Gründe auf der Pakete-Seite passen in die Karte; deutsch gebliebene Texte übersetzt.
- **Kernel-Log:** Ohne Bild (Fernseher aus) öffnet die App die Bildausgabe nicht mehr alle 5 s neu; die Kerntakte stehen in der richtigen Reihenfolge.

## Hinweise
- **An der Konsole:** Slim und Pro liefen diesen Stand. Installieren ohne Netzwerk zweimal mit einem PS4-Paket von USB erprobt (18 s, von der Konsole bestätigt); ein PS5-Paket ohne Netzwerk nicht. Das DLC nur mit Lizenz über den Hilfsordner an der Slim aus einer Testkopie eines echten Spiels gebaut. Dump ersetzen, Löschen während eines Dumps und Löschen eines unfertigen Dumps an der Slim mit ASTRO's PLAYROOM erprobt.
- **Am PC geprüft:** 51 Host-Tests mit Lüfter-Simulation, 407 Tests der Vollbild-App, Browser-Prüfungen in drei Sprachen, zwei Runden unabhängiger Durchsicht.
- Die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein). Danach eine offene Webseite einmal neu laden.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.2.0.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung (Deutsch) |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Besonders **quer3q** für Kraken Mount, Dump Forge und AMPR EMU NG, **itsPLK** für den Payload Manager und ps5-pkg-manager (der den Weg zum Installieren ohne Netzwerk zeigte), **drakmor** für ShadowMountPlus, **abcde6543** für PS5-NTFS-BROWSER, **gasb07** für PS4Mount sowie **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.1.0...v2.2.0
