# PS5 Cooling & System Center – Pro v2.10.1

## Highlights
- **„Jetzt aktualisieren“ ist leicht zu finden:** links unten in der Seitenleiste, dort wo die Version steht.
- **Beim Öffnen sucht die App selbst nach einer neuen Version** – ohne Knopfdruck.
- **Seite Kühlung:** Die große leere Fläche neben der Betriebsart ist weg.

## Neu
- Gibt es eine neuere Version, wird in der Weboberfläche aus der Versionsnummer links unten der Knopf **Jetzt aktualisieren** (mit „Version alt → neu“, während des Ladens mit dem Fortschritt). Er bleibt auch nach „Später“.
- Die Vollbild-App hat denselben Eintrag unten in der Seitenleiste und nennt die neue Version oben neben ihrer eigenen.
- Beim Öffnen der Weboberfläche oder der Vollbild-App startet die Suche von selbst: höchstens alle zehn Minuten und nur, wenn „Nach neuen Versionen suchen“ eingeschaltet ist.

## Verbesserungen
- Seite Kühlung: Die Schalter für die Anzeige per Mikrofon-Taste, das Pausieren eines Spiels im Hintergrund und die Versionssuche stehen jetzt in der Karte „Zieltemperatur“ (Abschnitt „Weitere Einstellungen“). Beide Karten sind gleich hoch.

## Hinweise
- **Aktualisieren:** Ab v2.8.0 genügt „Jetzt aktualisieren“ in der App (bis v2.10.0 steht der Knopf im Hinweis ganz oben auf der Seite). Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden.
- **An der Konsole erprobt (Firmware 12.00):** An zwei Konsolen wird die neue Seite ausgeliefert, und das Öffnen löst eine Suche aus.
- **Nicht an der Konsole erprobt:** der Knopf und der Seitenleisten-Eintrag bei wartender neuer Version (nur in der Vorschau am PC gesehen).

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.10.1.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die vollständige Liste steht in der App unter „Credits“ bzw. Profil → Danksagung. Besonders:
- **quer3q** für Kraken Mount, AMPR EMU NG und Dump Forge,
- **drakmor** für ShadowMountPlus,
- **BlackBearReloaded** für den ProsperoStore und ps5-homebrew-ui, auf dem die Vollbild-App aufbaut,
- **itsPLK** für den Payload Manager,
- **PSBrew** für MkPFS,
- **abcde6543** für PS5-NTFS-BROWSER,
- **gasb07** für PS4Mount,
- **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK.

Und an die Tester, die Fehler melden, Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.10.0...v2.10.1
