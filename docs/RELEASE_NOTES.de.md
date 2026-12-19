# PS5 Cooling & System Center – Pro v2.15.2

## Highlights
- **Behoben: Die Konsole konnte sich beim Schließen der Vollbild-App abschalten**, wenn Kraken Mount in der App lief.
- **Kraken Mount 0.6.0 ist eingebaut**, mit Netzwerk-Freigaben auf seiner eigenen Seite und einem schnelleren Start mit PS4-Fake-Installationen.
- **NTFS-Sticks bleiben heil:** Der Dateimanager der App und ein selbst gesendetes Kraken Mount schreiben nie gleichzeitig auf einen Stick.

## Fehlerbehebungen
- **Die Konsole schaltete sich beim Schließen der Vollbild-App ab:** Solange ShadowMountPlus nicht läuft, durchsucht Kraken Mount auch `homebrew` und legt dabei auch für die Kacheln der App einen Eintrag an. Startete die App Kraken Mount später, während eine ihrer Kacheln offen war – der übliche Weg, denn die Vollbild-App startet die App und die App startet Kraken Mount –, übernahm Kraken Mount die offene Kachel. Beim Schließen hängte es dann auch den Programmordner der Kachel aus, der dem System gehört, und die Konsole schaltete sich ab. Die App entfernt diese Einträge jetzt vor jedem Start von Kraken Mount und, solange ShadowMountPlus daneben läuft, einmal in der Minute. Die Spiele von Kraken Mount und ihre übrigen Einträge bleiben, wie sie sind. Der betroffene Teil von Kraken Mount ist seit 0.5.1 unverändert; auch frühere Versionen der App konnten das also auslösen.

## Fremdbausteine
- **Kraken Mount 0.6.0** (quer3q) ersetzt 0.5.1. Neu laut Veröffentlichung: Netzwerk-Speicher (SMB-, FTP- und NFS-Freigaben und ein gekoppeltes Dump Forge) auf seiner eigenen Seite, ein eigener NTFS-Treiber für USB-Laufwerke, eine Warnung bei offiziellen Updates über fake-signierten Spielen, `/data` und Laufwerke auch für installierte FPKG ohne AMPR EMU NG, das Aufräumen der Sandbox nach Spielende und ein schnellerer Start mit PS4-Fake-Installationen. Die Änderungen der App daran bleiben, wie sie waren.

## Verbesserungen
- **NTFS bleibt beim Dateimanager der App:** Schreiben zwei Treiber auf einen Stick, kann sein Dateisystem kaputtgehen. Die Fassung von Kraken Mount in der App erkennt deshalb kein NTFS; das gilt auch für eine mit „Neue Fassung von GitHub laden“ geholte. Eine spätere Fassung, die NTFS anders erkennt, wird nicht verwendet.
- **Selbst gesendetes Kraken Mount ab 0.6.0:** Solange es läuft, überlässt die App ihm die NTFS-Laufwerke und zeigt keine an; Browser und Vollbild-App sagen das unter den Orten des Dateimanagers. Ist es beendet, erscheinen die Laufwerke nach wenigen Sekunden wieder.
- **Ein Auftrag des Dateimanagers in diesem Moment:** Ein Auftrag, der auf einen NTFS-Stick schreibt (auch Verschieben von dort und Löschen), bricht sofort ab und nennt den Grund; ein Hochladen dorthin hört beim nächsten Block auf und lässt nichts zurück. Ein Auftrag, der nur vom Stick liest, behält ihn bis zum Ende – vorher brach das Kopieren mehrerer Einträge beim zweiten mit „… ist nicht mehr da.“ ab.

## Hinweise
- **Aktualisieren:** „Jetzt aktualisieren“ in der App genügt (ab v2.8.0). Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden.
- **An der Konsole ausprobiert (Firmware 12.00):** Vor der Behebung schaltete sich die Konsole beim Schließen der Vollbild-App zweimal hintereinander ab. Mit ihr übernimmt Kraken Mount den Programmordner der Kachel nicht mehr, und die Konsole blieb in drei Durchläufen an: mit ShadowMountPlus, ohne ShadowMountPlus und beim üblichen Start über die Vollbild-App. Kopieren von einem NTFS-Stick lief bis zum Ende durch, während ein Kraken Mount von Hand gesendet wurde; Kopieren auf den Stick brach ab und ließ nichts zurück.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.15.2.elf` | Das Hauptprogramm (an Port 9021 senden) |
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

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.15.1...v2.15.2
