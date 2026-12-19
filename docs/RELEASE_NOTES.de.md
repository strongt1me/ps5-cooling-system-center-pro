# PS5 Cooling & System Center – Pro v2.15.0

## Highlights
- **PS4-Spiele mit Trophäen:** Das neue Format „PS4-PKG (mit Trophäen) · für Kraken Mount“ macht aus einem PS4-Spielordner oder -Abbild ein PS4-Paket. Über Kraken Mount gestartet, meldet die Konsole die Trophäen des Spiels an, und „Trophy registration failed“ erscheint nicht mehr.
- **Dump Forge 0.7.0 mit AMPR EMU NG 0.5.4:** Der eigene Bau der App ergänzt die Trophäen-Einträge in PS4-Paketen und setzt die neueste AMPR EMU NG gleich in Abbilder mit Paketen.
- **Browser-App über den ganzen Fernseher:** Im Browser der Konsole wechselt die Quadrat-Taste zwischen Fenster und ganzem Fernseher, auch nach dem Ruhemodus.
- **Die Konsole bleibt nach „Neustart“ nicht mehr dunkel**, wenn die App seit dem Einschalten oft gestartet wurde.

## Neu
### PS4-Pakete mit Trophäen
- Konvertieren → **„PS4-PKG (mit Trophäen) · für Kraken Mount“** für PS4-Ordner und -Abbilder. Dump Forge schreibt ein unkomprimiertes PS4-Paket mit den Trophäen des Spiels ins Ziel B (`Kraken-Games`, jedes Laufwerk), und Kraken Mount richtet es ohne Installation ein.
- „Original danach“ schlägt **Verschieben** vor, solange Kraken Mount läuft, denn Kraken Mount nimmt das Paket erst, wenn das Original nirgends mehr angemeldet ist. Gleich danach lässt die App Kraken Mount neu suchen.
- Der Plan graut „PS4-PKG“ mit dem Grund aus bei einem PS4-Update, einem Zusatzinhalt, einem PS2-Klassiker oder allem anderen, was kein gewöhnliches PS4-Spiel ist. Vorher lehnte erst Dump Forge nach dem Start ab.
- Die Balken: „Schreiben“ zählt nur die Spieldateien und läuft bis 100 %, „Prüfen“ zeigt das Zurücklesen des Pakets.

### Browser-App im Vollbild
- **Quadrat-Taste:** Im Browser der Konsole wechselt sie zwischen Fenster und ganzem Fernseher; die Seite bleibt, wie sie ist. Im Fenster steht sie unten in der Leiste des Browsers neben Dreieck und Options.
- **Knopf „Vollbild“ / „Fenster“** oben rechts wechselt ebenfalls und schlägt denselben Reiter wieder auf. Im Vollbild nutzt die Seite die Breite (sechs statt vier Spielekarten nebeneinander).
- **Im Vollbild öffnen** (System → Weitere Einstellungen, ab Werk aus, in beiden Apps): Die Kachel öffnet die Browser-App gleich über den ganzen Fernseher.
- Die App ändert dafür einige Werte im laufenden Menü der Konsole, nur im Arbeitsspeicher; nach einem Neustart ist dort alles wie vorher. Kennt sie das Menü einer Firmware nicht, ändert sie nichts, und die Seite öffnet sich wie bisher. Vorbild: BFpilot (ItsBlurf), Idee: owendswang.

### Dump Forge 0.7.0
- **Eingebettet 0.6.4 → 0.7.0**, wieder als eigener Bau der App; er ergänzt nur noch die Trophäen-Einträge für PS4-Pakete, alles andere ist 0.7.0.
- **Neu in 0.7.0 laut Veröffentlichung:** PS4-Spiele als Quelle, ein PS4-Update lässt sich in sein Spiel einarbeiten, Update-Pakete für PS5-Spiele, ein Reiter zum Installieren, Schlüssel für DLC-Lizenzen und eine Warteschlange, die sich anhalten lässt.
- **Angehaltene Warteschlange:** Hält jemand sie auf der Seite von Dump Forge an, wartet ein Auftrag der App und sagt, warum. Der Hinweis verschwindet, sobald die Warteschlange wieder läuft.
- **AMPR EMU NG 0.5.4 in Dump Forge:** Die Veröffentlichung 0.7.0 bringt 0.5.1 mit, der Bau der App 0.5.4; Abbilder mit Paketen bekommen sie damit gleich von Dump Forge.

### AMPR EMU NG 0.5.4
- **Eingebettet sind 0.5.4 und 0.5.3** (je normal und debug); 0.5.2 ist entfernt. Pack- und Index-Formate sind unverändert.
- **Neu in 0.5.4 laut Veröffentlichung:** Ein Spiel blieb als installiertes FPKG auf einem schwarzen Bild, weil seine Dateien kein Datum tragen; AMPR EMU NG nennt solchen Dateien jetzt ein gültiges Datum.
- Kraken Mount bringt selbst noch 0.5.3 mit; die App legt ihm vor jedem Start ihre 0.5.4 in den Ordner, auch ohne Internet.

### Vollbild-App: gleich wie im Browser
- **Nur DLC dumpen** (Disc, Dreieck-Taste, solange das Spiel läuft), **Originale entfernen …**, **Pfad öffnen** (Aktionen eines Spiels, öffnet den Dateimanager) und **Alle … Pakete dieses Titels** in die Warteschlange (Pakete, Dreieck-Taste).
- Nach dem Packen, Prüfen, Entpacken und „Originale entfernen“ steht das Ergebnis mit Zahl und Größe im Fenster.

### Packen
- Neuer Knopf **Originale entfernen …**, wenn das Packen (LZ4/zstd) vor dem Ende unterbrochen wurde und neben den Paketen noch Originale liegen (Spiel gestartet, Abbruch, Stromausfall). Jede Datei wird vorher Byte für Byte mit den Paketen verglichen; weicht eine ab, bleibt alles liegen.

## Verbesserungen
- **Dumpen:** Entschlüsselte Dateien tragen in ihren ungenutzten Lücken keine Reste gelöschter Dateien mehr; die App schreibt dort Nullen. Ein PS4-Spiel mit Update in einem Ordner übernimmt Version, Bilder, Trophäendatei und „Was ist neu“ jetzt aus dem Update.
- **Dump-Liste:** Ein eigener Dump-Ordner auf der internen SSD wird jetzt mit durchsucht; seine Dumps stehen in „Dumps aus dem Disc-Bereich“ und lassen sich dort löschen.
- **Reste beendeter Spiele:** Nach einem Spiel, das mit Kraken Mount läuft, blieb bis zum nächsten Neustart ein Ordner mit einer Einhängung zurück (`/mnt/sandbox/<Titel-ID>_000` …). Andere Programme hielten das Spiel für noch laufend, und ShadowMountPlus lehnte das Auswerfen eines Laufwerks nach jedem Spiel zehn Sekunden lang ab. Die App räumt solche Reste jetzt einige Sekunden nach dem Ende weg, nur wenn vom Titel nichts mehr läuft.
- **ShadowMountPlus und Kraken Mount zusammen:** Fünf Minuten nach jedem Start nahm Kraken Mount Spiele von ShadowMountPlus vom Startbildschirm, wenn es diese Abbilder früher selbst eingehängt hatte; ein Spielstart genau dann endete mit „Device busy“. Die App entfernt die alten Einträge von Kraken Mount jetzt vorher.
- **Abbilder mit unterbrochener Änderung:** Wurde das Schreiben von AMPR-Index, APR-EMU oder PlayGo in ein `.ffpkg` oder `.ffpfs` unterbrochen (Absturz, Stromausfall), setzt die App das Abbild jetzt vor dem Kopieren, Verschieben, Konvertieren, Starten, Einhängen, Umbenennen und Entpacken zurück und sieht nach jedem Start selbst alle Abbilder durch.
- **Start gleich nach einer Änderung am Abbild:** ShadowMountPlus hängt ein Abbild erst zehn Sekunden nach der letzten Änderung ein; die App wartet den Rest jetzt ab, statt die Konsole scheitern zu lassen.
- **Start gleich nach dem Ende eines Spiels:** Wurde ein Spiel über das Menü der PS-Taste beendet und in der App sofort wieder gestartet, gab die Konsole es noch frei (`0x80020010`); die App fragt jetzt noch zweimal im Abstand von drei Sekunden.
- **Übertemperaturschutz:** „Aus“ und andere Grenzen gelten sofort, auch während des Countdowns. Solange der Wächter den Lüfter hält, läuft der Langzeitverlauf weiter.
- **Selbst-Update:** Meldet sich die neue Version nach drei Minuten nicht, sagt es die App, statt dauerhaft „Die App startet neu.“ zu zeigen.
- **Disc automatisch sichern:** Läuft beim Einlegen schon ein anderer Auftrag, versucht es die App danach von selbst noch einmal.
- **Weboberfläche:** Die Rückfrage vor dem Löschen konnte hinter einem Fenster liegen; geht eine Antwort der Konsole verloren (WLAN), fragen Downloads, Payload-Profile und Packaufträge noch einmal, statt abzubrechen; Ordnerauswahl und Häkchen der Berechtigungen sind mit Tastatur und Vorlesehilfen bedienbar.
- **Vollbild-App:** „Starten“ wartet wie der Browser 30 statt 8 Sekunden auf die Antwort.
- **Texte:** Rund 160 fehlende Übersetzungen je Sprache nachgetragen; 50 zitierte Knopfnamen passen jetzt zu den echten Knöpfen.

## Fehlerbehebungen
- **Konsole bleibt nach „Neustart“ dunkel:** Wurde die App seit dem Einschalten oft gestartet oder ersetzt, blieb die Konsole beim Neustarten dunkel und kam erst nach mehrmaligem Drücken der Ein/Aus-Taste wieder. Sehr wahrscheinliche Ursache: Bei jedem Ende gab die App im Kern der Konsole einen Verweis auf das Wurzelverzeichnis zurück, den nie jemand genommen hatte. Das tut sie nicht mehr; an der Konsole nachgemessen, steht der Zähler nach einem Neustart der App da, wo er vorher stand.
- **„Daten wegen Beschädigung entfernt“ nach dem Löschen von Spielständen:** „Löschen“ im Reiter Spielstände und das Löschen von Spielständen im Dateimanager entfernten die Dateien, ließen aber ihre Einträge in der Spielstand-Datenbank der Konsole stehen. Jetzt gehen sie mit (vorher eine Kopie der Datenbank, danach eine Prüfung). Das Zurückspielen legt fehlende Einträge wieder an, aus der Sicherung, aus der der Spielstand kommt.
- **Spielstand-Sicherungen:** Die automatische Sicherung und der „Stand vor dem Zurückspielen“ enthalten jetzt eine Kopie der Datenbank. Eine Datenbank, in die die Konsole gerade schreibt, gilt nicht mehr als beschädigt (die App spielte sonst ihre alte Kopie zurück, und was die Konsole geschrieben hatte, ging verloren).
- **Dateimanager, gleiche Namen:** Hatten mehrere ausgewählte Einträge denselben Namen (etwa Suchtreffer aus drei Ordnern), legte „Ersetzen“ einen über den anderen. Jetzt bekommt jeder weitere eine Nummer im Namen.
- **Spielprofile:** Das Laden einer leeren oder fremden Datei löschte alle Profile und meldete Erfolg. Jetzt wird sie abgelehnt, und die Profile bleiben.
- **PS4-Spiele dumpen:** „Nur Update“ entfernte einen fertigen Dump des Spiels, und die Warteschlange übersprang das Update, weil das Spiel schon gedumpt war.
- **Abgesicherter Modus:** Nimmt die Konsole den Neustart an und läuft nach zwei Minuten noch, nimmt die App das Kennzeichen zurück; der nächste normale Neustart führte sonst in den abgesicherten Modus.
- **Überhitzungsschutz nach dem Ruhemodus:** Er beginnt nach dem Aufwachen neu, statt mit den Werten von vorher weiterzuzählen.
- **Vollbild im Browser:** zwei seltene Lücken geschlossen (die große Fenstergröße konnte stehen bleiben, und ein Notende der App konnte das Menü der Konsole mitnehmen).
- **Bibliothek:** Nach einem Neustart zählten Dateien aus dem Backport-Ordner zum Spiel, auch wenn der Ordner weg war. Eine PS4-Fake-Installation von Kraken Mount gilt wieder als Kraken-Mount-Spiel.
- **PS4-Paket von Kraken Mount aus der Spieleliste löschen:** Kraken Mount löscht es jetzt selbst, wie im Reiter KrakenMount.
- **Alte PS4Mount-Spiele übergeben:** Übergeben werden genau die Spiele, die die Rückfrage nennt.
- **Emulatoren:** Auch der erste Katalog lädt im Hintergrund; ohne Internet stand die Vollbild-App sonst bis zu einer Minute still.
- **Spanisch und Italienisch:** Das Ziel eines Auftrags heißt jetzt „Destino“ / „Destinazione“ statt wie die Zieltemperatur.

## Hinweise
- **Aktualisieren:** „Jetzt aktualisieren“ in der App genügt (ab v2.8.0). Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden.
- **An der Konsole ausprobiert (Firmware 12.00, mit Testkopien; das Original eines PS4-Spiels wurde nur gelesen):** ein PS4-Paket mit Trophäen aus einem PS4-Spiel gebaut und über Kraken Mount ohne den Trophäen-Fehler gestartet; ein Abbild mit zstd-Paketen und AMPR EMU NG 0.5.4 von Dump Forge 0.7.0 gebaut und gestartet; ein PS5-FPKG mit Dump Forge 0.7.0 gebaut und gestartet, auch mit angehaltener und wieder freigegebener Warteschlange; Quadrat-Taste und Vollbild-Knopf im Browser, auch nach dem Ruhemodus und nach einem Neustart der Konsole; sauberer Neustart der Konsole nach vielen App-Starts; Spielstände sichern, im Dateimanager löschen und samt Datenbank-Einträgen zurückspielen; Dump einer PS4-Disc mit genullten Lücken.
- **Kraken Mount** bleibt bei der offiziellen 0.5.1; die nächste Fassung ist getaggt, aber noch nicht veröffentlicht.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.15.0.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Besonders:
- **quer3q** für Kraken Mount, AMPR EMU NG und Dump Forge,
- **ItsBlurf** für BFpilot, das Vorbild für den Browser über den ganzen Fernseher, und **owendswang** für die Idee,
- **drakmor** für ShadowMountPlus,
- **BlackBearReloaded** für den ProsperoStore und ps5-homebrew-ui, auf dem die Vollbild-App aufbaut,
- **itsPLK** für den Payload Manager,
- **PSBrew** für MkPFS,
- **abcde6543** für PS5-NTFS-BROWSER,
- **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK.

Und den Testern, die Fehler melden, ihre Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.14.0...v2.15.0
