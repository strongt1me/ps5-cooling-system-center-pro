# PS5 Cooling & System Center – Pro v2.6.0

## Highlights
- **AMPR EMU (NG) und AMPR-Index direkt ins Abbild:** Bei `.ffpkg` und `.ffpfs` schreibt die App die APR-EMU-/PlayGo-Datei und den AMPR-Index jetzt selbst in die Abbild-Datei. Ein Backport-Ordner ist dafür nicht mehr nötig. ShadowMountPlus hängt diese Abbilder nur zum Lesen ein, deshalb blieb bisher nur der Backport-Ordner.
- **Index gleich nach dem Einbau:** Wer AMPR EMU oder AMPR EMU NG einbaut, bekommt den AMPR-Index im selben Auftrag neu gebaut.
- **Abbilder, die bisher nicht gingen:** `.ffpfsc`, volle `.exfat` und nur lesbare Abbilder bekommen den Index im Backport-Ordner neben dem Abbild, statt einer Fehlermeldung.
- **Fremdbausteine aktualisiert:** AMPR EMU NG 0.5.2 und Dump Forge 0.6.2.
- **Am Auswerfen eines Laufwerks ist nichts geändert.**

## Neu
### Direkt ins Abbild schreiben (`.ffpkg`, `.ffpfs`)
- Die App schreibt so ins Abbild, wie es „Abbild bearbeiten“ im PC-Programm PS5 Dump & Image Converter tut.
- Hat ShadowMountPlus das Abbild eingehängt, hängt die App es aus, schreibt und hängt es wieder ein.
- Die alten Bytes jeder geänderten Stelle liegen bis zum Ende des Auftrags in `<Abbild>.undo`. Ein abgebrochener Vorgang wird beim nächsten Öffnen zurückgesetzt. Das Journal hat dasselbe Format wie das des PC-Programms, beide Programme setzen auch die Vorgänge des anderen zurück.
- Ein `.ffpkg` wächst nie, denn die App nimmt nur freie Blöcke. Ein `.ffpfs` wächst um die Größe der neuen Datei.
- Geht es nicht (Kraken Mount hält das Abbild, es ist voll oder sein Aufbau ist unbekannt), nimmt die App den Backport-Ordner und nennt in der Meldung den Grund.
- `.exfat` und `.ffpfsc` bleiben beim bisherigen Weg.

### AMPR-Index im Backport-Ordner
- Der Backport-Ordner ist `<Suchpfad>/backports/<Titel-ID>`; ShadowMountPlus legt ihn beim Spielstart über das Abbild.
- Liegt dort schon ein Index, wird er dort erneuert. Dateien des Backport-Ordners (etwa `fakelib/libSceAmpr.sprx`) stehen mit im Index.
- Browser und Vollbild-App zeigen, wo der Index liegt („Im Abbild“ / „Backport-Ordner“).
- Muss die APR-EMU-Datei in den Backport-Ordner und hat er noch keine `fakelib`, kopiert die App die übrigen Dateien der `fakelib` des Spiels mit. Dann ersetzt der Ordner die `fakelib` des Abbilds vollständig.

### Index gleich nach dem Einbau
- Der neu gebaute Index umfasst den Spielordner und alle Abbilder.
- Geht das nicht (etwa bei Spielen in LZ4-/zstd-Paketen), bleibt die Datei eingebaut, und die Meldung nennt den Grund.
- Vollbild-App: Zeile „Eingebaut · AMPR-Index neu gebaut (N Dateien)“.

## Verbesserungen
- **`.ffpfs` lesbar:** Die App las `.ffpfs` (ein PFS-Abbild, wie MkPFS `pack folder --raw` es baut) wie ein `.ffpfsc` und lehnte es ab. APR-EMU, „Abbild prüfen“ und „In einen Ordner entpacken“ gehen jetzt damit.
- **Einhängen nach dem Aushängen:** ShadowMountPlus beantwortet ein neues Einhängen einige Sekunden nach dem Aushängen mit „Input/output error“. Die App versucht es jetzt bis zu siebenmal im Abstand von 5 Sekunden (vorher dreimal).

## Fremdbausteine
- **AMPR EMU NG 0.5.2** (quer3q): Eingebettet sind 0.5.2 und 0.5.1, je mit und ohne Protokoll; 0.5.0 ist entfernt. Laut Veröffentlichung behebt 0.5.2 Probleme mit Spielständen und einen Fehler bei den Benutzereinstellungen in Marvel's Wolverine ohne Pakete (#116): Die Laufzeit hält weniger offene Dateien für sich. Der Index-Rechner gilt auch für 0.5.2.
- **Dump Forge 0.6.2** (quer3q):
  - DLC nur mit Lizenz baut 0.6.2 bei Spielen mit Symbolbild selbst richtig (#86). Den Hilfsordner nimmt die App jetzt nur noch bei Dump Forge 0.6.1 oder älter.
  - Ein gebautes FPKG hat so viele PlayGo-Chunks wie das Spiel (#87).
  - Nach dem Ruhemodus antwortet Dump Forge wieder (#85).

## Hinweise
- **Auswerfen:** Das Auswerfen und die Auswerfen-Knöpfe sind unverändert. Jeder neue Zugriff auf ein Laufwerk geht wie die bisherigen über das Laufwerkstor und das Auftragsregister.
- **An der Slim erprobt (Firmware 12.00):**
  - Eine Testkopie eines Spiels (1,7 GB) als `.ffpkg`, frei und von ShadowMountPlus eingehängt, und als `.ffpfs`: Einbauen, Entfernen und „Abbild prüfen“.
  - ShadowMountPlus las genau die geschriebene Datei und den Index zurück (SHA-256 verglichen), das `.ffpfs` startete als Spiel.
  - Gear.Club Unlimited 2 (`.ffpkg`, 27,7 GB auf USB): AMPR EMU NG 0.5.2 und der Index (9.364 Dateien) kamen in 19 Sekunden ins Abbild, ohne Backport-Ordner. Das Spiel startet, und AMPR EMU NG 0.5.2 meldet sich an der Konsole.
- **Am PC** lief der Abbild-Bearbeiter an sechs selbst gebauten Abbildern (64K-/32K-/16K-Blöcke und PFS) mit 163 Prüfungen, auch mit Abbrüchen an vier Stellen. Die Ergebnisse wurden mit dem PC-Programm und MkPFS geprüft.
- **Noch nicht an einer Konsole erprobt:** ein Auftrag mit Dump Forge 0.6.2.
- **Erst das Abbild sichern:** Bei einem wichtigen Spiel vor dem Einbau eine Kopie des Abbilds behalten. Das `.undo`-Journal schützt nur vor einem abgebrochenen Vorgang, nicht nach einem fertigen.
- Die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (dafür muss die Vollbild-App geschlossen sein). Eine offene Webseite danach einmal neu laden.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.6.0.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung (Deutsch) |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Besonders:
- **drakmor** für ShadowMountPlus, über das die App USB-Laufwerke auswirft,
- **quer3q** für Kraken Mount, Dump Forge und AMPR EMU NG,
- **PSBrew** für MkPFS,
- **abcde6543** für PS5-NTFS-BROWSER,
- **gasb07** für PS4Mount,
- **itsPLK** für den Payload Manager,
- **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK.

Und an die Tester, die Fehler melden, ihre Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.5.4...v2.6.0
