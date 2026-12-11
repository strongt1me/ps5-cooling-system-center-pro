# PS5 Cooling & System Center – Pro v2.11.0

## Highlights
- **Berechtigungen im Dateimanager ändern:** neuer Eintrag „Berechtigungen …“ im Menü ⋯ jeder Datei und jedes Ordners.
- **Das ganze System ist im Dateimanager jetzt änderbar** – kein „Nur ansehen“ mehr für Systemordner und Laufwerke als Ganzes.
- **Ein deutlicher Warnhinweis im Systembereich der Konsole**, über der Liste und beim Löschen, damit dort niemand aus Versehen etwas ändert.

## Neu
### Dateimanager: Berechtigungen
- „Berechtigungen …“ im Menü ⋯ zeigt die Zugriffsrechte einer Datei oder eines Ordners (z. B. `rwxr-xr-x 755`) und ändert sie: als Häkchen für Besitzer, Gruppe und Andere, als Zahl oder mit **777**, **755** und **644**.
- Bei Ordnern auf Wunsch **auch für alles darin**. Ordner behalten das Recht zum Öffnen, wo Lesen erlaubt ist.
- Im Fenster steht immer ein Warnhinweis: Falsche Rechte können Apps, Spiele oder Spielstände unbrauchbar machen, und die App merkt sich die alten nicht.
- Hilft, wenn sich ein Ordner sonst nicht ersetzen lässt („Zugriff verweigert“, auch über FTP).
- Vollbild-App: Aktionsmenü → **Berechtigungen** mit 777/755/644 und „Auch für alles darin“.

### Dateimanager: das ganze System änderbar
- „/“ und /mnt, die Ordner direkt darunter und eingehängte Laufwerke als Ganzes (`/user`, `/system`, `/data`, `/mnt/usb0` …) lassen sich jetzt ändern: Neuer Ordner, Hochladen, Umbenennen, Verschieben, Löschen, Berechtigungen.
- Überall außer `/data`, USB, M.2 und NTFS steht: **„Systembereich der Konsole: Hier lässt sich alles ändern. Ein Fehlgriff kann Spiele, Apps, Spielstände oder die Konsole selbst unbrauchbar machen – bitte vorsichtig arbeiten.“** Im Browser über der Liste, in der Vollbild-App als Hinweiskarte und als Zusatzzeile in der Rückfrage beim Löschen.
- Gesperrt bleiben „/“ selbst, `/dev`, `/proc`, Verknüpfungen und der Ordner eines nicht eingesteckten USB- oder M.2-Laufwerks. Was die Konsole selbst schreibgeschützt hält, lehnt sie weiter ab.

## Hinweise
- **Bitte im Systembereich vorsichtig arbeiten.** Wer unter `/system_data`, `/user` oder `/system` das Falsche löscht oder verschiebt, riskiert eine Konsole, die nicht mehr startet.
- **Aktualisieren:** „Jetzt aktualisieren“ in der App genügt (ab v2.8.0). Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden.
- **An der Konsole erprobt (Firmware 12.00):** Die Ordnerlisten melden den Systembereich richtig, `/dev` bleibt gesperrt, und in einem Testordner wurden Berechtigungen geändert, auch für alles darin.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.11.0.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
Ein Nutzer hat das Ändern von Berechtigungen im Dateimanager vorgeschlagen – danke!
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

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.10.2...v2.11.0
