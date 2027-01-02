# Handbuch

[README](../README.de.md) · [Handbuch](HANDBUCH.md) · [API](API.md) · [Entwicklung](ENTWICKLUNG.md)

> **This document is in German.** The [README](../README.md) is in English, and the manual is also built into the app in seven languages (page "Manual").

Ausführliche Bedienung von PS5 Cooling & System Center - Pro, Stand v2.14.0. Die Kurzfassung
steht in der [README](../README.de.md); die Schnittstelle der App in [API.md](API.md). Dieses Handbuch ist das
Nachschlagewerk für Fortgeschrittene: Es nennt auch Pfade, Dateiformate, Grenzen und das Verhalten in Sonderfällen.

## Überblick: die Seiten der Oberfläche

Nach dem Start: Browser auf **`http://<PS5-IP>:8086`**. Der Port ist fest, weil die Kacheln diese Adresse benutzen.

- **Kühlung** — Klartext-Status, wärmster Punkt, Lüfter (Ring) und laufendes Spiel; darunter Zieltemperatur mit
  Schnellwahl, Betriebsart (Leise/Ausgewogen/Kühl), Nachtmodus, Lüfterkurve, Temperaturverlauf, Sensoren und Profile pro
  Spiel. Die Expertenansicht ergänzt Regelzustand, Lüfterdiagnose, Verläufe und erweiterte Parameter.
- **Spiele** — die Spiele des Startbildschirms (starten, kopieren, konvertieren, packen, löschen) und die Reiter
  **Spielzeit**, **Spielstände**, **Pakete**, **KrakenMount**, **Disc**, **Sicherungen** und **Verlauf**.
- **Emulatoren** — die Emulatoren aus dem Katalog des ProsperoStore laden, starten und löschen (siehe [Emulatoren](#emulatoren)).
- **Dateimanager** — die Ordner der Konsole, der Laufwerke und NTFS-Laufwerke.
- **Payloads** — laufende, gespeicherte und auf USB liegende Payloads, Profile (Abläufe) und „Payloads herunterladen“.
- **System** — ShadowMountPlus, Konsole, Firmware, Netzwerk, Bildschirm, QR-Code „Am Handy öffnen“, Speicherplatz (mit
  „Auswerfen“), Kühlleistung über die Zeit, Zusatzabfragen; der **Expertenmodus** (nur hier, ab Werk aus) blendet Diagnose
  und Rohwerte ein.
- **Profil** — Anzeigename, Profilbild, Offline-Konto, Fake-Anmeldung, Profile sichern und übertragen.
- **Protokoll** — Ereignisse der App (als `.log` exportierbar) und das Kernel-Log live.
- **Credits**, **Handbuch** und **FAQ** — Handbuch und FAQ sind in der gewählten Sprache eingebaut (ohne Bildschirmfotos)
  und öffnen am PC in einem neuen Tab.

**Power-Optionen.** In der Kopfzeile jeder Seite stehen vier Knöpfe: **Ruhemodus**, **Neu starten**, **Ausschalten** und
**Abgesicherter Modus**. Sie wirken beim ersten Klick, ohne Rückfrage; solange ein Befehl läuft, ist der Knopf gesperrt.
Ruhemodus, Neustart und Ausschalten gehen denselben Weg wie das Ein/Aus-Menü der PS5: Die Konsole zeigt ihre Meldung
(z. B. „Die PS5 wird in den Ruhemodus versetzt“) und meldet die Benutzer ab. „Ausschalten“ schaltet ganz aus, auch wenn
der Ruhemodus eingeschaltet ist. Nimmt die Systemoberfläche Ruhemodus oder Ausschalten nicht an, löst die App sie direkt aus
(ohne Meldung). Nicht gespeicherte Spielstände gehen beim Ausschalten und Neustart verloren. Der abgesicherte Modus ist ein Menü
beim Hochfahren; „PS5 neu starten“ führt von dort zurück.

**Design.** Neben der Sprachwahl stehen vier Designs: **Standard** (dunkelblau, leuchtende Ränder), **Hell**, **Dunkel**
und **Optimal** (für Fernseher und PS5: kräftiger Kontrast, größere Schrift, ohne Transparenz, am schnellsten gezeichnet).
Jedes Gerät merkt sich seine Wahl im Browser.

**Protokolldatei.** Jedes Ereignis steht auch in `/data/PS5-Cooling-Center/app.log` (spätestens 2 s später, Warnungen
sofort; ab 1 MB wird die Datei zu `app.old.log`). Jeder Start beginnt mit `===== … gestartet =====`, ein reguläres Ende
schreibt `===== … beendet: <Grund> =====`; fehlt diese Zeile, sagt es der nächste Start.

**Rückfragen.** Beenden, Abbrechen, Starten und die Power-Optionen wirken sofort. **Löschen** fragt immer zuerst und nennt,
was weggeht (Name, Art, Ort, Größe) – im Browser wie in der Vollbild-App.

## Kühlung

### Betriebsarten

| Modus | Verhalten |
| --- | --- |
| `automatic` (Automatik an) | Komfortregelung: hält die Zieltemperatur, sanft und träge. |
| `observe` (Automatik aus, „Beobachten“) | Nur Beobachtung. Der Lüfter wird nur angefasst, wenn per Schnellwahl oder „Direkt setzen“ eine feste Schwelle gesetzt wurde (45–91 °C). Sie bleibt gespeichert (`fan_threshold_pinned`) und gilt auch nach einem Neustart der App; ohne sie bekommt die Konsole ihre eigene Einstellung (91 °C) zurück. |

### Komfortregelung

Ziel ist **nicht** die niedrigste Temperatur, sondern ein ruhiger, unauffälliger Lüfter (angelehnt an die
Temperaturregelung von Xbox 360 DashLaunch).

| Parameter | Standard | Bedeutung |
| --- | --- | --- |
| `target_temp_c` | 66 °C | zu haltende Temperatur (50–91, bis 72 empfohlen) |
| `profile` | comfort | comfort / balanced / cool (= Leise / Ausgewogen / Kühl); legt Band, Mittelwert, Schrittweite und Komfortgrenze fest |
| `control_band_c` | 14 / 10 / 8 K | Regelband je Profil |
| `deadband_c` | 1 °C | Ruhezone nur beim Runterregeln |
| `control_interval_s` | 1 s | Regelschritt und Messung jede Sekunde |
| `average_window_s` | 4 s | gleitender Mittelwert (3 s bei Kühl) |
| `max_step_pct` | 1 % | Änderung je Schritt (2 % bei Ausgewogen und Kühl) |
| `safety_temp_c` | 78 °C | Notfallgrenze (72–95; wirksam mindestens Ziel + 4) |
| `fan_cap_pct` | 100 | Obergrenze der Drehzahl im Normalbetrieb (30–100) |
| `warning_follows_target` | 1 | Warnschwelle folgt dem Ziel |

So arbeitet die Regelung:

- Sie nutzt **nie** den Rohwert, sondern den gleitenden Mittelwert; der **Trend** zählt mehr als der Einzelwert (fällt die
  Temperatur schon, wird nicht weiter hochgeregelt).
- Die Drehzahl folgt der **weichen Lüfterkurve** (unten) und steigt schon 10 °C unter dem Ziel sanft an. Runterregeln erst
  nach 20 s stabil niedriger Temperatur, bei deutlich zu kühler Konsole schneller.
- **Komfortgrenze**: Im Normalbetrieb dreht der Lüfter höchstens auf 65 % (Leise), 85 % (Ausgewogen) bzw. 100 % (Kühl),
  damit ein unerreichbares Ziel ihn nicht dauerhaft hochjagt. Ab `safety_temp_c` gelten Kurve, Trend und Komfortgrenze nicht.
- **Schnellwahl** auf der Karte „Zieltemperatur“: In der Automatik setzt sie das Ziel (Kühl 62, Ausgewogen 77, Leise 91 °C),
  im Beobachten eine feste Schwelle (58, 65, 74 °C) – sofort, ohne „Übernehmen“.
- **Ziele über 72 °C** sind erlaubt; die Konsole läuft dann wärmer und leiser. Die Notfallgrenze liegt immer mindestens bei
  Ziel + 4 °C (bei 91 °C also 95 °C); der eingestellte Wert bleibt gespeichert und gilt wieder, wenn das Ziel sinkt.
  **91 °C** ist der Wert, den die Firmware bei jedem Zustandswechsel selbst einstellt: Ein Ziel von 91 °C heißt „so leise wie
  ohne App“, erst darüber greift die Regelung ein. Die Firmware schützt sich unabhängig davon selbst.
- **Warnschwelle**: Mit `warning_follows_target` (ab Werk an) gilt in der Automatik max(`warning_cpu_c`, Ziel + 2 °C) –
  beim Spielprofil das Ziel des laufenden Spiels; die Hauptchip-Schwelle liegt 5 °C darüber. Aus = genau `warning_cpu_c`.
- **Profile pro Spiel**: Läuft ein Spiel, speichert „Aktuelle Einstellung merken“ Ziel und Betriebsart für diesen Titel; die
  App schaltet dann automatisch um. Voraussetzung ist die Spielerkennung unter *System → Zusatzabfragen*. Export und Import
  der Spielprofile stehen auf der Seite Profil.
- **Vorschläge aus deinen Sitzungen** (seit 28.11.2026, `src/coolsuggest.c`): Die Spielzeit misst je Sitzung, nur solange die
  Automatik regelt, wie lange der geregelte Wert (Mittel des wärmeren Sensors) 1 °C oder mehr über dem Ziel lag und wie oft
  der Lüfter um mindestens 10 Prozentpunkte sprang, dazu Ziel, Betriebsart und ob ein Spielprofil galt. Es zählen Sitzungen ab
  10 Minuten, zu mindestens 80 % in der Automatik, ohne Wechsel der Einstellung (z. B. Nachtmodus mitten im Spiel), aus den
  letzten 120 Tagen, je Spiel die neuesten zehn. Ab drei solchen Sitzungen ohne Spielprofil: **Kühl** (gleiches Ziel), wenn 20 %
  der Zeit oder mehr über dem Ziel lagen oder die Temperaturwarnung kam; sonst **Leise**, wenn der Lüfter 20-mal pro Stunde oder
  öfter sprang. Was schon global gilt, wird nicht vorgeschlagen, und „Leise“ nie gegen Spitzen. *Übernehmen* legt das Spielprofil
  an, *Ausblenden* verbirgt diesen Vorschlag (ein anderer für dasselbe Spiel erscheint wieder; `suggest-hidden.txt` im
  Datenordner). Bei einem gespeicherten Profil zeigt die Karte ab zwei Sitzungen mit genau diesem Profil die **Wirkung**:
  Zeit über dem Ziel, Lüftersprünge, typische Höchsttemperatur (Median) und Lüfter-Mittel, vorher → nachher. Die App
  schaltet nie selbst um. Vollbild-App: Kühlung → Einstellungen → Spielprofile, rechts die Messwerte.

### Schwelle statt Drehzahl

Der Lüfterbaustein (`/dev/icc_fan`) kennt **keine** Drehzahlvorgabe. Der einzige Hebel ist eine **Schwellentemperatur**:
Liegt sie über der Temperatur, bleibt der Lüfter auf seiner leisen Grundkurve; liegt sie darunter, dreht die Firmware
proportional zum Abstand auf (etwa 5 % je Grad). Die App rechnet deshalb zweistufig: Der Regler rechnet in Prozent, ein
Servo überträgt das auf die Schwelle, greift erst ab 7 Prozentpunkten Abweichung ein (im Notfall ab 4) und kalibriert sich
an der **gemessenen** Drehzahl.

- **Zurücklesen:** Alle 2 s liest die App die Schwelle zurück und setzt sie sofort neu, wenn die Firmware sie verändert hat
  (das tut sie bei jedem Spiel- oder App-Start). Lässt sie sich nicht lesen, wird sie alle `fan_reapply_sec` (15 s) gesendet
  (1–300 s; Browser: Expertenansicht → Erweiterte Einstellungen, „Reapply-Intervall“; Vollbild-App: Kühlung → Einstellungen →
  Experte, „Lüfterwert erneut setzen“).
- **Ruhelage:** Ohne Bedarf parkt die Schwelle bei Zielen bis 70 °C auf 80 °C, darüber auf Ziel + 10 °C (höchstens 91 °C);
  sonst könnte eine Konsole mit hohem Ziel nie so leise laufen, wie das Ziel verspricht. Über dem Ziel senkt der Servo die
  Schwelle um 1–3 °C alle 3 s (im Notfall alle 2 s).
- **Hohes Ziel (ab 85 °C):** Steigt die Temperatur schneller als 6 °C pro Minute, liest die App die Kurve bei der in etwa
  20 s erwarteten Temperatur (höchstens 6 °C voraus). Bei niedrigeren Zielen oder ruhiger Temperatur ändert sich nichts.
- **Mindestdrehzahl der Konsole:** Die Konsole dreht nie unter einen eigenen Mindestwert (gemessen rund 20 % im Leerlauf,
  34 % in Spielen). Die App lernt ihn im Betrieb und zeigt ihn in der Lüfterdiagnose; die Soll-Ist-Abweichung rechnet damit.
- **Ein Sensor fällt aus:** Antwortet nur einer der beiden Sensoren (Prozessor, Hauptchip) nicht, gilt sein letzter Wert
  bis zu 10 s weiter; danach regelt die App nach dem anderen allein (`sensor_single`). Fallen beide aus, hält sie den Lüfter
  nach 10 s auf mindestens 70 %.

### Nachtmodus

Zwischen zwei Uhrzeiten (zum Beispiel 23:00–07:00, auch über Mitternacht) gilt statt der Zieltemperatur das **Nachtziel**
(50–91 °C, meist wärmer und leiser). Eine Spielregel geht vor; gleiche Uhrzeiten bedeuten „nie“. Es gilt die Zeitzone,
die an der Konsole eingestellt ist, samt Sommerzeit. Kennt die App sie nicht, nimmt sie den Zeitversatz des Geräts, das zuletzt
gespeichert hat; nur dann zieht die Seite ihn bei Sommer-/Winterzeit still nach.
Protokoll `night_mode_on`/`night_mode_off`; im Status `control.night_active` und `control.effective_target_c`.

### Lüfterkurve, Obergrenze, Regelaufzeichnung

- **Kurve** (`band_duty` in `src/fan.c`): Ab 10 °C unter dem Ziel steigt der Wunsch von der üblichen Mindestdrehzahl (23 %)
  auf **28 % (Leise), 33 % (Ausgewogen), 40 % (Kühl)** am Ziel und von dort bis 100 % über das 1,75-Fache des Bandes (Leise
  rund 24 K, Ausgewogen rund 17 K, Kühl 14 K über dem Ziel). Ein Wunsch unter der Mindestdrehzahl der Konsole ändert nichts.
  Schnelles Aufholen (halbe Lücke je Sekunde) gilt nur nahe der Notfallgrenze.
- **Karte „Lüfterkurve“** (Vollbild-App: Reiter „Lüfterkurve“ unter Kühlung) zeigt die Kurve mit der Temperatur von jetzt
  (`GET /api/v1/fan/curve`).
- **Karte „Langzeitverlauf“** (Vollbild-App: Kühlung → Verlauf; `GET /api/v1/history`, Datei `history.csv`): ein Messwert je
  Minute (Prozessor, Hauptchip, Lüfter), bis zu 24 Stunden, dazu die Höchstwerte seit dem letzten Zurücksetzen
  (`POST /api/v1/history` leert beides; beide Oberflächen fragen vorher). Mehr als 5 Minuten zwischen zwei Messwerten gelten als
  Pause (Ruhemodus oder aus), die Kurve hat dort eine Lücke. Die Vollbild-App zeigt höchstens 144 Schritte mit dem höchsten Wert
  je Schritt (bei 24 Stunden je 10 Minuten). `telemetry_retention_days` (7–365 Tage, ab Werk 90; Browser „Retention“,
  Vollbild-App „Kühlleistung aufbewahren“) begrenzt die Wochenwerte der Kühlleistung (mindestens 4 Wochen) und beim Laden ältere
  Zeilen von `history.csv`.
- **Obergrenze der Lüfterdrehzahl** (`fan_cap_pct`, 30–100 %): senkt nur die Grenze des Normalbetriebs; Notfallregelung und
  Lüfterwächter beachten sie nicht.
- **Regelaufzeichnung** (`src/fantrace.c`): die letzten 30 Minuten im Speicher, eine Zeile je Sekunde
  (`zeit_utc;cpu_c;soc_c;mittel_c;wunsch_pct;luefter_pct;schwelle_c;ziel_c;profil;spiel;sicherheit;automatik`).
  „Regelaufzeichnung herunterladen“ liefert sie als CSV, `POST /api/v1/fan/trace/save` legt sie als
  `regelaufzeichnung-<Datum>-<Zeit>.csv` im Datenordner ab. Wechsel von Profil oder Ziel stehen im Protokoll.

### Übertemperaturschutz (Konsole ausschalten)

Ab Werk **aus**. Eingeschaltet („Konsole bei Übertemperatur ausschalten“; Browser: Karte „Übertemperaturschutz“, Vollbild-App:
Kühlung → Einstellungen) schaltet die App die Konsole aus, wenn die Kühlung versagt (ausgefallener oder blockierter Lüfter, zugestellte
Lüftungsschlitze). Gezählt wird jede Sekunde mit dem heißesten Sensor (Prozessor oder Hauptchip; Werte über 130 °C gelten als ungültig):

- **Schnell** (`overheat_fast_c` 90–100 °C, ab Werk 95, und `overheat_fast_s` 10–60 s, ab Werk 15): so lange auf oder über der Grenze.
- **Langsam** (`overheat_slow_c` 80–90 °C, ab Werk 85, und `overheat_slow_min` 1–30 min, ab Werk 5): so lange auf oder über der Grenze,
  **während der Lüfter schon mit mindestens 90 % läuft**. Läuft er nicht voll (hohes Ziel, leiser Lüfter), zählt die Regel nicht;
  fällt der Lüfter 20 s unter 90 %, beginnt ihre Zählung neu.
- **Spielraum:** Innerhalb von 2 °C unter der Grenze hält die Zählung an, darunter beginnt sie neu. Nach einer Pause der Konsole
  (Ruhemodus) fängt sie ebenfalls neu an.
- **Warnung:** Zehn Sekunden vor dem Ausschalten erscheinen eine Meldung auf dem Fernseher und ein roter Balken in der Oberfläche
  (gelb, sobald die Zählung läuft); Protokoll `overheat_warning`. Die Warnung steht immer die vollen zehn Sekunden (bei `overheat_fast_s` 10–12 s schaltet die Konsole entsprechend etwas später aus). Kühlt die Konsole vorher ab, folgt `overheat_cleared` und eine Entwarnung.
- **Ausschalten:** `ps5tm_power_off_emergency()` (`src/power.c`) wartet höchstens drei Sekunden auf die Sperre der Konsole und fährt
  sie dann herunter (erst `sceSystemStateMgrTurnOff`, dann `sceSystemServiceRequestPowerOff`, zuletzt Ruhemodus); wird es abgelehnt,
  versucht der Schutz es nach fünf Sekunden noch einmal. Vorher schreibt er `/data/PS5-Cooling-Center/overheat_last.json`
  (`at_ms`, `rule`, `hot_c`, `fan_pct`); beim nächsten Start zeigt eine Meldung einmal, dass der Schutz die Konsole ausgeschaltet hat.
- **Wo:** Die Zählung läuft im Lüfterwächter (`src/fanguard.c`), einem eigenen Faden, der nie auf die Sperre der Konsole wartet und
  von der Lüfterschleife unabhängig ist (nur die Einstellungen kommen von dort). Sie ersetzt nicht den eigenen Schutz der Konsole.
- **Status:** `control.overheat` (`enabled`, `state`, `rule`, `left_s`, `hot_c`, `last`); Einstellungen in `GET/PUT /api/v1/config`.
- **Prüfung:** elf Läufe der Lüftersimulation (`test/sim`, Szenarien `OH_*`) und der Host-Test `test/configoverheat`. Das wirkliche
  Ausschalten ist an der Pro am 03.12.2026 mit abgesenkten Grenzen erprobt: Die Konsole schaltete aus.

### Lüfter-Selbsttest und Lüfterdiagnose

In der Expertenansicht zeigt die Karte **Lüfterdiagnose (Soll / Ist / Clamp)** effektives Ziel, aktive Spielregel,
Soll-Ist-Abweichung, Anschlag und einen 60-Sekunden-Trend, dazu nummerierte Handlungsempfehlungen. **Lüfter jetzt testen**
setzt die Schwelle 8 °C unter die aktuelle Temperatur (nicht unter 30 °C) und prüft, ob die Drehzahl binnen 30 s um
mindestens 8 Prozentpunkte steigt (**reagierend**) oder nicht (**reagiert nicht**, mit möglichen Ursachen: Firmware
beachtet die Schwelle nicht, kstuff fehlt, Steuerung nicht verfügbar). Nur bei kühler Konsole (höchstens 72 °C, in der
Automatik unter dem Ziel) und lesbarer Drehzahl; der Lüfter wird bis zu 30 s hörbar lauter, der Knopf bricht ab.

### Lüfterwächter

`src/fanguard.c` ist ein eigener Faden, unabhängig von der Regelung, und liest die Temperaturen jede Sekunde selbst.

- **Totmann:** Meldet sich die Regelung 20 s nicht, gibt er den Lüfter an die Konsole zurück; ist es heiß, stellt er volle
  Kühlung.
- **Übertemperatur:** Bleibt die Temperatur 10 s über Notfallgrenze + 6 °C, obwohl der Lüfter nicht nahe am Maximum läuft,
  hält er volle Kühlung, bis es 8 °C kühler ist; meldet der Lüfter Höchstdrehzahl, greift er nach 60 s trotzdem ein.
- **Absturz:** Signalbehandlung auf eigenem Stapel; die Konsole bekommt den Lüfter zurück.
- Lässt er los, übernimmt die Regelung; im Beobachten ohne feste Schwelle bekommt die Konsole 91 °C zurück
  (`fan_released_late`). Solange er hält, zeigt der Status „Wächter“, und eine feste Schwelle von Hand wird mit
  `409 fanguard_holding` abgelehnt.

**Beenden der App.** Bei SIGTERM oder SIGINT gibt die App den Lüfter zuerst an die Konsole zurück (`fan_stop`) und endet
binnen weniger Sekunden (klemmt der Lüfterfaden, nach 5 s per Alarm). **SIGKILL** lässt sich nicht abfangen: Dann bleibt
die letzte Schwelle stehen, bis die Konsole beim nächsten Zustandswechsel selbst 91 °C setzt. Eine neue Ausführung beendet
eine ältere zuerst mit SIGTERM und erst nach etwa 6 s mit SIGKILL. Die App kann den Lüfter nur schneller machen, nie
langsamer als im Auslieferungszustand.

### Vergleich mit ShadowMountPlus (`fan_target_temperature`)

ShadowMountPlus kennt `fan_target_temperature=system|50..91` in seiner `config.ini`. Beide stellen dieselbe Größe ein, die
Schwelle des Lüfterbausteins (`/dev/icc_fan`), aber verschieden:

| | ShadowMountPlus | diese App |
| --- | --- | --- |
| Was | schreibt einen **festen Wert** als Schwelle | hält eine **Temperatur** und stellt die Schwelle laufend nach |
| Wann | einmal, wenn ein Spiel den Fokus bekommt; `system` = nichts | jede Sekunde; alle 2 s zurückgelesen |
| Rückmeldung | keine | Temperatur und Drehzahl, Mittelwert, Trend, Notfallgrenze |
| Pro Spiel | ein Wert für alle | Profile pro Spiel |

**Nicht beides zugleich:** Steht in ShadowMountPlus eine Zahl und läuft hier die Automatik, setzt die App ihre Schwelle
binnen etwa 2 s wieder durch (Protokoll: Überschreibung). Wer den Wert von ShadowMountPlus will, schaltet die Automatik aus
oder lässt ShadowMountPlus auf `system`.

**Mit etaHEN ebenso:** etaHEN kann in seiner Toolbox einen Lüfter-Schwellwert setzen (über denselben Weg, bei jeder Änderung und
beim Start eines Spiels, solange die Einstellung dort an ist). Läuft hier die Automatik, setzt die App ihre Schwelle binnen
etwa 2 s wieder durch; der Wert von etaHEN wirkt dann nur kurz. Nur ein Programm sollte den Lüfter führen: in der App die
Automatik ausschalten oder die Lüfter-Einstellung in etaHEN.

### Die Ring-Anzeige

Die Lüfter-Kachel zeigt die **gemessene** Drehzahl als Ring (0 % leer, 100 % voll, Zahl in der Mitte). Die Farbe zeigt die
Lüfterlast, nicht die Temperatur: stufenlos von Blau (bis 25 %) über Grün (um 55 %) und Gelb (um 75 %) zu Rot (ab 95 %).
Ohne gültigen Wert ist der Ring grau und leer („--“).

### Voraussetzung kstuff

`/dev/icc_fan` ist nur mit geladenem **kstuff** erreichbar. Fehlt es, laufen Sensoren und Oberfläche weiter, die
Lüfterregelung meldet aber „nicht verfügbar“, mit genauem `errno` im Protokoll.

## Die Seite „Spiele“

**Woher die Liste kommt.** Aus der App-Datenbank der Konsole (`/system_data/priv/mms/app.db`): die sichtbaren Kacheln der
Spiele-Reihe des angemeldeten Benutzers, mit Spielzeit und „zuletzt gespielt“, wie die PS5 sie zählt. Suche nach Titel,
Titel-ID oder Content-ID; Filter Alle, PS5, PS4 und „Backport · AMPR · PlayGo“; Sortierung wie auf dem Startbildschirm,
nach Name, zuletzt gespielt, Spielzeit, Größe oder installiert. Die **Darstellung** ist **groß** (Vorgabe) oder **kompakt**
(kleines Bild, Knöpfe als Symbole; Maus, Steuerkreuz oder „i“ zeigen, was ein Symbol macht). Beide Ansichten haben dieselben
Knöpfe, Sperren und Hinweise; was für ein Spiel nicht geht, bleibt ausgegraut sichtbar, der Grund steht im Hinweis.

**Marken unter dem Titel:**

- **Format:** Dump-Ordner, exFAT, ffpkg, ffpfs, ffpfsc, PS4 PKG oder PS5 PKG. Installierte Spiele liegen als `app.pkg` unter
  `/user/app`; ob echt oder Fake-PKG, lässt sich nicht erkennen. Spiele, die Kraken Mount eingehängt hat, tragen
  **KrakenMount** (`fpkgmount` in `GET /api/v1/library`). **PS4Mount (alt)** trägt ein altes PS4Mount-Spiel, das noch nicht an
  Kraken Mount übergeben ist (`ps4mount`; siehe [Alte PS4Mount-Spiele übergeben](#alte-ps4mount-spiele-übergeben)).
- **Firmware:** die Firmware, die das Spiel verlangt („FW 13.60“, bei PS4-Titeln „PS4-FW“). **Gelb** nur, wenn sie neuer ist
  als die der Konsole **und** auch das SDK, mit dem das Spiel gebaut ist (aus der `eboot.bin`, sonst `param.json`), neuer ist;
  passt das SDK, bleibt sie grau, denn dann startet das Spiel trotzdem. Mit Backport steht die Firmware, die der Backport trägt.
  Bei Spielen von Kraken Mount liest die App dafür dessen Zwischenspeicher (`/data/krakenmount/caches/<Titel-ID>`); die
  Bibliotheken, die Kraken Mount selbst beilegt (AMPR, PlayGo, DLC), zählen nicht als Backport. Die Vollbild-App zeigt in den
  Details zusätzlich „Gebaut mit SDK“.
- **Backport, AMPR EMU, PlayGo:** aus dem Spielordner eingehängter PS5-Spiele gelesen (Ersatzbibliotheken in `fakelib`,
  SDK-Version der `eboot.bin`). Abbilder lassen sich nur prüfen, solange sie eingehängt sind.
- **zstd gepackt / LZ4 gepackt:** Das Spiel liegt in AMPR-Packs (Ordner oder Abbild; bei Abbildern liest die App die
  Index-Dateien ohne Einhängen mit). Vollbild-App: farbige Plakette (grün zstd, blau LZ4).

**Infos & Metadaten** nennen den Ort, den ShadowMountPlus meldet (Dump-Ordner oder Abbild-Datei, nicht den Einhängepunkt
unter `/mnt/shadowmnt`), und „Gepackt“. **Pfad öffnen** (Vollbild-App: Quadrat-Taste) springt im Dateimanager in den Ordner des Spiels bzw. der Abbild-Datei.

**Woher die Bibliotheken kommen.** Die Marken folgen der Suchreihenfolge von ShadowMountPlus: Ein Backport-Ordner
`<Suchpfad>/backports/<TITEL-ID>/` (auch `<TITEL-ID> Spielname`; der genau so benannte gewinnt, sonst der erste in
Byte-Reihenfolge) geht vor dem Spiel, und in beiden geht `fakelib2` vor `fakelib`; der erste vorhandene Ordner gilt allein,
auch ein leerer (`fakelib2` ersetzt, ergänzt nicht). Ab ShadowMountPlus 1.7beta14 gelten `fakelib` im Backport-Ordner und
`fakelib` im Spiel zusammen; bei gleichem Namen gewinnt die Datei im Backport-Ordner. Kraken Mount macht es ab 0.6.3 bei
den Spielen, die es selbst spielt, ebenso. Die Spieleliste richtet sich nach der laufenden Fassung. Gesucht wird neben dem Spiel bzw. Abbild, in `/data/homebrew`,
`/data/etaHEN/games`, auf `ext0`/`ext1` und auf USB unter `etaHEN/games`; die Details nennen den Ordner. Die globale
Bibliothek `/data/shadowmount/fakelib` gilt für alle und wird nicht je Spiel angezeigt.

**Eigene Bibliotheken** legt man direkt in den `fakelib`-Ordner des Spiels (FTP oder Dateimanager); Hochladen über diese
Seite gibt es nicht. Bauen, Packen und Austauschen der mitgelieferten Fassungen geschieht im Fenster „AMPR & APR-EMU“ (unten).

**Covers & Metadaten.** Die App legt je Spiel unter `/data/PS5-Cooling-Center/covers_and_more/<Titel-ID>/` eine Kopie des
Titelbilds (`icon0.png`) und `meta.json` ab (Angaben, Größe des Spielordners, Backport/AMPR/PlayGo samt Merkmalen der
Dateien). So erscheint die Liste auch nach einem Neustart oder mit abgezogenem Stick sofort; eine vor weniger als sechs
Stunden gemessene Ordnergröße wird nicht neu gezählt, Geändertes (andere `eboot.bin`, neue Bibliothek, anderes Bild) wird
erkannt. Bilder über 6 MB werden nicht kopiert, alle zusammen bleiben unter 160 MB. Den Ordner darf man löschen; die App
legt ihn beim nächsten Lesen neu an.

**Doppelte Abbilder.** Liegt ein Spiel in mehr als einem Abbild, nimmt ShadowMountPlus bei jeder Suche mal das eine, mal
das andere. Die App sucht in der obersten Ebene jedes Laufwerks, eine Ebene darunter sowie in `homebrew` und `etaHEN/games`
nach `.exfat`, `.ffpkg`, `.ffpfs` und `.ffpfsc`, liest die Titel-ID (`param.json`/`param.sfo`, bei `.ffpfs` aus dem Namen)
und zeigt die Karte **Doppelte Abbilder** (eingeklappt). **Deaktivieren** benennt ein Abbild in `<Name>.off` um,
**Aktivieren** zurück; gelöscht wird nichts. Ein eingehängtes Abbild oder eines, dessen Spiel läuft, bleibt, wie es ist.

**Verlauf.** Der Reiter **Verlauf** zeigt alle Vorgänge der App (Kopieren, Konvertieren, Paket teilen, Installieren, Löschen,
Dateimanager, Spielstände, Disc-Abbilder, Dumps, AMPR-Index, APR-EMU, PlayGo, Packs, Abbild prüfen/entpacken/reparieren) mit
Ergebnis, Größe, Dauer und Zeit, nach Ergebnis filterbar. Die letzten 500 liegen in `/data/PS5-Cooling-Center/history.jsonl`;
**Verlauf leeren** fragt zuerst.

**Neue Spiele.** Die Liste bemerkt Änderungen nach höchstens 5 Sekunden, auch ohne „Aktualisieren“: Browser und Vollbild-App
fragen alle 5 s `GET /api/v1/library/stamp` ab und laden die Liste nur bei einer Änderung. Ein Spielordner, der neu in `homebrew`
oder `etaHEN/games` auf der internen SSD liegt und den ShadowMountPlus noch nicht angemeldet hat, steht schon vorher über der Liste
(„… wird von ShadowMountPlus angemeldet …“, Vollbild-App: Meldung; `pending` in `GET /api/v1/library`; nur Ordner der letzten
10 Minuten und nur, solange ShadowMountPlus läuft). Das Anmelden selbst übernimmt ShadowMountPlus; an der Slim dauerte es nach dem
Kopieren 8 bis 15 Sekunden. Solange ein Ordner wartet, fragen beide alle 2 s statt alle 5 s. Ist er nach zwei Minuten noch nicht
angemeldet, sagt der Hinweis das (Vollbild-App: eine zweite Meldung): Dann läuft das Kopieren noch, oder ShadowMountPlus nimmt
den Ordner nicht an, etwa weil Dateien fehlen.

## Spiele starten und beenden

„Starten“ startet das Spiel direkt; läuft es schon im Hintergrund, holt die App es nach vorn. Im Browser der Konsole schließt
sich der Browser sofort beim Tippen, damit das Spiel vorn ist; Meldungen der Konsole erscheinen oben rechts.

- **Läuft schon ein anderes Spiel** (auch pausiert), schließt „Starten“ es und startet das gewählte in einem Zug („… wird
  geschlossen, danach startet …“). Das laufende Spiel speichert vorher nicht. „Beendet“ gilt erst, wenn das System den Bereich
  des alten Spiels (`/mnt/sandbox/<ID>_000`) entfernt hat und ShadowMountPlus eine Sekunde Zeit zum Aushängen hatte.
- **„Spiel beenden“** steht auf der Kühlungsseite an „Läuft gerade“ und auf der Karte des laufenden Spiels; es beendet sofort,
  ohne Rückfrage, wie „Close App“ in Elf Arsenal (der Spielprozess wird beendet, bis er weg ist). Ob ein Spiel läuft, fragt die
  App zusätzlich direkt den Kernel; so werden auch pausierte und hinter dem Browser gestartete Spiele erkannt.
- **Öffnet die Kachel nur eine Webseite** oder lehnt der Starter ab (etwa bei einem noch nicht eingehängten Abbild), startet die
  App nichts selbst, sondern zeigt oben rechts eine Meldung mit „Starten“, die den Link der Kachel öffnet.
- **Nie zweimal starten:** Einen laufenden Titel erneut zu starten, bringt die Konsole zum Absturz. Ein zweiter Klick startet
  deshalb nichts, solange der erste Start läuft und noch 30 s danach (je Titel).
- **„Device busy“:** Lehnt ShadowMountPlus einen Start kurz ab (Starter `0x80940033`, im Protokoll von ShadowMountPlus
  `launch mount unavailable … status=16`), fragt die App noch zweimal im Abstand von 3 s, bevor sie die Meldung mit „Starten“
  anbietet – im Browser, nach dem Ende der Vollbild-App, beim Spielwechsel und in der Dump-Warteschlange. Seit 17.12.2026
  gilt das auch für `0x80020010`: So antwortet die Konsole, wenn ein Spiel erst vor wenigen Sekunden endete.

## Ein- und Aushängen über ShadowMountPlus

In der Spielkarte (Vollbild-App: Aktionen) hängen **Einhängen**, **Neu einhängen** und **Aushängen** ein Spiel über
ShadowMountPlus (ab 1.7beta10) ein oder aus – etwa wenn ein Spiel hängt oder nach Kopieren, Verschieben oder Löschen neu
erkannt werden soll. Nie, solange das Spiel läuft.

**Wichtig:** Ein eingehängtes Spiel, das nicht läuft, hält bei ShadowMountPlus den einzigen Platz für die Einhängung besetzt.
Bis es gestartet oder ausgehängt ist, startet kein anderes Spiel und keine Kachel (`launch mount unavailable: <Titel-ID>
status=16 (Device busy)`, an der Konsole ein Startfehler). Darum zeigt die Spieleseite einen gelben Hinweis mit „Aushängen“,
die Vollbild-App die Marke „EINGEHÄNGT“.

**Die App räumt selbst auf** (`src/smphold.c`): Jedes Spiel, das sie über ShadowMountPlus einhängt (Knöpfe der Karte,
Prüfung der Fakelibs, AMPR-Auftrag), merkt sie sich (auch in `/data/PS5-Cooling-Center/smp-mounted.txt`) und gibt es frei:

1. **sofort**, wenn sie selbst ein anderes Spiel startet (Browser, Vollbild-App, Dump-Warteschlange);
2. **sofort**, wenn die Konsole einen anderen Start ablehnt (das Kernel-Log nennt `launchApp(<ID>)`/`LaunchFlowError`): Die
   App hängt aus, schreibt `smp_hold_released` und meldet, dass der Start jetzt noch einmal versucht werden kann;
3. **sonst nach 30 s** ohne Start (nur solange kein Spiel läuft und kein Auftrag arbeitet; scheitert es, `smp_hold_failed` und
   ein neuer Versuch nach 10 s).

Was die App nicht selbst eingehängt hat (eigene Seite von ShadowMountPlus, dauerhafte Abbild-Einhängungen, Kraken Mount),
rührt sie nicht an; Hinweis und Marke gelten nur für `app_mounted` in der Spieleliste.

## Spiele kopieren und konvertieren

Auf der Karte eines Spiels, das als Dump-Ordner oder Abbild-Datei vorliegt: **Kopieren** legt es auf ein anderes Laufwerk,
**Konvertieren** macht daraus ein Abbild, **Verschieben** und das Entpacken eines Abbilds zurück zu einem Ordner erledigt
ShadowMountPlus selbst (damit es weiß, wo das Spiel danach liegt; zur Wahl stehen nur Ordner, in denen es sucht; bricht es
das Entpacken mit „Permission denied“ ab, entpackt die App selbst in denselben Zielordner). Der Streifen über der Bibliothek
zeigt diese Aufträge und auch Installationen, die ShadowMountPlus selbst ausführt.

**Ziel.** Drei Wahlmöglichkeiten: **A · Spielbar mit ShadowMountPlus** (Ordner `homebrew` des Laufwerks), **B · Spielbar
mit Kraken Mount** (Ordner `Kraken-Games`, dort sucht ShadowMountPlus nicht) und **C · Sicherung**
(`PS5-Sicherung/Spiele`, dort sucht niemand). Beim Format FPKG ist B vorgewählt und A gesperrt. Nichts wird überschrieben,
das Original bleibt unberührt, und bei Abbruch oder Fehler räumt die App ihre Dateien weg. Sichtbar wird ein Spiel erst, wenn
es vollständig ist: Bei einer Kopie kommt `sce_sys/param.json` zuletzt, ein Abbild trägt bis zum Schluss einen Zwischennamen.

### Formate

- **exFAT-Abbild** (`.exfat`) aus einem Dump-Ordner: unkomprimiert. Im Fenster steht es zuerst, ist vorgewählt und trägt die Marke
  „(empfohlen)“, weil beim Spielen nichts entpackt werden muss (bis 28.12.2026 stand die Marke bei ffpfsc).
- **`.ffpkg`** (UFS2, unkomprimiert) im Aufbau, den ShadowMountPlus empfiehlt: 64-KiB-Blöcke und -Fragmente, kein
  reservierter Platz (`newfs -O 2 -b 65536 -f 65536 -m 0 -i 262144`). Jede Datei belegt volle 64-KiB-Blöcke; ein Spiel mit
  sehr vielen winzigen Dateien wird dadurch größer. Größe: Spieldaten (aufgerundet) plus gut 1,2 % Verwaltung und etwa 0,5 %
  frei, mindestens 64 MB, höchstens 512 MB Zuschlag; der Dialog nennt die genaue Größe vorab. Eine Datei darf über 4 TB groß
  sein; ein Ordner fasst bei 20-Zeichen-Namen etwa 24.000, bei 255-Zeichen-Namen etwa 1.500 Einträge (höchstens 32.765
  Unterordner).
- **`.ffpfsc`** (exFAT innen, komprimiert) im Aufbau von MkPFS und ShadowMountPlus: spart Platz, wird beim Spielen aber
  laufend entpackt. Auch ein exFAT-, ffpkg-
  oder ffpfs-Abbild lässt sich zu `.ffpfsc` machen. Ein Block wird nur komprimiert, wenn er mindestens 5 % spart; Kopf und
  Abschluss sind ausdrücklich als Nullen geschrieben, nicht als Loch in der Datei.
- **Debug-FPKG** (`.pkg`) für Kraken Mount, geschrieben von Dump Forge (unten).

Was nicht geht, meldet schon der Plan: Namen, die exFAT nicht darstellen oder nicht unterscheiden kann, zu lange Pfade, zu
große Dateien, überfüllte Ordner. Der Code für exFAT und ffpfsc ist aus [MkPFS](https://github.com/PSBrew/MkPFS) (GPL-3.0)
übertragen, der für ffpkg nach [UFS2Tool](https://github.com/SvenGDK/UFS2Tool) (BSD-2-Clause) neu geschrieben.

**PS4-Spielordner** (nur `sce_sys/param.sfo` und `eboot.bin`) lassen sich in alle drei Formate konvertieren; ShadowMountPlus
bindet PS4-Abbilder ab 1.7beta8 ein. Die App legt dabei eine `param.json` aus der `param.sfo` und bei Bedarf eine korrigierte
`npbind.dat` mit ins Abbild; der Ordner bleibt unverändert. Für ShadowMountPlus und als Sicherung ist das Ziel nur USB oder
M.2 (mit ShadowMountPlus bringt ein PS4-Titel aus dem Speicher der Konsole sie zum Absturz); für Kraken Mount jedes Laufwerk,
auch der Speicher der Konsole. Aus einem Ordner oder Abbild meldet die Konsole bei PS4-Spielen „Trophy registration failed“
(`0x80551618`), und manche bleiben bei „Bitte warten“ stehen.

**PS4-PKG (mit Trophäen).** Die Trophäen eines PS4-Spiels meldet die Konsole nur aus einem Paket an. Dieses Format baut aus
einem PS4-Ordner oder einem PS4-Abbild ein PS4-Paket (`.pkg`) mit den Trophäen; Dump Forge schreibt es mit
seinem PS4-Schreiber, Kraken Mount richtet es aus dem Ordner `Kraken-Games` ein wie eine Installation. **Übergabe:**
Kraken Mount nimmt das Paket erst an, wenn das Original nirgends mehr angemeldet ist (weder bei ShadowMountPlus noch bei
Kraken Mount). Darum wählt das Fenster bei „Original danach“ **Verschieben** vor, solange Kraken Mount läuft (ist es aus,
bleibt „Behalten“ vorgewählt, und die Prüfung vor dem Start sagt es): Nach dem Prüfen meldet die App das
Original ab, räumt es weg, und Kraken Mount sucht gleich neu und richtet das Paket ein (Spielstände bleiben). Mit „Behalten“
bleibt das Paket liegen, bis du das Original in der Spieleliste löschst und im Reiter KrakenMount „Jetzt suchen“ wählst.
Ein Dump-Ordner oder ein Abbild selbst bekommt die Trophäen nie, auch nicht aus einem PKG gebaut. Der Ordner bleibt unverändert; hat seine `npbind.dat` eine falsche Prüfsumme, sagt es die Prüfung vor
dem Start. Kein DLC, kein Packen; die Prüfung danach liest immer jede Datei zurück.

- **Das ist das ganze Spiel** (seit Dump Forge 0.7.3, 28.12.2026): Ein PS4-Spiel, das mit installiertem Update gedumpt wurde, kennzeichnet sich in seiner
  `param.sfo` wie ein Update allein (`CATEGORY` `gp`). Das Fenster graut das Paket dann aus und zeigt unter dem Format den Schalter „Das ist das ganze
  Spiel“, im Browser und in der Vollbild-App. Eingeschaltet lässt sich das Paket wählen: Die App gibt Dump Forge `whole_game` mit, und im Paket steht es als
  Spiel. Nur einschalten, wenn es stimmt: Aus einem Update allein entsteht kein spielbares Paket. Ohne diese Kennzeichnung gibt es den Schalter nicht.
- **Stufen** (seit Dump Forge 0.7.1, 22.12.2026): **Schnell** (zlib 1, empfohlen), **Ausgewogen** (zlib 6), **Kleinste** (zlib 9) und **Unkomprimiert** (wie
  bisher; falls die Konsole ein komprimiertes nicht startet). Wie viel kleiner das Paket wird, hängt vom Spiel ab.
- **Platz:** Dump Forge legt die Datei erst in voller Größe an und verkleinert sie dann. Auf dem Ziel muss deshalb Platz für das ganze Spiel sein, und auf FAT32 geht
  es bei jeder Stufe nur bis 4 GB.
- **Fehlerhafte Felder:** Ein `SERVICE_ID_ADDCONT_ADD_n` der `param.sfo`, das weder leer noch eine gültige Kennung ist, kann die Konsole ausschalten. Dump Forge leert
  es im Paket, die App in den Abbildern aus einem PS4-Ordner, auch aus einem mit eigener `param.json` (`src/sfosafe.h`, `dimg_write_overlay`,
  `dimg_write_sfo_overlay`; Protokoll `ps4_image_sfo`). Der Ordner bleibt, wie er ist. Lässt sich ein Feld nicht leeren (es ist eine Zahl, oder die Datei ist
  ungewöhnlich aufgebaut), entsteht kein Abbild.

**Ruckler-Warnung bei ffpfsc.** Ein komprimiertes Abbild muss beim Spielen ständig entpackt werden. Der Plan
(`GET /api/v1/library/convert/plan`) liefert `stream_risk` bei mehr als 40 GB Daten, großen Streaming-Containern (`.ucas`,
`.utoc`, `.pak`, `.forge`, `.streamdb`, `.resources`, `.cas`, `.rpf`, zusammen ab 4 GB) oder einem Ordner, dessen Name mit
„stream“ beginnt (ab 2 GB); dann steht beim Eintrag „ffpfsc“ ein Hinweis. Eine Schätzung an Namen und Größen, keine Prüfung
der Engine.

**Hinweise von Dump Forge** (seit 28.12.2026). Dump Forge schreibt beim Bauen eines Pakets oder eines gepackten Abbilds in sein Auftragsprotokoll, wenn etwas
anders wird als erwartet, der Auftrag aber weiterläuft und gut endet. Die App liest das mit (`src/dfhints.h`) und behält zwei Arten von Zeilen: eine
PlayGo-Aufteilung des Spiels, die nicht übernommen wurde (mit dem Grund in Dump Forges Worten; es baut dann eine neue), und seine Warnungen (`warning: …`,
etwa ein Bild in `sce_sys`, das nicht das erwartete Format hat). Bekannte Zeilen stehen als deutscher Satz da, die übrigen mit den Worten von Dump Forge;
höchstens sechs je Auftrag. Zu sehen sind sie im Browser im Fenster des Auftrags und beim Eintrag der Warteschlange, in der Vollbild-App auf der Karte
„Konvertieren“ unter Aufträge (rechts die Anzahl; die Quadrat-Taste öffnet sie, sobald der Auftrag beendet ist) und in der Zeile der Warteschlange, dazu
einmal als Warnung im Protokoll (`game_convert_hint`). Die Schnittstelle trägt sie im Feld `hints` (`GET /api/v1/library/convert` und die Einträge von
`…/convert/queue`). Der Auftrag bricht deswegen nicht ab; ob das Ergebnis läuft, zeigt ein Test.

**Unsignierte Programmdateien.** Sind `eboot.bin`, `.prx`, `.sprx`, `.elf` oder `.self` einfache ELF-Dateien (`e_type`
`0xFE00`/`0xFE10`/`0xFE18`), startet die Konsole das Spiel nicht (PS5: `0x80020008`, PS4: CE-100008-9). Der Plan meldet sie (`unsigned_exec`). Das gilt auch für eine andere `.bin` direkt im Spielordner (etwa `tllr-boot.bin`); `.bin`-Datendateien in Unterordnern bleiben unberührt. Beim
Konvertieren eines **Spielordners** (PS5, seit 25.12.2026 auch PS4) schreibt die App sie als **fake-signierte SELF** (FSELF, Aufbau wie `make_fself.py
--ptype fake`) in einen Hilfsordner `<Ziel>.ps5cc-sign-teil`, der über den Spielordner gelegt wird; jede Datei wird
zurückgelesen, ein `ampr_emu.index` an die neuen Größen angepasst, der Spielordner nur gelesen. Beim PS4-PKG signiert das eingebaute
Dump Forge. Ausgenommen: Abbilder als Quelle (Byte für Byte übernommen), schon signierte Dateien und die unsignierten Kopien eines Dumps in
`decrypted/` (`decrypted/<Pfad>` neben `<Pfad>`; das Spiel lädt sie nicht, ins PS4-PKG kommen sie nicht). Beim Packen gilt dasselbe für „Als neuen Ordner …
daneben“ (LZ4); bei zstd ersetzt der Schalter **Programmdateien als FSELF signieren** (voreingestellt an) sie im Spielordner.

### Prüfung, Prüfsummen, Warteschlange

**Prüfung danach.** **Gründlich** (Vorgabe) liest das Ergebnis ganz zurück: Bei einer Kopie wird jede Datei gleich nach dem
Schreiben gelesen und ihre CRC-32 mit der des Originals verglichen; bei exFAT und ffpfsc die Prüfsumme der Nutzdaten, bei
ffpfsc zusätzlich Köpfe, Inodes, Blocktabelle, **jeder Block entpackt** und die leeren Bereiche; bei ffpkg Aufbau und Inhalt
jeder Datei, danach ein zweites Durchlesen. **Schnell** prüft bei ffpfsc den Aufbau und höchstens 2048 gleichmäßig verteilte
Blöcke, bei exFAT Größe und rund 400 Stücke, bei ffpkg alles in einem Durchgang; es entsteht keine `.sha256`, und ein
beschädigter Block außerhalb der Stichprobe bleibt unentdeckt.

**Prüfsummen-Datei.** Neben dem Ergebnis entsteht `<Name>.sha256` im Format von `sha256sum` (nicht bei „Schnell“, nicht bei
Abbildern mit Packs und nicht beim FPKG). Am PC im Ordner mit Ergebnis und `.sha256`:

```bash
sha256sum -c Spiel.ffpfsc.sha256      # Linux, WSL; auf dem Mac: shasum -a 256 -c …
```

ShadowMountPlus stört die Datei nicht; es durchsucht nur Ordner und Abbild-Dateien.

**Prüfung vor dem Start.** Das Fenster fragt bei jeder Wahl `POST /api/v1/library/convert/check` und zeigt die Befunde (Rot
sperrt Start und Warteschlange, Gelb warnt). Gelb steht dort auch ein beschädigtes Bild des Startbildschirms (`icon0.png`,
`pic0`–`pic2.png`: Kopf, jeder Abschnitt samt CRC-32 und `IEND` geprüft); es wird unverändert übernommen. Der **Name** der
Ausgabe kommt aus einer Vorlage mit `{titel}`, `{id}`, `{version}` und `{quelle}` (leer = Name des Ordners); die englischen
Namen `{title}` und `{source}` gehen ebenso, die anderen Sprachen der Oberfläche zeigen sie.

**Zur Warteschlange** legt den Auftrag in eine Warteschlange (höchstens 24 Einträge, im Speicher), die nacheinander abläuft;
scheitert ein Start an einem anderen Auftrag, wartet der Eintrag (alle zehn Sekunden ein neuer Versuch). Vor dem Schreiben
nimmt der Auftrag einen Fingerabdruck der Quelle; hat sich eine Datei bis zum Umbenennen geändert, wird das Ergebnis nicht
übernommen. Der Status nennt die Schritte (Vermessen, Schreiben, Prüfen, Umbenennen) mit ihrer Dauer.

### Original danach

Beim Konvertieren, Kopieren und Entpacken (auch über die Warteschlange) bestimmt „Original danach“, was mit dem Original
geschieht: **Behalten** (Vorgabe), **Löschen** oder **Verschieben** – damit derselbe Titel nicht zweimal auf der Konsole
liegt (ShadowMountPlus kommt damit nicht zurecht).

- **Löschen** fragt vorher (Name, Größe, Pfad); Spielstände bleiben. Gelöscht wird nur unter dem Einhängepunkt eines
  Laufwerks oder in `/data`, nie in der Ablage der App, nie bei laufendem Spiel. Wurde das Ergebnis nur „Schnell“ geprüft,
  bleibt das Original liegen (dann „Gründlich“ wählen).
- **Verschieben** macht zuerst eine geprüfte Kopie (jede Datei zurückgelesen, `.sha256` daneben) in einen Ordner deiner Wahl
  (interne SSD, M.2 oder USB; vorgeschlagen `PS5-Sicherung/Spiele`) und löscht das Original erst danach. Liegt das Ziel auf
  demselben Laufwerk (nicht bei der internen SSD), wird nur umbenannt. Abgelehnt werden Ordner, in denen ShadowMountPlus
  oder Kraken Mount sucht (`homebrew`, `etaHEN/games`, `Kraken-Games`, bei USB und M.2 die Wurzel bis zwei Ebenen tief),
  belegte Namen, zu wenig Platz und Wege über Verknüpfungen.
- Gelöscht oder verschoben wird erst, **nachdem der Vorgang gut zu Ende ging**. In dieser Zeit startet kein anderer Vorgang.
  Startet die App mittendrin neu, ist die Wahl verloren; der Verlauf und eine Meldung nennen, was offen blieb.
- Spielt Kraken Mount das Original (ohne ShadowMountPlus, siehe Kraken Mount), läuft „Löschen“ über Kraken Mount, und
  „Verschieben“ ist gesperrt.

Die Vollbild-App bietet dieselbe Auswahl; Schnittstelle in [API.md](API.md).

### Packen beim Konvertieren (AMPR-Packs)

Bei **exFAT** und **ffpkg** eines PS5-Spielordners gibt es die Gruppe **Packen (AMPR-Packs)**: **Nicht packen** (Vorgabe),
**LZ4-Packs** (Stufe 9 empfohlen, 3 schnell, 12 am kleinsten) oder **zstd-Packs** (Stufe 5 empfohlen, 1, 9, 19). Die
Laufzeit im Spiel ist immer **AMPR EMU NG**. Das Abbild schreibt dann **Dump Forge** und packt **im Strom**: Die Dateien
kommen beim Schreiben in die Packs, ohne Zwischenordner; das Original bleibt unverändert. Dump Forge liest die Quelle zweimal
(Vermessen, dann Schreiben) und legt NG selbst als `fakelib/libSceAmpr.sprx` ins Spiel; gepackt wird alles außer Programmen,
`sce_sys`, `sce_module`, `fakelib` und leeren Dateien. Den Index schreibt Dump Forge selbst, eine `.sha256` entsteht nicht.
Der Name der Ausgabe darf höchstens 63 Bytes haben. **Ausgegraut** bei PS4-Spielen, bei schon gepackten Spielen (erst
entpacken) und wenn sich das nicht prüfen lässt; für **ffpfsc** gibt es die Wahl nicht. Am Ende steht „<Größe> statt
<Größe des Spiels> (n %)“. Ob ein gepacktes Spiel läuft, hängt von AMPR EMU NG ab: zuerst an einem kleinen Spiel probieren.

**Neueste NG ins Abbild (seit 12.12.2026, Wunsch des Users):** Die Veröffentlichungen von Dump Forge bringen oft eine ältere NG mit (0.6.3 bis 0.7.0: 0.5.1; ab 0.7.1: 0.5.4),
der eigene Bau der App seit dem 19.12.2026 die neueste (0.5.4; Skill `ampr-ng-aktuell`, `tools/dumpforge_ng.py`): dann ist hier nichts zu tun. Ist
die neueste der App (`ps5tm_amprlib_ng_data`, zurzeit 0.5.4) neuer als die im fertigen Abbild, legt die App sie als
`/data/PS5-Cooling-Center/ng-fuer-abbild.sprx` bereit und lässt sie Dump Forge mit seinem **Bearbeitungsauftrag** (`edits`:
`add` nach `fakelib/libSceAmpr.sprx`; Undo-Journal neben dem Abbild, Prüfung über den Leser des Abbilds, Rücknahme bei einem
Fehler) in `.exfat` und `.ffpkg` setzen, solange es noch läuft; danach liest sie die Datei über das Dateisystem des Abbilds
zurück und vergleicht die SHA-256 (`cv_ng_upgrade` in `src/gameconvert.c`, Protokoll `game_convert_ng`). Dump Forge selbst
lässt eine gleich alte oder neuere NG in einem Spiel stehen (`RuntimeAction::Keep`). Gelingt es nicht (Abbild belegt,
Ablehnung, Abweichung), behält das Abbild die NG von Dump Forge, die die Packs ebenso liest; der Auftrag bleibt „fertig“ und
nennt es im Hinweis. Eine `.pkg` hat keine Laufzeit (die gibt Kraken Mount, auch dort die neueste der App).

### Debug-FPKG mit Dump Forge

Das Format **FPKG (Debug-.pkg)** schreibt **Dump Forge** (quer3q, GPL-3.0-or-later), ein eigenes PS5-Programm, das in der App steckt
(Veröffentlichung 0.7.4 mit geänderten Texten, zstd-gepackt in der ELF und damit auch in beiden Kacheln). Die App entpackt es für jeden Auftrag im Speicher,
prüft Größe und SHA-256, startet es über den Payload-Lader, zeigt seine Schritte und beendet es danach.

- **Stufen:** **Schnell** (Kraken, empfohlen), **Ausgewogen** und **Kleinste** (rund 2,6 % kleiner, aber etwa 6- bzw.
  9-mal so lange) und **Unkomprimiert** (falls die Konsole ein komprimiertes nicht startet).
- **Ziel:** B (`Kraken-Games`, vorgewählt) oder C. Name höchstens 63 Bytes (ohne „.pkg“). **Gründlich** liest jedes Byte des
  Pakets noch einmal, **Schnell** prüft Aufbau, kleine Dateien und eine Stichprobe.
- **PlayGo (ab 0.7.3):** Hat das Spiel noch seine PlayGo-Dateien (`sce_sys/playgo-chunk.dat`, `playgo-hash-table.dat`, `playgo-ficm.dat`), behält das
  Paket die eigene Aufteilung des Spiels (Abschnitte, Szenarien, Sprachen); im Protokoll steht dann „PlayGo: keeping the game's own layout“. Das behebt bei
  einzelnen Spielen einen schwarzen Bildschirm oder gesperrte Menüpunkte: das Paket dafür neu bauen.
- **Spiele mit AMPR-Packs** packt Dump Forge beim Umwandeln selbst aus (Kraken Mount nimmt kein Paket mit Packs an); das
  Paket enthält dann das ungepackte Spiel und wird entsprechend größer. Gesperrt nur, wenn sich das nicht prüfen lässt oder
  das Spiel zstd- und LZ4-Packs zugleich hat.
- Hängt das Original mit derselben Titel-ID bei ShadowMountPlus, vorher aushängen.
- **Fassung:** Die App nutzt immer ihre eingebaute Fassung; eine neuere kommt mit einem Update der App. Seit 27.12.2026 lädt
  sie keine mehr von GitHub und liest keine Datei mehr aus `/data/PS5-Cooling-Center/dumpforge/` oder dem Ordner `dumpforge`
  einer Kachel; was dort liegt, bleibt liegen und wird nicht benutzt. Läuft schon ein von Hand gestartetes Dump Forge,
  beauftragt die App dieses und prüft vorher, ob es den Auftrag kann.
- Startet die App Dump Forge, legt es keine eigene Kachel an (die App hält `/user/app/PDFG00001` kurz mit einer leeren Datei besetzt und nimmt sie nach einer Minute wieder weg). Startet jemand Dump Forge allein, legt es seine Kachel an.
- **DLC als eigene Pakete** (seit Dump Forge 0.6.1): Nennt die `dlc_emu.ini` des Spiels DLC (`[PSAC]` mit Datenordner,
  `[PSAL]` nur die Lizenz), listet das Fenster sie unter der Stufe, ab Werk ist keins gewählt (Vollbild-App: je DLC ein Schalter).
  Für jedes gewählte baut Dump Forge nach dem Paket des Spiels in einem zweiten Auftrag `<Content-ID>.pkg` in denselben Ordner;
  ein schon vorhandenes bleibt. Für Kraken Mount nicht nötig (die DLC stecken im Paket des Spiels, dlc_emu meldet sie an);
  gedacht zum Installieren über „Pakete“. Ein gescheitertes DLC-Paket ändert nichts am fertigen Paket des Spiels. Nicht bei
  Spielen mit AMPR-Packs (Dump Forge packt in diesem Auftrag nicht aus). Ein DLC nur mit Lizenz eines Spiels mit Symbolbild
  (`sce_sys/icon0.png` oder `.dds`) baut Dump Forge 0.6.1 aus dem Spielordner nicht: Es packt das Symbolbild mit ein und verwirft das
  Paket bei seiner eigenen Prüfung (an der Slim erprobt, 30.11.2026; behoben in quer3q/ps5-dump-forge#86, enthalten ab 0.6.2; die App bringt seit dem 01.01.2027 die Fassung 0.7.4 mit). Solange ein selbst gestartetes Dump Forge 0.6.1
  oder älter läuft, baut die App ein solches DLC in einem zweiten Auftrag aus einem Hilfsordner
  `/data/PS5-Cooling-Center/dlc-licence/<Titel-ID>/`, mit der Liste der DLC und der `sce_sys/param.json` des Spiels (aus dem
  Ordner oder dem Abbild gelesen), und entfernt ihn danach; am PC mit der CLI von 0.6.1 geprüft: aus dem Spielordner „unexpected:
  sce_sys/icon0.png“, aus dem Hilfsordner ein Paket mit `param.json` und Lizenzschlüssel.
  Hat ein DLC einen Lizenzschlüssel (`entitlement_key` in der `dlc_emu.ini` oder eine Zeile in `entitlements.txt`) und keine Daten, schreibt
  Dump Forge 0.7.4 von sich aus ein Paket ohne Abbild (Inhaltstyp 0x22), und das nimmt die Konsole nicht an: `0x80B2116C` (an der Slim am 01.01.2027,
  quer3q/ps5-dump-forge#142). Solange Dump Forge 0.7.4 arbeitet, baut die App deshalb jedes DLC ohne Daten aus dem Hilfsordner: mit einer eigenen
  `dlc_emu.ini` der gewählten DLC und, wenn das DLC einen Schlüssel hat, einer kleinen Textdatei (`licence/licence.txt`) als Daten. Das Paket hat dann
  ein Abbild wie jedes andere DLC-Paket. Pakete von Dump Forge bis 0.7.3 hatten ein leeres Abbild, und ein Spiel stürzte daran ab: neu bauen.
- **PS4-PKG ab 0.7.4:** Das Paket behält alle PlayGo-Abschnitte des Spiels (aus `playgo-chunk.dat`). Vorher hatte es nur einen, und ein Spiel, das auf
  die übrigen wartet, blieb bei 99 % stehen (quer3q/ps5-dump-forge#139): das Paket dafür neu bauen.

### Wenn sich das Laufwerk abmeldet

Ein USB-Laufwerk an einem schlechten Kabel, wackligen Anschluss oder mit zu wenig Strom kann mitten im Schreiben vom Bus fallen;
jeder Zugriff scheitert dann mit „Device not configured“. Die Meldung rät dann: anderes, kurzes Kabel direkt an der Konsole,
bei Störungen die Konsole neu starten. Typisch: Die Anzeige bleibt stehen, nach etwa einer Minute scheitert der Auftrag, im
Kernel-Log steht `umass0: USB_ERR_TIMEOUT` und das Laufwerk meldet sich ab und wieder an.

**Reste.** Nach einem Absturz oder Stromausfall kann eine `….ps5cc-konv-teil`-Datei liegen bleiben. Ein neuer Auftrag mit
demselben Ziel ersetzt sie; außerdem räumt die App vor der ersten Konvertierung nach jedem Start solche Reste auf, die älter
als eine Stunde sind (in `homebrew`, `Kraken-Games`, `PS5-Sicherung/Spiele` und im alten Ordner `FPKG-Games` jedes
Laufwerks). Anderes löscht man im Dateimanager.

**Außerdem:** Während einer Kopie oder Konvertierung hält die App den automatischen Ruhemodus zurück (ein selbst gewählter
Ruhemodus bricht den Auftrag ab, er räumt auf). Liegen Quelle und Ziel auf verschiedenen Laufwerken, wird gleichzeitig
gelesen und geschrieben (Protokoll `game_copy_io`, `game_convert_io`), auf einem Laufwerk nacheinander; gelesen wird in
4-MiB-Stücken.

## AMPR-Index, APR-EMU und PlayGo

Jede Spielkarte hat unter **Konvertieren** den Knopf **LZ4-/zstd-Asset-Packs …** (bei einem Abbild **AMPR & APR-EMU …**).
Das Fenster bündelt den AMPR-Index, „APR-EMU im Spiel“, „PlayGo im Spiel“, die Spiel-Plugins, das Packen (nur bei
Dump-Ordnern), die Optimierung per Mitschnitt und bei Abbildern Prüfen, Entpacken und Reparieren.

### AMPR-Index

Der **AMPR-Index** (`ampr_emu.index`) ist die Liste aller Dateien des Spiels, die APR-EMU zum Finden braucht. Das Fenster
zeigt, ob es einen gibt und wie viele Dateien er kennt.

- **Bauen / Neu bauen**: bei einem Dump-Ordner direkt. In ein `.ffpkg` oder `.ffpfs` **schreibt die App selbst** (nach dem
  Vorbild von „Abbild bearbeiten“ im PC-Programm PS5 Dump & Image Converter): Hat ShadowMountPlus das Abbild eingehängt, gibt
  es das Abbild dafür kurz frei und hängt es danach wieder ein. Die alten Bytes jeder geänderten Stelle liegen währenddessen
  in `<Abbild>.undo`; bricht der Vorgang ab (Absturz, Strom weg), setzt die App das Abbild damit zurück, bevor sie es das
  nächste Mal startet, kopiert, verschiebt, umbenennt, umwandelt, entpackt oder ändert. Ist es noch eingehängt, lehnt sie das
  mit einem Hinweis ab. Nach jedem Start sucht die App auch von selbst nach solchen Abbildern, sobald ShadowMountPlus läuft,
  setzt sie zurück und meldet das auf der Konsole. Nach einem Absturz oder Stromausfall mitten in der Änderung das Spiel deshalb
  erst vom Startbildschirm aus starten, wenn die App etwa eine Minute läuft. Ein `.ffpkg` wächst nie
  (nur freie Blöcke), ein `.ffpfs` um die neue Datei. Ein `.exfat` hängt ShadowMountPlus kurz
  zum Schreiben ein. Geht das nicht (Kraken Mount hält das Abbild, das Abbild ist voll oder anders aufgebaut) oder ist das
  Abbild komprimiert (`.ffpfsc`), kommt der Index in den Backport-Ordner `<Suchpfad>/backports/<Titel-ID>/` daneben;
  ShadowMountPlus legt ihn beim Spielstart über das Abbild, das Abbild bleibt unberührt. Liegt dort schon ein Index, wird er
  dort erneuert. Ein alter Index bleibt als `ampr_emu.index.bak`. Ein laufendes Spiel oder ein anderer Vorgang sperrt das
  Bauen, ebenso ein gepacktes Spiel.
- **Nach dem Einbauen** einer APR-EMU-Fassung (AMPR EMU oder AMPR EMU NG) baut die App den Index im selben Vorgang neu: Die
  neue Datei hat eine andere Größe, als ein alter Index nennt. Ein Spiel in LZ4- oder zstd-Paketen behält seinen Index. Lässt
  sich der Index nicht bauen, bleibt die eingebaute Datei, und die Meldung nennt den Grund.
- **Backport-Ordner eines Spielordners:** Hat ein Spielordner einen Backport-Ordner (`<Suchpfad>/backports/<Titel-ID>/`, sonst
  `/data/homebrew/backports/<Titel-ID>/`), nimmt die App dessen Dateien mit in den Index des Spielordners auf. ShadowMountPlus
  legt sie beim Spielstart über das Spiel, und AMPR EMU NG behandelt den Spielordner dann als nur lesbar: Was der Index nicht
  nennt, findet das Spiel nicht. Eine Datei, die es in beiden Ordnern gibt, steht mit der Größe aus dem Backport-Ordner im
  Index. Nach einer Änderung im Backport-Ordner den Index deshalb neu bauen. Der Index bleibt im Spielordner; läge einer im
  Backport-Ordner, würde er den neuen verdecken, die App legt ihn dort als `ampr_emu.index.bak` beiseite. Beim Packen in LZ4-
  oder zstd-Pakete bleiben Dateien, die auch im Backport-Ordner liegen, lose; als Kopie daneben packt die App ein solches Spiel
  nicht, wenn im Backport-Ordner ein Index liegt. Beim Konvertieren zählt der Backport-Ordner, der am Ziel über dem Abbild
  liegen wird.
- Beim Konvertieren eines Dump-Ordners kommt der Index mit **AMPR-Index vorher bauen** ins Abbild (bei Spielen mit APR-EMU
  angehakt); bei `.ffpfsc` ist das der einzige Weg in das Abbild selbst, nachträglich kommt er in den Backport-Ordner.
- Aufbau nach `build_ampr_index.py` aus [ampr_emu](https://github.com/drakmor/ampr_emu) (drakmor, GPL-3.0-or-later), Byte für Byte
  verglichen: Kennung `AMPRIDX3`, Pfade klein geschrieben, sortiert, mit FNV-1a-Tabelle.

### APR-EMU im Spiel

Die Zeile zeigt, welche `libSceAmpr.sprx` ein Spiel lädt, und lässt eine Version einbauen, das Original zurückholen oder die
Datei entfernen. Die Versionen liegen in `/data/PS5-Cooling-Center/AMPR_EMU` (Namen wie bei drakmor,
`libSceAmpr.sprx-0.4.2.1-test-pack`). Mitgeliefert sind sieben Fassungen; sie stehen in der Auswahl, auch wenn sie noch nicht
im Ordner liegen:

- **AMPR EMU NG @quer3q** (liest LZ4- und zstd-Packs, Marke „NG“): NG 0.5.4, NG 0.5.4 debug, NG 0.5.3, NG 0.5.3 debug;
- **AMPR EMU @Drakmor**: 0.4.2.1 (ohne Paketunterstützung, `test-nopack`);
- **LZ4 Asset Pack Version**: `0.4.2.1 test-pack` und `test-debug-pack`.

„Datei hinzufügen“ legt weitere Fassungen in den Ordner (Dateien einer NG-Veröffentlichung, `libSceAmpr.sprx` und
`libSceAmpr-debug.sprx`, benennt es passend um). **Auf neue AMPR-EMU-NG-Fassung prüfen und laden** fragt GitHub nach der
neuesten **stabilen** Veröffentlichung (nie eine Beta), lädt beide Dateien, prüft sie gegen `SHA256SUMS` und die Kennung,
stellt sie oben in die Liste und lässt die älteste NG-Fassung entfallen (von der App abgelegte Dateien werden gelöscht,
eigene bleiben). Geladen wird nur auf Knopfdruck.

**Automatische Fakelib-Aktualisierung von ShadowMountPlus.** Ist sie an (`update_emulators=1`, ab 1.7beta12
`update_enabled=1` unter `[emulators]`), ersetzt ShadowMountPlus die Datei beim Spielstart aus `/data/shadowmount/emus`.
Darum **fragt die App beim Einbauen von NG**: **Ja** setzt nur diese Zeile in `/data/shadowmount/config.ini` auf 0 (einmal
gesichert als `config.ini.ps5cc-bak`) und baut ein, **Abbrechen** lässt alles. Dieselbe Einstellung steht als Schalter
**Fakelib automatisch aktualisieren** in der Karte **ShadowMountPlus** auf der Seite System (Vollbild-App: System →
ShadowMountPlus). Die App versteht das alte und das neue Format der `config.ini` (ab 1.7beta12 Abschnitte, `[config]
version = 2`) und lässt Kommentare und alles andere unverändert; welches gilt, erkennt sie an der Datei (**Automatisch
erkennen**), festlegen lässt es sich dort mit **Ab 1.7beta12** oder **Vor 1.7beta12**.

**Wohin die Datei kommt** (Suchreihenfolge von ShadowMountPlus, siehe „Die Seite Spiele“):

- **Spielordner, `.exfat`, `.ffpkg`, `.ffpfs`:** `fakelib/libSceAmpr.sprx` im Spiel (ein `.exfat` wird kurz zum Schreiben
  eingehängt, in ein `.ffpkg` oder `.ffpfs` schreibt die App selbst, wie beim AMPR-Index). Ein `fakelib2` daneben würde
  gewinnen; davor warnt das Fenster. Bei einem Abbild steht unter „Wohin kommt die
  Datei?“ **Im Abbild** (Vorgabe) oder **Im Backport-Ordner** neben dem Abbild (`<Ordner des Abbilds>/backports/<Titel-ID>/fakelib`;
  lässt das Abbild unberührt). Ist das Abbild voll oder hängt ShadowMountPlus es nur zum Lesen ein (`.ffpkg`, `.ffpfs`), nimmt
  die App von selbst den Backport-Ordner.
- **`.ffpfsc`:** nicht beschreibbar, also immer ein Backport-Ordner; die übrigen Dateien der `fakelib` des Spiels werden
  hineinkopiert, weil ShadowMountPlus vor 1.7beta14 dann nur den Backport-Ordner liest.
- **Vorhandener Backport-Ordner mit `fakelib`:** Die Datei kommt immer dorthin, bei jedem Format, auch bei einem Spielordner.
  Fehlt sie dort und bringt das Spiel selbst eine mit, zeigt das Fenster ab ShadowMountPlus 1.7beta14 „aus dem Spiel selbst“.
- Die Datei des Spiels wird einmal als `libSceAmpr.sprx.orig` gesichert und nie überschrieben (ein früherer APR-EMU oder
  PlayGo-Stub gilt nicht als Original). Ein leer werdender Backport-Ordner wird entfernt.
- Ein Spiel in LZ4-Packs nimmt nur Versionen mit „pack“ oder NG, ein zstd-Spiel nur NG.

### PlayGo im Spiel und Spiel-Plugins

**PlayGo im Spiel** arbeitet genauso für `libScePlayGo.sprx`, den PlayGo-Stub von drakmor
([pgo_stub](https://github.com/drakmor/pgo_stub), GPL-3.0). Er meldet einem Spiel, dessen PlayGo-Inhalte fehlen, alles als
vollständig installiert, und hilft nur bei solchen Spielen. Mitgeliefert: `libScePlayGo.sprx-0.6-nolog` und `-0.6-log`
(schreibt `/app0/playlgo.log`), Ordner `/data/PS5-Cooling-Center/PlayGo`. Ort, Sicherung (`.orig`), Warnungen und Entfernen wie
bei APR-EMU; ein Stub in `/data/shadowmount/emus` gewinnt auch hier.

**Spiel-Plugins** hält die Ersatzmodule von drakmor im `fakelib` des Spiels aktuell: den PlayGo-Stub (pgo_stub 0.6) und die
DLC-Module von dlc_emu 0.3 (`libSceAppContent.sprx`, `libSceGameUpdate.sprx`, `libSceNpEntitlementAccess.sprx`, Fassung
„log“, schreibt `/app0/dlc_emu.log`), die DLC aus der `dlc_emu.ini` des Spiels als gekauft zeigen. Eine bekannte ältere
Fassung wird ersetzt (die alte bleibt als `.old`), eine unbekannte bleibt. Der PlayGo-Stub kommt nie in ein Spiel ohne Stub,
die DLC-Module nur, wenn eine `dlc_emu.ini` im Spielordner liegt. Fehlt einer Bibliothek das Ausführungsrecht, setzt
„Aktualisieren“ es. Bei `fakelib2` oder einem Backport-Ordner ändert die App nichts.

### Abbild prüfen, entpacken, reparieren

Für `.exfat`, `.ffpkg`, `.ffpfs` und `.ffpfsc`; die App liest das Abbild selbst, ohne es einzuhängen. Ein `.ffpfs` ist ein
PFS-Abbild mit dem Spiel darin (wie MkPFS mit `pack folder --raw` es baut, Dateien auch einzeln PFSC-gepackt); signierte oder
verschlüsselte PFS-Abbilder liest die App nicht.

- **Abbild prüfen:** Bei `.ffpfsc` zuerst der ganze Container (Kopf, Blocktabelle, jeder Block entpackt und gegen seine
  Prüfsumme), dann ob die Dateien dort liegen, wo das Dateisystem es sagt; bei `.exfat` und `.ffpkg` wird jede Datei ganz
  gelesen. Das Fenster nennt betroffene Dateien mit der Stelle.
- **In einen Ordner entpacken:** nach `homebrew/<Name des Abbilds>` auf einem Laufwerk deiner Wahl (FAT32 nimmt keine Datei
  über 4 GB). Geschrieben wird nach `….ps5cc-teil`, jede Datei per CRC-32 zurückgeprüft, erst dann umbenannt. Das Abbild
  bleibt (außer „Original danach“ sagt etwas anderes).
- **Reparieren:** nur, wo es sicher geht: Stimmt die Größe einer `.ffpfsc` nicht mit dem Kopf überein, die Daten sind aber
  vollständig und der Überhang leer, setzt die App die Größe richtig und prüft erneut. Gesperrt, solange ShadowMountPlus das
  Abbild eingehängt hat.

### Passt der Index in AMPR EMU NG?

AMPR EMU NG baut aus dem Pack-Index Tabellen, die in seinen Indexspeicher passen müssen; passt es nicht, liefert NG **keine**
gepackte Datei aus, und das Spiel startet nicht. Bei einem Spiel mit Packs zeigt das Fenster deshalb **Passt der Index in
AMPR EMU NG?** („passt“, „knapp“ = innerhalb von 2 MiB, „zu groß“) mit den geschätzten Tabellen in MiB (Vollbild-App:
„INDEX-TABELLEN (AMPR EMU NG)“; `index_check` in `GET /api/v1/library/ampr`). Gerechnet wird nach dem Modell von NG 0.4.1
bis 0.5.x: Die Ansicht aller Dateien der `ampr_emu.index` und die Paket-Tabellen müssen zusammen in 80 MiB passen (`src/indexlimit.c`).
Das ist eine Schätzung aus dem Quelltext von NG; verbindlich ist die Meldung von NG beim Start. Hilft nichts, das Spiel mit
weniger Dateien packen.

## LZ4- und zstd-Asset-Packs

Ein **Asset-Pack** besteht aus wenigen großen Dateien (`ampr_assets-NNN.pak` mit `ampr_assets.index` und
`ampr_assets.index.crc` bei LZ4, `ampr_zstd-NNN.pak` mit `ampr_zstd.index` bei zstd). Die App packt die Spieldaten hinein;
die APR-EMU liest sie beim Spielen und entpackt jeden Block erst, wenn das Spiel ihn braucht. Das spart Platz und lädt oft
schneller, aber **nicht jedes Spiel verträgt das**. Ein Spiel liegt in LZ4- oder in zstd-Packs, nie in beiden.

### Was nötig ist

- Das Spiel liegt als **Ordner** vor (ein Abbild vorher mit „In einen Ordner entpacken“).
- Es **lädt libSceAmpr selbst** (die App sucht in `eboot.bin` und `sce_module`): Bei „✗ lädt libSceAmpr nicht selbst“ ist
  Packen gesperrt; solche Spiele lassen sich nur als `.ffpfsc` komprimieren.
- ShadowMountPlus bindet die `fakelib` des Spiels ein (fakelib-Modus „Emulatoren“ oder „Voll“, nicht „Deaktiviert“); sonst
  warnt die Zeile „LZ4-Asset-Packs“, ebenso wenn `eboot.bin` nicht ausführbar ist.
- Im Spielordner liegen keine Verknüpfungen. Platz: Beim Packen im Spielordner etwa die Hälfte der Spieldaten zusätzlich, bis
  die Originale entfernt sind. Das Fenster schätzt die Dauer; nach jedem Packen über 20 s rechnet es mit dem Tempo dieser Konsole.

### Schritt für Schritt (LZ4)

1. **APR-EMU einbauen:** bei „APR-EMU im Spiel“ AMPR EMU NG. Liegt beim Packen keine Version im Spiel, die Pakete liest, legt
   die App NG selbst ein (bis v2.17.0 `0.4.2.1 test-pack`). Auch Versionen mit „pack“ im Namen lesen LZ4-Pakete, damit starten
   aber nicht alle gepackten Spiele.
2. **Ungepackt testen:** Menü, ein Level, einen Spielstand laden. Läuft es so nicht, läuft es gepackt nie.
3. **Mit LZ4 packen …:** Stufe 9 (3 = LZ4 Fast, 12 = am kleinsten) und **Automatisch** oder ein Profil. **Im Spielordner
   packen** spart am meisten: Index neu bauen, packen, jede Datei Byte für Byte mit dem Original vergleichen, erst dann die
   Originale entfernen; bei einem Fehler bleibt alles wie vorher. Wurde das Packen vor dem Ende unterbrochen (Spiel gestartet,
   Abbruch, Stromausfall) und liegen noch Originale neben den Paketen, holt **Originale entfernen …** den Rest nach: Es
   vergleicht jede Datei zuerst mit den Paketen; weicht eine ab, bleibt alles liegen. Das gilt auch für zstd. **Als neuen Ordner `<Name>-lz4` daneben** lässt das Original
   unberührt, legt aber zwei Ordner mit derselben Titel-ID nebeneinander – das Original vorher aus dem Suchpfad nehmen.
4. **Pakete prüfen:** liest jeden Block, entpackt ihn und prüft gegen die CRC-Datei. Dabei richtet es: fehlende oder ersetzte
   Pack-APR-EMU, Dateien, die die PS5 auf der Platte sucht, aber nur im Paket liegen, und die Rechte im Spielordner (0777);
   alles unter **Repariert**.
5. **Starten und länger spielen**, auch Laden und Speichern.
6. **Läuft es nicht:** Ist eine Version mit „pack“ im Namen eingebaut, zuerst AMPR EMU NG einbauen; die Pakete können bleiben.
   Sonst **LZ4 entpacken …**: schreibt alle Dateien zurück, vergleicht und entfernt die Pakete.

### zstd

**Mit zstd packen …** schreibt das Format von quer3q (ampr-emu-ng), gelesen nur von **AMPR EMU NG**; die App legt NG beim
Packen selbst in `fakelib` (ist die Fakelib-Aktualisierung von ShadowMountPlus noch an, warnt das Ergebnis). Gepackt wird das
ganze Spiel außer Systemdateien (Programme, `.ini`-Dateien wie `dlc_emu.ini`, `sce_sys`, `sce_module`, `fakelib*`, leere
Dateien, die Dateien, die die PS5 auf der Platte sucht); kein Profil. Stufen 1, 5 (Vorgabe), 9, 19; jedes Stück von 256 KiB
ist ein eigener zstd-Frame mit Prüfsumme. zstd packt **immer im Spielordner**; die Originale gehen erst nach dem Vergleich
Byte für Byte. **zstd entpacken …** bringt alles zurück. Unsignierte Programmdateien ersetzt der Schalter „Programmdateien
als FSELF signieren“.

### Profile

- **Getestete Profile** (von danthespal, an der Konsole getestet): **ASTRO BOT**, **EA Sports UFC 6**, **Insomniac-Engine**
  (Marvel's Wolverine) und **Unity-Engine** (God of War Sons of Sparta). Passt eines über Titel-ID, Name oder Aufbau, zeigt die
  Zeile „✓ getestetes Profil“, und es ist vorgewählt; ein eigenes Profil für die Titel-ID geht vor.
- **Eigene Profile** (TOML wie drakmors `ampr_pack.py`) liegen in `/data/PS5-Cooling-Center/LZ4_Profile` oder `LZ4_Profile`
  auf einem USB-Laufwerk. Die letzte passende Regel gewinnt.
- **Immer lose** bleiben leere Dateien, die PlayGo-Marker (`cache_ps5/pgc_*_dummy_file`, `cache_ps5/playgo.pgm`), die
  Startdateien, die Ghost of Yōtei vor dem schwarzen Bildschirm braucht, und die `*.rmdtoc` von Remedy-Spielen (Alan Wake 2):
  Die PS5 sucht sie auf der Platte, wo die APR-EMU nicht hilft. Ebenso ein zweites Startprogramm direkt im Spielordner: eine
  `.bin`, die mit der Kennung eines ELF, PS4-SELF oder PS5-SELF beginnt (Uncharted `tllr-boot.bin`); die Konsole startet es von
  der Platte (`lzc_root_launcher` in `src/lz4cfg.c`, wie Dump Forge 0.6.4, quer3q/ps5-dump-forge#103; gilt für LZ4 und zstd,
  und beim Entfernen der Originale bleibt eine solche Datei auch aus einem älteren Satz liegen). Alles, was die App in einen
  Spielordner schreibt, bekommt 0777.
- **Automatisch** lässt außerdem lose: Programme und Bibliotheken, `sce_sys`, `sce_module`, `fakelib`, Spielstände, schon
  komprimierte Medien, Konfigurations- und Datendateien (`.json`, `.xml`, `.ini`, `.dat`, `.bin`, `.utoc`), Archive, eigene
  `.pak` des Spiels, die Ordner `trophy2`, `uds`, `_DUPLEX_`, `decrypted`, Film-Ordner, Wwise-Soundbanks, Dateien direkt im
  Spielordner und große, kaum packbare Dateien.

**Optimierung per Mitschnitt** – zuverlässiger als „Automatisch“:

1. **Mitschnitt starten:** Die App legt `0.4.2.1 test-debug-pack` in einen Ordner `fakelib2` (mit den übrigen Bibliotheken
   aus `fakelib`). Voraussetzung: Das Spiel lädt libSceAmpr, der Index ist gebaut, es ist nicht gepackt.
2. **Spielen** und normal beenden; das Spiel schreibt `ampr_commands.bin` (die Debug-Version ist langsamer).
3. **Sitzung einsammeln** nach jeder Sitzung (der Mitschnitt wird bei jedem Start geleert) nach
   `/data/PS5-Cooling-Center/traces/<Titel-ID>/<n>/`. Mehrere Sitzungen ergeben ein besseres Profil.
4. **Profil erzeugen:** `<Titel-ID>-mitschnitt.toml` in `LZ4_Profile`, mit Blockgröße, Anordnung und „heiß“ je gelesener
   Datei; nie gelesene Dateien bleiben lose.

Danach **Mitschnitt beenden** (entfernt `fakelib2`).

### Wenn das Spiel nicht startet oder abstürzt

- **Erst klären, wer schuld ist:** entpacken und mit derselben APR-EMU-Version ungepackt starten. Stürzt es schon so ab,
  hilft nur eine andere APR-EMU (ältere Fassungen nimmt „Datei hinzufügen“) oder keine.
- **„mount flag / attribute error“** im Protokoll von ShadowMountPlus: Der Bibliothek fehlt das Ausführungsrecht. Die App legt
  sie mit 0755 an; selbst kopierte per FTP `SITE CHMOD 755`. ShadowMountPlus ab 1.7beta13b setzt das Recht in Spielordnern
  auf der internen SSD und der M.2-SSD beim Suchen selbst, bei `eboot.bin` und allen Modulen.
- **SIGBUS oder CE-108255-1 beim Start:** `eboot.bin` oder Module ohne Ausführungsrecht (typisch nach einer Kopie aus einem
  `.exfat`). **Pakete prüfen** setzt die Rechte auf 0777.
- **Absturz nach wenigen Sekunden, obwohl es ungepackt lief:** Das Spiel liest Dateien per **mmap** oder schreibend; diese
  müssen lose bleiben (eigenes Profil mit `loose`-Regel am Ende). Welche es nicht öffnen konnte, schreibt die Debug-Version als
  `apr.pack.open.fail` in `ampr_emu.log`.

**Grenzen:** Die APR-EMU lehnt Sätze mit mehr als 2 000 000 Dateien, 16 000 000 Blöcken oder 1 024 Paketdateien ab. Index,
`.runtime` und Pakete gehören zusammen (gleiche Build-ID): nie einzelne Teile tauschen und nichts ändern, während das Spiel
läuft. Solange ein Spiel gepackt ist, sind AMPR-Index und die Wahl der APR-EMU eingeschränkt. Vorbilder:
[drakmor/ampr_emu](https://github.com/drakmor/ampr_emu) (GPL-3.0-or-later), PS5-LZ4-Compression und
[danthespal/MkPFS.CSharp](https://github.com/danthespal/MkPFS.CSharp); von LZ4 Compression (Husam Osman, GPL-3.0) stammen
die Liste der losen Dateien, die Rechte 0777, die Reparatur beim Prüfen und die Auswahl der getesteten Profile (nachgebaut).

## Kraken Mount (Reiter „KrakenMount“)

Der Reiter **KrakenMount** spielt (F)PKG-Spiele, Spielordner (roh, zstd, LZ4) und Abbilder (`.exfat`, `.ffpkg`, `.ffpfs`,
`.ffpfsc`) direkt von der Platte oder vom USB-Laufwerk, ohne sie zu installieren, ab 0.5.0 auch PS4-Spiele (siehe
[PS4-Spiele mit Kraken Mount](#ps4-spiele-mit-kraken-mount)). Dafür bringt die App **Kraken Mount** von quer3q mit
(GPL-3.0-or-later, Version 0.6.5; ein eigenes Programm), startet es und zeigt seine Spiele. Die Vollbild-App hat dieselbe Seite
unter Spiele → KrakenMount.

Kraken Mount bringt AMPR EMU NG für seine Spiele mit (0.6.5: AMPR EMU NG 0.5.4). Vor jedem Start legt die App ihr neuestes AMPR EMU NG (zurzeit 0.5.4)
nach `/data/krakenmount/ampr/`, auch ohne Internet; eine dort von Hand abgelegte `libSceAmpr.sprx` bleibt.

**Neben ShadowMountPlus:** Drei Fälle.

| Fall | Was gilt |
|---|---|
| ShadowMountPlus läuft, Kraken Mount ist in der App eingeschaltet | Beide laufen nebeneinander. ShadowMountPlus nutzt die üblichen Spielordner (`homebrew`, `etaHEN/games`), Kraken Mount nur die Spiele in den Ordnern `Kraken-Games`. |
| Kraken Mount ist in der App eingeschaltet, ShadowMountPlus ist nicht geladen | Kraken Mount startet auch die Spiele aus `homebrew` und `etaHEN/games` (Abschnitt „Ohne ShadowMountPlus“ unten). |
| Kraken Mount wird separat als Payload gesendet (in der App nicht eingeschaltet) | Es darf nicht neben ShadowMountPlus laufen, sonst funktioniert Kraken Mount nicht und startet keine Spiele. Erst ShadowMountPlus beenden oder Kraken Mount stattdessen in der App einschalten. Ohne ShadowMountPlus spielt es `homebrew`, `etaHEN/games` und `Kraken-Games` und startet auch die Kacheln der App: Es liest `/data/krakenmount/config.toml`, das Kraken Mount der App seit 12.12.2026 `appcfg.toml` (`tools/patch_kraken.py` Punkt 5, `src/kraken.c` `split_config`). |

**Was die App an Kraken Mount ändert.** Im Original wartet Kraken Mount, bis ShadowMountPlus beendet ist. Damit beide
nebeneinander laufen, ändert die App in ihrer eingebauten Fassung den Namen des Prozesses, auf den es
wartet; auf kstuff wartet Kraken Mount seit 0.4.4 selbst nicht mehr. Außerdem schaltet sie die Selbst-Aktualisierung ab (neue Fassungen kommen
mit einem Update der App; seit 27.12.2026 lädt auch die App keine mehr von GitHub, und Aus- und Wiedereinschalten startet immer die eingebaute) und verlegt seine Ersatz-Schnittstelle für ShadowMountPlus von Port 10101 auf 18097, weil die App
selbst über 10101 mit ShadowMountPlus spricht. Antwortet trotzdem Kraken Mount auf 10101 (eine selbst gestartete Fassung),
schickt die App ihm keine Aufträge für ShadowMountPlus (`smp_port_kraken`); eine selbst gesendete ELF darf nicht neben
ShadowMountPlus laufen: Sie wartet, bis ShadowMountPlus beendet ist, und startet bis dahin keine Spiele. Ab 0.4.3 hat Kraken Mount einen Reiter „Fan“, der die Lüfterschwelle von `/dev/icc_fan` setzt; die App
regelt dieselbe Schwelle, beide würden sich abwechseln. In der Fassung der App bleibt der Reiter deshalb ohne Wirkung (der Name
des Geräts ist geändert, Kraken Mount erreicht den Lüfter nicht); den Lüfter regelt nur die App.

- **Vorbereiten:** Spiele kommen in den Ordner **`Kraken-Games`** (direkt oder in einem Unterordner): intern
  `/data/Kraken-Games` (legt die App an), auf USB oder M.2 `Kraken-Games` im Hauptordner (selbst anlegen, oder Kopieren und
  Konvertieren mit „B · Spielbar mit Kraken Mount“ legen ihn an). Dort sucht ShadowMountPlus nicht. Backports kommen nach
  `<Suchordner>/backports/<TITEL-ID>*`. Ein älterer Ordner `FPKG-Games` wird beim nächsten Einschalten in `Kraken-Games`
  umbenannt, sofern die Suchordner noch die von der App angelegten sind.
- **Einschalten:** Ab Werk aus. „Einschalten“ sendet das Programm an den ELF-Lader; danach startet die App es bei jedem eigenen
  Start (nach etwa 5 s). Die Wahl steht in `kraken/zustand.txt` im Datenordner. Ausschalten wird abgelehnt, solange ein Spiel
  läuft, Kraken Mount installiert oder im Reiter „Files“ an Dateien arbeitet. Läuft nach einem Update noch die ältere Fassung, sagt es die Seite (aus- und einschalten).
- **Liste:** Name, Titel-ID, Version, Größe, Laufwerk, Art (FPKG, PS4-PKG, Ordner, Abbild) und Zustand. **Neu aufbauen** baut den
  Zwischenspeicher eines Spiels neu (`/data/krakenmount/caches`). **Spiel löschen** fragt und löscht Datei bzw. Ordner, Kachel
  und Zwischenspeicher; Spielstände bleiben. **PlayGo-Stub ausschalten/einschalten** (nur bei Spielen, die PlayGo laden) hilft,
  wenn ein Spiel mit dem Stub auf schwarzem Bildschirm bleibt (`playgo_off`).
- **Einstellungen** (Suchordner, Fakelib, Zusatzmodule, Auswerfen je USB-Laufwerk, Installieren auf die Konsole) bleiben auf
  der eigenen Seite von Kraken Mount (Port 8097, Link im Reiter). Eine eigene Kachel (`KRKN00001`) legt Kraken Mount dabei nicht an: Startet die
  App es, hält sie `/user/app/KRKN00001` beim Start mit einer leeren Datei besetzt und nimmt sie nach 150 s wieder weg
  (`src/kraken.c` `keep_tile_away`, `src/tilekeep.c`). Eine vorhandene Kachel bleibt; ein allein gestartetes Kraken Mount legt
  seine Kachel wie gewohnt an. Die Liste im Reiter zeigt nur seine eigenen Spiele, nie die
  auf der Konsole installierten und nie die Kacheln der App.
- **Seine Seite ab 0.4.4:** Reiter „Files“ (Dateien der Laufwerke umbenennen, verschieben, kopieren und löschen, Abbilder
  auspacken) und Suchregeln je Ordner (`scan_depth`, Ordner und Dateien einzeln an/aus). Die Seite fragt nach keinem Kennwort:
  Jedes Gerät im Heimnetz erreicht sie. Mit `web_ui = "loopback"` (auf seiner Seite oder in `/data/krakenmount/appcfg.toml`;
  ein einzeln gesendetes Kraken Mount liest `config.toml`) antwortet sie nur noch dem Browser der Konsole; der Knopf „Weboberfläche von Kraken Mount“ öffnet sie dann nur noch dort.
  Die App spricht Kraken Mount über 127.0.0.1 an und ist davon nicht betroffen.
- **Ausschalten und Ruhemodus (ab 0.4.4):** Kraken Mount gibt seine Einhängungen (Spielordner und Abbilder) beim Ausschalten
  der Konsole selbst frei; vorher konnte die Konsole dabei hängen. Vor dem Ruhemodus beendet es Spiele von USB-Laufwerken und
  gibt deren Einhängungen frei. Das gilt auch für PS4-Spielpakete auf USB-Laufwerken (auch in Abbildern darauf); PS4-Pakete
  auf der internen SSD und der M.2 bleiben eingehängt. Nach dem Aufwachen hängt Kraken Mount die gelösten Pakete selbst wieder ein.
- **Fehlt die Quelle 5 Minuten** (abgezogenes Laufwerk), nimmt Kraken Mount das Spiel vom Startbildschirm; es kommt mit der
  Quelle zurück. Ein Spiel, das noch kopiert wird, wird übersprungen, bis sich seine Dateien 10 s nicht mehr ändern.
- **Abbilder und Auswerfen:** Kraken Mount hängt Abbilder schreibgeschützt über `/dev/lvdN` ein. Hält es ein Abbild von einem
  USB-Laufwerk, wirft die App dieses Laufwerk nicht aus (`usb_eject_held`): Die Einhängung bleibt auch nach dem Ausschalten von
  Kraken Mount stehen. Dann das Laufwerk zuerst auf der Seite von Kraken Mount aushängen.
- **Vorhängeschloss an der Kachel:** Trägt die `param.json` „upgradable“ als `applicationDrmType`, meldet Kraken Mount sie
  unverändert an (ShadowMountPlus schreibt „standard“). Starten lässt sich das Spiel trotzdem.
- **Derselbe Titel bei zwei Einhängern** (`src/mounters.c`): Liegt dieselbe Titel-ID bei Kraken Mount und ShadowMountPlus,
  kommen sie sich in die Quere (`Device busy`, verschiedene Kacheln). Der Reiter warnt gelb; das Spiel soll
  nur bei einem liegen. Wird so ein Spiel beendet, hängt die App es bei ShadowMountPlus aus. Ein altes, noch nicht
  übergebenes PS4Mount-Spiel, das Kraken Mount auch listet, nennt der Hinweis ebenfalls (`by: "ps4mount"`); es wird unter
  „Alte PS4Mount-Spiele“ übergeben.
- Für große Spiele empfiehlt der Autor zstd-Packs statt einer `.pkg`. Nach einem Neustart der Konsole muss Kraken Mount laufen,
  damit die Spiele sichtbar bleiben.

### Ohne ShadowMountPlus: homebrew und etaHEN/games

Läuft kein ShadowMountPlus (zum Beispiel nach einem Neustart nicht geladen), ergänzt die App die Suchordner von Kraken Mount
**eine Minute später** um die Ordner von ShadowMountPlus: `homebrew` und `etaHEN/games` intern und auf jedem Laufwerk sowie den
Hauptordner jedes Laufwerks (Liste in `src/krakenmig.h`). Kraken Mount meldet die Spiele dort genauso an wie ShadowMountPlus:
Kacheln von ShadowMountPlus gelten weiter, auch die von Homebrew-Programmen in `/data/homebrew`, und eine `.pkg` im Hauptordner
eines Laufwerks spielt es ohne Installation.

- **Startet ShadowMountPlus**, nimmt die App die Ordner beim nächsten Blick (alle 5 s) wieder heraus; Kraken Mount gibt seine
  Einhängungen und Abbilder dieser Spiele selbst frei, ShadowMountPlus übernimmt die Kacheln (an der Konsole in etwa einer
  Sekunde). Eine `.pkg` aus dem Hauptordner behält ihre Kachel, startet aber erst wieder mit Kraken Mount.
- Kraken Mount muss nicht neu starten (die App schickt die Liste mit `POST /api/settings`). Jeder Start von Kraken Mount durch
  die App beginnt **ohne** diese Ordner, damit ein ShadowMountPlus aus dem Autostart Zeit hat. Eine von Hand geänderte
  Ordnerliste fasst die App nie an. Als laufend gilt ShadowMountPlus auch, wenn es in der letzten Minute auf seinem Port
  geantwortet hat.
- Solange Kraken Mount die Ordner hat, nimmt die Spieleliste Quelle und Format eines solchen Spiels von Kraken Mount (es lässt
  sich kopieren und konvertieren); „Original danach löschen“ und das Löschen laufen über Kraken Mount, Verschieben des Originals
  und „Deaktivieren“ eines von Kraken Mount eingehängten Abbilds werden abgelehnt.
- **Die Kacheln bleiben bei ShadowMountPlus:** Kraken Mount merkt sich zu jedem Spiel die Quelle. Bei Abbildern ist das seine
  eigene Einhängung; sie fehlt, sobald ShadowMountPlus die Ordner wieder hat, und nach 5 Minuten nahm Kraken Mount diese Spiele
  vom Startbildschirm. Die App entfernt solche Einträge jetzt rechtzeitig, aber nur, wenn ShadowMountPlus läuft, die Quelle
  fehlt und die Kachel von ShadowMountPlus stammt. Eigene Spiele von Kraken Mount verschwinden weiterhin mit ihrer Datei.
  Protokoll `kraken_smp_tiles`.
- **Die Kacheln der App sind nie Spiele von Kraken Mount** (19.12.2026): Solange es `homebrew` hat, legt es auch für die Kacheln
  der App einen Eintrag an. Startete die App Kraken Mount danach, während eine ihrer Kacheln offen war (der übliche Weg: die
  Vollbild-App startet die App, die App startet Kraken Mount), übernahm es die offene Kachel und hängte beim Schließen auch ihren
  Programmordner `/app0` aus, den das System selbst eingehängt hatte. Die Konsole schaltete sich dabei ab (an der Slim zweimal
  hintereinander, Fehler CE-108262-9). Eine Kachel, deren Start Kraken Mount selbst sieht, lässt es in Ruhe. Die App entfernt die
  Einträge der Kacheln (nur die Datei `.done`, wie oben) vor jedem Start von Kraken Mount durch die App und, solange
  ShadowMountPlus daneben läuft, einmal in der Minute (`src/krakensmp.h` `ps5tm_krsmp_own_tiles`). Protokoll `kraken_own_tiles`. Seit Kraken Mount
  0.6.1 übernimmt es ein fremdes `/app0` gar nicht mehr (quer3q/kraken-mount#182, aus diesem Projekt); das gilt auch für andere Homebrew-Apps.
- **Lämpchen** im Reiter (Browser und Vollbild, `smp_folders` in `GET /api/v1/kraken`): **grün pulsierend** = Kraken Mount
  hat die Ordner, **gelb blinkend** = Übernahme gleich oder Rückgabe läuft, **blau** = ShadowMountPlus hat sie, **grau** = von
  Hand geänderte Liste; bei der Grundeinstellung von Kraken Mount (leere Liste) sagt es die Zeile „Suchordner“. Protokoll
  `kraken_smp_folders`.

**Löschen in der Spieleliste.** Ein Spiel, das Kraken Mount angemeldet hat, löscht die App über Kraken Mount selbst
(aushängen, Daten samt Prüfsummen-Datei löschen, abmelden, Zwischenspeicher leeren); das Fenster nennt „Spiel von Kraken
Mount“ und die Datei. Ist Kraken Mount aus, beschäftigt (antwortet nicht in 5 s) oder führt es das Spiel gerade nicht, lehnt der
Plan mit Grund ab. Sehr lange Pfade werden nicht gekürzt, sondern auf den Reiter KrakenMount verwiesen.

### PS4-Spiele mit Kraken Mount

Ab 0.5.0 spielt Kraken Mount auch **PS4-Spiele**: PS4-Spielordner und Abbilder meldet es wie PS5-Spiele an, ein fake-signiertes
**PS4-Spielpaket** (`.pkg`) ohne Installation („PS4 fake install“, aus ps4mount von gasb07 portiert). In seiner Liste hat so ein
Spiel die Art `ps4pkg`; der Reiter KrakenMount zeigt „PS4-PKG“.

- **Wohin:** in einen Ordner `Kraken-Games`, intern `/data/Kraken-Games` oder auf einem USB- oder M.2-Laufwerk `<Laufwerk>/Kraken-Games`; ein
  PS4-Abbild auch auf die interne SSD, anders als bei ShadowMountPlus.
  Solange ShadowMountPlus läuft, sucht Kraken Mount in der App nur dort (die drei Fälle oben gelten unverändert). **Auch von der
  M.2-Erweiterung:** Paket, Abbild und Ordner liefen an der Slim von dort (13.12.2026; ein Paket ab Kraken Mount 0.5.1, das die Korrektur für die
  M.2 enthält und in der App steckt).
- **Updates:** Kraken Mount nutzt ein PS4-Update nur, wenn es mit dem Spiel in einem Paket zusammengeführt ist. Ein separates
  Update-PKG für ein nur angemeldetes Spiel geht nicht.
- **DLC:** über den Installer der Konsole: Weboberfläche von Kraken Mount → „Installieren“.
- **Trophäen** können bei PS4-Spielordnern fehlen.
- **Geprüft** am 13.12.2026 an einer PS5 Slim mit 5 PS4-Spielen (3 von der internen SSD, 2 von USB): Alle starteten und liefen,
  auch nach einem Neustart der Konsole.
- **Außerdem neu in 0.5.0** (seine eigene Seite): Deinstallieren auf der Karte eines installierten Spiels, ein frisch
  installiertes FPKG bekommt den PlayGo-Stub wieder, ausgepackte Dateien sind ausführbar; mitgebracht wird ampr-emu-ng 0.5.3.
- **Neu in 0.5.1:** PS4-Pakete auf der M.2-SSD starten (vorher Fehler 0x80b2150f), installierte PS4-Spiele auf der Erweiterung zeigen Name und Bild,
  vor dem Ruhemodus löst Kraken Mount PS4-Pakete auf USB-Laufwerken und beendet vorher ein PS4-Spiel, das davon läuft. Beim Start zeigt es sofort die Liste
  des letzten Suchlaufs. Homebrew mit einer PPSA- oder CUSA-Titel-ID darf wieder auf USB-Laufwerke und die M.2 schreiben.
- **Neu in 0.6.0** (seine eigene Seite): Netzwerk-Speicher unter „Storage“ → „Network“ (SMB-, FTP- und NFS-Freigaben, ein gekoppeltes Dump
  Forge; Dateien in „Files“, Pakete eines gewählten Ordners in „Install“, Zugangsdaten in `/data/krakenmount/network.json`), eine Warnung in
  „Install“ bei offiziellen Updates über fake-signierten Spielen, `/data` und Laufwerk auch für installierte FPKG ohne AMPR EMU NG, Aufräumen der
  Sandbox nach Spielende, schon angemeldete PS4-Fake-Installationen sofort beim Start.
- **Neu in 0.6.1:** Eine Homebrew-App, die beim Start von Kraken Mount schon lief, schaltet die Konsole beim Schließen nicht mehr aus; „Install“ lehnt PS4-Pakete
  mit fehlerhafter `param.sfo` ab und erklärt den Fehler `0x80B21104`; Abbilder aus Werkzeugen auf Basis von MkPFS werden gelesen; mitgebracht wird ampr-emu-ng 0.5.4.
- **Neu in 0.6.2:** Kraken Mount startet auf jeder Firmware bis 14.42 (0.6.1: bis 14.22). Seine Seite sagt bei gesperrtem Start, welches Spiel gerade läuft, zeigt in
  der leeren Bibliothek den Knopf „Rescan“ und hat „Stop“ jetzt unter „Settings“ → „Maintenance“.
- **Neu in 0.6.3:** Hat ein Spiel einen Backport-Ordner mit `fakelib`, gelten dessen Dateien jetzt zusammen mit denen in der `fakelib` des Spiels; bei gleichem
  Namen gewinnt die Datei im Backport-Ordner (vorher zählte nur der Backport-Ordner; `fakelib2` gilt weiter allein). Beim Suchlauf macht Kraken Mount `eboot.bin`,
  `.prx` und `.sprx` in Spielordnern und Backport-Ordnern ausführbar, wenn das Recht fehlt.
- **Neu in 0.6.4:** PS4-Spiele, deren Titel-ID nicht mit `CUSA` beginnt, erkennt Kraken Mount jetzt an ihren Dateien; hielt es eines davon bisher für ein
  PS5-Spiel, baut es dessen Cache einmal neu. Geht die Konsole in den Ruhemodus, schließt Kraken Mount seine Seite und öffnet sie rund 10 Sekunden nach dem
  Aufwachen wieder: In dieser Zeit zeigt die App „ruht (Ruhemodus)“ und startet es nicht ein zweites Mal; „Einschalten“ und „Ausschalten“ bitten um einige
  Sekunden Geduld. Bleibt es dabei, beende Kraken Mount auf der Seite „Payloads“ und schalte es danach wieder ein. Ein Aufruf des Installers der Konsole, der nie zurückkommt, blockiert Kraken Mount nicht mehr bis zum Neustart. Seine Seite gibt es auch auf
  Polnisch.
- **Neu in 0.6.5:** Während die Konsole im Ruhemodus ist, schreibt Kraken Mount nichts mehr auf das interne Laufwerk; vorher konnte sie dabei abstürzen, vor allem mit
  eingeschaltetem „Debug“. Ein unterbrochener Suchlauf oder Cache-Bau läuft nach dem Aufwachen noch einmal. Auf der eigenen Seite von Kraken Mount lassen sich
  installierte Spiele mit „Hide“ ausblenden und unter „Hidden“ wieder zeigen: Sie bleiben installiert, verschwinden aber vom Startbildschirm aller Benutzer.
- **NTFS (ab 0.6.0):** Kraken Mount liest und beschreibt NTFS-USB-Laufwerke auch selbst. In der Fassung der App ist das ausgeschaltet (wie der
  Reiter „Fan“), weil zwei Treiber auf einem Stick sein Dateisystem beschädigen können; NTFS-Sticks öffnet nur der Dateimanager der App
  ([NTFS-Laufwerke](#ntfs-laufwerke)).

### Alte PS4Mount-Spiele übergeben

Bis v2.13 brachte die App PS4Mount 0.8.0 (gasb07) als eigenen Reiter „PS4 PKG von USB“ mit. Es ist herausgenommen (kein Reiter,
kein Schalter, keine Routen `/api/v1/ps4mount*` mehr); PS4-Spiele spielt jetzt Kraken Mount. Wer vor dem Update Spiele über
PS4Mount angemeldet hatte, sieht im Reiter KrakenMount (Browser und Vollbild-App) die Karte **Alte PS4Mount-Spiele** mit dem
Knopf **An Kraken Mount übergeben** (`GET`/`POST /api/v1/ps4handover`, `src/ps4old.c`). Je Spiel nennt sie Laufwerk, Größe,
Zielordner und gegebenenfalls „1 Update“ bzw. „N Updates“ und „N DLC“. Diese Zahlen zählen nur, was PS4Mount verknüpft hat; die Übergabe nimmt
weitere Pakete desselben Spiels mit, das Ergebnis nennt die tatsächliche Zahl. Die Liste zeigt auch alte Spiele, die die Konsole
nicht mehr angemeldet hat (eine frühere Übergabe, deren Spielpaket nicht verschoben werden konnte).

1. Die App löst die alte Anmeldung wie PS4Mount selbst: aushängen, dann deinstalliert die Konsole den Titel. Läuft eine
   Deinstallation noch, wartet die Übergabe bis zu 5 Minuten.
2. Sie verschiebt Spiel, Updates **und** Zusatzinhalte (DLC) des Spiels auf ihrem Laufwerk nach
   `Kraken-Games/<Spielname> [<Titel-ID>]/` – ein Umbenennen, sofort fertig. Gesucht werden die Pakete, die PS4Mount benutzt hat,
   und weitere Update- und DLC-Pakete derselben Titel-ID in den Ordnern von PS4Mount: Hauptordner des Laufwerks, Ordner `pkg`
   (dort legen viele ihre PS4-Pakete ab), die Ordner aus den Einstellungen von PS4Mount, sein eigener Ordner
   `ps4/<Titel-ID>` älterer Fassungen (ohne dessen Unterordner `replaced`, dort hatte PS4Mount alte Updates beiseitegelegt) und
   neben dem Spielpaket; nie in `Kraken-Games` selbst.
3. Erst wenn das Spielpaket in `Kraken-Games` angekommen ist, löscht die App die Haltordner und Merkdateien von PS4Mount
   (`/system_data/ps4mount/…`, `/data/ps4mount/<Titel-ID>.*`). Sonst bleibt das Spiel auf der Karte, und die nächste Übergabe
   versucht es wieder.
4. Kraken Mount meldet das Spiel neu an (die App hält seine Suche während der Übergabe an und stößt danach einen Durchgang an).

Vor dem Start fragt die App: Sie nennt die Spiele und was gelöscht wird, nämlich die alten Kacheln (die Konsole meldet sie ab) sowie die Haltordner und Merkdateien von PS4Mount. Die Pakete selbst werden nur verschoben. Kann die App die Suche von Kraken Mount nicht sicher anhalten, beginnt die Übergabe nicht.

- Kraken Mount ab 0.5.0 muss laufen. Läuft nach einem Update der App noch ein älteres Kraken Mount, lehnt die App ab und bittet,
  es im Reiter KrakenMount aus- und wieder einzuschalten.
- Solange das eigenständige PS4Mount (`ps4mount.elf`; erkannt an Port 8770, der Sperre auf Port 9032 oder dem Prozessnamen)
  läuft, übergibt die App nichts; auch **Löschen** nimmt dann kein altes PS4Mount-Spiel heraus.
- Kann ein Spiel gerade nicht übergeben werden (etwa weil es läuft oder sein Paket nicht erreichbar ist), nennt die Karte den
  Grund: „läuft gerade“ (`running`) oder, warum das Paket nicht erreichbar ist (`ready: false`, `why`).
- Die Übergabe ist ein Auftrag der App und belegt ihn vor allen Prüfungen: Daneben startet kein anderer Auftrag und kein
  Auswerfen. Jeder Blick auf ein Laufwerk, auch auf ein zweites mit einem Update, läuft durch das Laufwerkstor.
- Update- und DLC-Pakete in `Kraken-Games` zeigt Kraken Mount danach auf seiner Weboberfläche im Reiter „Installieren“; dort
  installiert man sie. Ein separates Update nutzt Kraken Mount für ein nur angemeldetes Spiel nicht (nur zusammengeführte
  Pakete, siehe oben).
- Leere Ordner, aus denen alles verschoben wurde, entfernt die App samt den darüber leer gewordenen; nie den Hauptordner des
  Laufwerks, den Ordner `pkg` selbst oder die Ordner aus den Einstellungen von PS4Mount. Im Ordner `ps4/<Titel-ID>` verschwinden
  geleerte Unterordner; `origin.txt` und der Ordner selbst nur, wenn sonst nichts mehr darin liegt. Liegen in `replaced` noch
  Pakete, nennt das Ergebnis Anzahl und Ort.
- **Ohne Übergabe** starten die alten Kacheln nach einem Neustart der Konsole nicht mehr.
- Ein altes PS4Mount-Spiel lässt sich auch über **Löschen** entfernen: Die Anmeldung verschwindet, die Pakete bleiben liegen
  (Löschplan `kind` `ps4mount`).

## Disc im Laufwerk

Den Reiter **Disc** gibt es nur, wenn die Konsole ein Laufwerk hat (`has_drive` in `GET /api/v1/disc`; die App sucht nur das
Gerät, ohne dem Laufwerk einen Befehl zu schicken). Er beruht auf ps-disc-detect (GPL-3.0), neu geschrieben in `src/disc.c`.

- **Erkennung** (Schalter, ab Werk aus): fragt das Laufwerk alle anderthalb Sekunden. Profil wie bei der Konsole (PS2 DVD,
  PS3 DVD/BD, PS4 BD, PS5 BD; PS1/PS2-CDs kann das Laufwerk nicht lesen) und Titelkennung aus `SYSTEM.CNF`,
  `PS3_GAME/PARAM.SFO`, `bd/param.sfo` bzw. `bd/param.json`; gelesen wird die eingehängte Disc unter `/mnt/disc`.
- **Abbild (ISO):** nur von PS2-DVD und PS3-Disc. `/dev/cd0` wird in 128-KiB-Stücken in eine `.iso.part` gelesen, dabei
  CRC-32, MD5 und SHA-1; danach umbenannt. Ziel `/data/PS5-Cooling-Center/disc/` (Platz: Größe der Disc plus 512 MiB), daneben
  `<Name>.hash.json`. Ein vorhandenes Abbild gleicher Größe wird nicht neu gelesen. **Neue Disc automatisch sichern** ist ein
  zweiter Schalter (ab Werk aus).
- **Redump:** Eine `/data/redump.db` (mit `tools/build_redump_db.py` aus ps-disc-detect gebaut, bis 64 MB) liefert den Namen
  und prüft das fertige Abbild gegen Größe und Prüfsummen. CD-Abbilder und PS3-IRD werden nicht unterstützt.

**Disc-Spiele dumpen.** Die Liste zeigt die PS5- und PS4-Spiele, die von Disc installiert sind. Zum Dumpen muss das Spiel
laufen und die Disc im Laufwerk liegen: **„Dumpen starten“** startet das Spiel und dumpt es nach der Ladezeit von selbst (die
App muss nicht wieder geöffnet werden; die Konsole meldet „Dump gestartet“, „Dump fertig“ oder „Dump gescheitert“). Läuft
schon ein anderes Spiel, fehlt ein Ziel oder gibt es den Dump schon, startet der Knopf („Starten“) nur das Spiel.

- **Dump-Einstellungen:** Ziel (Laufwerk und Ordner, bis 3 Ebenen tief), Spielname im Ordnernamen, DLC mitdumpen, nach dem
  Schreiben prüfen, bei PS4 Spiel und Update getrennt/zusammen/einzeln. **Spielbar machen**: „Programmdateien entschlüsseln“
  und „Als FSELF signieren“ (beide nötig, damit der Dump startet und ShadowMountPlus ihn einbindet; das Entschlüsseln ist laut
  Oberfläche noch nicht an der Konsole erprobt). Unter „Für
  Fortgeschrittene“: **SDK herunterpatchen (Backport)** für ältere Firmware (kann den Dump beschädigen).
- **Nur DLC** (seit 16.12.2026; Vollbild-App: Dreieck-Taste → Nur DLC dumpen): dumpt allein die DLC-Pakete eines Spiels, solange es läuft.
- **Dump-Warteschlange:** dumpt mehrere Spiele nacheinander (jedes wird gestartet, ein laufendes beendet; Ladezeit 5–600 s);
  fehlt eine Disc, wartet sie und erinnert alle zwei Minuten. Vorhandene Dumps: überspringen oder ersetzen. Sie läuft auf der
  Konsole weiter, auch bei geschlossener Seite.
- **Einstellungen je Spiel** in der Warteschlange (`queue_set`): Entschlüsseln, FSELF, Backport mit PS4- und PS5-Ziel und bei
  PS4-Spielen, ob Spiel und Update getrennt, nur das Spiel, nur das Update oder beide in einem Ordner gedumpt werden. Browser:
  „Einstellungen“ am Eintrag; Vollbild-App: X-Taste auf dem Eintrag. „Wie die Dump-Einstellungen“ (`reset`) nimmt sie zurück.
  Ziel, Ordner, DLC und Prüfen kommen immer aus den Dump-Einstellungen.
- **Dumps aus dem Disc-Bereich** listet nur die hier entstandenen Dumps (USB, M.2; intern `homebrew` und der
  eingestellte Dump-Ordner).

Nur für Sicherungen eigener Spiele. Schnittstelle: `GET`/`POST /api/v1/disc` ([API.md](API.md)).

## Spiele und Sicherungen löschen

Jede Spielkarte hat **Löschen**; der Reiter **Sicherungen** listet die Kopien und Konvertierungen der App (Ordner
`PS5-Sicherung/Spiele` intern und auf jedem Laufwerk, mit „unfertig“ und „mit Prüfsumme“), jede ebenfalls mit Löschen.

- **Installierte Spiele** (auch Fake-PKG): über die Deinstallation der Konsole wie im Menü „Löschen“, dazu Updates und
  Zusatzinhalte; die App wartet, bis das Spiel aus Bibliothek und SSD verschwunden ist.
- **Spiele von ShadowMountPlus:** Zuerst meldet ShadowMountPlus das Spiel ab (sonst würde es die Datei wieder einbinden), dann
  löscht die App Abbild bzw. Ordner und eine `.sha256` daneben.
- **Spiele von Kraken Mount:** über Kraken Mount (siehe dort).
- **Alte PS4Mount-Spiele** (noch nicht übergeben): Die App entfernt die alte Anmeldung (aushängen, abmelden); die
  Paketdateien bleiben liegen. Zum Weiterspielen stattdessen [an Kraken Mount übergeben](#alte-ps4mount-spiele-übergeben).
- **Sicherungen:** Datei bzw. Ordner und die Prüfsummen-Datei.

**Die Spielstände bleiben immer erhalten.** Ein Klick holt nur den Plan; das Fenster nennt Name, Art, Ort und Größe, erst
„Löschen“ darin löscht („Abbrechen“ hat den Fokus). Die Konsole löscht nur mit dem Kennwort zum Plan (einmal, zehn Minuten,
nur für genau dieses Ziel). Der Fortschritt zählt gelöschte Bytes (große Dateien werden in 512-MB-Schritten von hinten gekürzt)
bzw. bei installierten Spielen, wie weit die Konsole die Ordner geleert hat.

**Nicht gelöscht wird:** ein laufendes (auch pausiertes) Spiel; irgendetwas, solange ein anderer Vorgang der App läuft; ein
über eine Verknüpfung eingebundenes Spiel, das ShadowMountPlus nicht führt; alles außerhalb der Laufwerke und `/data`, ein
Laufwerk selbst und der Ordner der App. Verknüpfungen werden nie verfolgt. Protokoll: `game_delete_start`,
`game_delete_done`, `game_delete_failed`, bei installierten Spielen `pkg_uninstall_called`.

## Spielzeit

Der Reiter **Spielzeit** zeigt, wann gespielt wurde, wie lange und wie warm die Konsole dabei wurde.

- **Woher:** Die App sieht jede Sekunde nach, welches Spiel läuft und ob es vorn ist (Spielerkennung unter *System →
  Zusatzabfragen* muss an sein, sonst steht ein Hinweis da). Gezählt wird nur, solange das Spiel vorn ist. Das ist nicht die
  Spielzeit auf den Karten der Bibliothek: Die zählt die Konsole selbst, von Anfang an.
- **Sitzung:** vom Start bis zum Beenden, auch mit Pausen. Sie endet, wenn das Spiel 45 s nicht mehr da war, ein anderes
  startet oder die Konsole schlief; als Ende gilt der letzte Augenblick, in dem es vorn war. Sitzungen mit weniger als 30 s
  vorn werden nicht gespeichert.
- **Anzeige:** das laufende Spiel, Summen für *Heute*, *7* und *30 Tage* und *Insgesamt*, die letzten 14 Tage als Balken,
  *Meistgespielt* (mit Anteil und höchster Temperatur) und die letzten Sitzungen mit CPU- und SoC-Höchstwert und mittlerer
  Lüfterdrehzahl, ab 5 Minuten auch die Zeit über dem Ziel und die Lüftersprünge (Grundlage der Profilvorschläge, siehe
  Kühlung). Marken: **Notfallmodus**/**Warnung** (die Regelung kam in diesen Zustand) und **Ende geschätzt** (App oder
  Konsole endete während des Spiels; als Ende gilt der letzte Zwischenstand, alle 30 s).
- **Tage und Uhr:** Die Zuordnung zu Tagen folgt der Ortszeit des Browsers (über Mitternacht anteilig auf beide Tage), „jetzt“
  der Uhr der Konsole; weicht sie mehr als zehn Minuten vom Gerät ab, steht ein Hinweis da.
- **Dateien:** beendete Sitzungen in `/data/PS5-Cooling-Center/sessions.csv` (die letzten 3000), die laufende in
  `session-open.csv`. Wird die App während eines Spiels ersetzt, führt die neue die Sitzung fort, wenn das keine drei Minuten
  dauert; sonst schließt der nächste Start sie am letzten bekannten Zeitpunkt ab.
- **Als Tabelle speichern** legt `ps5-spielzeit.csv` ab (Semikolon, Ortszeit, für Excel und Calc). **Verlauf löschen** fragt
  zuerst; ein laufendes Spiel zählt weiter.

## Spielstände sichern und zurückspielen

Der Reiter **Spielstände** kopiert die Spielstände der Konsole auf einen USB-Stick, eine Platte oder die interne SSD,
spielt einzelne Titel zurück und überträgt Spielstände als ZIP auf eine andere Konsole. Spiele und Trophäen gehören
nicht dazu. **Apps** (YouTube und andere) stehen nicht in der Liste und werden nie gesichert, zurückgespielt, gelöscht oder
eingespielt (die Schnittstelle antwortet 403). Als App gilt, was die Konsole so beschreibt: bei PS5 `applicationCategoryType`
ungleich 0, bei PS4 eine `CATEGORY`, die nicht mit „g“ beginnt, und die System-Anwendungen `NPXS…`.

**Aufbau (seit 22.12.2026).** Die Seite beginnt mit vier Feldern: **Jetzt sichern**, **Zurückspielen**, **Automatisch
sichern** und **Andere Konsole**. Jedes öffnet seinen Teil; „Zur Übersicht“ führt zurück (Vollbild-App: Kreis-Taste). Darunter
zeigt „Zuletzt gesichert“ die drei neuesten Sicherungen mit allen ihren Spielen (Browser: „Alle N anzeigen“ öffnet
„Zurückspielen“); ein Druck auf eine Sicherung führt zum Zurückspielen aus ihr. Die Auftragskarte steht in jedem Teil.

**Was kopiert wird.** Die Dateien der Spielstände so, wie sie sind (verschlüsselt, unverändert): PS4 (`savedata`), PS5
(`savedata_prospero` mit der Sicherungsdatei der Konsole) und die Begleitdateien (Bild, Beschreibung). Dazu die
Spielstand-Datenbank der gewählten Benutzer (`savedata.db`, `game_setting.dat`) – nur aufbewahrt, nie zurückgespielt. Die Liste
steht je Benutzer (bis 16) getrennt nach PS5- und PS4-Spielen, mit Name, Größe und Datum; dazu, falls vorhanden, die
Spielstände des Emulators ProsperoEden (unten).

**Benutzer-ID (seit 31.12.2026).** Bei jedem Benutzer steht seine Benutzer-ID, der Name seines Ordners auf der Konsole:
`/user/home/<Benutzer-ID>/savedata_prospero` (PS5) und `…/savedata` (PS4). Die Vollbild-App zeigt sie in der Überschrift und in
genauer Schreibweise rechts bei den Einzelheiten. Auch „Zurückspielen“ nennt sie bei den Spielen jeder Sicherung und „Andere
Konsole“ bei der Auswahl des Benutzers für eine ZIP-Datei.

**Sichern** (Feld „Jetzt sichern“). Titel wählen (alle vorgewählt), Ziel wählen (vorgewählt ein Stick oder eine Platte, sonst die interne SSD) und
„Spielstände sichern“. Die Sicherung liegt in `PS5-Sicherung/Spielstände/<Datum_Uhrzeit>` (UTC im Namen, Ortszeit in der
Anzeige), mit denselben strengen Rechten wie auf der Konsole. Auf dem Ziel müssen 64 MB mehr frei bleiben, als sie braucht.
Sicherungen aus dem alten Ordner `PS5-Sicherung/Spielstaende` (bis Version 2.15) erscheinen weiter in der Liste; nach dem
ersten Zurückspielen daraus zieht die App sie in den neuen Ordner um (ohne Kopieren, auf demselben Laufwerk).

- **Geprüft wird jede Datei:** nach dem Schreiben zurückgelesen; die SHA-256 kommt in `manifest.json` und
  `pruefsummen.sha256` (am PC: `sha256sum -c pruefsummen.sha256`). Ein Fehler bricht ab und räumt auf; solange geschrieben
  wird, trägt der Ordner die Marke `.ps5cc-unfertig`. Eine Sicherung zählt nur, wenn sich beim Sichern keine Quelldatei geändert
  hat und kein Spiel gestartet wurde.
- **Läuft ein Spiel** (auch pausiert), wird weder gesichert noch zurückgespielt; „Prüfen“ geht trotzdem. Es läuft immer nur ein
  Vorgang, auch nicht neben Kopieren, Konvertieren oder Verschieben.
- **Prüfen** liest jede Datei einer Sicherung neu und vergleicht sie mit der Liste.
- Die Seite zeigt je Art die 100 neuesten Sicherungen (automatische, die Stände vor dem Zurückspielen, Einspielen oder Löschen und
  von Hand angelegte, zusammen höchstens 300; bis 06.12.2026: 40 insgesamt); unfertige werden gezählt, aber nicht gezeigt. Die App löscht keine Sicherung
  (außer älteren automatischen, wenn „Behalten je Spiel“ es verlangt, siehe unten): Das geht am PC, per FTP oder im
  Dateimanager.

**Zurückspielen** (Feld „Zurückspielen“; jede Sicherung zeigt alle ihre Spiele mit einem Kästchen davor). Die Spiele, die
zurückkommen sollen, anhaken und bei der Sicherung „Zurückspielen“ drücken (Vollbild-App: die X-Taste hakt an, X auf der
Sicherung öffnet „Ausgewählte zurückspielen“). Mehrere Spiele laufen nacheinander in einem Vorgang („Spiel 2 von 3“); für
jedes gelten die Schritte unten. Geht eins schief oder wird abgebrochen, hört der Vorgang dort auf: die schon fertigen bleiben
zurückgespielt, die übrigen unverändert, und die Meldung nennt, wie viele es waren.

1. Die Sicherung wird ganz geprüft; ist eine Datei des Titels beschädigt, wird nichts geändert.
2. Der jetzige Stand wird als eigene Sicherung abgelegt (`…_vor-Zurueckspielen_<Titel-ID>`), die sich ebenso zurückspielen lässt.
3. Platzprüfung auf der Konsole (Größe plus 64 MB); Reste eines abgebrochenen Zurückspielens (`.ps5cc-neu`) werden entfernt.
4. **Alle** neuen Dateien werden neben die alten geschrieben (`.ps5cc-neu`) und geprüft – bis hier ist nichts ersetzt.
5. Unmittelbar davor sieht die App noch einmal nach, ob ein Spiel gestartet wurde.
6. Die neuen Dateien werden in einem Zug umbenannt (Modus und Besitzer der alten); ab hier verschwindet „Abbrechen“.
7. Zum Schluss wird alles gelesen und mit der Sicherung verglichen.

Dateien dieses Titels, die es in der Sicherung nicht gab, werden entfernt, sofern der Stand davor gesichert wurde (dort liegen
sie dann); andere Titel bleiben unberührt. Die Datenbank wird nie zurückgespielt, ihre Einträge folgen aber seit 18.12.2026 den
Dateien: Ein Spielstand, den das Zurückspielen so entfernt hat, verliert seinen Eintrag, und fehlt der Eintrag eines Spielstands,
der jetzt wieder da ist (er wurde mit „Löschen“ oder an der Konsole gelöscht), übernimmt die App ihn aus der Kopie der Datenbank
in der Sicherung. Vorhandene Einträge bleiben, wie sie sind. **Nur zur selben Konsole:**
Spielstände sind an ihre Konsole gebunden; eine fremde Sicherung trägt die Marke *andere Konsole* und lässt sich nur prüfen.

**Löschen** je Titel: Das Fenster nennt den Titel und das Laufwerk, auf das vorher gesichert wird („Stand vor dem Löschen“;
ohne Laufwerk wird ohne Sicherung gelöscht, ein Hinweis sagt es). Dann werden die Spielstand-Ordner dieses Titels für diesen
Benutzer entfernt und seit 18.12.2026 auch seine Einträge in der Spielstand-Datenbank der Konsole (`savedata.db`). Blieben
sie stehen, meldete die Konsole beim nächsten Start des Spiels, die Daten seien wegen einer Beschädigung entfernt worden. Vorher
kommt eine Kopie der Datenbank in den „Stand vor dem Löschen“, damit dessen Zurückspielen die Einträge wieder anlegt. Nur ohne
laufendes Spiel.

**Regeln für die Spielstand-Datenbank (seit 19.12.2026, `db_rows_change` in `src/savebackup.c`):** Vor jeder Änderung prüft die
App die Datenbank; meldet die Prüfung einen Fehler, ändert die App nichts und sagt es. Nach der Änderung prüft sie noch einmal.
Nur ein gemeldeter Fehler führt zum Zurücksetzen aus der Kopie. Konnte die Prüfung nicht laufen, weil die Konsole die Datenbank
gerade hält, bleibt die Änderung stehen und die Kopie liegen (`/data/PS5-Cooling-Center/savexport/db-backup`): Ein Zurücksetzen
würde überschreiben, was die Konsole inzwischen geschrieben hat. Löscht jemand Spielstände im **Dateimanager**
(`/user/home/<Benutzer>/savedata[_prospero]/<Titel>/…`), nimmt die App die Einträge der Spielstände, deren Datei danach fehlt,
ebenfalls aus der Datenbank; umbenennen und verschieben ändern nichts daran. Beim **Zurückspielen** bekommt ein Eintrag, der
schon da ist, die Werte aus der Sicherung, wenn sein Spielstand aus dieser Sicherung zurückkam (Größe, Zeit, Marke „beschädigt“).
Enthält die Sicherung keine Kopie der Datenbank und fehlt ein Eintrag, steht das als Hinweis am Auftrag.

### Automatisch sichern

Eingeschaltet (Karte **Automatisch sichern**, ab Werk aus) sichert die App die Spielstände eines Spiels von selbst, sobald es
beendet ist. Ein Wächter sieht alle 4 s nach, welches Spiel läuft (Apps zählen nicht), und merkt sich beim Start den Stand
seiner Spielstände (Name, Größe und Zeit jeder Datei, je Benutzer; gelesen wird nichts). Ist es beendet und läuft 20 s lang
kein Spiel, vergleicht die App erneut: Für jeden Benutzer, dessen Spielstände dieses Titels sich geändert haben, startet dieselbe
Sicherung wie „Spielstände sichern“ (Ordner `<Zeit>_auto_<Titel-ID>`; seit 19.12.2026 mit einer Kopie der Spielstand-Datenbank,
damit ein Zurückspielen nach „Löschen“ die Einträge wieder anlegt. Lässt sich die Datenbank in dem Moment nicht lesen, entsteht
die Sicherung ohne sie, und das Protokoll sagt es). Sie trägt die Marke
*automatisch* und lässt sich genauso prüfen und zurückspielen. Hat sich nichts geändert, sagt die Karte es.

- **Ziel:** eines der Laufwerke der Liste, auch die interne SSD. Fehlt es beim Spielende, wird nichts gesichert; der
  Verlauf und die Karte sagen es.
- **Läuft ein anderer Vorgang** (Kopieren, Konvertieren, ein Auswurf, ein anderer Spielstand-Vorgang), wartet die Sicherung und
  versucht es alle 30 s wieder, höchstens zehn Minuten lang; bis zu acht Spiele können warten. Gesichert wird nur, solange kein
  Spiel läuft. Ein USB-Ziel, das gerade ausgeworfen wird oder sich danach neu anmeldet, zählt ebenso als „später“.
- **Startet während der Sicherung ein Spiel**, bricht sie ab und stellt sich wieder in die Warteschlange; sie läuft nach dem Ende
  dieses Spiels (Karte: „Währenddessen wurde ein Spiel gestartet; die Sicherung folgt nach dessen Ende.“).
- **Behalten je Spiel** (0 bis 100, ab Werk 10; 0 = alle): Nach einer erfolgreichen automatischen Sicherung löscht die App auf
  demselben Laufwerk die ältesten vollständigen automatischen Sicherungen dieses Spiels, bis nur noch so viele da sind. Von Hand
  angelegte Sicherungen und die Stände vor dem Zurückspielen oder Löschen bleiben immer. Es zählen nur automatische Sicherungen
  dieser Konsole (Modell und Seriennummer im Manifest) und derselben Benutzer; die einer anderen Konsole oder eines anderen Kontos
  auf demselben Laufwerk bleiben unberührt. Die Liste zeigt je Art bis zu 100 Sicherungen (weder automatische noch die
  Stände vor einer Änderung verdrängen von Hand angelegte). Senkt man den Wert, löscht die App nichts sofort; beide Oberflächen nennen vorher, wie viele ältere
  automatische Sicherungen bei der nächsten Sicherung welches Spiels wegfallen (Browser: Text der Karte; Vollbild-App: Auswahl
  „Je Spiel“ und der Text daneben). Gezählt wird wie beim Löschen: nur Sicherungen dieser Konsole auf dem Ziel, die genau dieses
  Spiel enthalten; die neue Sicherung zählt mit.
- Ein Spiel, das schon lief, als die App startete oder die Sicherung eingeschaltet wurde, wird an seinem Ende auf jeden Fall
  gesichert (es gibt keinen Stand zum Vergleichen).
- Die wartenden Spiele stehen in `/data/PS5-Cooling-Center/saves-auto-pending.json`: Wird die App in den 20 s nach dem
  Spielende neu gestartet (eine neue ELF, ein Absturz), holt sie die Sicherung nach; jedes Spiel wartet dann noch einmal 20 s.
- Einstellung in `/data/PS5-Cooling-Center/saves-auto.json`; Schnittstelle `GET/POST /api/v1/saves/auto` (siehe `docs/API.md`).
- **Vollbild-App:** Feld „Automatisch sichern“ der Übersicht; die X-Taste öffnet das Menü mit An/Aus, Ziel und
  „Je Spiel“.

### ProsperoEden-Spielstände

Ist der Emulator ProsperoEden (`PPSA99008`, auch unter `PPSA99016`) auf der Konsole und hat er seinen Spielstand-Ordner
(`/data/prosperoeden/user/nand/user/save/0000000000000000`) angelegt, erscheint er als eigener Eintrag „ProsperoEden“ mit der
Gruppe „ProsperoEden-Spiele“. Sichern, Prüfen, Zurückspielen und das automatische Sichern gehen wie bei den anderen
Spielen; zurückgespielte Dateien bekommen die Rechte, die der Emulator braucht. Es sind gewöhnliche Dateien: **Löschen, „Für andere
Konsole auslesen“ und Einspielen** gibt es dafür nicht (die Schnittstelle antwortet 403) – das geht im Dateimanager.

### Auf eine andere Konsole übertragen (Feld „Andere Konsole“)

**Für andere Konsole auslesen** (im Feld „Andere Konsole“: die Titel anhaken, dann den Knopf darunter; Vollbild-App: X hakt
an, „Mehr → Ausgewählte auslesen“; bis 21.12.2026 „Als ZIP“ bei jedem Titel) liest alle Spielstände jedes gewählten Titels
aus, mehrere nacheinander in einem Vorgang, eine ZIP-Datei je Spielstand (`<Titel-ID>_<Spielstand>_<Zeit>.zip` in
`/data/PS5-Cooling-Center/savexport`). Die Konsole hängt dafür eine **Kopie** des Abbilds ein und liest es mit eigenen Mitteln im Klartext; die App entschlüsselt nichts selbst, das Original wird nie eingehängt.
Die ZIP-Datei (gespeichert, nicht komprimiert) enthält die Dateien, das echte `sce_sys/param.sfo` und bei PS5 `chives.json`
(Größe und Aufbau des Abbilds, Besitzer und Rechte jeder Datei). Darunter listet „Bereit zum Herunterladen“ die
Dateien (die neuesten 60) zum Herunterladen und Löschen. Das ist keine Sicherung für diese Konsole; dafür gibt es „Jetzt
sichern“.

- Die ZIP-Datei ist **nicht verschlüsselt**. `ACCOUNT_ID` steht darin als Null; die übrigen Besitzerangaben (`PARAMS`) bleiben,
  weil das Einspielen sie braucht – nur weitergeben, wem man das zutraut.
- Nur ohne laufendes Spiel; frei sein müssen etwa die doppelte Größe des Spielstands plus 64 MB; höchstens 5000 Dateien und
  Ordner, keine Datei ab 4 GiB, höchstens 16 Spielstände je Titel.

**Spielstand einspielen** (auf der anderen Konsole): ZIP-Datei(en) wählen (von dieser App oder von Garlic SaveMgr, bei PS5 mit
`chives.json`). Jede enthält genau einen Spielstand: Eine ZIP-Datei von Garlic SaveMgr mit mehreren Spielständen oder mit der
Datei `chives.dat` nimmt die App nicht und nennt den Grund. Sie gehen nach `/data/PS5-Cooling-Center/savexport/import`; die App
zeigt Titel, Dateien und Größe, **ohne etwas zu ändern**. Dann den Benutzer wählen:

1. Vorhandene Spielstände dieses Titels werden als „Stand vor dem Einspielen“ auf ein Laufwerk gesichert (ohne Laufwerk kein
   Einspielen).
2. Die Konsole legt mit ihrem eigenen Formatierer ein **neues Abbild** an (Größe und Aufbau aus `chives.json`); die App
   schreibt die Dateien hinein und trägt im `param.sfo` Konto (`ACCOUNT_ID`) und Benutzer-Kennung dieser Konsole ein.
3. Das Abbild wird erneut eingehängt und **jede Datei zurückgelesen** und verglichen.
4. Erst dann ändert sich etwas: Das Abbild kommt nach
   `/user/home/<Benutzer>/savedata_prospero/<Titel>/sdimg_<Spielstand>` (ein vorhandenes bleibt bis zum Ende als
   `.ps5cc-alt`), das Bild in `savedata_prospero_meta`, und der Eintrag in der `savedata.db` wird angelegt, nachdem die
   Datenbank nach `/data/PS5-Cooling-Center/savexport/db-backup` kopiert wurde (je Benutzer bleiben die 10 neuesten Kopien).
   Scheitert etwas, geht alles auf den Stand davor zurück.

- **Mehrere ZIP-Dateien** müssen zum selben Titel gehören und verschiedene Spielstände enthalten; der Stand davor wird einmal
  für das ganze Spiel gesichert.
- **Unterbrochenes Einspielen:** Ab der ersten Umbenennung führt die App `savexport/import.journal`. Nach Stromausfall oder
  Absturz führt der nächste Start das Einspielen zu Ende oder nimmt es zurück.
- **Neueres Abbildformat:** Ein PS5-Spielstand mit `fs_ext` ungleich 0 wird als klassisches Abbild aus seinen Datenblöcken
  angelegt; ob das Spiel ihn annimmt, zeigt erst ein Start. Nicht unterstützt: andere neuere Abbildformate und ZIP-Dateien
  ohne `chives.json` (PS5) oder mit mehreren Spielständen; gepackte Einträge über 64 MB lehnt die App vorher ab.
- **Zu kleines Abbild:** Passen die Dateien nicht in ein Abbild der ursprünglichen Größe, legt die App es einmal größer an
  (Platz der Dateien, ein Viertel mehr und 16 Blöcke) und trägt die neue Größe in der
  Spielstand-Datenbank und bei PS5-Spielständen in der `param.sfo` ein. Der Auftrag nennt beide Blockzahlen.
- **PS4-Spielstände** (`CUSA…`, Ordner `savedata`): Der versiegelte Schlüssel liegt in `<Spielstand>.bin` neben dem Abbild
  (ohne ihn kein Auslesen); die ZIP-Datei hat kein `chives.json`. Beim Einspielen berechnet die App die Größe selbst, und die
  Konsole legt das Abbild mit einem **neuen, für sie versiegelten Schlüssel** an.
- **`PARAMS`** (Benutzer-Kennung und ein 32-Byte-Wert, gleich in allen Spielständen eines Benutzers) muss stimmen. Die App
  übernimmt ihn aus einem vorhandenen Spielstand desselben Benutzers an dieser Konsole (über eine eingehängte **Kopie**;
  bevorzugt gleicher Titel). Gibt es keinen, wird trotzdem eingespielt, und der Auftrag warnt, dass das Spiel ihn vielleicht
  nicht annimmt.
- **Vollbild-App:** Im Teil „Andere Konsole“ öffnet die X-Taste auf einem Spiel das Menü; „Auslesen auf …“ schreibt die
  Dateien nach `PS5-Sicherung/Spielstand-ZIP` des gewählten Laufwerks; an der anderen Konsole listet dort „ZIP-DATEIEN ZUM
  EINSPIELEN“ diesen Ordner, die X-Taste
  prüft eine Datei, danach „Für <Benutzer> einspielen“ (bzw. „… alle N Spielstände einspielen“). Dateinamen nur aus
  Buchstaben, Ziffern, `_`, `-` und `.`.

Während ein eingehängter Spielstand gelesen oder geschrieben wird, regelt der Lüfter weiter.

## Pakete finden und aufteilen

Der Reiter **Pakete** zeigt die Spiel-Pakete (`.pkg`) auf USB-Laufwerken, Platten, einer Disc und im Konsolenspeicher, teilt
große auf und [installiert](#pakete-installieren) sie (nach dem Vorbild des PS5 PKG Managers von itsPLK, siehe
[Credits](../README.de.md#credits-und-danksagung)).

- **Wo gesucht wird:** auf jedem Laufwerk unter `/mnt` im Hauptordner (nur die Dateien direkt darin) und im Ordner `pkg`/`PKG`
  bis drei Ebenen tief; im Konsolenspeicher nur in `/data/pkg`. Verknüpfungen werden nicht verfolgt, Dateien unter 4 KB zählen
  nicht, höchstens 512 Pakete je Suche.
- **Was gelesen wird:** nur einige Kilobyte des Kopfes: Titel-ID, Name, Version, Content-ID, Art (Spiel, Update,
  Zusatzinhalt), PS4/PS5, Bild und bei PS5 das **SDK-Ziel** („SDK 5.xx“, nur wenn eindeutig lesbar). Ein Rückportier-Patch
  (Kopf `LIH`) und Pakete mit Patch-Inhaltsmarke gelten als Update. Es wird nichts geschrieben; Kaputtes wird übersprungen
  (`failed`). Unveränderte Pakete (Pfad, Größe, Zeit) werden bei „Neu suchen“ nicht erneut gelesen.
- **Geteilte Pakete** erscheinen als ein Eintrag („geteilt, vollständig“ oder „Teile: 2 von 3“); Teile dürfen auf anderen
  Laufwerken oder Discs liegen.
- **Aufteilen …** (ab 128 MB): Ziel und Teilgröße wählen – **FAT32-Stick** (4095 MB), **Blu-ray 25 GB** (23 GB), **Blu-ray
  50 GB** (46 GB) oder eigene Größe (ab 64 MB, höchstens 256 Teile). Die Teile heißen `<Name>.pkg.part1`, `.part2` … im Ordner
  `pkg` des Ziels: je ein 4096 Byte großer Kopf (Paket, Teilnummer, Lage, Titel, Content-ID, Version, im ersten Teil das Bild)
  und dahinter ein Stück des Pakets, wie es ist – dasselbe Format liest der PS5 PKG Manager.
- **Absicherung:** Das Paket wird nur gelesen. Jeder Teil entsteht als `….ps5cc-teil`, wird zurückgelesen (SHA-256 des
  Stücks) und bekommt seinen Namen erst, wenn **alle** Teile gut sind. Fehler, gezogener Stecker oder „Abbrechen“ entfernen das
  Geschriebene; vorhandene Teile gleichen Namens werden nicht überschrieben. Ein Vorgang zugleich, Ruhemodus währenddessen
  verhindert; die SHA-256 des Pakets steht in der Meldung am Ende.

## Pakete installieren

**„Installieren“** an einer Paketkarte startet sofort die Installation der Konsole selbst (Systembibliothek AppInstUtil, wie
im Menü); die App stellt das Paket nur bereit und zeigt den Fortschritt. Der Knopf fehlt bei unvollständig geteilten Paketen und
solange auf der Seite ein Vorgang läuft. Lehnt die Konsole ab, klappt unter der Karte ein **Plan** auf: Name, Art, Version,
PS4/PS5, Größe (bei geteilten Paketen samt Zahl der Teile), freier Platz und eine schon installierte Version; Rot verhindert,
Gelb warnt, „Jetzt installieren“ geht nur ohne Rot.

**Was verhindert:**

- *schon da:* ein Spiel, das die Konsole kennt (die App überschreibt nichts; zum Neuinstallieren erst an der Konsole löschen);
  ein Update ohne Spiel oder mit gleicher oder neuerer installierter Version; ein vorhandener Zusatzinhalt. Lässt sich die Liste
  der Konsole nicht lesen, wird ein **Spiel** aus Vorsicht nicht installiert (Update und Zusatzinhalt mit Warnung schon).
- *es läuft etwas:* das Spiel selbst (Zusatzinhalte gehen trotzdem) oder ein anderer Vorgang der App, der die Laufwerke braucht.
- *das Paket stimmt nicht:* seit der Suche verändert, ein Link, unbekannte Plattform oder Kennung; bei geteilten Paketen
  falsch beschriftete, fehlende, doppelte, komprimierte oder nicht lückenlos passende Teile (geprüft wird das Paket in den
  Teilen, nicht der Kopf).
- *die `param.sfo` eines PS4-Spiels oder -Updates ist fehlerhaft* (seit 22.12.2026, `src/sfosafe.h`): Sie fehlt, ist beschädigt, oder Titel-ID, Inhalts-ID, Version oder ein
  `SERVICE_ID_ADDCONT_ADD_n` haben nicht die vorgeschriebene Form (Titel- und Inhalts-ID müssen auch zum Kopf des Pakets passen). So ein Paket kann die Konsole bei der
  Installation ausschalten; Kraken Mount ab 0.6.1 lehnt es ebenso ab. Beurteilt wird der Eintrag mit der festen Kennung `0x1000`. Zusatzinhalte (Inhaltstyp `0x1B`, `0x1C`, `0x21`) und PS5-Pakete betrifft das nicht. Dump Forge ab 0.7.1 leert ein fehlerhaftes `SERVICE_ID_ADDCONT_ADD_n`, wenn es das Paket neu baut.
- *Warnungen:* wenig oder unbekannter Platz (die Konsole verlangt die Paketgröße, ein Fünftel davon zusätzlich und 2 GB mehr; sonst Fehler `0x80B21104`), unbekannte Versionen.

**Wie das Paket zur Konsole kommt.** Die App öffnet für diese eine Installation einen Server nur auf der Konsole selbst
(`127.0.0.1:18851`), der genau diese Datei unter einem einmaligen Namen liefert (Bereichsanfragen, bis 16 zugleich; geteilte
Pakete als eine Datei, ohne Zusammensetzen). Von dieser Adresse liest die Konsole nur, wenn sie mit einem Netzwerk verbunden ist
(LAN oder WLAN, kein Internet nötig). **Ohne Netzwerkverbindung** (seit 30.11.2026, wie ps5-pkg-manager 1.4.1) bekommt der
Installer bei einem Paket, das eine ganze Datei auf einem Laufwerk ist, ihren Pfad: Die Konsole liest sie selbst, zeigt den Fortschritt
nur in ihren Benachrichtigungen, und abbrechen lässt es sich in der App nicht (Karte und Warteschlange bieten es nicht an).
Bestätigt („installiert“) ist es nur, wenn die Konsole selbst das Ende meldet („completed“, oder „playable“ mit ihrer eigenen Zählung am
Ziel). Die Liste der Konsole allein bestätigt nichts, ein neuer Titel steht dort lange vor dem Ende: Nennt die Konsole „playable“ ohne
Zahlen, führt sie die Aufgabe nicht mehr, lässt sie sich nicht fragen (kein Hilfsprogramm, fünf Antworten ohne Zustand) oder läuft die
Frist ab (30 Minuten plus eine Minute je GB), endet der Auftrag als „fertig, nicht bestätigt“ mit einem Hinweis, der sagt, was gilt und
dass das Laufwerk erst nach der Benachrichtigung der PS5 entfernt werden soll (01.12.2026). Führt die Konsole die Aufgabe eine Minute nach
dem Aufruf nicht mehr und steht nichts in ihrer Liste, ist es ein Fehler. Geteilte Pakete und Pakete aus dem Browser brauchen weiter ein Netzwerk; sonst meldet die Konsole `0x80B21121`.

**Das Hilfsprogramm.** Den Aufruf in die Systembibliothek macht ein kleines eingebautes Programm (`ps5cc-inst.elf`, über den
Payload-Lader, Port 9021, verbunden über `127.0.0.1:18853` mit einem Kennwort je Start). Hängt oder stirbt es, bleibt die App
unberührt; die Installation gehört nach dem Aufruf der Konsole. Antwortet das Hilfsprogramm 40 s nicht, übernimmt ein neues die
Fortschrittsfragen (bis zu sechsmal). Ist keines mehr zu bekommen, liefert die App das Paket trotzdem fertig aus. Seine Zeilen
stehen in `/data/PS5-Cooling-Center/pkginst-helper.log`.

**Fortschritt und Ende.** Die Karte „Paket wird installiert“ steht oben (auch nach Neuladen): Phase, Prozent, Bytes, Zustand
der Konsole (läuft, spielbar, abgeschlossen …), Versuch, Dauer, Restzeit. Danach prüft die App bis zu 90 s die Datenbank der
Konsole. Fünf Ausgänge: **„Paket installiert“** (grün, in der Liste gefunden), **„Von der Konsole als fertig gemeldet“** (gelb,
nicht in der Liste), **„Paket geliefert, Ergebnis nicht bestätigt“** (gelb, kein Hilfsprogramm mehr), **„Fertig, nicht bestätigt“**
(gelb, nur ohne Netzwerkverbindung: in der Liste, aber die Konsole hat das Ende nicht selbst gemeldet; der Hinweis nennt den Grund) und
**„Installieren fehlgeschlagen“**. In der Warteschlange steht bei einem unbestätigten Ende der Hinweis des Auftrags am Eintrag. Nach einem Neustart der App steht „Installieren unterbrochen“; Näheres in der Download-Liste der Konsole.

- **Fehler:** Vorübergehende Codes (`0x80B2116F`, `0x80B2100D`, `0x80B2100E`) versucht die App bis zu dreimal neu (nach 2 und
  5 s). Andere stehen im Klartext mit Code (zum Beispiel `0x80A30002`: zu wenig Speicher). Drei Minuten ohne Fortschritt geben
  einen Hinweis, zwanzig Minuten beenden mit Fehler; ebenso eine veränderte Paketdatei oder ein abgezogenes Laufwerk.
- **Abbrechen** beendet Hilfsprogramm und Server. Was die Konsole schon angelegt hat, kann liegen bleiben; für ein großes Spiel
  reserviert sie gleich den ganzen Platz – freigeben in der Download-Liste der Konsole mit „Löschen“.
- **Was die App nie tut:** löschen, deinstallieren, überschreiben, ein Spiel starten oder das Paket verändern.
- **Protokoll:** `pkg_install_start`, `pkg_install_called`, `pkg_install_status`, `pkg_install_retry`,
  `pkg_install_helper_lost`/`_restarted`, `pkg_stream_*`, am Ende `pkg_install_done`, `pkg_install_unverified` oder
  `pkg_install_failed` mit `pkg_install_detail`.

### Pakete in der Warteschlange installieren

- **„In die Warteschlange“** an jeder Paketkarte; **„Alle … Pakete dieses Titels in die Warteschlange“** legt Spiel, Updates
  (ältere zuerst) und Zusatzinhalte in der richtigen Reihenfolge hinein (Vollbild-App: Dreieck-Taste). Die Karte **Warteschlange** zeigt je Paket den Zustand.
- Nichts läuft von allein: **„Starten“** setzt sie in Gang. Geprüft wird, wenn ein Paket dran ist (dieselben Regeln); was die
  Konsole ablehnt, wird **übersprungen**, mit Grund.
- **Ein Fehler hält an:** „Weiter“ macht beim nächsten Paket weiter, „Wiederholen“ versucht das fehlgeschlagene noch einmal.
  „Nach diesem Paket anhalten“, „Abbrechen“, „Entfernen“, „Erledigte entfernen“, „Alle entfernen“.
- Höchstens 64 Pakete, nur im Arbeitsspeicher (nach einem Neustart der App leer).

### Pakete direkt vom PC installieren

Die Karte **„Vom PC installieren“** installiert eine `.pkg` vom Rechner, an dem der Browser läuft, ohne sie vorher auf die
Konsole zu kopieren: Datei wählen oder auf die Karte ziehen, Plan lesen, „Jetzt installieren“.

- Die Seite schickt die Datei in 1-MB-Stücken, *während* die Konsole installiert; die App hält einen Ring von 64 Stücken im
  Speicher (das erste bleibt immer) und liefert, was die Konsole gerade anfordert. Es wird nichts auf der Konsole gespeichert.
- Geteilte Pakete gehen auf diesem Weg nicht. Die Seite muss offen bleiben (auch im Hintergrund-Tab); meldet sich der Browser
  40 s nicht oder fehlt ein gebrauchtes Stück zwei Minuten lang, bricht die Konsole mit einem Satz ab.
- Ein Vorgang zugleich; eine verwaiste Übertragung endet nach drei Minuten, ein offener Plan nach einer halben Stunde. Die
  Konsole braucht wie bei jeder Installation eine Netzwerkverbindung.

## Dateien: der Dateimanager

Die Seite **Dateimanager** zeigt oben die Orte (Interne SSD `/data`, jedes angeschlossene Laufwerk, NTFS-Laufwerke, „Ganzes
System“), darunter den Pfad zum Anklicken und die Liste (Ordner zuerst, mit Größe und Datum). USB-Laufwerke heißen wie auf der
Konsole: `usb0`, `usb1` …

Im Browser der Konsole wirkt die Kreis-Taste wie „↑ Hoch“: eine Ebene nach oben, bis man am Anfang des Orts ist (zum Beispiel
`/data`, usb0 oder ntfs0); der verlassene Ordner hat dann den Fokus. Der nächste Druck fragt, ob der Browser geschlossen werden soll.

- **Ansehen und Herunterladen gehen überall.** „Ansehen“ zeigt Bilder (PNG, JPG, GIF, WebP, BMP, ICO) und den Anfang von
  Textdateien (bis 256 KB) mit strenger Sicherheitskopfzeile; Gerätedateien werden nicht ausgeliefert. **Bearbeiten** öffnet
  Textdateien bis 64 KB im Editor (`POST /api/v1/files/write`).
- **Ändern geht überall**, auch in `/user` und im Ordner der App: **Neuer Ordner**, **Hochladen** (mehrere Dateien, am PC auch
  per Ziehen), **Ordner hochladen** (vorhandene Dateien werden übersprungen, nie überschrieben), **Umbenennen**, **Kopieren**,
  **Ausschneiden**, **Löschen**. Im Browser der PS5 fehlen die beiden Hochladen-Knöpfe und jede andere Dateiauswahl: Er kann keine Dateien
  auswählen und meldet dabei CE-116960-3. Speichern kann er auch nichts: Export- und Herunterladen-Knöpfe fehlen dort auf
  allen Seiten. Schreibgeschützte Bereiche der Konsole (`/system` u. a.) lehnen selbst ab.
- **Berechtigungen** (Menü **⋯**, Vollbild-App: Aktionsmenü): die Zugriffsrechte einer Datei oder eines Ordners, als Häkchen
  (Besitzer, Gruppe, Andere × Lesen, Schreiben, Ausführen), als Zahl oder mit 777/755/644; bei Ordnern auf Wunsch auch für alles
  darin (`POST /api/v1/files/chmod`). Hilft, wenn sich ein Ordner sonst nicht ersetzen lässt („Zugriff verweigert“, auch über FTP).
  **Vorsicht:** Falsche Rechte können Apps, Spiele oder Spielstände unbrauchbar machen.
  **Rückgängig:** Die App merkt sich die alten Rechte der letzten Änderung (bis 50.000 Einträge, bis zur nächsten Änderung, auch
  über einen Neustart der App hinweg: `/data/PS5-Cooling-Center/files-chmod-undo.bin`); direkt danach und beim nächsten Öffnen für denselben Eintrag steht „Rückgängig: zurück auf …“ da
  (Vollbild-App: oben im Menü; `GET`/`POST /api/v1/files/chmod/undo`). Ordner behalten das Recht zum Öffnen, wo Lesen erlaubt ist. Nicht änderbar: „/“ selbst, `/dev`, `/proc`, Verknüpfungen, NTFS.
- **Warteschlange beim Hochladen** (nur Browser): Jede Auswahl ist ein Eintrag (beim Ziehen jeder Ordner für sich, lose Dateien
  zusammen) mit Ziel, Dateizahl und Größe. Die Einträge laufen nacheinander, auch wenn man inzwischen den Ordner wechselt und
  weitere dazulegt; oben Gesamtfortschritt, Tempo und Restzeit. **Entfernen** (wartende Einträge, löscht nichts), **Abbrechen**
  (der laufende; fertige Dateien bleiben, die angefangene wird nicht gespeichert), **Alle abbrechen**. Ein gescheiterter Eintrag
  hält die übrigen nicht auf. Die Seite muss offen bleiben; solange etwas hochlädt, fragt der Browser vor dem Schließen.
- **Laufwerk beim Hochladen abgezogen** (seit 05.12.2026): Die alte Datei bleibt ganz (geschrieben wird in `<Name>.ps5cc-hochladen` daneben,
  erst am Ende umbenannt). Die Teil-Datei kann die Konsole dann nicht löschen; die App merkt sie sich (Protokoll `files_upload_part_left`)
  und entfernt sie, sobald das Laufwerk wieder da ist und der Dateimanager seine Orte abfragt oder einen Ordner listet
  (`files_upload_leftover`): nur genau diese Datei, nicht größer als das Geschriebene, nie während eines Auswerfens oder eines Hochladens.
- **Datei ab 4 GiB kurz nach einem Auswerfen** (seit 05.12.2026): Ob ein USB-Laufwerk FAT32 ist, liest die App aus dessen erstem Sektor,
  und rund um ein Auswerfen (bis etwa eine Minute) liest sie kein Laufwerk. Für ein Laufwerk, das sie in dieser Zeit noch nicht kennt, wartet
  das Hochladen einer Datei ab 4 GiB (die Seite fragt alle 3 s nach), statt sie durchzulassen und an der Grenze abzubrechen; Kopieren,
  Verschieben, Konvertieren, Entpacken, Dumpen und „Original danach“ lehnen den Start so lange mit „in einer Minute noch einmal“ ab.
- **Systembereich** (seit 11.12.2026, Wunsch des Users „wirklich alles“): Auch `/`, `/mnt`, die Ordner direkt darunter und
  eingehängte Laufwerke als Ganzes (`/user`, `/data`, `/mnt/usb0` …) lassen sich ändern. Überall außer `/data`, USB, M.2 und
  NTFS steht dann der **Warnhinweis** „Systembereich der Konsole“ über der Liste (Vollbild-App: Hinweiskarte rechts) und als
  Zusatzzeile in der Rückfrage beim Löschen (`system` in `files/list`).
- **Freier Platz im Systembereich** (seit 20.12.2026, nach der Frage eines Users „nur 804 KB frei im ganzen System“): `statvfs`
  nennt dort den Platz des Stücks, auf dem der Ordner liegt; `/` selbst liegt auf einem kleinen, fast vollen Bereich (an der Slim
  rund 760 KB frei). Der Ort `/` heißt deshalb **„Systembereich“** (vorher „Ganzes System“, Wunsch des Users), die Orte-Abfrage
  fragt ihn nicht mehr nach freiem Platz (`free_bytes` −1, keine Zahl neben dem Ort), und in einem Ordner des Systembereichs steht
  gar kein freier Platz (Wunsch des Users; Browser: rechts über der Liste nichts, Vollbild-App: keine Zeile „Frei“).
- **Gesperrt** („Nur ansehen“): `/` selbst (umbenennen, löschen), `/dev`, `/proc` und alles auf Gerätedateisystemen;
  Verknüpfungen (nie verfolgt, liegt eine auf dem Weg, ist der ganze Pfad gesperrt); der Ordner eines nicht eingesteckten USB-
  oder M.2-Laufwerks (was dort landet, füllt die Systempartition). Kopieren und Löschen gehen nie auf ein anderes Laufwerk über:
  Ein als Ganzes gelöschtes Laufwerk wird geleert, sein Ordner bleibt.

> **Vorsicht:** Unter `/system_data` und `/user` liegen Datenbanken und Einstellungen der Konsole. Wer dort das Falsche löscht
> oder verschiebt, riskiert eine Konsole, die nicht mehr startet.

**Bilder.** Im Fenster von „Ansehen“ lassen sich Bilder vergrößern (bis 800 %), verschieben und in Vierteln drehen: **−**, **+**,
**Einpassen** und **↻ Drehen**, am PC auch mit dem Mausrad und durch Ziehen. Die Vollbild-App zeigt PNG- und JPEG-Bilder bis 16 MB und
16 Megapixel (die übrigen zeigt der Browser; `GET /api/v1/files/view`): R2-Taste größer, L2-Taste kleiner, Steuerkreuz oder linker
Stick verschieben, Dreieck-Taste dreht, Quadrat-Taste passt ein, Kreis-Taste schließt.

**Neue Textdatei** (neben „Neuer Ordner“; Vollbild-App: Dreieck-Taste → „Neue Textdatei“) legt eine leere Datei an
(`POST /api/v1/files/newfile`, nie über eine vorhandene) und öffnet sie gleich im Editor. Auf NTFS-Laufwerken geht das nicht.

**Lesezeichen.** Oft gebrauchte Ordner lassen sich bei den Orten anheften: **Anheften** rechts neben dem Pfad oder Menü **⋯** eines
Ordners → **Als Lesezeichen anheften** (Vollbild-App: Dreieck-Taste → „Ordner bei den Orten anheften“ oder das Menü des Ordners). Sie
stehen mit ★ hinter den Laufwerken, bis 32, Namen bis 40 Zeichen (`POST /api/v1/files/bookmark`, gespeichert in
`/data/PS5-Cooling-Center/files-bookmarks.json`; Browser und Vollbild-App teilen sie). Im angehefteten Ordner stehen **Umbenennen**
und **Lösen** daneben (Vollbild-App: Quadrat-Taste auf dem Lesezeichen). Lösen nimmt nur das Lesezeichen weg, nie den Ordner, und
fragt deshalb nicht. Ein Lesezeichen auf ein abgezogenes Laufwerk bleibt stehen und zeigt beim Öffnen, dass der Ordner fehlt.

**Pfad eingeben.** **✎ Pfad eingeben** rechts neben dem Pfad öffnet ein Feld; Enter oder **Los** springt hin, Escape schließt es. Ein
Pfad zu einer Datei öffnet ihren Ordner und hebt die Datei hervor; gibt es den Pfad nicht, bleibt der Ordner offen und das Feld nennt
den Grund. Vollbild-App: Dreieck-Taste → „Pfad eingeben …“; die Tastatur beginnt mit Kleinbuchstaben, den Schrägstrich hat ihre
Zeichenseite (einmal R2-Taste).

**Ordnen und auswählen.** Sortieren nach Name, Größe oder Datum (der Browser merkt es sich); „Alle auswählen“ (ohne
Verknüpfungen und Sonderdateien); „Größe berechnen“ im Menü „⋯“ eines Ordners bzw. „Ordnergrößen“ für alle (höchstens etwa 8 s
je Ordner, sonst „mindestens“).

**Suchen.** Das Feld **Suchen** filtert den offenen Ordner sofort nach Namensteilen (ohne Groß-/Kleinschreibung, auch bei
Umlauten); mit `*` und `?` muss der ganze Name passen (`*.pkg`, `PPSA?????`). **Auch Unterordner** sucht im Ordner und allen
darunter (`/api/v1/files/search`): höchstens 2.000 Treffer und 1 Million geprüfte Einträge, ohne Verknüpfungen, ohne andere
Laufwerke, nicht in `/`. **Ordner öffnen** springt zum Treffer. **Spieltitel:** Ordner und Abbilder, deren Name mit einer
Titel-ID beginnt, zeigen den Titel des Spiels (aus `param.json`/`param.sfo` oder den Spielen der Konsole; Abbilder werden nicht
eingehängt); die Suche findet sie auch über den Titel. Ist ein Spiel nicht mehr installiert (etwa bei Spielstand-Ordnern
unter `/user/home/<Benutzer>/savedata_prospero`), nimmt die App den Namen, den sie sich gemerkt hat (`title-names.json`, wie
die Seite „Spielstände“; seit 22.12.2026).

**Kopieren und Verschieben.** Einträge ankreuzen (oder Menü „⋯“) und **Kopieren nach** / **Verschieben nach** wählen, im
Zielfenster den Ordner wählen und **Hierhin kopieren/verschieben**; oder über die Ablage (Kopieren/Ausschneiden, Zielordner,
**Hier einfügen**). Gibt es einen Namen schon, fragt ein Fenster: **Ersetzen** (Datei erst daneben geschrieben, dann
darübergelegt; Ordner zusammengeführt), **Beide behalten** (`Name (2)`), **Überspringen** oder Abbrechen. Die Anzeige nennt
Eintrag x von y, von/nach, Prozent, aktuelle Datei, Rate und Restzeit. **Abbrechen** entfernt den angefangenen Eintrag im Ziel.
Verschieben auf demselben Laufwerk ist ein Umbenennen, sonst Kopie und danach Löschen; der Platz wird vorher geprüft.

**Löschen fragt zuerst** und nennt Namen, Art, Größe und bei Ordnern Zahl und Umfang der Dateien (Plan
`POST /api/v1/files/delete/plan`, Kennwort einmal gültig, zehn Minuten, genau für diese Liste). Während Kopieren, Verschieben
oder Löschen läuft, startet kein zweiter solcher Auftrag, und der Dateimanager startet nicht neben anderen Vorgängen der App.

**Herunterladen.** **Herunterladen …** in der Leiste der Auswahl (Browser am Handy oder PC; im Browser der Konsole fehlt der Knopf,
dort lässt sich nichts speichern): eine einzelne Datei lädt sofort. Mehrere Einträge kommen als eine **TAR-Datei** (ustar mit
pax-Einträgen, ungepackt, Ordner mit allem darin; Windows 11, macOS und 7-Zip öffnen sie) oder **einzeln nacheinander** (nur ohne
Ordner). Die Konsole zählt die Auswahl zuerst (`POST /api/v1/files/download/prepare`, höchstens 100 Einträge, 15 s) und baut die
TAR-Datei dann beim Senden (`GET /api/v1/files/download?id=`), ohne sie irgendwo abzulegen; ein Streifen über der Liste zeigt den
Fortschritt mit **Abbrechen** (`…/download/state`, `…/download/cancel`). Solange es lädt, wirft die App das Laufwerk nicht aus.
Verknüpfungen, Gerätedateien und andere Laufwerke darunter fehlen in der Datei (das Fenster nennt sie „ausgelassen“).

**Am Handy oder PC laden** (Vollbild-App, Quadrat-Taste auf einem Eintrag): Der Fernseher kann nichts speichern; die Vollbild-App zeigt
einen QR-Code (`POST /api/v1/files/handoff`, gilt 30 Minuten). Er öffnet den Dateimanager im Browser bei diesem Ordner, die Einträge sind
schon ausgewählt (`#fm=<Schlüssel>`), dann **Herunterladen …**. Mehrere Einträge vorher auswählen. Handy oder PC müssen im selben Netz
sein wie die Konsole; ohne Kamera steht die Adresse zum Eintippen darunter.

**Ergebnisse** (über der Liste; Vollbild-App: Dreieck-Taste → „Ergebnisse“): die letzten Kopier-, Verschiebe- und Löschaufträge des
Dateimanagers aus dem Verlauf der App (`GET /api/v1/jobs/history`, die Einträge `files_*`), mit Namen, Weg, Größe, Dauer, „übersprungen“
und dem Grund eines Fehlers. **Ziel öffnen** springt in den Zielordner, beim Löschen **Ordner öffnen** in den Ordner, aus dem gelöscht
wurde; in der Vollbild-App zeigt die X-Taste die Einzelheiten, dort auch **Quelle öffnen**.

**Größte Dateien** (über der Liste; Vollbild-App: Dreieck-Taste → „Größte Dateien“): die 50 größten Dateien und die 50 größten Ordner
eines Laufwerks oder des offenen Ordners (`/api/v1/files/largest`); ein Ordner zählt alles darunter mit. Beim ersten Öffnen das
Laufwerk des offenen Ordners, der **Bereich** lässt sich wechseln, nie aber auf `/`. Durchsucht wird wie bei der Suche (ohne
Verknüpfungen und andere Laufwerke); auf einer vollen SSD bis zu einer Minute, **Abbrechen** beendet es. Eine Datei öffnet ihren Ordner
und hebt sie hervor, ein Ordner öffnet sich selbst. Das Ergebnis bleibt bis **Neu durchsuchen** oder bis die App neu startet.
Vorbild für alle vier: der Dateimanager von BFpilot (ItsBlurf, MIT), neu geschrieben.

**USB-Laufwerk sicher auswerfen.** Neben jedem USB-Laufwerk (`/mnt/usb0`–`usb7`, `/mnt/ext0`) steht **Auswerfen**; im Browser
wechselt die Seite dafür auf System → Speicherplatz und wirft dort aus (Regeln siehe [System](#system)). Vollbild-App:
Quadrat-Taste auf dem Laufwerk unter „Orte“ oder Dreieck-Taste → Mehr → **Sicher auswerfen**.

**Vollbild-App.** Dieselben Routen und Regeln; dazu ein **Auswahlmodus** (X setzt den Haken und geht weiter, O beendet), **Alle
Größen messen** (Dreieck-Taste → Mehr), Bearbeiten von Textdateien zeilenweise mit der Bildschirmtastatur und die Suche über
Dreieck-Taste → **Suchen …**.
Hochladen und Herunterladen bleiben im Browser.

### Payload, Paket oder NTFS-Abbild direkt öffnen

Das Menü **⋯** einer Datei (Vollbild-App: Quadrat-Taste) bietet je nach Endung mehr an:

- **`.elf`: Payload starten** fragt zuerst und schickt die Datei an den Payload-Lader (Port 9021). **Zu Payloads hinzufügen** legt eine
  Kopie in den internen Payload-Ordner; gibt es den Namen dort schon, fragt die App vor dem Ersetzen (`POST /api/v1/files/payload`).
- **`.pkg`, `.fpkg`: PKG-Infos** (Bild, Name, Titel-ID, Art, Version, Größe, schon installiert?) und **Installieren** über die Warteschlange im
  Reiter Pakete (`POST /api/v1/files/package`, danach `packages/install/plan` und `packages/queue/*`). Warten dort schon andere, nicht
  gestartete Pakete, wird die Datei nur dazugelegt.
- **`.img`: Als NTFS-Abbild öffnen** (nur lesen) zeigt den Inhalt als Ort „Abbild: Name“ (`/ntfs7` abwärts; `POST /api/v1/files/image`).
  Ansehen, Herunterladen und Herauskopieren gehen. **Schließen** beendet es, die Datei bleibt unverändert.

Dateien auf einem NTFS-Laufwerk oder in einem Abbild zuerst auf die Konsole kopieren (`ntfs_copy_first`).

### ZIP und 7z ansehen und entpacken

Im Menü **⋯** eines Archivs (Vollbild-App: Quadrat-Taste):

- **Inhalt ansehen** zeigt Dateien, Ordner und Größen (`GET /api/v1/files/archive`), höchstens 2000 Einträge.
- **Entpacken** schlägt einen Ordner mit dem Namen des Archivs daneben vor (`POST /api/v1/files/unpack`). Einstellbar sind Ziel, Umgang mit
  vorhandenen Namen (erfragen, beide behalten, überspringen, ersetzen) und **Archiv danach löschen**; gelöscht wird nur, wenn alles daraus
  entpackt wurde. Auf NTFS ersetzt die App nichts.

Das Entpacken ist ein Auftrag wie das Kopieren. Bei Abbruch oder Fehler wird ein neu angelegter Zielordner wieder entfernt; gab es ihn schon,
bleibt, was bis dahin entpackt war. Prüfsummen werden beim Entpacken geprüft. Archive mit Kennwort, RAR und Archive mit Namen, die aus dem
Ziel hinausführen (`..`), lehnt die App ab. Verknüpfungen werden ausgelassen.

### Netzwerkfreigaben, FTP- und WebDAV-Server

Der Dateimanager öffnet Freigaben im Heimnetz über SMB 2 und 3, FTP- und WebDAV-Server, nur lesend. Browser: **+ Netzwerk** am Ende der Orte; Vollbild-App: bei den
Orten Dreieck-Taste → **Netzwerk verbinden …** (`GET`/`POST /api/v1/files/network`).

- **Verbinden:** Adresse, Benutzer, Kennwort; **Freigaben suchen** listet die Freigaben, **Speichern und öffnen** prüft die Verbindung und legt
  den Ort `/smb/<Name>` an. Ohne Benutzer: Anmeldung als Gast. Höchstens 16 Verbindungen. SMB 1 geht nicht.
- **FTP-Server:** Art „FTP“, Adresse mit Port, wenn es nicht 21 ist (`192.168.1.20:2121`). Statt der Freigabe der **Startordner** (leer: der
  oberste Ordner), Ort `/ftp/<Name>`. Ohne Benutzer: „anonymous“. Kennwort und Dateien gehen unverschlüsselt durchs Netz, nur im Heimnetz
  benutzen. Der Server muss den passiven Modus können (der übliche). FTPS (verschlüsselt) geht nicht. Server ohne `MLSD` listet die App über
  `LIST`; deren Uhrzeiten sind dann die des Servers. Zeilen, die die App dabei nicht versteht, zählt sie: Die Seite sagt, dass nicht
  alles angezeigt wird, und ein solcher Ordner wird nicht als vollständig kopiert gemeldet. Manche Server ohne `MLSD` verschweigen
  Namen, die mit einem Punkt beginnen.
- **WebDAV-Server:** Art „WebDAV“, für NAS und eigene Cloud-Server, Adresse mit `http://` (`http://192.168.1.20:5005`), Ort `/dav/<Name>`.
  Ein Ordner in der Adresse wird zum Startordner. Anmeldung Basic oder Digest (MD5); bietet der Server beides, nimmt die App Digest.
  Kennwort (Basic) und Dateien gehen unverschlüsselt durchs Netz, nur im Heimnetz benutzen. `https://` geht nicht.
- **Kennwort:** nur mit **Kennwort auf der Konsole merken** gespeichert, dann unverschlüsselt in `files-network.json` im Datenordner der App;
  sonst nur im Arbeitsspeicher, bis die App neu startet. Der Dateimanager gibt diese Datei nicht heraus: Ansehen, Herunterladen,
  Kopieren, Umbenennen und Verschieben lehnt er ab, und beim Kopieren ihres Ordners lässt er sie weg und sagt es. Per FTP bleibt sie
  lesbar. Am besten einen eigenen Benutzer nehmen, der nur lesen darf.
- **Geht:** Ordner öffnen, ansehen, suchen, herunterladen, Größe berechnen, auf die Konsole kopieren.
- **Geht nicht:** Ändern auf der Freigabe oder dem Server (`smb_read_only`). Payloads, Pakete, Archive und Abbilder zuerst auf die Konsole kopieren
  (`smb_copy_first`). Spiele starten nicht von einer Freigabe.
- **Bearbeiten und Entfernen:** im Browser neben der geöffneten Freigabe, in der Vollbild-App Quadrat-Taste auf dem Ort.

### NTFS-Laufwerke

NTFS hängt die Konsole nicht ein; der Dateimanager liest und beschreibt solche Laufwerke mit dem Treiber aus
[PS5-NTFS-BROWSER](https://github.com/abcde6543/PS5-NTFS-BROWSER) (abcde6543, v1.4.0, GPL-3.0-or-later; mit eigenen
Härtungen, `src/third_party/ntfsb/ORIGIN.md`), im Browser wie in der Vollbild-App. Solange der Dateimanager offen ist, sucht die
App höchstens alle 3 s nach Platten (`/dev/daN`), von denen die Konsole nichts eingehängt hat. Jede NTFS-Partition (ohne
Tabelle, MBR samt logischen, GPT) wird ein Ort `ntfs0` … `ntfs7` mit Pfaden `/ntfsN/...`.

- **Geht:** Liste, Ansehen, Herunterladen, Größe, Hochladen (auch Ordner), Neuer Ordner, Kopieren und Verschieben in beide
  Richtungen (auch NTFS zu NTFS) und Löschen. Einträge mit dem Windows-Merkmal „System“ sind schreibgeschützt.
- **Geht nicht:** Umbenennen, Bearbeiten und Ersetzen (das Konfliktfenster bietet nur „Beide behalten“ und „Überspringen“).
  Unter Windows verbotene Zeichen und Namen (`\ : * ? " < > |`, `CON`, `NUL` …) schreibt die App als `_`. Spiele lassen sich von
  NTFS weder starten noch einhängen.
- **Nur lesbar**, wenn das Laufwerk nicht sauber getrennt wurde (Dirty-Flag), das Windows-Journal offen ist, chkdsk nicht
  fertig ist, die Systemplatte eines Windows-PCs im Ruhezustand ist, NTFS älter als 3.x ist oder ein Schreibfehler auftrat.
  Die Seite nennt den Grund und die Schritte am Windows-PC („Nur lesbar · Grund“).
- **Auswerfen** (`POST /api/v1/files/eject`, ohne ShadowMountPlus): schreibt Offenes aus, schließt das Gerät und meldet
  „ntfs0 kann jetzt abgezogen werden.“; abgelehnt, solange die App das Laufwerk benutzt.
- **Kraken Mount:** Ein selbst gesendetes Kraken Mount ab 0.6.0 hängt NTFS-Sticks selbst ein. Solange es läuft (Port 8097 antwortet,
  der Port 18097 der App-Fassung nicht), schreibt die App Offenes aus, sucht keine neuen NTFS-Laufwerke und sagt das unter den Orten
  (`ntfs_kraken` in `/api/v1/files/places`). Ein Auftrag des Dateimanagers, der auf ein NTFS-Laufwerk schreibt (auch Verschieben von
  dort und Löschen), bricht sofort ab und nennt den Grund; ein Hochladen dorthin hört beim nächsten Block auf und lässt nichts zurück.
  Ein Auftrag, der nur davon liest, behält seine Laufwerke bis zum Ende und liest alle Einträge. Danach gibt die App jedes Laufwerk frei.
  Ist Kraken Mount beendet, erscheinen die Laufwerke nach wenigen Sekunden wieder. Das Kraken Mount der App lässt NTFS in Ruhe.

## Emulatoren

Die Seite **Emulatoren** (Browser und Vollbild-App) zeigt die Spiele-Emulatoren und Spielemaschinen aus dem Katalog des
ProsperoStore (`prosperostore.net`, Kategorie „emulators“). Du lädst einen Emulator hier herunter, **ShadowMountPlus** legt
dafür eine Kachel auf dem Startbildschirm an. Starten kannst du ihn über die Kachel oder auf dieser Seite; löschen auf dieser
Seite.

- **Voraussetzung:** ShadowMountPlus läuft. Ohne es entsteht keine Kachel, und der Emulator lässt sich nicht starten.
- **Speicherort:** interne SSD, M.2 oder USB. Der Emulator liegt im Ordner `homebrew` des Laufwerks (intern
  `/data/homebrew/<Titel-ID>`). Hast du ShadowMountPlus eigene Suchordner gegeben, nimmt die App einen davon auf dem gewählten
  Laufwerk; durchsucht es dort keinen, sagt die App das und lädt nicht.
  Auf einem langsamen USB-Stick kann das Entpacken großer Emulatoren (oft Tausende kleiner Dateien) sehr lange dauern;
  interne SSD und M.2 sind deutlich schneller.
- **Katalog:** Er ist signiert (Ed25519, zwei Schlüssel); jede Datei wird vor dem Entpacken mit ihrer SHA-256-Prüfsumme
  geprüft. Ein älterer Katalog als der zuletzt gesehene wird abgelehnt. Ist er nicht erreichbar, zeigt die Seite den letzten.
- **Herunterladen:** Bricht der Download ab, macht der nächste Versuch weiter; „Abbrechen“ verwirft ihn. Während eines
  Downloads läuft kein zweiter. Die Kachel erscheint danach innerhalb von etwa einer halben Minute; bis dahin steht
  „Kachel wird angelegt“ an der Karte.
- **Starten:** wie ein Spiel aus der Liste (ein laufendes Spiel wird beendet), über die Kachel oder „Starten“ auf der Seite.
- **Auswerfen:** Läuft ein Emulator oder wird er geladen, lässt sich sein Laufwerk nicht auswerfen.
- **Aktualisieren:** Dateien, die es nur in deinem Ordner gibt, wandern in die neue Fassung; der Rest der alten liegt bis zum
  nächsten Update unter `PS5-Cooling-Center/emulators/.previous` desselben Laufwerks. Ließ sich etwas nicht übernehmen, sagt es
  die Seite; die Dateien liegen dann noch dort.
- **Löschen:** fragt zuerst und entfernt Kachel und Ordner des Emulators samt allem darin, wie das Löschen eines Spiels;
  auch Spiele und Spielstände, die dort liegen, gehen mit; was in anderen Ordnern liegt, bleibt. Ist die Vollbild-App offen,
  schließt sie sich dafür.

Die Emulatoren stammen von ihren jeweiligen Entwicklern, die Beschreibungen vom Katalog; Spiele und BIOS-Dateien liefert die App
nicht. Ein Emulator mit der Marke „Sandbox“ verlässt laut Katalog die Sandbox der Konsole.

## Payloads

Die Seite **Payloads** zeigt, was gerade läuft (mit „Beenden“), was in `/data/PS5-Cooling-Center/payloads` liegt, und die
`.elf`-Dateien auf USB-Sticks (Hauptordner und Ordner `payloads`). **Starten** schickt die Datei an den Payload-Lader (elfldr,
Port 9021) – wie vom PC, nur ohne PC. Von einem Stick lässt sich eine Datei in den internen Ordner kopieren; dort lässt sie
sich löschen (mit Rückfrage).

- Gestartet wird nur, was auf `.elf` oder `.bin` endet, eine gewöhnliche Datei ist und mit dem Kopf einer 64-Bit-x86-64-ELF
  beginnt; die Seite nennt nie einen Pfad, nur Einträge aus der Liste der Konsole. Ein zweiter Klick während eines Starts wird
  abgewiesen. Startet ein Payload die App neu, findet die Seite sie von allein wieder.
- Der Ordner wird nur angelegt, wenn es ihn nicht gibt; ein vorhandener bleibt unberührt.
- Als laufendes Payload zählt ein Programm mit einem Namen auf `.elf` ohne App-Nummer. Hat es sich selbst umbenannt oder hat die Konsole
  den langen Namen gekürzt, zählt es, wenn der Payload-Lader es gestartet hat oder es nach dem System an Prozess 1 hängt, ohne App-Nummer und
  ohne Titel. Programme des Systems stehen nie in der Liste.
- Ist ein Programm abgestürzt, kann die Konsole es festhalten; „Beenden“ sagt dann, dass erst ein Neustart der Konsole es entfernt.

### Payloads herunterladen

Der Bereich **Payloads herunterladen** zeigt zwei Listen zusammen: die des Payload Managers von itsPLK
(`https://itsplk.github.io/ps5-payloads-mirror/payloads_v2.json`, täglich mit der neuesten Fassung jedes Payloads) und die von
strongt1me (`https://raw.githubusercontent.com/strongt1me/ps5-payload-source/main/payloads.json`). Beide werden zusammen
geladen und in `/data/PS5-Cooling-Center/payload-store/catalog.json` bzw. `catalog-strongt1me.json` gespeichert; ist eine nicht
erreichbar, bleibt ihre gespeicherte Kopie. Bei gleicher Kennung oder Datei gilt die Liste von itsPLK.
Namen löst die App selbst auf (`src/upd_dns.c`): erst über öffentliche DNS-Server (1.1.1.1, 8.8.8.8, 9.9.9.9, 1.0.0.1), dann
über die an der Konsole eingestellten DNS-Server (z. B. Router oder Pi-hole; wie Payload Manager 0.6.6), dann über TCP und
DNS über HTTPS; Antworten wie 0.0.0.0 oder private Adressen (Sperrlisten) zählen nicht.

- **Liste laden** holt die Listen aus dem Internet (beim Öffnen höchstens alle drei Stunden erneuert); davor lädt die Seite
  nichts. Suche und Kategorien
  filtern, „Geladen“ und „Mit Update“ zeigen, was schon da ist.
- **Herunterladen** schreibt die Datei zuerst unter einem versteckten Namen und benennt sie erst um, wenn ihre SHA-256 zur
  Liste passt; sonst wird sie verworfen. Ein Download zugleich, mit Fortschritt und „Abbrechen“.
- **Aktualisieren** zeigt „alt → neu“ und ersetzt die alte Datei. Liegt im Ordner schon eine fremde Datei gleichen Namens,
  fragt die App zuerst und nennt sie.
- **Löschen** entfernt nur Dateien, die die App selbst geladen hat (`payload-store/installed.json`); eine seither veränderte
  Datei bleibt liegen.
- Verbunden wird nur per HTTPS mit GitHub, mit eigener Namensauflösung und festen Wurzelzertifikaten. Die Payloads stammen
  von ihren Autoren; die App prüft nur, dass die Datei die aus der Liste ist.

### Profile: Abläufe aus mehreren Payloads

Ein **Profil** ist eine benannte Abfolge aus Payloads des internen Ordners und Pausen (zum Beispiel kstuff, 3 s Pause, dann
ShadowMountPlus). „Ausführen“ startet sie Schritt für Schritt, „Anhalten“ nach dem laufenden Schritt.

- **Startprofil:** Mit „Als Startprofil“ führt die App das Profil nach jedem eigenen Start aus (etwa 5 s danach; wer länger
  warten will, setzt mit „Pause einfügen“ eine Pause an den Anfang des Profils). Höchstens eines. Wurde der letzte Ablauf nicht beendet (ein Payload hat App oder Konsole neu gestartet), läuft das Startprofil diesmal
  **nicht**, und das Protokoll sagt es.
- **Bearbeiten:** Name, Einträge, Pausen (1 ms bis 10 Minuten), Reihenfolge; höchstens 24 Profile mit je 64 Einträgen.
  „Vom PC importieren“ lädt `.elf`-Dateien in den Ordner (am PC auch per Ziehen auf „Gespeicherte Payloads“; gibt es den Namen schon, fragt die Seite „Payload ersetzen?“ und überschreibt nur nach „Ersetzen“), ebenso beim Kopieren von einem USB-Stick: Knopf „Im internen Speicher ersetzen“, in der Vollbild-App die Quadrat-Taste „Intern ersetzen“; „Profile sichern“/„Profile laden“ als Datei.
- Gespeichert in `/data/PS5-Cooling-Center/payload-profiles.json`. Die Idee stammt vom ps5-payload-manager von itsPLK
  (GPL-3.0), neu gebaut ohne dessen Code.

## Profil

- **Anzeigename** des angemeldeten Benutzers (höchstens 16 Zeichen); gilt sofort, im Startmenü manchmal erst nach einem
  Benutzerwechsel.
- **Profilbild:** eines der **30 eingebauten Bilder** (`web/avatars/`, kein PC und keine Datei nötig) oder ein eigenes Bild vom
  Gerät (Zuschneiden oder Einpassen). Der Browser rechnet es in die vier Größen um, die die PS5 erwartet; vor der ersten
  Übernahme wird das bisherige Bild gesichert, **Vorheriges zurückholen** macht die Änderung rückgängig.
- **Eigene Bilder in der Vollbild-App:** JPG oder PNG bis 16 MB in `/data/PS5-Cooling-Center/Profilbilder` (legt die App an)
  oder auf einem USB-Stick im Hauptordner bzw. in `Profilbilder`. Sie stehen vorn mit der Marke „EIGENES“; die Vollbild-App
  rechnet sie auf der Konsole um. X übernimmt, Quadrat holt das vorherige Bild zurück, Dreieck ändert den Namen.
- **Offline-Konto aktivieren:** setzt für einen vorhandenen Benutzer Konto-ID, Typ „np“ und Kennzeichen in der
  Systemregistrierung (wie OffAct); der Name bleibt. Braucht einen aktiven Jailbreak.
- **Fake-Anmeldung schreiben / zurücksetzen:** sendet die ELF np-fake-signin (earthonion) an den ELF-Lader; sie schreibt
  `auth.dat`, `config.dat` und Registrierungseinträge für den aktiven Benutzer (`/system_data/priv/home/<uid>/`).
  Zurücksetzen löscht die beiden Dateien und leert die Einträge wieder – die der Basis und die des Platzes, auf dem der
  Benutzer steht (np-fake-signin schreibt beide; 01.12.2026). Name, Konto-ID und Typ des Offline-Kontos bleiben; seine Kennzeichen,
  die np-fake-signin mit überschreibt (an der Slim 4098 → 6), stehen danach wieder auf dem Wert der Aktivierung (4098) –
  für den eigenen Platz und für Platz 1, dessen Einträge np-fake-signin immer mitschreibt. Bei mehreren Benutzern heißt
  das: Nach dem Schreiben oder Zurücksetzen als anderer Benutzer die Fake-Anmeldung des Benutzers auf Platz 1 neu schreiben.
- **Profile sichern und übertragen:** **Web-Profil** (Einstellungen dieses Browsers wie Expertenmodus und eigene Alarme, Format
  `ps5tm-web-profile-v1`) und **Spielprofile** (Zieltemperaturen je Spiel) als Datei exportieren und auf einem anderen Gerät
  oder einer anderen Konsole importieren.

## System

- **ShadowMountPlus** (oben): Version, Schalter **Fakelib automatisch aktualisieren** und die Wahl des Formats der
  `config.ini` (Automatisch erkennen, Ab 1.7beta12, Vor 1.7beta12; siehe „APR-EMU im Spiel“).
- **Konsole:** Modell, Firmware, Laufzeit und **Seriennummer** – ab Werk gekürzt (`••••8023`); **Vollständig** zeigt die ganze
  Nummer, **Gekürzt** schaltet zurück (Einstellung `serial_full`, gilt für Browser und Vollbild-App). Ist sie ganz eingeschaltet,
  kann jedes Gerät im Heimnetz sie abrufen.
- **Netzwerk** und **Bildschirm**, **Am Handy öffnen:** ein QR-Code mit der Adresse dieser Seite (nur die Adresse der Konsole,
  keine Zugangsdaten); das Handy muss im selben Netz sein. Encoder aus webhb von slopmaster33 (GPL-3.0).
- **Speicherplatz** mit **Auswerfen** für USB-Laufwerke (unten), **Kühlleistung über die Zeit**.
- **Zusatzabfragen**, einzeln zuschaltbar: Spielerkennung (nötig für Spielzeit und Profile pro Spiel), Netzwerk und
  Bildschirm, Controller-Akku, Risikotelemetrie (Last aller 16 CPUs, Takt, Stromschienen über riskantere Pfade),
  Laufwerkstelemetrie (Temperatur der Laufwerke, siehe unten), USB-Laufwerkstemperatur (eigener Schalter für die Befehle an USB-Laufwerke, ab Werk aus)
  und Bilder pro Sekunde; dazu die Voreinstellungen Sicher, Monitoring und Voll (Voll schaltet alle ein außer der USB-Laufwerkstemperatur).
- **Hintergründe der Vollbild-App** – nur, wenn die Seite aus der Vollbild-App heraus geöffnet wurde (Options → „Weboberfläche
  im Browser öffnen“); dort lädt man eigene Hintergrundbilder hoch.

**Expertenansicht** (Schalter „Expertenmodus“ auf dieser Seite, ab Werk aus): Region, Sprache und Zeitzone als Rohcodes
(`SYSTEM_language`, `DATE_time_zone` …, weil die Zuordnung je Firmware variiert), Firmware-Interna, Auslastung je Kern,
Arbeitsspeicher, **Live-Status und Warnungen** (Ampel: Grün ohne Warnung, Gelb ab Ziel + 5 °C oder fehlendem Adapter, Rot bei
Warnflag oder Notfallmodus; mit Ampelgrund, letzten Zustandswechseln und Zählern für 2/5/10 Minuten), Diagnostik-Masteransicht,
Monitoring-Alarme, **Assistent und Integrationen** (Warn-Countdown 30–900 s, Prospero Lights = DualSense-Licht als
Temperaturampel, best effort; „Nur bestätigte Rohsensorwerte“; Konfiguration exportieren/importieren; Live-Protokoll),
Power-Telemetrie, Controller-Diagnose, **Grafikdaten** (einen eigenen GPU-Sensor und eine GPU-Auslastung meldet die PS5
nicht; auf der Pro erscheint SoC-Kanal 7 als Grafiktemperatur, statt der Auslastung die Grafikleistung) und **Rohsensoren
(SoC-Kanäle)** mit der letzten gültigen Messung je Kanal (`/api/v1/channels`) und als unbestätigt markierten Heuristiken.

### USB-Laufwerk auswerfen

Unter „Speicherplatz“ hat jedes USB-Laufwerk (`/mnt/usb0`–`usb7`, `/mnt/ext0`) den Knopf **Auswerfen** (Vollbild-App: System
→ Speicher, X-Taste). Ausgeworfen wird über ShadowMountPlus (ab 1.7beta10); läuft gar kein ShadowMountPlus, bittet die App
die Konsole selbst (siehe unten). In beiden Fällen nur, wenn

- kein Auftrag der App läuft (Kopieren, Konvertieren, Verschieben, Löschen, Dateimanager, Spielstände, Pakete, AMPR-Index,
  Disc-Abbild),
- kein altes, noch nicht übergebenes PS4Mount-Spiel von diesem Laufwerk läuft (die Übergabe selbst ist ein Auftrag der App)
  und Kraken Mount kein Abbild davon hält,
- kein laufendes Spiel oder Programm das Laufwerk in seiner Sandbox eingehängt hat (die Meldung nennt den Titel; erst beenden,
  dann auswerfen),
- die App selbst nichts darauf offen hat; andere Programme prüft sie, wo die Konsole die Abfrage zulässt (auf der Pro mit
  Firmware 12.00 nicht).

**Warum so vorsichtig:** Die Konsole trennt das Laufwerk mit einem erzwungenen Unmount und fragt niemanden; was dann noch darauf
liest, wird mitgerissen. Darum beansprucht die App das Laufwerk zuerst (nichts Neues liest mehr davon, laufende Leser haben bis
zu 4 s), hält die Suche von Kraken Mount an (ab 0.4.4 über dessen Schalter „Suche aus“, wie ShadowMountPlus seine eigene Suche
anhält; ein laufender Durchgang hat bis zu 8 s, ebenso ein Kraken Mount, das nach dem Ruhemodus noch nicht wieder antwortet; die Suche läuft eine Minute nach dem Auswerfen wieder, bei einem ruhenden Kraken Mount, sobald es antwortet),
lässt einer eben gesendeten Abfrage der Laufwerkstemperatur 5 s Ruhe (10 s, wenn ein Befehl in seine Frist lief;
Protokoll `usb_eject_wait_temp`), prüft offene Dateien (`src/driveholders.c`; abfragbar mit
`GET /api/v1/storage/holders?mount=/mnt/usb0`), ruft `sync()` auf und schreibt einen Zustandsbericht (`usb_eject_state`) sofort
in `app.log`; erst dann fragt sie ShadowMountPlus. Als in Benutzung gilt das Laufwerk auch, wenn ein Ordner davon als
unionfs-Schicht eingehängt ist (die Einhängetabelle nennt ihn `<above>:/mnt/usbN/…`).

**Laufwerk in der Sandbox eines Spiels (04.12.2026):** Die Konsole hängt jedes USB-Laufwerk ganz in die Sandboxen ihrer eigenen
Programme ein (`/mnt/sandbox/NPXS40087_000/usb0` und andere); das steht bei jedem Auswerfen in `usb_eject_state` und stört nicht.
Hat aber ein laufendes Spiel oder Programm das Laufwerk ebenfalls in seiner Sandbox (im Protokoll etwa
`/mnt/usb1 auf /mnt/sandbox/PPSA38500_000/mnt/usb1 (nullfs)`), wirft die App nicht aus und nennt den Titel: erst beenden, dann
auswerfen. Anlass: Im Protokoll eines Testers (Firmware 4.03, ShadowMountPlus 1.7beta12) ist das einzige Auswerfen, das die
Konsole nicht überstand, genau dieses; dasselbe Laufwerk ließ sich dreieinhalb Stunden später ohne laufendes Spiel auswerfen.
Die Einhängung legt ShadowMountPlus an: Startet es ein Spiel mit Fakelib oder Backport, hängt es `/data`, die Schriften und jedes
Laufwerk (`/mnt/usb0` bis `usb7`, `/mnt/ext…`, `/mnt/disc`) als nullfs in dessen Sandbox (1.7beta12, `sm_fakelib.c`). Es nimmt
sie erst weg, nachdem es das Laufwerk hat verschwinden sehen; sein Auswerfen hält genau diese Suche an und zählt die Einhängung
nicht als Hindernis. Die Konsole trennt das Laufwerk dann unter einer Einhängung, die das laufende Spiel noch hat. Ein einzelner
Fall belegt keine Ursache; an einer Slim mit Firmware 12.00 war die Einhängung beim Test schon wieder weg (04.12.2026). ShadowMountPlus prüft diesen Zustand nicht. Die Sperre gilt mit und ohne ShadowMountPlus, nie für die
eigenen Programme der Konsole (NPXS…) und nie für die beiden Kacheln der App.
Danach meldet die Konsole „… ist ausgeworfen und kann abgezogen werden“ oder den Grund der Ablehnung. Erst dann abziehen;
manche Laufwerke meldet die Konsole nach einigen Sekunden von selbst wieder an.

**Regel (04.12.2026):** Ausgeworfen wird **über ShadowMountPlus**. Nur wenn ShadowMountPlus nicht läuft, wirft die App selbst aus,
und dann so, wie ShadowMountPlus es macht, Schritt für Schritt.

**Ohne ShadowMountPlus** (03.12.2026, seit 04.12.2026 eins zu eins) macht die App, was ShadowMountPlus 1.7beta12 in
`handle_storage_eject` und `run_usb_eject_job` macht, nach denselben gemeinsamen Schritten wie oben: Sie prüft, dass das Laufwerk
noch dasselbe ist (Quelle `/dev/daN…` und Dateisystemkennung aus der Einhängetabelle, kein nullfs; dann wie ShadowMountPlus mit
`statfs` am Einhängepunkt, dessen `sm_usb_check_mount`), dass die Konsole nicht gerade in den Ruhemodus geht oder abschaltet
(die Ereignisflaggen `SceSystemStateMgrInfo` mit Zustand 100, 300 oder 500 und `SceSystemStateMgrStatus` mit dem Bit `0x200000`,
wie ShadowMountPlus sie liest; Meldung „Die Konsole geht gerade in den Ruhemodus oder schaltet ab.“; lässt sich der Zustand nicht
lesen, wird ausgeworfen und das Protokoll nennt es, `usb_eject_state_unknown`), dass kein laufendes Spiel (auch im Hintergrund) unter
`user/{app,patch,addcont}/<Titel-ID>` oder `ps5/user/…` des Laufwerks installiert ist, dass keine andere Partition derselben
Platte eingehängt ist und dass unter `/mnt/shadowmnt` kein Abbild eines beendeten ShadowMountPlus mehr hängt (welche Datei
dahintersteckt, weiß ohne ShadowMountPlus niemand; dann lehnt sie ab). Wird gerade ein Spiel gestartet oder beendet, lehnt sie
ebenfalls ab. Diese Prüfungen laufen wie bei ShadowMountPlus **zweimal**: wenn das Auswerfen verlangt wird und noch einmal
unmittelbar vor der Anfrage an die Konsole. Dann bittet sie die Konsole über deren eigenen Dienst (`SceAutoMounterIpc`, derselbe wie „Sicher entfernen“ im Menü der
Konsole; Port von ShadowMountPlus `src/sm_usb.c`, `src/usbipmi.c`): Geräte auflisten, Einhängepunkt lesen, kurz vor dem
Auswurf noch einmal prüfen, dass es dasselbe Laufwerk ist, dann **einmal** auswerfen – auch nach einem Fehler nie ein zweites
Mal. „Ausgeworfen“ meldet sie erst, wenn das Laufwerk ausgehängt ist: Sie sieht wie ShadowMountPlus alle 0,1 s mit `statfs` am
Einhängepunkt nach, höchstens 5 s; sonst „angenommen, aber noch da“. (Bis v2.5.2 las dieses Nachsehen nur die Einhängetabelle;
seit 04.12.2026 ist es dasselbe wie bei ShadowMountPlus.) Was nicht gleich sein kann: ShadowMountPlus fragt sein eigenes
Verzeichnis, welche Titel-Einhängungen und Abbilder seine sind, und hält vor der Anfrage seine eigene Suche an. Ohne
ShadowMountPlus gibt es beides nicht; darum hält jede Einhängung aus dem Laufwerk und jedes Abbild unter `/mnt/shadowmnt` das
Auswerfen zurück.
Läuft ein ShadowMountPlus, das nicht auswerfen kann (vor 1.7beta10) oder nicht antwortet, lehnt die App ab, statt es zu
umgehen: Dessen Suche beobachtet die Laufwerke, und nur sein eigenes Auswerfen schließt diese Beobachter vorher. Ob
ShadowMountPlus läuft, erkennt die App am Prozess `shadowmountplus.elf`; ist die Prozessliste nicht lesbar, lehnt sie ebenfalls ab.

- Der Auswerfen-Knopf auf der Seite von ShadowMountPlus kennt die Aufträge dieser App nicht: während eines Auftrags nur über
  diese App auswerfen.
- **Gesperrt nach einem Absturz:** Kurz vor der Anfrage schreibt die App `usb_eject_offen.txt` in den Datenordner und löscht
  sie 30 s nach dem Ende. Findet sie die Datei beim Start, bleibt Auswerfen gesperrt, bis man es mit „Auswerfen wieder
  erlauben“ (System → Speicherplatz oder Seite Dateien) freigibt. Wer ganz sicher gehen will, schaltet die Konsole aus und zieht
  das Laufwerk erst dann ab.

### Temperatur der Laufwerke

Die Zusatzabfrage **Laufwerkstelemetrie** (System → Zusatzabfragen, ab Werk aus) fragt USB-Laufwerke und die M.2-Erweiterung
nach ihrer eigenen Temperatur. Das Ergebnis steht auf der Karte „Laufwerkstelemetrie“ (Vollbild-App: System → Experte; Schnittstelle
`GET /api/v1/drives`). Die Methode (SCSI LOG SENSE, Seite 0x0D) stammt von PS5Upload; die App versucht zusätzlich die
SMART-Temperatur (ATA PASS-THROUGH), weil mehrere USB-Gehäuse LOG SENSE ablehnen. Beides läuft über die CAM-Schnittstelle der
Konsole (`/dev/xpt0` → `/dev/passN`; auf `/dev/daN` selbst liefert die Firmware 12.00 einen Fehler).

**USB-Laufwerke** fragt die App nur, wenn zusätzlich die Zusatzabfrage **USB-Laufwerkstemperatur** an ist (seit 04.12.2026; Bit `0x40`
der Probe-Maske). Sie ist ab Werk aus und auch nach dem Update aus; die Vorgabe „Voll“, die Diagnose-Knöpfe und ein importiertes
Profil schalten sie nicht ein. Der Grund: Die Befehle gehen direkt an das Laufwerk. Von v2.4.0 bis v2.5.1 gingen sie schon mit
„Laufwerkstelemetrie“ hinaus, und die schalten „Voll“, „Diagnose 10 Min.“ und ein importiertes Profil mit ein. Auf Firmware 4.03
wurden seit v2.4.0 Abstürze beim Auswerfen einer USB-SSD gemeldet; ob die Befehle die Ursache sind, ist nicht belegt. Stürzt die
Konsole beim Auswerfen ab, den Schalter aus lassen. Ohne ihn sendet die App an kein USB-Laufwerk einen Befehl, wie vor v2.4.0;
auf der Karte steht dann, dass die Abfrage aus ist. Die M.2-Erweiterung ist davon nicht betroffen.

- **Mit Temperatur:** zum Beispiel „45 °C“, dazu steht, welcher Weg sie lieferte (`scsi_log_sense` oder `ata_smart`). An der Slim
  (Firmware 12.00) erprobt: eine USB-SSD meldet sich über SMART, ein 62-GB-Stick meldet keine Temperatur.
- **„Meldet keine Temperatur“:** viele USB-Gehäuse und Sticks tun das nicht. Die App fragt dann 30 Minuten lang nicht erneut
  (jede abgewiesene Abfrage schreibt mehrere Zeilen ins Kernel-Log).
- **M.2-Erweiterung (`/mnt/ext1`):** die App liest die Temperatur der SSD selbst über den Steuerknoten des Speichertreibers der
  Konsole (`/dev/m2.ctl`; Sensorname `m2_ctl`). An der Slim (Firmware 12.00) erprobt: 56 °C im Leerlauf, unter Dauerschreiben
  bis 63 °C. Der Wert gilt 10 s. Es ist nicht SoC-Kanal 2: der misst den Hauptchip und bleibt unter Last bei etwa 41 °C. „Nicht
  lesbar“ steht nur noch, wenn der Knoten auf einer Firmware fehlt oder abweist.
- **Sicherheit:** gefragt wird nur auf Anfrage (solange die Seite offen ist), immer nur ein Befehl auf einmal, nie während eines
  Auswerfens (das Laufwerkstor lässt die Abfrage dann nicht durch), mit höchstens 1,8 s je Befehl und etwa 3 s für alle Befehle einer Abfrage; ein Messwert gilt 20 s. Ist das Auswerfen gesperrt (das letzte kam nicht zurück), wird kein Laufwerk abgefragt.
- **Seit dem 03.12.2026 strenger** (nach einem Absturz kurz nach dem Auswerfen aus dem Dateimanager mit 2.4.0 an einer Konsole
  mit Firmware 4.03, der ersten Fassung, die solche Befehle sendet): Während **irgendein** USB-Laufwerk ausgeworfen wird und eine
  Minute danach bekommt **kein** Laufwerk einen Befehl (gemerkte Werte werden weiter gezeigt). Der Dateimanager und die
  Vollbild-App fragen die Laufwerke dann gar nicht erst ab; vorher öffnete der Dateimanager die Seite System, die 1,5 s vor dem
  Auswerfen die Laufwerke abfragte. Läuft ein Befehl in seine Frist, fragt die App das Laufwerk 30 Minuten nicht mehr
  (Protokoll `drive_temp_timeout`).

### Firmware

Die App ist mit dem PS5-Payload-SDK **v0.52** und dessen neuestem Startcode gebaut; er kennt jede Firmware **von 1.00 bis 14.42**. Eine
Firmware, die er nicht kennt, kommt nicht bis `main()`: Das Programm startet dann nicht und schreibt nichts ins Protokoll.
Getestet ist die **Firmware 12.00** auf einer PS5 Pro; Nutzer melden auch 4.xx bis 10.xx, 13.60, 14.23 und 14.42. Ob Lüftersteuerung und
Sensoren auf anderen Ständen gleich arbeiten, ist nicht geprüft. Was die Konsole meldet, steht unter System („Firmware“) und im
Protokoll (`firmware`).

## Protokoll

Der erste Reiter **Ereignisse der App** zeigt, was die App gemessen, geregelt und gemeldet hat (Zähler für Einträge, Hinweise,
Fehler; als `.log` exportierbar; dauerhaft in `app.log`, siehe Überblick).

### Kernel-Log live

Der zweite Reiter zeigt die Meldungen der Konsole selbst, wie sie entstehen: Start und Ende von Spielen, Abstürze,
Fehlercodes und die Zeilen dieser App – ohne den Umweg über `klogsrv` und `nc` am PC (Port 3232).

- **Woher:** aus dem Meldungspuffer des Kernels (`kern.msgbuf`, ein Ring von rund einem halben Megabyte), im Sekundentakt,
  nur solange der Reiter offen und die Seite vorn ist. `klogsrv` bleibt unberührt.
- **Uhrzeit:** Die Kernelzeilen tragen keine Zeit; die Spalte zeigt, wann die App die Zeile zuerst sah (Uhr der Konsole).
- **Filter:** Wörter, die alle vorkommen müssen (ohne Groß-/Kleinschreibung), `-` schließt aus (`sce -fmem`). Schnellwahl
  *Alles*, *Ohne Rauschen*, *Diese App* (`[ps5tm.elf]`), *Spiele*, *Fehler*. Fehler rot, Warnungen gelb, die App grün.
- **Pause**, **Leeren** (nur das Fenster), **Mitlaufen** (hochscrollen schaltet es aus, ans Ende scrollen wieder an).
- **Speichern** legt die gefilterten Zeilen auf der Konsole ab: `/data/PS5-Cooling-Center/klog-live-log/klog-<Datum>_<Uhrzeit>.log`.
  **Herunterladen** lädt sie als `ps5-kernel-log.log` auf das Gerät des Browsers. **Aufnahme** lässt die **Konsole selbst**
  mitschreiben (`aufnahme-<Datum>_<Uhrzeit>.log`, auch bei geschlossener Seite, alle 5 s auf den Datenträger gebracht, mit den
  letzten 200 Zeilen als Rückblick, ohne Filter). Sie endet mit „Aufnahme beenden“, bei 64 MB, unter 128 MB freiem Platz oder bei
  einem Schreibfehler; sie beginnt nicht unter 512 MB frei.
- **Auf der Konsole gespeichert** listet die Dateien des Ordners zum Herunterladen; **Ordner leeren** löscht nach Rückfrage
  nur Dateien der App (`klog-….log`, `aufnahme-….log`), nie eine laufende Aufnahme.
- **Grenzen:** Die App hält 3000 Zeilen, die Seite 5000, das Fenster zeigt 1500. Schreibt die Konsole schneller, als
  abgefragt wird, steht eine Zeile „Lücke“ da.
- **Zeiten** in den Dateien folgen der Zeitzone des Browsers, der gespeichert oder die Aufnahme gestartet hat (in der ersten
  Zeile genannt; ohne Angabe UTC).
- **Vorsicht beim Weitergeben:** Das Kernel-Log nennt Konsolenname, Benutzerkennung, Titel und Pfade.

## Die Vollbild-App

Die Vollbild-App (Kachel `FAKE86921`, gebaut auf dem Oberflächen-Baukasten ps5-homebrew-ui, `tvapp/`) kann fast alles, was
die Weboberfläche kann; beide sprechen mit derselben laufenden App über `127.0.0.1:8086`.

- **Tasten:** Touchpad-Taste öffnet die Seitenleiste; L1/R1 vorheriger/nächster Bereich, L2/R2 Unterreiter, Steuerkreuz
  auswählen und Werte ändern, X starten/bestätigen, Kreis zurück, Quadrat Aktionen, Dreieck Details oder „Mehr“,
  Options-Taste Menü („Weboberfläche im Browser öffnen“, „Neu laden“, „Sprache / Language“, „App beenden“, Power-Optionen).
  Die Leiste unten zeigt die gerade gültigen Tasten.
- **Bereiche:** Kühlung (Übersicht, Einstellungen mit Warnungen, Lichtleiste, Spielprofilen, Nachtmodus,
  Übertemperaturschutz, Experte, Selbsttest; Reiter Lüfterkurve mit Regelaufzeichnung; Reiter Verlauf mit
  den letzten 24 Stunden), Spiele (Bibliothek mit Aktionen – Kopieren, Konvertieren,
  Verschieben, Entpacken, Abbild prüfen, Löschen, Extras, Aus-/Einhängen, Spiel beenden –, Spielzeit, Spielstände, Pakete,
  KrakenMount, Disc, Sicherungen, Aufträge), Emulatoren, Dateimanager, Payloads (eigene, geladene, Store, Profile mit
  Editor), System (Konsole, ShadowMountPlus, Speicher, Kühlleistung, Zusatzabfragen, Experte), Profil (Profil, Konto,
  Danke) und Protokoll (App-Protokoll, Kernel-Log live, Gespeicherte).
- **Sprache:** wie die Systemsprache der Konsole (sonst Englisch); Options → „Sprache / Language“ wählt eine der sieben
  Sprachen. Die Texte kommen aus denselben Wörterbüchern wie im Browser.
- **Nur im Browser:** Hochladen vom PC, Herunterladen, Profile als Datei sichern/laden, Links öffnen, die Spieleliste
  durchsuchen, filtern und sortieren. Unter System zeigt die
  Vollbild-App einen QR-Code mit der Adresse der Weboberfläche.
- **Eingaben** über die Bildschirmtastatur (mit ä ö ü ß). **Hintergrundbilder** je Bereich unter System → Speicher →
  Hintergrundbilder; eigene Bilder lädt man in der Weboberfläche hoch, die man aus der Vollbild-App öffnet.

## Kacheln `FAKE86921` (Vollbild) und `FAKE86922` (Browser)

Mit den Kacheln muss die ELF nicht mehr gesendet werden. `FAKE86921.zip` und/oder `FAKE86922.zip` aus der Veröffentlichung
entpacken und die Ordner nach `/data/homebrew/` kopieren (FTP oder Dateimanager); ShadowMountPlus legt dafür Kacheln im
Medien-Bereich an. Beide können nebeneinander liegen. (Ältere Fassungen hießen `PPSA86921`/`PPSA86922`; diese Ordner und
Kacheln löschen – ShadowMountPlus hielt eine offene PPSA-Kachel für ein laufendes Spiel.)

- **`FAKE86921`, die Vollbild-App:** startet die App, falls sie nicht läuft, und zeigt sie im Vollbild mit Controller-Bedienung.
- **`FAKE86922`, die Browser-Kachel:** startet die App, falls nötig (die `eboot.bin` schickt die eingebettete ELF an den Lader
  auf `127.0.0.1:9021`), wartet, bis die Oberfläche antwortet, und öffnet sie über `POST /api/v1/open-ui` im Browser der Konsole.
- Die `eboot.bin` ist ein nativer, signierter PS5-Titel (gebaut mit `tools/make_starter.sh`); die App steckt darin. Nach einem
  Update den Ordner aus der neuen Veröffentlichung kopieren (die Vollbild-App muss dafür geschlossen sein, sonst lehnt FTP ihre
  `eboot.bin` ab).
- **Eine ältere laufende App wird ersetzt:** Beim Antippen vergleicht die Kachel ihre Version (Marke `PS5CC-VERSION:<Version>:`
  in der ELF) mit der laufenden (`app_version` in `GET /api/v1/system`). Ist die laufende älter, tritt die eingebaute an ihre
  Stelle (die Kachel wartet bis 30 s); eine gleiche oder neuere bleibt. Läuft gerade ein **Auftrag**, wird nichts ersetzt
  („Eine neuere App liegt bereit“; nach dem Auftrag noch einmal öffnen).
- **Alte Seite, neue App:** Kommt eine neue ELF, während die Weboberfläche offen ist, steht oben „Neue Version … läuft“ (bei
  gleicher Versionsnummer, aber anderem Bau „Neue Fassung der App läuft“) mit **Seite neu laden** (selbst lädt sie nicht neu,
  eine Eingabe ginge verloren). Ist die ELF in der Vollbild-Kachel älter als die
  laufende App, zeigt die Vollbild-App das gelb neben der Version und bittet einmal, die Kachel neu zu kopieren.
- **Neue Version aus der App (seit 08.12.2026, `src/selfupdate.c`):** Beim Öffnen der Weboberfläche oder der Vollbild-App (seit
  10.12.2026, höchstens alle zehn Minuten) und einmal am Tag (zuerst 90 s nach dem Start) fragt die App
  `api.github.com` nach der neuesten Release (Schalter **Nach neuen PS5 Cooling & System Center Versionen suchen** unter System → Karte
  „App-Aktualisierung“ (seit 12.12.2026, vorher bei der Zieltemperatur), ab Werk an, Feld `update_check`; **Jetzt suchen** fragt sofort). Ist sie neuer, wird in der
  Seitenleiste links unten aus der Versionsnummer der Knopf **Jetzt aktualisieren** (Vollbild-App: ein Eintrag unten in der
  Seitenleiste, dazu die neue Nummer neben der Version im Kopf); oben steht ein Hinweis mit **Was ist neu?**, **Jetzt
  aktualisieren** und **Später** (blendet nur den Hinweis für einen Tag aus, der Knopf bleibt). Ist der Schalter aus, zeigt die App weder Knopf noch Hinweis, auch nicht für eine früher gefundene Version (seit 12.12.2026); nur **Jetzt suchen** zeigt, was es findet. Die Vollbild-App zeigt außerdem
  einmal ein Fenster, ihr Schalter steht unter System → Konsole → App-Aktualisierung. Findet die tägliche Suche eine neue Version, meldet
  die Konsole sie einmal oben links (`ps5tm_notify_plain`, gemerkt als `told_ver` in `update/check.json`; wer die App offen hat, sieht den Knopf und bekommt
  keine Meldung). Jede Suche schreibt eine Protokollzeile mit ihrem Anlass (täglich, beim Öffnen, Knopf): `update_available`, `update_none` oder
  `update_check_failed`. Installiert wird nur nach **Jetzt aktualisieren** und der Rückfrage; sie nennt zuerst unter „Neu in v…“
  die Punkte unter „## Highlights“ des Release-Textes (deutsch, in den anderen Sprachen englisch; Feld `highlights`, auch in
  `update/check.json` gemerkt), dann die Dateiliste: die App-ELF und nur die Kacheln, deren `eboot.bin` schon in `/data/homebrew/FAKE8692x` liegt. Jede Datei wird beim
  Laden gegen die SHA-256-Prüfsumme der Release geprüft, die ELF und jede `eboot.bin` müssen die Marke der neuen Version tragen;
  zu wenig Platz, eine falsche Prüfsumme oder ein kaputtes ZIP brechen ab, ohne etwas zu ersetzen. Die Kacheln werden Datei für
  Datei ersetzt (andere Dateien im Ordner bleiben); die Vollbild-Kachel, solange sie läuft, erst nach ihrem Ende (auch durch die
  neue App, falls die alte vorher endet). Läuft beim Klick ein Auftrag, lehnt die App ab („… Bitte danach noch einmal auf
  „Jetzt aktualisieren“ drücken.“); beginnt einer während des Ladens, wartet sie bis zu 30 Minuten. Dann schickt sie die neue ELF an den Lader
  (`127.0.0.1:9021`), die die alte beendet. Der Lader selbst wird nie ersetzt.
- **Ältere Kopien im Autoloader und im Payload Manager (seit 21.12.2026, `src/selfcopies.c`):** Startet ein Autoloader die App
  nach dem Jailbreak oder der Payload Manager, käme nach einer Aktualisierung beim nächsten Jailbreak wieder die alte Version.
  Die App sucht deshalb nach jeder Suche nach einer neuen Version, 20 s nach ihrem Start und beim Öffnen der Oberfläche (höchstens
  einmal in der Minute) nach älteren Kopien von sich. **Autoloader:** in `/mnt/usb0…7/ps5_autoloader` (nur über das Laufwerkstor)
  und `/data/ps5_autoloader`, nur `.elf`/`.bin` direkt im Ordner, 256 KB bis 96 MB, mit der Versionsmarke der App und älter als
  das Ziel; aus `autoload.txt` liest sie nur, ob und in welcher Zeile die Datei steht. **Payload Manager:** nur über seine
  Schnittstelle `127.0.0.1:8084` (`GET /api/v1/status?id=ps5-cooling-system-center-pro`, Ersetzen mit
  `POST /api/v1/update?slot=…` und dem Kopf `X-PLDMGR-Request: 1`); seine Ordner liest die App nie (Bitte seiner Doku). Kopien,
  die dort von Hand hinzugefügt wurden (`local/…`), aktualisiert diese Schnittstelle nicht. Die App erkennt sie an der Payload-Liste
  (`GET /list_payloads`) und am Dateinamen der Release (`PS5_Cooling_System_Center_v<Version>.elf`) und ersetzt sie mit den Befehlen
  seiner Weboberfläche: Quelle der App eintragen, falls sie fehlt (`/sources_list`, `/sources_add`), dann `/repository_install` mit
  `mode=replace` und `replace_slot`. Der Payload Manager setzt die neue Kopie an denselben Platz seines Autoloaders und löscht erst
  danach die alte; die App liest das Ergebnis zurück. Diese Befehle sind nicht zugesagt (gelesen an 0.6.6) und können sich ändern:
  Bei jeder unerwarteten Antwort bricht die App mit einer Meldung ab. Ist seine Schnittstelle ausgeschaltet oder stehen schon zwei
  Kopien der App in seinem Autoloader, ändert sie nichts. Die Einstellung für mehrere Quellen schaltet sie nicht um. Die Frage nach
  **Jetzt aktualisieren** nennt jede Kopie mit einem angehakten Kästchen (Browser und Vollbild-App); die Wahl legt die alte
  Version mit der geprüften ELF in `update/keep/copies.json` ab, die neue ersetzt die angehakten Kopien etwa 20 s nach ihrem
  Start und meldet das Ergebnis auch als Meldung der Konsole. Kam die neue Version ohne Wahl (von einer älteren Version
  aktualisiert, ELF von Hand gesendet), fragt sie selbst (Browser: Hinweis mit **Ersetzen …** / **Nicht ersetzen**,
  Vollbild-App: ein Fenster mit Kästchen) und lädt für die Autoloader-Ordner ihre eigene ELF über
  `releases/tags/v<Version>` noch einmal von GitHub (SHA-256 des Anhangs geprüft). **Ersetzen:** die neue Datei als
  `.ps5cc-<Name>.part` neben die alte, zurücklesen und SHA-256 vergleichen, dann `autoload.txt` (nur die Zeile mit dem alten
  Namen, wenn die Versionsnummer im Dateinamen steht und der Name sich deshalb ändert; auf einem USB-Stick ohne Rücksicht auf
  Groß- und Kleinschreibung, wie der Autoloader dort sucht), zuletzt die alte Datei weg; eine Kopie, die sich seit der Suche
  geändert hat, bleibt. Lässt sich `autoload.txt` nicht ganz lesen oder nicht schreiben, bleiben die alte Datei und ihre Zeile,
  die neue Datei geht wieder. Wurde ein Ersetzen abgebrochen (App beendet, Ruhemodus), macht der nächste Versuch weiter: Eine
  neue Datei, die schon an ihrem Platz liegt (gleiche Größe, Marke der neuen Version), wird genommen; eigene Reste
  (`.ps5cc-*.part` ab 10 Minuten Alter, `<Name>.ps5cc-old`) räumt die Suche weg, eine zur Seite getretene Datei, deren Ersatz
  fehlt, kommt zurück. Andere Dateien und Zeilen fasst die App nie an. **Nicht ersetzen** und jedes nicht angehakte Kästchen
  gelten für diese Version, aber nur für die Kopien, die gezeigt wurden: Eine Kopie, die die Suche vor dem Update nicht fand
  (der Payload Manager antwortete zu spät, ein Stick kam später), fragt die neue Version selbst. Die Frage nach der neuen
  Version wartet bis zu 15 s auf die Suche nach den Kopien; endet sie später, kommen die Kästchen in das offene Fenster dazu
  (Vollbild-App). Protokoll: `copies_found`, `copies_replaced`, `copies_not_replaced`, `copies_elf`, `copies_decision`,
  `copies_old_left`.
- **Nur die ELF, keine Kachel:** Liegt keiner der beiden Ordner in `/data/homebrew` und gibt es keine Kachel, legt die App etwa
  eine Minute nach dem Start einmal selbst eine einfache Medien-Kachel `PSCC69690` an, die nur die Weboberfläche öffnet
  (Notiz `tile-auto` im Datenordner; die App muss trotzdem nach jedem Neustart der Konsole gesendet werden). Wird diese
  Kachel im Menü der PS5 gelöscht, legt die App sie beim nächsten Senden der ELF wieder an (seit 30.11.2026; vorher blieb sie
  weg, bis man `tile-auto` von Hand löschte).

## Tasten am Controller im Browser

Im Browser der Konsole wechseln **L1** und **R1** zur vorherigen und nächsten Seite, **L2** und **R2** rollen die Seite um
knapp eine Bildschirmhöhe. Der Browser meldet diese Tasten als F5 bis F8; die Seite fängt sie ab, ein Neuladen lösen sie nicht
aus. Die Gamepad-Schnittstelle des Browsers liefert auf der PS5 nichts.

Die **Kreis-Taste** kommt als Escape an und geht Schritt für Schritt zurück (seit 08.12.2026): Zuerst schließt sie, was offen
ist (Fenster, Infokasten, Menü, Aufgeklapptes, die Suche im Dateimanager), im Dateimanager geht sie danach wie „↑ Hoch“ eine
Ebene nach oben, bis zum Anfang des Orts (der verlassene Ordner bekommt den Fokus). Ist nichts mehr offen, erscheint „Browser
schließen?“. Ein kurzer Druck schließt diese Meldung wieder; um den Browser zu schließen, die Taste lange gedrückt halten (erkannt wird das nach 1 s): Die Seite ruft dann
`POST /api/v1/browser/close`, und die App holt den Startbildschirm nach vorn (die Seite selbst kann den Browser nicht schließen,
`window.close()` wirkt dort nicht). Wurde der Browser aus der Vollbild-App geöffnet (Adresse mit `?vollbild=1`, für den Besuch
gemerkt), schickt die Seite `{"back":"fullscreen"}`, und nach dem Startbildschirm kommt wieder die Vollbild-App nach vorn, wie ein
Spiel nach dem Wechsel (seit 12.12.2026; vorher wirkte sie mit geschlossen). Gehalten schickt der Browser alle ~80 ms einen weiteren Druck, das Loslassen meldet er; ein
langer Druck zählt nur, wenn die Taste so belegt noch gedrückt ist. Geht der Browser trotzdem selbst einen Schritt zurück, fängt
ein eigener Eintrag im Verlauf das ab. Beim Laden und bei den ersten Drücken steht eine Zeile `ui_otaste` im Protokoll (höchstens
15 je Besuch). Am Handy und PC bleibt Escape, wie es war.

Die **Quadrat-Taste** wechselt zwischen dem Fenster und dem ganzen Fernseher (seit 17.12.2026), solange die Seite über die Kachel, die
Vollbild-App oder den Knopf „Vollbild“/„Fenster“ oben rechts geöffnet wurde; die Seite bleibt dabei, wie sie ist. Der Knopf öffnet sie
neu und schlägt denselben Reiter wieder auf. Die App ändert dafür einige Werte im laufenden Menü der Konsole, nur im Arbeitsspeicher
(`src/webfull.c`); nach einem Neustart der Konsole ist alles wie vorher. Nach dem Ruhemodus lädt das Menü seinen Teil für den Browser erst
wieder, wenn ein Browser aufgeht. Fehlt die Quadrat-Taste deshalb beim Öffnen, öffnet die App die Seite zuerst auf dem üblichen Weg,
sucht nach, sobald sie da ist, und öffnet sie dann einmal neu mit der Taste (Protokoll `webfull_plain`, `webfull_late`; seit 18.12.2026).
Ein Suchergebnis ohne Quadrat-Taste behält sie nicht, das nächste Öffnen sucht wieder. Findet sie die Stellen auf einer Firmware nicht, ändert sie
nichts, die Seite öffnet sich im Fenster, und der Knopf verschwindet nach dem ersten Versuch.

Die Browser-Kachel öffnet die Seite immer unter einer neuen Adresse (`/?t=…`), und die Seite lädt ihre Skripte mit der Kennung
ihres Baus (`?b=…`): Der Browser der Konsole zeigte sonst nach einer neuen ELF mit gleicher Versionsnummer die gespeicherte
Seite. Stammt eine offene Seite aus einem anderen Bau als die laufende App (`app_build` in `/api/v1/system`), zeigt sie „Neue
Fassung der App läuft“.

## Bildschirmanzeige auf der Konsole

Beim Start meldet sich die App oben links (einzeilig, ohne Ton) mit Version, IP-Adresse und Port. Weitere Meldungen kommen bei
Warnungen und Fehlern sowie am Ende längerer Aufträge.

**Anzeige per Mikrofon-Taste** (Schalter im Reiter System, Karte „Weitere Einstellungen“, seit 12.12.2026; vorher auf der Kühlungsseite; Vollbild-App: System → Weitere Einstellungen): Die Mikrofon-Taste **zweimal kurz hintereinander** zeigt
oben links Prozessortemperatur und Lüfterdrehzahl, auch ohne offene Oberfläche (höchstens alle 5 s). Das Mikrofon ist danach
wie vorher. Ein Payload darf den Controller nicht lesen; die App wertet die Kernelzeile `MicMuteKeyPressed` aus (ab Firmware
10.01), auf älterer Firmware `onPostUmmStatusChanged`, die auch bei Headset- oder Party-Wechseln kommen kann.

**Spiel im Hintergrund pausieren** (Schalter im Reiter System, Karte „Weitere Einstellungen“, ab Werk an; Vollbild-App: System → Weitere Einstellungen): Geht
ein Spiel in den Hintergrund und ist der Startbildschirm vorn, pausiert die App es selbst. Das verhindert die Fehlermeldung
„Device busy“ beim Antippen einer Kachel der App (die Konsole scheiterte sonst beim Pausieren, und ShadowMountPlus gab in dieser
Zeit die Einhängung der Kachel frei). Nur für echte Spiele (PPSA/CUSA, nie eine Kachel der App oder eine Medien-App), nur wenn
der Startbildschirm selbst vorn ist, einmal je Aufenthalt im Hintergrund und nur, solange ShadowMountPlus antwortet; ein kleines
Hilfsprogramm (`src/helper/bgpause_helper.c`) ruft dafür die Konsole auf. Protokoll `bg_pause`, `bg_pause_skip`,
`bg_pause_failed`.

**Browser-App im Vollbild öffnen** (Schalter „Im Vollbild öffnen“ im Reiter System, Karte „Weitere Einstellungen“, ab Werk aus;
Vollbild-App: System → Weitere Einstellungen → „Browser-App im Vollbild öffnen“; seit 17.12.2026): Die Browser-Kachel und der Weg aus
der Vollbild-App öffnen die Seite gleich über den ganzen Fernseher statt im Fenster. Gilt nur für den Browser der Konsole, nicht für
Handy und PC. Kennt die App das Menü der Firmware nicht, bleibt es beim Fenster. Umschalten mit der Quadrat-Taste, siehe
[Tasten am Controller im Browser](#tasten-am-controller-im-browser).

Ein dauerhaft eingeblendetes Overlay wie bei etaHEN ist von außen nicht möglich (dafür müsste die App den Renderer des Spiels
hooken); die Systembenachrichtigung erscheint zuverlässig über Spielen und Menüs.

## Zugriff und Sicherheit im Heimnetz

Die Weboberfläche ist im Heimnetz offen erreichbar – jedes Gerät im selben Netz kann lesen **und** ändern. Das ist bewusst so:
Die Konsole steht im eigenen LAN, und eine Kennwortabfrage brachte dort nur eine Hürde. Wer das anders braucht, setzt die
**Bind-Adresse** (`bind_address`, Kühlung → Expertenansicht → Erweiterte Einstellungen) auf `127.0.0.1`; dann antwortet der Server nur der Konsole selbst. Die neue Adresse gilt sofort. Gehört sie der Konsole nicht, lauscht die Weboberfläche auf allen Adressen (Protokollzeile `http_bind_address_unavailable`); lässt sich der Anschluss aus einem anderen Grund nicht binden, sagt die Oberfläche es und die Einstellung gilt nach dem nächsten Start der App.

ShadowMountPlus nimmt ab 1.7beta8 ebenfalls Anfragen aus dem ganzen Heimnetz an (Port 10101, ohne Anmeldung); wer das nicht
möchte, setzt in dessen `config.ini` `api_bind_address=127.0.0.1` (die App spricht es ohnehin über `127.0.0.1` an).
**Kraken Mount** (Port 8097, nur eingeschaltet) und **Dump Forge** (Port 8095, nur während eines Auftrags) sind Programme anderer
Autoren; sie lauschen im ganzen Heimnetz und prüfen weder `Host` noch `Origin`. Wer das nicht will, lässt Kraken Mount aus.

Offen heißt nicht „für jede Webseite“: Eine fremde Seite im Browser eines Geräts im Heimnetz könnte dessen Verbindungen zur
Konsole mitbenutzen. Der Server weist deshalb ab, was erkennbar von einer fremden Webseite kommt:

- Der `Host` muss eine IP-Adresse, `localhost` oder ein Name mit einer Heimnetz-Endung sein, die es im öffentlichen DNS nicht
  gibt (`.local`, `.lan`, `.home`, `.home.arpa`, `.internal`, `.localdomain`, `.intranet`) – Schutz vor DNS-Rebinding. Namen
  ohne Punkt und `.fritz.box` gelten nicht; dann die IP-Adresse der Konsole nehmen (sonst Fehler 403 mit Hinweis).
- Bei allem außer Lesen muss ein mitgeschickter `Origin` dieselbe Adresse nennen; Browser schicken ihn dabei immer mit. Werkzeuge
  ohne `Origin` (curl, Skripte, die Kacheln) funktionieren normal.
- Nennt der Browser selbst eine fremde Seite (`Sec-Fetch-Site` `cross-site` oder `same-site`), wird jede API-Anfrage abgelehnt, auch
  das Lesen. Das tun Browser nur bei `https://` und `localhost`, nicht bei der IP-Adresse der Konsole. Dort kann eine fremde Seite eine
  Leseanfrage auslösen, die Antwort aber nicht sehen; ändern lässt sich so nichts.
- Höchstens 24 gleichzeitige Verbindungen (ein Browser braucht etwa sechs); wer Kopfzeilen nicht in 15 s bzw. den Inhalt nicht
  in 20 s schickt, wird getrennt. Die Seite kommt mit einer Content-Security-Policy (kein Skript von außen, kein Einbetten).

## Weboberfläche nach einem Netzwerkwechsel

Wird das WLAN aus- und eingeschaltet oder das Kabel gezogen, beendet die Konsole mitunter den Zugang der Weboberfläche, obwohl
App und Lüftersteuerung weiterlaufen. Die App versucht deshalb nach zehn Sekunden Leerlauf eine Verbindung zur eigenen Adresse;
wird sie abgelehnt, öffnet sie einen neuen Zugang (Protokoll `http_listener_refused`).

## Sprache der Oberfläche

Oben rechts: **Auto (System), Deutsch, English, Italiano, Español, Français, Русский, Svenska**. **Auto** (ab Werk) übernimmt die
Sprache des Browsers – im Browser der PS5 die der Konsole –, sonst Englisch. Die eigene Wahl speichert der Browser
(`localStorage`, Schlüssel `lang`); Zahlen, Datum und Uhrzeit folgen ihr. Die Quelltexte sind deutsch; jede andere Sprache lädt
ein Wörterbuch (`/lang/<xx>.json`). Seltene Meldungen der Konsole können deutsch bleiben, ebenso die Texte, die die Konsole auf
dem Fernseher einblendet. Lücken bitte als Issue („Translation“) melden; zum Ergänzen siehe
[ENTWICKLUNG.md](ENTWICKLUNG.md#übersetzungen). Handbuch und FAQ gibt es in allen sieben Sprachen in der App.

## Einstellungen

Alles steht in `/data/PS5-Cooling-Center/config.json` und gilt nach jedem Start wieder; eine unbrauchbare Datei wird
beiseitegelegt und die Standardwerte gelten. Läuft die App nicht, greift nichts davon – dann regelt die PS5 den Lüfter mit ihrer
eigenen Kennlinie. Die ganze Konfiguration lässt sich unter System → Expertenansicht exportieren und importieren; das
Web-Profil und die Spielprofile auf der Seite Profil. Die Felder sind in [API.md](API.md#konfiguration) beschrieben.

## Credits

Die Seite **Credits** dankt den Entwicklern, deren Arbeit in der App steckt, und weiteren Entwicklern der Community: je eine
Karte mit Profilbild (in der App eingebaut), Name, Dank und Links. Die Links zu GitHub sind nur anklickbar, wenn der Browser
Internet hat (er lädt dafür einmal ein kleines Symbolbild von github.com); sonst stehen sie grau da. Die vollständige Liste
steht in der [README](../README.de.md#credits-und-danksagung).
