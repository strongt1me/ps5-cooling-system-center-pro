# PS5 Cooling & System Center – Pro v2.3.2

## Highlights
- **Die zwei offenen Punkte von v2.3.1 sind an der Konsole erprobt.** v2.3.1 nannte zwei Sperren als nicht an einer Konsole erprobt: PS4-Spiele auf einem Erweiterungsspeicher und den AMPR-Index in einem Abbild mit Paketen. Beide wurden an der Slim nachgestellt, und beide halten.
- **AMPR-Index: Ein Abbild mit Paketen sagt es sofort.** Bei einem Abbild, dessen Spiel in LZ4- oder zstd-Paketen liegt, ist der Knopf zum Bauen des Index abgeblendet und nennt den Grund. Vorher startete der Auftrag und wurde erst abgelehnt, nachdem ShadowMountPlus das Abbild schon zum Schreiben eingehängt hatte. Der Text nennt jetzt den Weg, den es für ein Abbild gibt: zuerst „In einen Ordner entpacken“, dort dann die Pakete entpacken.

## Fehlerbehebungen
- Ein gescheiterter AMPR-Index- oder APR-EMU-Auftrag hinterlässt eine Zeile im Protokoll; bisher stand dort nur der Beginn.

## Hinweise
- **AMPR-Index, an der Slim:** Eine Testkopie eines PS5-Spiels wurde als exFAT-Abbild mit LZ4-Paketen und als eines mit zstd-Paketen geschrieben. Der Neuaufbau des Index wurde bei beiden abgelehnt, der Index im Abbild blieb unverändert. Mit dieser Version lehnt schon der Plan ab, ohne das Abbild einzuhängen (mit dem zstd-Abbild erprobt); ein Abbild ohne Pakete lässt sich weiter bauen.
- **PS4-Spiel auf der M.2, an der Slim:** Ein PS4-Spiel (1,9 GB) wurde im Menü der PS5 auf die M.2 verschoben, während sein Paket auf einem USB-Laufwerk liegt. PS4Mount lässt das Paket liegen („auf der Konsole installiert“), meldet nichts über das installierte Spiel an, und seine Suche läuft nicht in den eigenen Ordner der Konsole auf der M.2 hinein. Das Spiel bleibt installiert und startbar.
- **Nicht erprobt:** ein USB-Erweiterungsspeicher (`/mnt/ext0`); es war keiner zur Hand. Die App behandelt ihn wie die M.2.
- **Am PC geprüft:** 51 Host-Tests mit Lüfter-Simulation. Die Vollbild-App ist seit v2.3.1 unverändert.
- Die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein). Danach eine offene Webseite einmal neu laden.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.3.2.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung (Deutsch) |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Besonders **quer3q** für Kraken Mount, Dump Forge und AMPR EMU NG, **itsPLK** für den Payload Manager, **drakmor** für ShadowMountPlus, **abcde6543** für PS5-NTFS-BROWSER, **gasb07** für PS4Mount sowie **John Törnblom** und die Mitwirkenden des PS5-Payload-SDK.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.3.1...v2.3.2
