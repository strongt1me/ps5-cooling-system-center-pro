# PS5 Cooling & System Center – Pro v2.5.4

## Highlights
- **Payloads aktualisieren ohne Umweg:** Eine neuere Fassung ersetzt die vorhandene, beim „Vom PC importieren“ (Browser) und beim Kopieren von einem USB-Laufwerk in den internen Speicher (Browser und Vollbild-App). Die App fragt vorher und zeigt Größe und Datum beider Fassungen.
- **Der Dateimanager fragt, bevor er sendet:** Gibt es einen Namen im Ziel schon, kommt die Frage (Ersetzen, Beide behalten, Überspringen, Abbrechen) sofort und nicht erst, nachdem die ganze Datei hochgeladen war.
- **FAT32-Laufwerke werden erkannt:** Eine Datei ab 4 GiB wird abgelehnt, bevor etwas geschrieben wird, statt mittendrin an der Grenze abzubrechen.
- **Am Auswerfen eines Laufwerks ist nichts geändert.**

## Neu
### Payloads
- **Vom PC importieren:** Ist der Name im Payload-Ordner vergeben, erscheint „Payload ersetzen?“ mit Größe und Datum beider Dateien, den Profilen, in denen der Payload steht, und dem Hinweis, wenn er gerade läuft (er läuft unverändert weiter, die neue Fassung gilt ab dem nächsten Start). Die alte Datei bleibt ganz, bis die neue vollständig da ist. Was kein startbares ELF ist, ersetzt nichts.
- **Von USB in den internen Speicher:** Liegt der Name schon im internen Speicher, heißt der Knopf „Im internen Speicher ersetzen“ (Vollbild-App: Quadrat-Taste „Intern ersetzen“) und fragt genauso.

### Dateimanager
- Eine Teil-Datei, die ein Hochladen auf einem abgezogenen Laufwerk hinterlassen hat, räumt die App weg, sobald das Laufwerk wieder steckt.
- Ein FAT32-Laufwerk steht in den Laufwerkslisten als FAT32. Ein Laufwerk, das kurz nach einem Auswerfen noch nicht geprüft werden kann, steht als „exFAT/FAT32?“; Dateien ab 4 GiB warten dann oder werden mit „in einer Minute noch einmal“ abgelehnt.

## Verbesserungen
- **4-GiB-Grenze von FAT32:** Die Konsole bindet FAT32 über ihren exFAT-Treiber ein, die App hielt solche Laufwerke deshalb für exFAT. Sie liest jetzt einmal je eingestecktem Laufwerk dessen ersten Sektor. Hochladen, Kopieren, Verschieben, Konvertieren, Entpacken, Dumpen und „Original danach“ lehnen eine Datei ab 4 GiB vorab ab.
- **Dumpen:** Ein abgelehnter Dump lässt keinen leeren Ordner mehr zurück.
- **Reiter „Disc“:** Zeile und Knopf folgen dem laufenden Spiel; die Vollbild-App bietet „Dumpen starten“ auch nach einem fertigen Dump an.
- **Vollbild-App:** Die X-Taste auf dem Spiel, das schon läuft, holt es nach vorn.
- **Protokoll:** Ohne ShadowMountPlus schrieb die App bei offener Vollbild-App alle 10 Sekunden eine Warnung. Das ist behoben.
- **Port der Weboberfläche ändern:** Die Seite nennt die neue Adresse, statt die Verbindung kommentarlos zu verlieren.
- **Profilvorschläge:** Die Schwellen (20 % der Zeit über dem Ziel, 20 Lüftersprünge pro Stunde) sind geprüft und bleiben.

## Fehlerbehebungen
### Browser
- „Überspringen“ beim Hochladen sendet die Datei nicht mehr erst an die Konsole.
- Ein Schreibfehler mitten im Hochladen (kein Platz, Laufwerk weg) zeigt den Grund statt „Die Verbindung brach ab“, und die Datei wird nicht ein zweites Mal gesendet.
- Löschen großer Ordner, Spiele und Sicherungen: Die Seite wartet lange genug auf den Start (120 statt 8 Sekunden).
- Ein hineingezogener Ordner landet in dem Ordner, auf den er gezogen wurde. Eine neben die Liste gezogene Datei öffnet der Browser nicht mehr selbst.
- „Diagnose stoppen“ stellt die Zusatzabfragen richtig zurück, auch mit eingeschalteter „USB-Laufwerkstemperatur“.
- Spielstand einspielen fragt die Konsole, bevor die ZIP gesendet wird.
- Kopieren mit „Original danach: Verschieben“ zeigt das Ergebnis der Kopie; „Kopie abbrechen“ bricht nicht mehr den Umzug des Originals ab.
- Einstellungen werden beim Wechsel der Seite neu gelesen (eine Änderung aus der Vollbild-App blieb sonst unsichtbar).
- Dazu: Konvertier-Warteschlange, Reiter „Disc“ nach verdecktem Tab, Lüfter-Selbsttest, PS4Mount „Updates“, Nachtmodus-Anzeige, Benutzername mit Umlauten.

### Vollbild-App
- **Der Fokus folgt dem Eintrag, nicht der Zeilennummer:** In „Spiele“, „Kraken-Games“, „Pakete“ und „PS4 PKG von USB“ konnte nach einem Neuaufbau der Liste ein anderer Eintrag unter dem Fokus stehen; die X-Taste traf dann ein anderes Spiel oder Paket.
- Einstellungen zeigen nach einem abgelehnten Speichern wieder, was gilt.
- Payload-Profile: Ein zweites Speichern kurz nach dem ersten verwirft das erste nicht mehr.
- Der Verlauf nennt Dumps, Disc-Abbilder und weitere Aufträge beim Namen.

### Konsole
- Die Frage vor dem Hochladen und das Hochladen selbst antworten gleich (kaputter oder zu langer Name, Ordner gleichen Namens).
- Namen von 240 bis 255 Bytes lassen sich hochladen, bearbeiten und ansprechen.
- Verschieben zwischen zwei Laufwerken löscht das Original auch dann, wenn dessen Zeitstempel vor der Uhr der Konsole liegt.

## Hinweise
- **Auswerfen:** Der Ablauf des Auswerfens und die Auswerfen-Knöpfe sind unverändert. Zwei neue Zugriffe auf Laufwerke halten dessen Regeln ein: das Wegräumen der Teil-Datei und das Lesen des ersten Sektors für die FAT32-Erkennung. Beide gehen durch das Laufwerkstor, ruhen während eines Auswerfens und in der Minute danach, und ein Auswerfen, das beginnt, wartet auf sie.
- **Ohne ShadowMountPlus auswerfen** geht jetzt auch an Firmware 12.00: an der Slim erprobt, mit einem FAT32-Stick aus dem Browser und mit einer USB-SSD aus der Vollbild-App.
- **Ohne ShadowMountPlus und ohne Kraken Mount** startet nichts aus `/data/homebrew`, auch die beiden Kacheln der App nicht. Die Weboberfläche am PC oder Handy geht weiter.
- **An der Slim erprobt (Firmware 12.00):** Payload ersetzen (Browser und Vollbild-App), die Frage vor dem Hochladen, FAT32-Erkennung, das Wegräumen der Teil-Datei, der Dump ohne leeren Ordner, „Dumpen starten“ nach einem fertigen Dump, das Protokoll ohne ShadowMountPlus. Die Pro hat denselben Stand bekommen; eigens erprobt wurde dort nichts.
- **Nicht an einer Konsole erprobt:** ein USB-Laufwerk, das nur lesbar zurückkommt (ein Host-Test deckt es), und die Schwellen der Profilvorschläge. Die beiden Konsolen maßen in 34 Sitzungen keine Sekunde über dem Ziel, die Schwellen sind deshalb an simulierten Sitzungen geprüft.
- **Teil-Dateien** nach einem Absturz der Konsole, Reste eines Kopierens im Dateimanager und NTFS-Laufwerke räumt die App nicht von selbst auf.
- Die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (dafür muss die Vollbild-App geschlossen sein). Eine offene Webseite danach einmal neu laden.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.5.4.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung (Deutsch) |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Besonders **drakmor** für ShadowMountPlus, über das die App USB-Laufwerke auswirft, **quer3q** für Kraken Mount, Dump Forge und AMPR EMU NG, **abcde6543** für PS5-NTFS-BROWSER, **gasb07** für PS4Mount, **itsPLK** für den Payload Manager sowie **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK. Und an die Tester, die Fehler melden, ihre Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.5.3...v2.5.4
