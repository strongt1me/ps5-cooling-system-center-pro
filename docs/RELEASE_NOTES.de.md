# PS5 Cooling & System Center – Pro v2.17.7

## Highlights
- **Dump Forge 0.7.3 und Kraken Mount 0.6.4** sind eingebaut, und die App nutzt nur noch diese eingebauten Fassungen.
- **Der Konvertier-Auftrag zeigt, was Dump Forge** zum Ergebnis zu sagen hat, im Browser und in der Vollbild-App.
- **Das exFAT-Abbild ist jetzt das empfohlene Format**, wenn du einen Spielordner konvertierst.

## Neu
- **Hinweise von Dump Forge:** Wird ein Paket oder ein gepacktes Abbild anders als erwartet, obwohl der Auftrag weiterläuft und gut endet, steht das jetzt beim Auftrag. Beispiele sind eine PlayGo-Aufteilung, die nicht übernommen werden konnte, oder ein Bild im falschen Format. In der Vollbild-App zeigt die Karte „Konvertieren“ unter Aufträge, wie viele Hinweise es gibt, und die Quadrat-Taste öffnet sie nach dem Ende des Auftrags. Auch die Warteschlange und das Protokoll nennen sie.
- **PS5-Pakete behalten die eigene PlayGo-Aufteilung des Spiels** (Abschnitte, Szenarien, Sprachen), wenn deren Dateien in Ordnung sind. Das behebt bei einzelnen Spielen einen schwarzen Bildschirm oder gesperrte Menüpunkte; das Paket dafür neu bauen.
- **„Das ist das ganze Spiel“:** Ein PS4-Spiel, das mit installiertem Update gedumpt wurde, gibt sich als Update aus, und „PS4-PKG (mit Trophäen)“ war dann ausgegraut. Für so eine Quelle gibt es jetzt diesen Schalter, und mit ihm lässt sich das Paket bauen. Aus einem Update allein entsteht weiter kein spielbares Paket.
- **Kraken Mount erkennt PS4-Spiele, deren Titel-ID nicht mit CUSA beginnt.** Ein Aufruf des Installers der Konsole, der nie zurückkommt, blockiert es nicht mehr bis zum Neustart.

## Änderungen
- **Dump Forge und Kraken Mount lassen sich in der App nicht mehr von GitHub laden.** Neue Fassungen prüfen wir, sie kommen dann mit einem Update der App. Dateien, die du in die alten Ordner gelegt hast, bleiben liegen und werden nicht mehr benutzt. Die Suche nach einer neuen Version der App und das Laden einer neueren AMPR EMU NG gehen wie bisher.
- **Empfohlenes Format:** Das exFAT-Abbild steht in der Liste oben und ist vorgewählt, denn die Konsole spielt daraus, ohne etwas zu entpacken. ffpfsc spart Platz, wird aber beim Spielen laufend entpackt.

## Fehlerbehebungen
- **PS5-Paket bauen:** Der Fortschrittsbalken zeigte oft schon 100 %, wenn noch ein Viertel des Spiels fehlte, und die Restzeit fehlte. Größe, Prozent und Restzeit stimmen jetzt von Anfang bis Ende.
- **Kraken Mount und Ruhemodus:** Geht die Konsole in den Ruhemodus, schließt Kraken Mount kurz seine Seite. Die App hielt das für „ausgeschaltet“. Jetzt zeigt sie, dass Kraken Mount ruht, und startet keine zweite Kopie.
- **Dump Forge antwortet nicht:** Die App beginnt dann keinen Auftrag mehr damit. Die Konvertier-Warteschlange versucht es bis zu zehnmal, statt den Eintrag sofort aufzugeben.
- **ZIP-Dateien von Spielständen und Garlic SaveMgr 2.0.12:** Garlic SaveMgr lehnte ZIP-Dateien von Spielständen mit sehr vielen Dateien ab, und Spielstände aus seinen neueren ZIP-Dateien bekamen zu enge Rechte. Beides geht jetzt.

## Hinweise
- **Aktualisieren:** „Jetzt aktualisieren“ in der App genügt (ab v2.8.0). Sonst die neue ELF an Port 9021 senden und die Kacheln FAKE86921 und FAKE86922 aus diesem Release neu kopieren (die Vollbild-App muss dafür geschlossen sein), danach eine offene Webseite einmal neu laden.
- **An einer PS5 Slim mit echten Spielen ausprobiert (Firmware 12.00):** PS5-Pakete wurden gebaut und mit Kraken Mount gestartet, die Hinweise von Dump Forge und der Fortschrittsbalken beim Bauen geprüft, ein PS4-Paket mit Trophäen gebaut, PS5- und PS4-Spielstände aus ZIP-Dateien zurückgespielt, und nach dem Ruhemodus hatte Kraken Mount alle Spiele wieder bereit.
- **Noch nicht an einer Konsole ausprobiert:** ein Paket, das die eigene PlayGo-Aufteilung eines Spiels behält, und das Paket eines PS4-Spiels, das mit seinem Update gedumpt wurde.

## Downloads
| Datei | Wofür |
|---|---|
| `PS5_Cooling_System_Center_v2.17.7.elf` | Das Hauptprogramm (an Port 9021 senden) |
| `FAKE86921.zip` | Vollbild-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `FAKE86922.zip` | Browser-Kachel: den Ordner nach `/data/homebrew/` kopieren |
| `LIESMICH.txt` | Anleitung |
| `payload-manager.json` | Liste für den Payload Manager von itsPLK: `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` als Quelle eintragen, dann lädt er die App von GitHub (mit SHA-256-Prüfung) |

## Danke
An alle, deren Arbeit in der App steckt oder sie möglich macht – die ganze Liste steht in der App unter „Credits“ bzw. Profil → Danke. Für diese Fassung besonders [quer3q](https://github.com/quer3q) für Dump Forge und Kraken Mount und [earthonion](https://github.com/earthonion) für Garlic SaveMgr.

Und den Testern, die Fehler melden, ihre Protokolle schicken und Testfassungen ausprobieren.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.17.6...v2.17.7
