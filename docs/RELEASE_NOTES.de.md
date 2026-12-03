# PS5 Cooling & System Center – Pro v2.4.1

## Highlights
- **Power-Optionen mit der Meldung der Konsole:** Ruhemodus, Neu starten und Ausschalten in der App (Browser und Vollbild) gehen jetzt denselben Weg wie das Ein/Aus-Menü der PS5. Die Konsole zeigt ihre Meldung („Die PS5 wird in den Ruhemodus versetzt“, „… wird neu gestartet“, „… wird ausgeschaltet“), meldet die Benutzer ab und schließt ihre Erweiterungen, bevor sie den Zustand wechselt. Vorher rief die App nur den letzten Schritt direkt auf – ohne Meldung und ohne Abmelden.
- **Ausschalten schaltet wirklich aus:** Der Knopf wirkt wie ein langer Druck auf die Einschalttaste. Die Konsole geht damit ganz aus, auch wenn in ihren Energieeinstellungen der Ruhemodus eingeschaltet ist.

## Verbesserungen
- Der Ruhemodus geht nur dann über das Ein/Aus-Menü, wenn die App weiß, dass der Ruhemodus eingeschaltet ist. Sonst – und immer, wenn die Systemoberfläche Ruhemodus oder Ausschalten ablehnt – löst die App ihn wie bisher direkt aus.
- Hat die Systemoberfläche Ausschalten oder Neustart angenommen, läuft die Konsole aber zwei Minuten später noch (z. B. weil eine Systemaktualisierung vorbereitet wird), steht das im Protokoll (`power_not_done`). Ein abgelehnter Neustart steht jetzt im Protokoll und in der Antwort der App; vorher warf der Aufruf seine Antwort weg.
- Absichtlich unverändert: Der Übertemperaturschutz schaltet weiter direkt aus, ohne auf etwas zu warten, und der abgesicherte Modus arbeitet wie bisher.
- Handbuch (sieben Sprachen): Der Abschnitt zu den Power-Optionen beschreibt die Meldung.

## Hinweise
- **An der Pro erprobt (FW 12.00, Ruhemodus eingeschaltet):** Ruhemodus, Neu starten und Ausschalten über die App-Knöpfe. Jedes Mal kam die Meldung am Fernseher, und das Kernel-Log zeigt den Ablauf des Ein/Aus-Menüs. Aufwachen und Einschalten mit der PS-Taste gingen danach normal.
- **Am PC geprüft:** 55 Host-Tests mit der Lüfter-Simulation.
- Die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (dafür muss die Vollbild-App geschlossen sein). Eine offene Webseite danach einmal neu laden.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.4.1.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung (Deutsch) |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Besonders **quer3q** für Kraken Mount, Dump Forge und AMPR EMU NG, **itsPLK** für den Payload Manager, **drakmor** für ShadowMountPlus, **abcde6543** für PS5-NTFS-BROWSER, **gasb07** für PS4Mount sowie **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.4.0...v2.4.1
