# PS5 Cooling & System Center – Pro v2.10.0

## Highlights
- **AMPR EMU NG 0.5.3.**
- **Kraken Mount 0.4.5.**
- **Spiele über KrakenMount bekommen das neueste AMPR EMU NG der App**, auch ohne Internet.

## Neu
- Bevor die App Kraken Mount startet, legt sie AMPR EMU NG 0.5.3 nach `/data/krakenmount/ampr/` (ohne Internet blieb Kraken Mount bei 0.5.1). Eine selbst dort abgelegte Datei und eine neuere Fassung bleiben unangetastet.

## Verbesserungen
- **AMPR EMU NG 0.5.3** (enthalten sind 0.5.3 und 0.5.2): laut dessen Versionshinweisen stürzen manche Spiele, die als Ordner vorliegen, nicht mehr bei jedem zweiten Start ab, und die Debug-Fassung nennt bei einem gescheiterten Lesezugriff die Datei.
- **Kraken Mount 0.4.5:** laut dessen Versionshinweisen blockieren übrig gebliebene Einhängungen, die sich nach dem Beenden eines Spiels nicht lösen lassen, Starten, Beenden und die Suche nicht mehr. In der Prozessliste heißt er jetzt `kraken-mount.elf`.

## Hinweise
- **Aktualisieren:** Ab v2.8.0 genügt „Jetzt aktualisieren“ in der App. Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden.
- **Läuft Kraken Mount gerade**, im Reiter KrakenMount einmal aus- und wieder einschalten: erst dann arbeiten 0.4.5 und AMPR EMU NG 0.5.3.
- **An der Konsole erprobt (Firmware 12.00):** An zwei Konsolen hat die App AMPR EMU NG 0.5.3 in den Ordner von Kraken Mount gelegt und Kraken Mount 0.4.5 hat sie behalten; ein PS5-Spiel lief damit über KrakenMount.
- **Hier nicht erprobt:** die Absturzbehebung von AMPR EMU NG 0.5.3 selbst.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.10.0.elf` | Das Hauptprogramm (an Port 9021 senden) |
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

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.9.0...v2.10.0
