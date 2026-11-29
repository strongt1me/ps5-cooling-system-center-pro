# PS5 Cooling & System Center – Pro v2.0.0

## Highlights
- **Profilvorschläge je Spiel.** Die App lernt Spiel für Spiel, wie sich diese Konsole verhält – ohne Modell, mit nachprüfbarer Statistik. Je Sitzung in der Automatik misst sie die Zeit 1 °C oder mehr über dem Ziel, die Sprünge des Lüfters um mindestens 10 Prozentpunkte und die geltende Einstellung. Ab drei Sitzungen von mindestens 10 Minuten schlägt sie **Kühl** vor, wenn das Spiel 20 % der Zeit oder mehr über dem Ziel liegt (oder die Temperaturwarnung kam), sonst **Leise**, wenn der Lüfter 20-mal pro Stunde oder öfter springt. Jeder Vorschlag nennt seinen Grund aus den Messwerten, mit *Übernehmen* (legt das Spielprofil an) und *Ausblenden*. Die App schaltet nie selbst um. Browser: Kühlung → „Profile pro Spiel“; Vollbild: Kühlung → Einstellungen → Spielprofile.
- **Was ein gespeichertes Spielprofil bewirkt:** ab zwei Sitzungen mit dem Profil vorher → nachher (Zeit über dem Ziel, Lüftersprünge, typische Höchsttemperatur, Lüfter im Mittel), Verbesserungen grün.
- **Spielzeit** nennt für jede Sitzung ab 5 Minuten die Zeit über dem Ziel und die Lüftersprünge (Browser und Vollbild).

## Neu
- Ein Spielprofil entfernen fragt jetzt zuerst (Browser und Vollbild) und nennt Spiel, Ziel und Betriebsart.
- Namen in Kyrillisch, Griechisch, Polnisch/Tschechisch oder Japanisch/Chinesisch/Koreanisch bekommen richtige Initialen auf Spielkarten, Paketen und Payload-Kacheln.
- Anführungszeichen richten sich nach der Sprache, auch um Spielnamen: “…” auf Englisch, «…» auf Russisch, Spanisch und Italienisch, « … » auf Französisch, ”…” auf Schwedisch.
- Vollbild-App: Die Zeile zum Original auf der Auftragskarte ist kurz und behält den Ordner („Original verschoben → /mnt/ext0/PS5-Sicherung/Spiele“); eine Ablehnung oder ein Fehler behält den vollständigen Grund der App.
- Kürzere russische Texte in der Vollbild-App, wo sie abgeschnitten waren; zwei Meldungen des Spielwechsels sind jetzt in allen Sprachen übersetzt.
- Helles Design der Weboberfläche: Wirkungswerte, Hauptknöpfe und gedämpfter Text sind lesbar.

## Fehlerbehebungen
- Sitzungen mit Spielprofil wären fast nie gezählt worden: Beim Wechsel ins Spiel las die Spielzeit oft noch die Momentaufnahme der Regelung von vorher (ohne Spielprofil) und hielt das für einen Einstellungswechsel. Vor dieser ersten Veröffentlichung der Funktion gefunden und behoben; 67 Prüfungen decken die Auswertung ab.
- Browser: „Aktuelle Einstellung merken“ blieb nach einem Spielwechsel beim alten Spiel; am Handy rutschte „Auswerfen“ im Dateimanager neben das falsche Laufwerk; die Legende des Verlaufs und die Tabellen des Handbuchs ließen die Seite seitlich scrollen; „-1 °C“ und „In 0 von 3 Sitzungen“ bei fehlenden Werten; „undefined“ in einem Löschplan; 16 Texte waren nicht übersetzt.
- Vollbild: Auf der Zeile des laufenden Spiels (Spielzeit) stand „Alle anzeigen“, die Leertaste hieß „Empty“, an der Seriennummer fehlte der Hinweis, und die Einstellungen laden Spielprofile und Vorschläge jetzt sofort beim Öffnen.
- API: `GET /api/v1/library/orig/check` prüfte bei einem zu langen Ziel still einen gekürzten Pfad; jetzt abgelehnt wie bei POST.

## Hinweise
- **An der Konsole:** Slim und Pro laufen mit diesem Stand (gesendet und per SHA-256 geprüft); die Vorschläge antworten dort. Die Vorschläge selbst brauchen erst echte Spielsitzungen – drei Sitzungen von mindestens 10 Minuten je Spiel.
- **Am PC getestet:** 48 Host-Tests mit der Lüfter-Simulation, 401 Tests der Vollbild-App, Fuzzing der Sitzungsdatei und der Auswertung ohne Fund und eine Prüfung der ELF und beider Kacheln auf private Daten.
- Die Schwellen (3 Sitzungen, 10 Minuten, 20 % über dem Ziel, 20 Sprünge pro Stunde) sind Startwerte.
- Eine ältere Fassung der App überspringt die neuen Sitzungszeilen nur in ihrer Spielzeit-Anzeige; nichts geht verloren.
- Die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein). Danach eine offene Webseite einmal neu laden.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.0.0.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die vollständige Liste steht in der App unter „Credits“ bzw. Profil → Danke. Besonders **quer3q** für Kraken Mount, Dump Forge und AMPR EMU NG, **drakmor** für ShadowMountPlus, **abcde6543** für PS5-NTFS-BROWSER, **gasb07** für PS4Mount, **itsPLK** für den Payload Manager und den Payload-Spiegel sowie **John Törnblom** und allen Beteiligten am PS5-Payload-SDK.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v1.99.0...v2.0.0
