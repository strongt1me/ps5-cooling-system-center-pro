<div align="center">

<img src="docs/images/header.jpg" alt="PS5 Cooling &amp; System Center - Pro" width="860">

# PS5 Cooling & System Center - Pro

**Lüftersteuerung, Temperaturüberwachung und Systemzentrale für die gejailbreakte PlayStation 5,<br>bedienbar im Browser (Konsole, Handy, PC) oder als Vollbild-App auf dem Fernseher mit dem Controller, in sieben Sprachen.**

![Version](https://img.shields.io/badge/Version-2.17.6-1f6feb)
![Firmware](https://img.shields.io/badge/FW-1.00%20bis%2014.42%20Support-2ea44f)
![Lizenz](https://img.shields.io/badge/Lizenz-GPL--3.0--or--later-blue)
![Plattform](https://img.shields.io/badge/Plattform-PS5%20Payload-003791)
![Sprachen](https://img.shields.io/badge/Sprachen-DE%20%C2%B7%20EN%20%C2%B7%20IT%20%C2%B7%20ES%20%C2%B7%20FR%20%C2%B7%20RU%20%C2%B7%20SV-lightgrey)

[Funktionen](#funktionen) · [Schnellstart](#schnellstart) · [Voraussetzungen](#voraussetzungen) · [Bedienung](#bedienung) · [Dokumentation](#dokumentation) · [Rechtliches](#rechtliches-und-haftungsausschluss) · [Credits](#credits-und-danksagung)

**Deutsch** · [English](README.md) · [Italiano](README.it.md) · [Español](README.es.md) · [Français](README.fr.md) · [Русский](README.ru.md) · [Svenska](README.sv.md)

<img src="docs/images/kuehlung.jpg" alt="Kühlung: Temperatur, Lüfter, laufendes Spiel, Zieltemperatur und Betriebsart" width="860">

</div>

Ein Homebrew-Payload (ELF), das die Temperatursensoren der PS5 liest, den Lüfter nach einer ruhigen, einstellbaren Komfortkurve regelt und eine Browser-App sowie eine Vollbild-App mitbringt. Dazu kommen Spiele-, Datei-, Payload- und Profilverwaltung. Alles läuft auf der Konsole selbst, ohne PC und ohne Internet.

## Zwei Oberflächen

Dieselbe App, zwei Arten der Bedienung. Die Vollbild-App kann fast alles, was die Browser-App kann; nur Dateien hoch- und herunterladen geht allein im Browser.

<table>
  <tr>
    <td width="50%"><img src="docs/images/kuehlung.jpg" alt="Browser-App: Kühlung"></td>
    <td width="50%"><img src="docs/images/vollbild-kuehlung.jpg" alt="Vollbild-App: Kühlung"></td>
  </tr>
  <tr>
    <td valign="top">
      <h3>🌐 Browser-App</h3>
      Im Browser der Konsole oder von Handy und PC im Heimnetz: <code>http://&lt;PS5-IP&gt;:8086</code>. Als Kachel <b>FAKE86922</b> öffnet ein Tipp den Browser der Konsole mit der App. Vier Designs, sieben Sprachen, Handbuch und FAQ eingebaut.
    </td>
    <td valign="top">
      <h3>📺 Vollbild-App</h3>
      Die Kachel <b>FAKE86921</b> im Medien-Bereich der Konsole füllt den Fernseher und wird nur mit dem Controller bedient, ganz ohne Browser. L1/R1 wechseln die Seite, L2/R2 die Ansicht, <b>X</b> öffnet oder startet, <b>Dreieck</b> zeigt mehr, <b>Quadrat</b> öffnet die Aktionen.
    </td>
  </tr>
</table>

## Funktionen

<table>
  <tr>
    <td width="33%" valign="top">
      <h3>🌡️ Kühlung</h3>
      Ruhige Lüfterregelung auf eine Zieltemperatur (50–91 °C), Betriebsarten, Profile pro Spiel (mit Vorschlägen aus den eigenen Sitzungen und ihrer gemessenen Wirkung), Nachtmodus mit leiserem Ziel, Lüfter-Selbsttest, Sicherheitsrampe und Lüfterwächter.
    </td>
    <td width="33%" valign="top">
      <h3>📊 Messwerte</h3>
      Prozessor, Hauptchip, Grafik (Pro), Lüfter, Kernlast, Takt, Stromschienen, Bildrate und Controller-Akku, mit Verläufen.
    </td>
    <td width="33%" valign="top">
      <h3>🎮 Spiele</h3>
      Starten, beenden, kopieren, verschieben, löschen, in exFAT/ffpkg/ffpfsc/FPKG umwandeln, LZ4- und zstd-Pakete, APR-EMU, PlayGo. Ansicht groß (Standard) oder kompakt.
    </td>
  </tr>
  <tr>
    <td valign="top">
      <h3>💾 Spielen ohne Installation</h3>
      PS5-FPKG, PS4-Fake-PKGs, Spielordner und Abbilder, mit dem eingebauten Kraken Mount (quer3q).
    </td>
    <td valign="top">
      <h3>📦 Pakete & Spielstände</h3>
      PKG finden, aufteilen und installieren; Spielstände sichern, zurückspielen und als ZIP auf eine andere Konsole übertragen; Spielzeit mit Temperaturen.
    </td>
    <td valign="top">
      <h3>📁 Dateien & Payloads</h3>
      Dateimanager für Konsole und Laufwerke (auch NTFS) mit Suche; Payloads aus zwei Listen herunterladen (eine davon die des Payload Managers), starten, beenden und als Profile nacheinander laden.
    </td>
  </tr>
  <tr>
    <td valign="top">
      <h3>🖥️ System & Protokoll</h3>
      Modell, Firmware, Netzwerk, Bildschirm; Ereignisprotokoll und Kernel-Log live mit Aufnahme.
    </td>
    <td valign="top">
      <h3>🕹️ Bedienung am Controller</h3>
      L1/R1 wechseln die Seite, L2/R2 scrollen; Mute-Taste zweimal zeigt Temperatur und Lüfter auf dem Fernseher.
    </td>
    <td valign="top">
      <h3>🚀 Starter-Kacheln</h3>
      Zwei Ordner für <code>/data/homebrew</code>: <code>FAKE86921</code> startet die Vollbild-App, <code>FAKE86922</code> öffnet die Browser-App.
    </td>
  </tr>
</table>

### Ansichten der Browser-App

<table>
  <tr>
    <td width="50%"><img src="docs/images/spiele.jpg" alt="Spiele-Bibliothek"></td>
    <td width="50%"><img src="docs/images/spiele-gross.jpg" alt="Spiele in großer Ansicht"></td>
  </tr>
  <tr>
    <td align="center"><sub>Spiele: Bibliothek in kompakter Ansicht mit Starten, Kopieren, Konvertieren</sub></td>
    <td align="center"><sub>Spiele in großer Ansicht (Standard): große Titelbilder, Knöpfe mit Beschriftung (auf der Seite Spiele umschaltbar)</sub></td>
  </tr>
  <tr>
    <td><img src="docs/images/spielzeit.jpg" alt="Spielzeit"></td>
    <td><img src="docs/images/dateimanager.jpg" alt="Dateimanager"></td>
  </tr>
  <tr>
    <td align="center"><sub>Spielzeit mit Tagesübersicht und Temperaturen</sub></td>
    <td align="center"><sub>Dateimanager für Konsole und USB-Laufwerke</sub></td>
  </tr>
  <tr>
    <td><img src="docs/images/payloads.jpg" alt="Payloads"></td>
    <td><img src="docs/images/system.jpg" alt="System"></td>
  </tr>
  <tr>
    <td align="center"><sub>Payloads: Profile, laufende und gespeicherte</sub></td>
    <td align="center"><sub>System: Konsole, Netzwerk, Bildschirm</sub></td>
  </tr>
</table>

<details>
<summary><b>Weitere Ansichten</b> (Kühlung im Detail, Spielstände, Pakete, Profil, Protokoll, Handy)</summary>
<br>
<table>
  <tr>
    <td width="50%"><img src="docs/images/kuehlung-diagramme.jpg" alt="Lüfterkurve, Temperaturverlauf und Sensoren"></td>
    <td width="50%"><img src="docs/images/spielstaende.jpg" alt="Spielstände sichern"></td>
  </tr>
  <tr>
    <td><img src="docs/images/pakete.jpg" alt="Pakete installieren"></td>
    <td><img src="docs/images/profil.jpg" alt="Profil mit 30 eingebauten Profilbildern"></td>
  </tr>
  <tr>
    <td><img src="docs/images/protokoll.jpg" alt="Protokoll"></td>
    <td align="center"><img src="docs/images/kuehlung-mobil.jpg" alt="Kühlung auf dem Handy" width="240"></td>
  </tr>
</table>
<sub>Alle Bilder mit Beispieldaten und erfundenen Spielen, aufgenommen mit Version 1.99.0.</sub>
</details>

### Ansichten der Vollbild-App

<table>
  <tr>
    <td width="50%"><img src="docs/images/vollbild-spiele.jpg" alt="Vollbild-App: Spiele"></td>
    <td width="50%"><img src="docs/images/vollbild-dateien.jpg" alt="Vollbild-App: Dateimanager"></td>
  </tr>
  <tr>
    <td align="center"><sub>Spiele: Bibliothek mit Starten, Details und Aktionen</sub></td>
    <td align="center"><sub>Dateimanager: ein Ordner auf dem USB-Laufwerk</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/images/vollbild-payloads.jpg" alt="Vollbild-App: Payloads"></td>
    <td width="50%"><img src="docs/images/vollbild-spielzeit.jpg" alt="Vollbild-App: Spielzeit"></td>
  </tr>
  <tr>
    <td align="center"><sub>Payloads: laufende ansehen und beenden</sub></td>
    <td align="center"><sub>Spielzeit mit Tagesübersicht</sub></td>
  </tr>
</table>
<sub>Alle Bilder mit Beispieldaten und erfundenen Spielen, aufgenommen mit Version 1.99.0.</sub>

<details>
<summary><b>Alle Funktionen im Detail</b></summary>

**Kühlung**
- Hält eine Zieltemperatur (Standard 66 °C, einstellbar 50–91 °C) mit gleitendem Mittelwert, Totzone und Trend und ändert die Drehzahl nur in kleinen Schritten.
- Betriebsarten leise, ausgewogen und kühl, Schnellwahl und eigene Regeln je Spiel.
- Ab der Sicherheitstemperatur (Standard 78 °C) wird der Lüfter kräftig hochgefahren; ein eigener Lüfterwächter gibt ihn an die Konsole zurück, wenn die Regelung hängt, und hält bei Übertemperatur volle Kühlung. Ohne App regelt die Konsole selbst.
- Nachtmodus: Zwischen zwei Uhrzeiten gilt ein leiseres Nachtziel; die Uhrzeit ist die des Geräts, auf dem die Seite offen ist.
- Übertemperaturschutz (ab Werk aus, von dir einzuschalten): schaltet die Konsole aus, wenn der heißeste Sensor 15 Sekunden auf 95 °C bleibt oder 5 Minuten auf 85 °C, obwohl der Lüfter schon voll läuft; beide Grenzen sind einstellbar, zehn Sekunden vorher kommt eine Warnung.
- Lüfter-Selbsttest per Knopf und gelernte Mindestdrehzahl der Konsole (20 % im Leerlauf, 34 % im Spiel), die in der Diagnose steht.

**Spiele**
- Starten (aus dem Konsolen-Browser schließt sich die Seite sofort), beenden, löschen (fragt zuerst), mit ShadowMountPlus verschieben oder entpacken; auf ein anderes Laufwerk kopieren, als Spiel für ShadowMountPlus (`homebrew`), für Kraken Mount (`Kraken-Games`) oder als Sicherung.
- Ohne PC in exFAT-, ffpkg- und ffpfsc-Abbilder umwandeln (dieselben drei Ziele); alles wird zurückgelesen und geprüft, mit `.sha256`-Datei; unsignierte PS5- und PS4-Programmdateien werden fake-signiert. Dazu ein Debug-FPKG (`.pkg`) für Kraken Mount, geschrieben vom eingebauten Dump Forge (quer3q).
- LZ4- und zstd-Pakete, AMPR-Index, APR-EMU (ampr_emu und AMPR EMU NG), PlayGo-Stub und DLC-Module pro Spiel, Abbilder prüfen, entpacken und reparieren.
- KrakenMount: FPKG, Spielordner und Abbilder aus den Ordnern `Kraken-Games` ohne Installation spielen, mit Kraken Mount von quer3q (eingebaut, ab Werk aus). Ab Kraken Mount 0.5.0 auch PS4-Spiele: fake-signierte PS4-Spielpakete (`.pkg`), PS4-Spielordner und Abbilder, von jedem Laufwerk (interne SSD, USB oder M.2). Spiele, die in früheren Versionen der App PS4Mount angemeldet hat, übergibt ein Knopf im Reiter an Kraken Mount (Spiel, Updates und DLC kommen nach `Kraken-Games`). Ein Lämpchen im Reiter zeigt, welches Programm welche Ordner hat. Zusammen mit ShadowMountPlus gilt:
  - **ShadowMountPlus läuft, Kraken Mount ist in der App eingeschaltet:** Beide laufen nebeneinander. ShadowMountPlus nutzt die üblichen Spielordner (`homebrew`, `etaHEN/games`), Kraken Mount nur die Spiele in den Ordnern `Kraken-Games`.
  - **Kraken Mount in der App eingeschaltet, ShadowMountPlus nicht geladen:** Kraken Mount startet auch die Spiele aus `homebrew` und `etaHEN/games`.
  - **Kraken Mount separat als Payload gesendet (in der App nicht eingeschaltet):** Es darf nicht neben ShadowMountPlus laufen, sonst funktioniert Kraken Mount nicht und startet keine Spiele.
- Disc: zeigt, welche Disc im Laufwerk liegt (PS2/PS3/PS4/PS5, Titelkennung), legt von PS2-DVDs und PS3-Discs ein Abbild mit CRC-32, MD5 und SHA-1 an, auf Wunsch geprüft gegen Redump (nach ps-disc-detect), und dumpt von Disc installierte PS5- und PS4-Spiele als Sicherung auf ein Laufwerk.
- Spielzeit mit Temperaturen, Spielstände sichern, zurückspielen und auf eine andere Konsole übertragen, Pakete finden, aufteilen und installieren, Verlauf aller Vorgänge.

**Verwaltung**
- Dateimanager: ansehen, bearbeiten, herunter- und hochladen (auch ganze Ordner), Ordner anlegen, umbenennen, kopieren, verschieben, löschen – überall, mit Geschwindigkeit und Restzeit beim Kopieren; Löschen fragt zuerst und nennt, was weggeht. Suche nach Namen im Ordner oder darunter (auch auf dem ganzen Laufwerk), und Ordner mit einer Titel-ID als Namen zeigen den Titel des Spiels.
- NTFS-Laufwerke (Windows): NTFS-Sticks und -Festplatten im Dateimanager lesen und beschreiben (hochladen, Ordner anlegen, kopieren, verschieben, löschen; nicht umbenennen oder ersetzen), auswerfen ohne ShadowMountPlus (Treiber aus PS5-NTFS-BROWSER von abcde6543).
- Emulatoren: die Emulatoren aus dem Katalog des ProsperoStore (signiert, mit Prüfsumme) auf die interne SSD, M.2 oder USB laden; ShadowMountPlus legt die Kachel auf dem Startbildschirm an, starten und löschen geht auch in der App.
- Payloads: laufende ansehen und beenden, eigene `.elf` aus einem Ordner oder vom USB-Stick starten, Profile als Startfolge; die Payloads aus der Liste des Payload Managers von itsPLK und aus der Liste von strongt1me herunterladen und aktualisieren (mit SHA-256-Prüfung).
- Profil: Anzeigename und Profilbild (30 eingebaute Bilder oder eigene Datei); Offline-Konto aktivieren (wie OffAct) und Fake-Anmeldung schreiben (np-fake-signin von earthonion).
- Design: Standard, Hell, Dunkel und Optimal (am schnellsten gezeichnet, gedacht für den Fernseher); jedes Gerät merkt sich seine Wahl.
- System: Modell, Firmware, Laufzeit, Speicher, Netzwerk; Rohsensoren und Diagnose im Expertenmodus.
- Kopfzeile auf jeder Seite: Ruhemodus, Neu starten, Ausschalten, abgesicherter Modus (je ein Klick).

**Technik**
- Eigener HTTP-Server ohne Fremdbibliothek, dokumentierte [JSON-Schnittstelle](docs/API.md), Einstellungen unter `/data/PS5-Cooling-Center/config.json`.
- Wenig Zugriff aufs Internet. Von selbst fragt die App nur bei GitHub, ob es eine neue Version von ihr gibt: kurz nach dem Start, einmal am Tag und beim Öffnen (höchstens alle zehn Minuten). Abschalten lässt sich das unter System → App-Aktualisierung. Alles andere lädt sie nur, wenn du es öffnest oder drückst: den Katalog auf der Seite „Emulatoren“ (prosperostore.net oder dessen Kopie bei GitHub), Payload-Listen und Payloads, App-Updates und eine neuere Fassung von AMPR EMU NG. Kraken Mount und Dump Forge stecken in der App und werden nicht nachgeladen. Sonst spricht die App nur mit Programmen auf der Konsole und mit den Browsern im Heimnetz.

</details>

## Schnellstart

1. Aus den [Releases](../../releases) die Datei `PS5_Cooling_System_Center_v<Version>.elf` laden.
2. An die Konsole senden (ELF-Lader, Port **9021**), zum Beispiel:
   ```bash
   nc -q0 <PS5-IP> 9021 < PS5_Cooling_System_Center_v2.17.6.elf
   ```
3. Im Browser öffnen: **`http://<PS5-IP>:8086`** (die Adresse zeigt auch die Meldung oben links auf dem Fernseher).

> [!TIP]
> **Ohne Senden starten:** `FAKE86921.zip` (Vollbild-App mit Controller) und/oder `FAKE86922.zip` (Weboberfläche im Browser) aus dem Release entpacken und die Ordner nach `/data/homebrew/` kopieren. ShadowMountPlus legt die Kacheln an (läuft es nicht, das eingeschaltete Kraken Mount); ein Tipp startet die App.

> [!IMPORTANT]
> Es darf immer nur **eine** Instanz laufen, sonst regeln zwei Programme gegeneinander am Lüfter. Eine alte Instanz lässt sich auf der Seite „Payloads“ beenden. Mehr in der [LIESMICH](docs/LIESMICH.txt).

> [!WARNING]
> **ShadowMountPlus und Kraken Mount:** Mit dem in der App eingeschalteten Kraken Mount läuft ShadowMountPlus problemlos daneben (Einzelheiten bei KrakenMount in der Funktionsliste). Eine Kraken-Mount-ELF, die du selbst an die Konsole sendest, darf **nicht** neben ShadowMountPlus laufen: Sie würde nicht funktionieren und keine Spiele starten. Beende erst ShadowMountPlus oder schalte Kraken Mount stattdessen in der App ein.

## Voraussetzungen

| | |
| --- | --- |
| **Konsole** | PS5 mit Jailbreak und ELF-Lader auf Port 9021 ([elfldr](https://github.com/ps5-payload-dev/elfldr) o. ä.) |
| **Firmware** | **FW 1.00 bis 14.42 Support** |
| **Getestet** | PS5 Pro (CFI-7021) und PS5 Slim (CFI-2116), Firmware 12.00; laut mehreren Nutzern auch 4.xx bis 10.xx und 13.60 |
| **Lüfter** | [kstuff](https://github.com/EchoStretch/kstuff-lite) (ohne laufen Sensoren und Oberfläche, die Regelung nicht) |
| **Netzwerk** | Browser im selben Netz, oder der Browser der Konsole selbst |
| **Optional** | [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus) für Verschieben, Entpacken und die Starter-Kacheln; ohne es spielt das eingebaute Kraken Mount dessen Ordner |

<details>
<summary>Firmware und SDK im Detail</summary>

Die ELF ist mit dem PS5-Payload-SDK **v0.52** und dessen neuestem Startcode (23.12.2026) gebaut, der jede Firmware **von 1.00 bis 14.42** kennt. Eine Firmware, die der Startcode nicht kennt, kommt nicht bis `main()`: Das Programm startet dann gar nicht und schreibt nichts ins Protokoll. Die Grafiktemperatur gibt es nur auf der Pro.
</details>

## Bedienung

| Seite | Inhalt |
| --- | --- |
| **Kühlung** | Status, Verlauf, Sensoren, Zieltemperatur, Betriebsart, Profile pro Spiel mit Vorschlägen |
| **Spiele** | Bibliothek, Spielzeit, Spielstände, Pakete, KrakenMount, Disc (mit Laufwerk), Sicherungen, Verlauf |
| **Dateimanager** | Ordner der Konsole und der Laufwerke (auch NTFS), Suche |
| **Payloads** | laufende, gespeicherte und auf USB liegende Payloads, Profile, Payloads herunterladen |
| **System** | Konsole, Speicher, Netzwerk, Diagnose |
| **Profil** | Anzeigename, Profilbild, Offline-Konto, Fake-Anmeldung |
| **Protokoll** | Ereignisse der App und Kernel-Log live |
| **Credits** | Dank an die Entwickler; dazu **Handbuch** und **FAQ** in sieben Sprachen |

**Am Controller (Browser der Konsole):** L1 / R1 vorherige / nächste Seite · L2 / R2 nach oben / unten scrollen · Mute-Taste zweimal: Temperatur und Lüfter auf dem Fernseher.

> [!WARNING]
> Die Oberfläche hat **keine Anmeldung**: Jedes Gerät im Heimnetz kann lesen und ändern. Keine Portweiterleitung auf Port 8086 einrichten. Wer nur den Browser der Konsole zulassen will, setzt `bind_address` auf `127.0.0.1`. Details im [Handbuch](docs/HANDBUCH.md#zugriff-und-sicherheit-im-heimnetz) und in der [Sicherheitsrichtlinie](SECURITY.md).

## Dokumentation

| Dokument | Inhalt |
| --- | --- |
| [Handbuch](docs/HANDBUCH.md) | Bedienung im Detail (auch in der App, in sieben Sprachen) |
| [API](docs/API.md) | Alle Endpunkte und Konfigurationsfelder |
| [Entwicklung](docs/ENTWICKLUNG.md) | Bauen, Senden, Fehlersuche, Quellcode-Aufbau |
| [Änderungen](CHANGELOG.md) | Was sich in welcher Version geändert hat |
| [Entscheidungsprotokoll](docs/ERWEITERUNGEN.md) | Warum etwas so gebaut ist, was gemessen wurde |
| [Fremde Bestandteile](THIRD_PARTY_NOTICES.md) | Übernommener Code und seine Lizenzen |
| [Mitwirken](CONTRIBUTING.md) · [Sicherheit](SECURITY.md) | Beiträge und Meldung von Sicherheitslücken |

<details>
<summary><b>Aus dem Quellcode bauen</b></summary>

Voraussetzung ist das [PS5-Payload-SDK](https://github.com/EchoStretch/sdk/releases/tag/v0.52) **v0.52** mit dem Startcode für 14.42 (wie man ihn einsetzt, steht in [docs/ENTWICKLUNG.md](docs/ENTWICKLUNG.md#bauen)); der Bau prüft, dass es jede Firmware von 1.00 bis 14.42 kennt, und bricht sonst ab. Unter Windows genügt Git Bash mit GNU Make und LLVM 21:

```bash
tools/build-windows.sh
```

Unter Linux oder WSL:

```bash
export PS5_PAYLOAD_SDK=$HOME/ps5sdk/sdk
make
```

Ergebnis ist `PS5_Cooling_Center.elf`; die beiden Kacheln baut `tools/make_starter.sh` (braucht WSL). Alles Weitere in [docs/ENTWICKLUNG.md](docs/ENTWICKLUNG.md).
</details>

## Rechtliches und Haftungsausschluss

> [!CAUTION]
> **Kein offizielles Produkt, keine Piraterie, keine Haftung.** Dieses Projekt steht in keiner Verbindung zu den Rechteinhabern der Konsole. Es enthält keine Spiele, keine Firmware und keine fremden Schlüssel (nur einen öffentlich bekannten Schlüssel für selbst gebaute Test-Pakete, siehe THIRD_PARTY_NOTICES.md); das Dumpen (Reiter Disc) lässt nur die eigene Konsole die auf ihr installierten Spiele für eine Sicherung entschlüsseln. Von selbst fragt es nur bei GitHub nach einer neuen Version der App (abschaltbar); alles andere aus dem Internet kommt nur auf deinen Wunsch: Payload-Listen samt Dateien, App-Updates, der Katalog der Emulatoren samt Downloads und eine neuere Fassung von AMPR EMU NG. Das Modifizieren einer Konsole kann Garantie und Konto kosten; das Risiko trägt, wer es tut. Das Programm wird **ohne jede Gewährleistung** bereitgestellt.

<details>
<summary>Vollständiger Text</summary>

> Dieser Abschnitt ist eine allgemeine Information und keine Rechtsberatung. Wer das Projekt benutzt, ist selbst dafür verantwortlich, dass seine Nutzung in seinem Land und gegenüber seinen Vertragspartnern zulässig ist.

- **Kein offizielles Produkt.** „PlayStation“, „PS5“ und die zugehörigen Logos sind Marken ihrer jeweiligen Inhaber. Dieses Projekt steht in keiner Verbindung zu ihnen und wird von ihnen weder unterstützt noch gebilligt. Alle weiteren Namen gehören ihren jeweiligen Inhabern.
- **Eigene Konsole, eigene Verantwortung.** Das Programm läuft nur auf einer Konsole, die der Besitzer selbst modifiziert hat. Das Modifizieren kann gegen Nutzungsbedingungen verstoßen und zum Verlust der Garantie, zur Sperrung des Kontos oder der Konsole führen, in manchen Ländern auch rechtliche Folgen haben. Das Risiko trägt, wer die Konsole modifiziert und dieses Programm einsetzt.
- **Keine Piraterie.** Dieses Projekt ist **nicht** dafür gedacht, Raubkopien zu beschaffen, zu verbreiten oder zu nutzen, und es unterstützt das nicht. Kopieren, Verschieben und Konvertieren wirken nur auf Spiele, die schon auf der eigenen Konsole liegen, und sind für Sicherungen rechtmäßig erworbener Spiele gedacht. Pakete finden, aufteilen, installieren und von USB einbinden wirken nur auf Pakete, die du selbst auf die Konsole oder ein Laufwerk gelegt hast; die App besorgt keine. Das Verbreiten urheberrechtlich geschützter Inhalte ist in den meisten Ländern strafbar. Hilfe dazu gibt es hier nicht, auch nicht in Issues.
- **Keine fremden Systemdateien im Repository.** Systembibliotheken, Firmware und proprietäre SDK-Dateien werden weder mitgeliefert noch angenommen (siehe [CONTRIBUTING](CONTRIBUTING.md)). Die 30 Profilbilder hat der Autor selbst erzeugt.
- **Keine Gewährleistung, keine Haftung.** Das Programm greift in die Lüftersteuerung und in Systemfunktionen der Konsole ein. Es wird so bereitgestellt, wie es ist, **ohne jede Gewährleistung** (GNU GPL, Abschnitte 15 und 16). Der Autor haftet nicht für Schäden an Konsole, Daten oder Konten. Eine verstaubte Konsole kühlt schlechter, egal wie der Lüfter geregelt wird.
- **Datenschutz.** Verläufe, Protokoll und Einstellungen bleiben auf der Konsole unter `/data/PS5-Cooling-Center/`. Die App sendet nichts davon ins Internet; die Suche nach einer neuen Version fragt bei GitHub nur nach der neuesten Veröffentlichung. Im Browser lädt die Seite „Credits“ einmal das kleine Symbolbild von github.com, um zu sehen, ob der Browser Internet hat; nur dann sind die Links anklickbar.
- **Drittprojekte** stehen unter ihren eigenen Lizenzen, siehe [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
</details>

## Mitwirken und Fehler melden

Fehler und Wünsche gern als [Issue](../../issues), mit Konsolenmodell, Firmware, Version und dem exportierten Protokoll (Seite „Protokoll“). Beiträge: [CONTRIBUTING.md](CONTRIBUTING.md). Sicherheitslücken bitte wie in [SECURITY.md](SECURITY.md) beschrieben melden.

## Credits und Danksagung

Dieses Projekt steht auf den Schultern der PS5-Homebrew-Gemeinschaft. **Vielen Dank!** Ein ganz besonderer Dank an **[Gezine](https://github.com/Gezine)**: Ohne Gezines Arbeit liefe auf vielen Konsolen kein Homebrew, und damit auch diese App nicht.

<details>
<summary><b>Plattform und Werkzeuge</b></summary>

- **John Törnblom und alle Mitwirkenden von [ps5-payload-dev](https://github.com/ps5-payload-dev)**: das [PS5-Payload-SDK](https://github.com/ps5-payload-dev/sdk), der Payload-Lader [elfldr](https://github.com/ps5-payload-dev/elfldr), [klogsrv](https://github.com/ps5-payload-dev/klogsrv), [ftpsrv](https://github.com/ps5-payload-dev/ftpsrv), [websrv](https://github.com/ps5-payload-dev/websrv) und [OffAct](https://github.com/ps5-payload-dev/offact) (Offline-Konto aktivieren, nach C übertragen).
- **Die Entwickler von kstuff**: [sleirsgoevy](https://github.com/sleirsgoevy), [EchoStretch](https://github.com/EchoStretch) und [drakmor](https://github.com/drakmor) ([kstuff-lite](https://github.com/EchoStretch/kstuff-lite)). Ohne kstuff gäbe es keinen Zugriff auf den Lüfter-Controller.
</details>

<details>
<summary><b>Code aus anderen Projekten (portiert oder eingebunden)</b></summary>

- **[gasb07](https://github.com/gasb07), [PS4Mount](https://github.com/gasb07/ps4mount)** (GPL-3.0): PS4-Fake-PKGs ohne Installation; die PS4-Unterstützung in Kraken Mount (ab 0.5.0) ist aus ps4mount portiert.
- **[RenanGBarreto](https://github.com/RenanGBarreto), [rdmrocha](https://github.com/rdmrocha) und die Mitwirkenden von [MkPFS](https://github.com/PSBrew/MkPFS)** ([PSBrew](https://github.com/PSBrew), GPL-3.0): exFAT-, PFS- und PFSC-Abbilder.
- **[SvenGDK](https://github.com/SvenGDK), [UFS2Tool](https://github.com/SvenGDK/UFS2Tool)** (BSD-2-Clause): Vorlage für den UFS2-/ffpkg-Schreiber.
- **[drakmor](https://github.com/drakmor)**: [ampr_emu](https://github.com/drakmor/ampr_emu) (LZ4-Asset-Packs, APR-EMU), [pgo_stub](https://github.com/drakmor/pgo_stub) und [dlc_emu](https://github.com/drakmor/dlc_emu) (eingebettete Fassungen, GPL-3.0).
- **[quer3q](https://github.com/quer3q)** (GPL-3.0-or-later): [AMPR EMU NG](https://github.com/quer3q/ampr-emu-ng), eine Weiterentwicklung von ampr_emu, die auch zstd-Pakete liest (0.5.4 und 0.5.3 eingebettet, neuere auf Knopfdruck); [Kraken Mount](https://github.com/quer3q/kraken-mount), das Programm hinter dem Reiter „KrakenMount“ (eingebettet ist die Veröffentlichung 0.6.4, die sechs Korrekturen aus diesem Projekt enthält, in wenigen Bytes geändert, damit es neben ShadowMountPlus läuft); [Dump Forge](https://github.com/quer3q/ps5-dump-forge), der Motor für FPKG und das Packen beim Konvertieren (eingebettet als eigener Bau von 0.7.3, der auch PS4-Pakete schreibt, mit geänderten Texten: siehe THIRD_PARTY_NOTICES.md). zstd-Pakete und Fake-Signieren der App folgen ihren Formaten.
- **BlackBearReloaded, [ProsperoStore](https://prosperostore.net)** (GPL-3.0-or-later): Vorbild des Bereichs „Emulatoren“ (Katalog, Regeln für Signatur und Archiv, in C neu geschrieben); sein Katalog wird dort genutzt. **[Monocypher](https://monocypher.org/)** (BSD-2-Clause/CC0) prüft die Signatur, **[miniz](https://github.com/richgel999/miniz)** (MIT) entpackt. Die Emulatoren gehören ihren Entwicklern.
- **BlackBearReloaded, ps5-homebrew-ui, ps5-opengl und ps5-native-app-boilerplate** (GPL-3.0): Die Vollbild-App ist auf ps5-homebrew-ui gebaut (aus der erhaltenen Kopie von [JMUtechnologies](https://github.com/JMUtechnologies/ps5-homebrew-ui)), die Browser-Kachel nach der Boilerplate.
- **[itsPLK](https://github.com/itsPLK), [ps5-pkg-manager](https://github.com/itsPLK/ps5-pkg-manager)** (GPL-3.0): Aufbau der Pakete und Ablauf des Installierens (eigener Code nach diesem Vorbild).
- **[phantomptr](https://github.com/phantomptr), [ps5upload](https://github.com/phantomptr/ps5upload)** (GPL-3.0): Profilfunktion und Format des Profilbilds; das Verfahren, die Temperatur eines USB-Laufwerks zu lesen (SCSI LOG SENSE, Seite 0x0D).
- **[EchoStretch](https://github.com/EchoStretch) und slopmaster33, [ps5-app-dumper](https://github.com/EchoStretch/ps5-app-dumper)** 2.10 (GPL-3.0-or-later): Grundlage des Dumpens im Reiter Disc, übernommen und für die App neu geschrieben (mit dem Self-Pager von [idlesauce](https://github.com/idlesauce), SELF-Strukturen nach Cryptogenics PS5-SELF-Decrypter).
- **slopmaster33, webhb** (GPL-3.0): QR-Encoder.
- **[danthespal](https://github.com/danthespal), [MkPFS.CSharp](https://github.com/danthespal/MkPFS.CSharp)** (GPL-3.0): die vier getesteten LZ4-Profile (ASTRO BOT, EA Sports UFC 6, Insomniac-Engine, Unity-Engine), unverändert eingebettet.
- **[Knutwurst](https://github.com/knutwurst), [PatchDL](https://github.com/knutwurst/ps5-patchdl)** (GPL-3.0): eigene Namensauflösung und HTTPS-Abruf der App (für die Downloads von GitHub).
- **[abcde6543](https://github.com/abcde6543), [PS5-NTFS-BROWSER](https://github.com/abcde6543/PS5-NTFS-BROWSER)** (GPL-3.0-or-later): der NTFS-Treiber (Lesen und Schreiben) hinter den NTFS-Laufwerken im Dateimanager, eingebaut (v1.4.0), ergänzt um Prüfungen, einen Schreib-Cache und die Behandlung des Journals.
- **[BearSSL](https://bearssl.org/)** 0.6 (Thomas Pornin, MIT): TLS für die Downloads von GitHub.
- **[Eric Biggers](https://github.com/ebiggers), [libdeflate](https://github.com/ebiggers/libdeflate)** (MIT) · **[Dave Gamble](https://github.com/DaveGamble), [cJSON](https://github.com/DaveGamble/cJSON)** (MIT) · **[LZ4](https://github.com/lz4/lz4)** (BSD-2-Clause) · **[zstd](https://github.com/facebook/zstd)** (BSD-3-Clause) · **[SQLite](https://sqlite.org/)** (gemeinfrei) · **stb_image** (Sean Barrett, gemeinfrei oder MIT; Vollbild-App).
</details>

<details>
<summary><b>Zusammenspiel, Wissen und Vorbilder</b></summary>

- **[drakmor](https://github.com/drakmor)**: [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus) (Spiele einhängen, verschieben, entpacken; ohne ShadowMountPlus wirft die App USB-Laufwerke mit einem Port seines USB-Auswerfens aus, GPL-3.0) und [ps5-hwinfo](https://github.com/drakmor/ps5-hwinfo) (Stromschienen, Taktwerte).
- **V-10, [exFAT2AMPR](https://github.com/exFAT2AMPR/exfat2ampr)**: Liste für „Automatisch“, Mitschnitt zur Profil-Erzeugung, Pflege der Spiel-Plugins.
- **theghostonline (Husam Osman), PS5 LZ4 Compression**: Dateien, die beim Packen lose bleiben müssen, Rechte 0777, Reparatur beim Prüfen der Pakete, Auswahl der getesteten Profile.
- **[kerrdec97](https://github.com/kerrdec97), [exFAT Image Builder](https://github.com/kerrdec97/ps5-exfat-builder)**: Parameter für `.ffpkg`-Abbilder.
- **[itsPLK](https://github.com/itsPLK)**: [ps5-unified-autoloader](https://github.com/itsPLK/ps5-unified-autoloader) und [Payload Manager](https://github.com/itsPLK/ps5-payload-manager) (Vorbild und Liste für „Payloads herunterladen“, [ps5-payloads-mirror](https://github.com/itsPLK/ps5-payloads-mirror)).
- **[StonedModder](https://github.com/StonedModder), [ps-game-state-lib](https://github.com/StonedModder/ps-game-state-lib)** (MIT): Erkennung des laufenden Spiels.
- **[ItsBlurf](https://github.com/ItsBlurf), [BFpilot](https://github.com/ItsBlurf/BFpilot)** (MIT): Vorbild für das Vollbild im Browser der Konsole (wie sich die Größe einer Karte im Menü der Konsole finden und ändern lässt); die Idee stammt von [owendswang](https://github.com/owendswang/ps5-web-browser-fullscreen).
- **[earthonion](https://github.com/earthonion), [Garlic SaveMgr](https://github.com/earthonion/garlic-savemgr)**: Vorbild für das Übertragen von Spielständen auf eine andere Konsole (Format der ZIP-Datei mit `chives.json`, Weg über das eigene Einhängen der Konsole); der Code dieser App ist neu geschrieben. Dazu np-fake-signin 1.3, unverändert eingebettet für die Fake-Anmeldung.
- **[etaHEN](https://github.com/etaHEN/etaHEN)** und **[onionHEN](https://github.com/aydencharles/onionHEN)**: Systemaufrufe, Messwerte, Bildrate.
- **[Soniciso](https://git.etawen.dev/soniciso), [Elf Arsenal](https://git.etawen.dev/soniciso/elf-arsenal)**: Vorbild für viele Funktionen (Code jeweils neu geschrieben).
- **BestPig, [BackPork](https://github.com/BestPig/BackPork)**: Prinzip der Ersatzbibliotheken.
- **Juma Sayeh und Osama Abualia, PS5 Game Compressor**: Ideen fürs Prüfen und Konvertieren (alles neu geschrieben, der Quelltext trägt keine Lizenz).
- **PS4FFPFSC** 0.2.9 (GPL-3.0-or-later): Vorbild dafür, was ein PS4-Spielordner für ein Abbild braucht (neu geschrieben in C).
- **Transmission für die PS5** (GPL-3.0-or-later): Vorbild für zwei Sicherungen beim Auswerfen (wer noch Dateien auf dem Laufwerk offen hat, ein Auswerfen, das nicht zurückkam).
- **[Daniel Nylander](https://github.com/yeager)**: die schwedische Übersetzung der Browser-Oberfläche.
- **Linux-Treiber `hid-playstation`** (Akkustand des DualSense) · **Xbox 360 DashLaunch** (Gedanke der ruhigen Regelung) · **ps-disc-detect** (Vorbild für den Reiter Disc).
</details>

<details>
<summary><b>Danke an die Community</b></summary>

Ihr Code steckt nicht in dieser App, aber ohne ihre geteilte Arbeit gäbe es die Szene so nicht: [owendswang](https://github.com/owendswang), [LightningMods](https://github.com/LightningMods), [Andy Nguyen / TheFloW](https://github.com/TheOfficialFloW), [Specter](https://github.com/Cryptogenic), [ChendoChap](https://github.com/ChendoChap), [flatz](https://github.com/flatz), [Al Azif](https://github.com/Al-Azif), [zecoxao](https://github.com/zecoxao), [ArkSama](https://github.com/ArkSama), [nexgen999](https://github.com/nexgen999), [matem6](https://github.com/matem6), [Phoenixx1202](https://github.com/Phoenixx1202), [SiSTR0](https://github.com/SiSTR0) – und allen anderen, die mit Code, Tests, Anleitungen oder Antworten beitragen. In der App stehen alle mit Bild auf der Seite „Credits“.
</details>

Wer sich hier vermisst oder falsch beschrieben findet: bitte melden, die Liste wird gern ergänzt.

## Lizenz

Copyright © 2026 strongt1me · **GNU General Public License v3.0 oder später**, siehe [LICENSE](LICENSE). Bis 1.45.1 galt MIT; ab 1.46.0 GPL-3.0-or-later, weil Teile aus GPL-Projekten übernommen sind (Einzelheiten in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)).

<sub>Diese README gibt es auch auf [English](README.md), [Italiano](README.it.md), [Español](README.es.md), [Français](README.fr.md), [Русский](README.ru.md) und [Svenska](README.sv.md). Handbuch und FAQ liegen jeder Veröffentlichung in allen sieben Sprachen bei.</sub>
