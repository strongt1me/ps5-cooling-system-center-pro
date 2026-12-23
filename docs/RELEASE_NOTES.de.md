# PS5 Cooling & System Center – Pro v2.16.0

## Highlights
- **Ein viel größerer Dateimanager:** Lesezeichen, Pfad eingeben, Bilder zoomen, eine Auswahl herunterladen, die größten Dateien, Payloads starten und Pakete installieren aus jedem Ordner, ZIP und 7z sowie Netzwerkfreigaben (SMB, FTP, WebDAV).
- **Eine einfachere Spielstand-Seite:** vier Felder – Jetzt sichern, Zurückspielen, Automatisch sichern, Andere Konsole – und die neuesten Sicherungen mit allen ihren Spielen.
- **Das Steuerkreuz geht dorthin, wohin man zeigt**, im Browser der Konsole und in der Vollbild-App.
- **Sehr große Pakete lassen sich installieren:** Die App wartet, solange die Konsole noch liest, und zeigt, wie weit sie ist.
- **PS4-Pakete werden kleiner und sicherer:** vier Stufen wie beim FPKG, und ein Paket, das die Konsole ausschalten könnte, wird nicht mehr installiert.

## Neu
### Dateimanager
- **Lesezeichen** bei den Orten, **Pfad eingeben**, **neue Textdatei** und Bilder, die sich **zoomen, verschieben und drehen** lassen (auch in der Vollbild-App, PNG und JPEG).
- **Mehrere Einträge herunterladen** auf einmal als eine TAR-Datei oder einzeln (Browser am Handy oder PC); in der Vollbild-App öffnet ein QR-Code dieselbe Auswahl am Handy.
- **Ergebnisse** der letzten Kopier-, Verschiebe- und Löschaufträge und die **50 größten Dateien und Ordner** eines Laufwerks oder Ordners.
- **Dateien direkt öffnen:** eine `.elf` als Payload starten oder zu den Payloads legen, die Infos einer `.pkg` ansehen und sie installieren, eine `.img` als NTFS-Abbild öffnen.
- **ZIP und 7z:** hineinsehen und entpacken, auch mehrteilige Archive und auf NTFS-Laufwerken, als Auftrag mit Fortschritt und Abbrechen.
- **Netzwerk:** SMB-Freigaben von PC oder NAS (SMB 2 und 3), FTP-Server und WebDAV-Server, nur lesend: ansehen, suchen, herunterladen und auf die Konsole kopieren.
- „Ganzes System“ heißt jetzt **„Systembereich“** und zeigt keinen irreführenden freien Platz mehr.

### Spielstände
- **Vier Felder** zum Start, jedes öffnet nur seinen Teil; „Zur Übersicht“ (Vollbild-App: Kreis-Taste) führt zurück.
- **Zuletzt gesichert:** die drei neuesten Sicherungen mit allen ihren Spielen.
- **Jede Sicherung zeigt alle ihre Spiele.**
- **Kästchen beim Zurückspielen und Auslesen**, wie beim Sichern: die Spiele einer Sicherung anhaken und mit einem Knopf zurückspielen, oder die Titel anhaken, die für eine andere Konsole ausgelesen werden. Mehrere Spiele laufen nacheinander in einem Vorgang („Spiel 2 von 3“); jedes bekommt weiter seine eigene Sicherung des Stands davor. In der Vollbild-App hakt die X-Taste an.
- **„Als ZIP“ heißt jetzt „Für andere Konsole auslesen“** (Vollbild-App: „Auslesen auf …“) und sagt, dass das keine Sicherung für diese Konsole ist.
- Der Dateimanager zeigt bei Ordnern nicht mehr installierter Spiele den **Namen des Spiels**.

### App-Aktualisierung
- **Ältere Kopien im Autoloader und im Payload Manager** lassen sich mit der Aktualisierung ersetzen, damit der nächste Jailbreak nicht wieder die alte Version startet. Jede Kopie steht mit einem Kästchen da, das man abwählen kann.

### PS4-Pakete
- **Vier Stufen für „PS4-PKG (mit Trophäen)“:** Schnell (empfohlen), Ausgewogen, Kleinste und Unkomprimiert. Bisher waren diese Pakete immer unkomprimiert. Auf dem Ziel muss weiter Platz für das ganze Spiel sein, deshalb geht FAT32 nur bis 4 GB.
- **Schutz vor Paketen, die die Konsole ausschalten können:** Ein PS4-Spiel oder -Update, dessen `param.sfo` fehlt oder fehlerhafte Kennungen hat, installiert die App nicht mehr und nennt das Feld. Baut sie ein Abbild aus einem PS4-Ordner, leert sie das betroffene Feld im Abbild; der Ordner bleibt, wie er ist.
- **Ein fertiges PS4-Paket wird gegengelesen:** Ist seine `param.sfo` nicht in Ordnung, wird das Paket wieder entfernt, und die Meldung nennt das Feld. Einen Spielordner, dessen Kennungs- oder Versionsfeld eine unübliche Form hat, lehnt die App schon vor dem Bau ab und nennt das Feld; als Abbild lässt er sich weiter konvertieren.
- **Zu wenig Platz beim Installieren** (`0x80B21104`) steht jetzt im Klartext da. Der Hinweis vor dem Installieren rechnet wie die Konsole: Paketgröße, ein Fünftel davon und 2 GB.

### Fremdbausteine
- **Dump Forge 0.7.1** (eigener Bau mit den Trophäen-Einträgen im PS4-Paket), **Kraken Mount 0.6.1** und AMPR EMU NG 0.5.4. ShadowMountPlus 1.7beta13 ist gegengelesen; an der App war dafür nichts zu ändern.
- **Kraken Mount 0.6.1:** Eine Homebrew-App, die bei seinem Start schon lief, schaltet die Konsole beim Schließen nicht mehr aus (CE-108262-9). Die Korrektur stammt aus diesem Projekt. Abbilder aus Werkzeugen auf Basis von MkPFS werden gelesen.

## Verbesserungen
- **Steuerkreuz im Browser der Konsole:** Von einer leeren Stelle aus geht es zum nächsten Ziel in dieser Richtung; Fenster und Menüs halten den Zeiger fest, sobald der erste Druck ihn hineingeholt hat; hoch und runter gehen Reihe für Reihe; Regler ändern sich mit links und rechts.
- **Steuerkreuz in der Vollbild-App:** Lange Menüs rollen, Menüs beginnen auf einer brauchbaren Zeile, Listen halten ihre Zeile, während Einträge kommen und gehen.
- **Fertige Meldungen im Browser** gehen nach 5 Sekunden von selbst weg; Fehler und Warnungen bleiben.
- **Reiter „Sicherungen“ ohne Sicherung** sagt jetzt, wo gesicherte Spielstände stehen.
- **Neue Spielstand-Sicherungen liegen in `PS5-Sicherung/Spielstände`**; Sicherungen im alten Ordner bleiben in der Liste und werden nach dem ersten Zurückspielen hinübergezogen.

## Fehlerbehebungen
- **Ein Paket mit 212 GB scheiterte** mit „nicht innerhalb von 120 Sekunden angenommen“, obwohl die Konsole noch sein Verzeichnis las. Die App wartet jetzt, solange die Konsole liest, und der Balken zeigt das Einlesen statt „0 %“.
- **Browser der PS5:** Knöpfe, die eine Datei auswählen oder speichern (Hochladen, Profile laden und sichern, Exporte), fehlen dort jetzt. Der Browser der Konsole kann das nicht und meldete dabei CE-116960-3.
- **Spielstände zurückspielen:** Die falsche Warnung „haben keinen Eintrag in der Liste der Konsole“ bei vielen PS5-Spielen ist behoben.
- **Warteschlange in der Vollbild-App:** Eine Meldung, die länger ist als ihre Zeile (ein Fehler mit Pfad), steht jetzt vollständig unter der Liste.
- **Dumpen auf Firmware 14.00 bis 14.23:** Das Entschlüsseln fehlte dort und geht jetzt auch (von ZigZagBoi1). An einer Konsole mit 14.xx noch nicht ausprobiert.
- **Viele kleinere Korrekturen** aus einer Durchsicht des ganzen Programms (Spielstände, Dateimanager, Netzwerk, Archive, Übersetzungen); die ganze Liste steht im CHANGELOG.

## Hinweise
- **Aktualisieren:** „Jetzt aktualisieren“ in der App genügt (ab v2.8.0). Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden.
- **Netzwerkfreigaben** sind nur lesend. FTP und WebDAV über `http://` übertragen Kennwort und Dateien unverschlüsselt; ein Kennwort wird nur auf Wunsch gespeichert.
- **An einer PS5 Slim ausprobiert (Firmware 12.00):** jede Stufe des Dateimanagers, das Installieren von Paketen, das Steuerkreuz im Browser, die Spielstand-Seite mit dem Controller in beiden Oberflächen, Kraken Mount 0.6.1 mit einem gestarteten Spiel, ein FPKG und ein Abbild mit zstd-Packs, gebaut mit Dump Forge 0.7.1, sowie ein PS4-Paket in der Stufe „Schnell“ (aus 5,0 GB wurden 1,76 GB; es startete über Kraken Mount ohne Trophäen-Fehler). Nicht ausprobiert: die PS4-Stufen „Ausgewogen“ und „Kleinste“ an der Konsole (am PC geprüft), SMB mit Samba oder einem NAS, FTP-Server auf einem NAS oder PC, mehrere Spiele auf einmal zurückspielen oder auslesen an der Konsole (am PC getestet).

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.16.0.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Besonders:
- **ItsBlurf** für BFpilot, das Vorbild für die neuen Teile des Dateimanagers und für den Browser über den ganzen Fernseher, und **owendswang** für die Idee,
- **quer3q** für Kraken Mount, AMPR EMU NG und Dump Forge,
- **ZigZagBoi1** für den Beitrag, der das Entschlüsseln beim Dumpen auf Firmware 14.00 bis 14.23 bringt,
- **Ronnie Sahlberg** für libsmb2 und **Igor Pavlov** für das LZMA SDK,
- **drakmor** für ShadowMountPlus,
- **BlackBearReloaded** für den ProsperoStore und ps5-homebrew-ui, auf dem die Vollbild-App aufbaut,
- **itsPLK** für den Payload Manager,
- **PSBrew** für MkPFS,
- **abcde6543** für PS5-NTFS-BROWSER,
- **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK.

Und den Testern, die Fehler melden, ihre Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.15.2...v2.16.0
