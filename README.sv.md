<div align="center">

<img src="docs/images/header.jpg" alt="PS5 Cooling &amp; System Center - Pro" width="860">

# PS5 Cooling & System Center - Pro

**Fläktstyrning, temperaturövervakning och systemcentral för den jailbreakade PlayStation 5,<br>som används i en webbläsare (konsol, mobil, dator) eller som helskärmsapp på TV:n med handkontrollen, på sju språk.**

![Version](https://img.shields.io/badge/Version-2.17.8-1f6feb)
![Firmware](https://img.shields.io/badge/FW-1.00%20till%2014.42%20st%C3%B6d-2ea44f)
![Licens](https://img.shields.io/badge/Licens-GPL--3.0--or--later-blue)
![Plattform](https://img.shields.io/badge/Plattform-PS5%20Payload-003791)
![Språk](https://img.shields.io/badge/Spr%C3%A5k-DE%20%C2%B7%20EN%20%C2%B7%20IT%20%C2%B7%20ES%20%C2%B7%20FR%20%C2%B7%20RU%20%C2%B7%20SV-lightgrey)

[Funktioner](#funktioner) · [Snabbstart](#snabbstart) · [Krav](#krav) · [Användning](#användning) · [Dokumentation](#dokumentation) · [Juridiskt](#juridisk-information-och-ansvarsfriskrivning) · [Medverkande](#medverkande-och-tack)

[Deutsch](README.de.md) · [English](README.md) · [Italiano](README.it.md) · [Español](README.es.md) · [Français](README.fr.md) · [Русский](README.ru.md) · **Svenska**

<img src="docs/images/en/kuehlung.jpg" alt="Kylning: temperatur, fläkt, pågående spel, måltemperatur och driftläge" width="860">

</div>

En homebrew-payload (ELF) som läser PS5:ans temperatursensorer, styr fläkten längs en tyst, justerbar komfortkurva och levereras med en webbapp och en helskärmsapp. Dessutom: hantering av spel, filer, payloads och profil. Allt körs på själva konsolen, utan dator och utan internet.

## Två gränssnitt

En app, två sätt att använda den. Helskärmsappen kan nästan allt som webbappen kan; bara att ladda upp och hämta filer går enbart i webbläsaren.

<table>
  <tr>
    <td width="50%"><img src="docs/images/en/kuehlung.jpg" alt="Webbapp: kylning"></td>
    <td width="50%"><img src="docs/images/en/vollbild-kuehlung.jpg" alt="Helskärmsapp: kylning"></td>
  </tr>
  <tr>
    <td valign="top">
      <h3>🌐 Webbapp</h3>
      I konsolens webbläsare eller från mobil och dator i hemnätverket: <code>http://&lt;PS5-IP&gt;:8086</code>. Som ruta <b>FAKE86922</b> öppnar ett tryck konsolens webbläsare med appen. Fyra teman, sju språk, handbok och FAQ inbyggda.
    </td>
    <td valign="top">
      <h3>📺 Helskärmsapp</h3>
      Rutan <b>FAKE86921</b> i konsolens medieområde fyller TV:n och styrs enbart med handkontrollen, helt utan webbläsare. L1/R1 byter sida, L2/R2 vy, <b>X</b> öppnar eller startar, <b>Triangel</b> visar mer, <b>Fyrkant</b> öppnar åtgärderna.
    </td>
  </tr>
</table>

## Funktioner

<table>
  <tr>
    <td width="33%" valign="top">
      <h3>🌡️ Kylning</h3>
      Tyst fläktstyrning mot en måltemperatur (50–91 °C), driftlägen, profiler per spel (med förslag utifrån dina egna sessioner och deras uppmätta effekt), ett tystare mål på natten, ett fläkttest, en säkerhetsramp och en fläktvakt.
    </td>
    <td width="33%" valign="top">
      <h3>📊 Mätvärden</h3>
      Processor, SoC, grafik (Pro), fläkt, kärnbelastning, klockfrekvenser, strömskenor, bildfrekvens och handkontrollens batteri, med historik.
    </td>
    <td width="33%" valign="top">
      <h3>🎮 Spel</h3>
      Starta, stäng, kopiera, flytta, radera, konvertera till exFAT/ffpkg/ffpfsc/FPKG, LZ4- och zstd-paket, APR-EMU, PlayGo. Stor vy (standard) eller kompakt.
    </td>
  </tr>
  <tr>
    <td valign="top">
      <h3>💾 Spela utan installation</h3>
      PS5-FPKG, PS4-fake-PKG, spelmappar och avbilder, med inbyggda Kraken Mount (quer3q).
    </td>
    <td valign="top">
      <h3>📦 Paket & spelsparningar</h3>
      Hitta, dela och installera PKG; säkerhetskopiera och återställ spelsparningar och för över dem till en annan konsol som ZIP; speltid med temperaturer.
    </td>
    <td valign="top">
      <h3>📁 Filer & payloads</h3>
      Filhanterare för konsolen och enheterna (även NTFS) med sökning; hämta payloads från två listor (en är Payload Managers), starta och avsluta dem, ladda dem efter varandra som profiler.
    </td>
  </tr>
  <tr>
    <td valign="top">
      <h3>🖥️ System & logg</h3>
      Modell, firmware, nätverk, skärm; händelselogg och levande kärnlogg med inspelning.
    </td>
    <td valign="top">
      <h3>🕹️ Genvägar på handkontrollen</h3>
      L1/R1 byter sida, L2/R2 rullar; två tryck på Mute visar temperatur och fläkt på TV:n.
    </td>
    <td valign="top">
      <h3>🚀 Startrutor</h3>
      Två mappar för <code>/data/homebrew</code>: <code>FAKE86921</code> startar helskärmsappen, <code>FAKE86922</code> öppnar webbappen.
    </td>
  </tr>
</table>

### Vyer i webbappen

<table>
  <tr>
    <td width="50%"><img src="docs/images/en/spiele.jpg" alt="Spelbibliotek"></td>
    <td width="50%"><img src="docs/images/en/spiele-gross.jpg" alt="Spel i stor vy"></td>
  </tr>
  <tr>
    <td align="center"><sub>Spel: bibliotek i kompakt vy med start, kopiering, konvertering</sub></td>
    <td align="center"><sub>Spel i stor vy (standard): stora omslag, knappar med text (växlas på sidan Spel)</sub></td>
  </tr>
  <tr>
    <td><img src="docs/images/en/spielzeit.jpg" alt="Speltid"></td>
    <td><img src="docs/images/en/dateimanager.jpg" alt="Filhanterare"></td>
  </tr>
  <tr>
    <td align="center"><sub>Speltid med dagsdiagram och temperaturer</sub></td>
    <td align="center"><sub>Filhanterare för konsolen och USB-enheter</sub></td>
  </tr>
  <tr>
    <td><img src="docs/images/en/payloads.jpg" alt="Payloads"></td>
    <td><img src="docs/images/en/system.jpg" alt="System"></td>
  </tr>
  <tr>
    <td align="center"><sub>Payloads: profiler, pågående och sparade</sub></td>
    <td align="center"><sub>System: konsol, nätverk, skärm</sub></td>
  </tr>
</table>

<details>
<summary><b>Fler vyer</b> (kylning i detalj, spelsparningar, paket, profil, logg, mobil)</summary>
<br>
<table>
  <tr>
    <td width="50%"><img src="docs/images/en/kuehlung-diagramme.jpg" alt="Fläktkurva, temperaturhistorik och sensorer"></td>
    <td width="50%"><img src="docs/images/en/spielstaende.jpg" alt="Säkerhetskopiering av spelsparningar"></td>
  </tr>
  <tr>
    <td><img src="docs/images/en/pakete.jpg" alt="Installera paket"></td>
    <td><img src="docs/images/en/profil.jpg" alt="Profil med 30 inbyggda profilbilder"></td>
  </tr>
  <tr>
    <td><img src="docs/images/en/protokoll.jpg" alt="Logg"></td>
    <td align="center"><img src="docs/images/en/kuehlung-mobil.jpg" alt="Kylning på en mobil" width="240"></td>
  </tr>
</table>
<sub>Alla bilder använder exempeldata och påhittade spel och togs med version 1.99.0; gränssnittet visas på engelska.</sub>
</details>

### Vyer i helskärmsappen

<table>
  <tr>
    <td width="50%"><img src="docs/images/en/vollbild-spiele.jpg" alt="Helskärmsapp: spel"></td>
    <td width="50%"><img src="docs/images/en/vollbild-dateien.jpg" alt="Helskärmsapp: filhanterare"></td>
  </tr>
  <tr>
    <td align="center"><sub>Spel: bibliotek med start, detaljer och åtgärder</sub></td>
    <td align="center"><sub>Filhanterare: en mapp på USB-enheten</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/images/en/vollbild-payloads.jpg" alt="Helskärmsapp: payloads"></td>
    <td width="50%"><img src="docs/images/en/vollbild-spielzeit.jpg" alt="Helskärmsapp: speltid"></td>
  </tr>
  <tr>
    <td align="center"><sub>Payloads: se och avsluta pågående</sub></td>
    <td align="center"><sub>Speltid med dagsöversikt</sub></td>
  </tr>
</table>
<sub>Alla bilder använder exempeldata och påhittade spel och togs med version 1.99.0; gränssnittet visas på engelska.</sub>

<details>
<summary><b>Alla funktioner i detalj</b></summary>

**Kylning**
- Håller en måltemperatur (standard 66 °C, justerbar 50–91 °C) med glidande medelvärde, dödzon och trend och ändrar fläkthastigheten bara i små steg.
- Tyst, balanserat och kyligt läge, snabbval och egna regler per spel.
- Från säkerhetstemperaturen (standard 78 °C) körs fläkten upp kraftigt; en separat fläktvakt ger tillbaka den till konsolen om regleringen hänger sig och håller full kylning vid överhettning. Utan appen reglerar konsolen sig själv.
- Nattläge: ett tystare mål mellan två klockslag; tiden är den på den enhet där sidan är öppen.
- Överhettningsskydd (av från fabrik, du slår på det): stänger av konsolen om den varmaste sensorn ligger kvar 15 sekunder på 95 °C eller 5 minuter på 85 °C medan fläkten redan går på full fart; båda gränserna är justerbara, en varning kommer tio sekunder innan.
- Fläkttest med ett knapptryck och konsolens inlärda lägsta fläkthastighet (20 % i vila, 34 % i spel), som visas i diagnosen.

**Spel**
- Starta (från konsolens webbläsare stängs sidan direkt), stäng, radera (frågar först), flytta eller packa upp med ShadowMountPlus; kopiera till en annan enhet som spel för ShadowMountPlus (`homebrew`), för Kraken Mount (`Kraken-Games`) eller som säkerhetskopia.
- Konvertera till exFAT-, ffpkg- och ffpfsc-avbilder utan dator (samma tre mål); allt läses tillbaka och kontrolleras, med en `.sha256`-fil, och osignerade PS5-programfiler fejksigneras. Dessutom ett felsöknings-FPKG (`.pkg`) för Kraken Mount, skrivet av det inbyggda Dump Forge (quer3q).
- LZ4- och zstd-paket, AMPR-index, APR-EMU (ampr_emu och AMPR EMU NG), PlayGo-stub och DLC-moduler per spel; kontrollera, packa upp och reparera avbilder.
- KrakenMount: spela FPKG, spelmappar och avbilder från mapparna `Kraken-Games` utan installation, med Kraken Mount från quer3q (inbyggt, avstängt från början). Från Kraken Mount 0.5.0 även PS4-spel: fake-signerade PS4-spelpaket (`.pkg`), PS4-spelmappar och avbilder, från vilken enhet som helst (intern SSD, USB eller M.2). Spel som PS4Mount anmälde i tidigare versioner av appen lämnas över till Kraken Mount med en knapp på fliken (spel, uppdateringar och DLC flyttas till `Kraken-Games`). En lampa på fliken visar vilket program som har vilka mappar. Tillsammans med ShadowMountPlus:
  - **ShadowMountPlus körs och Kraken Mount är påslaget i appen:** båda körs sida vid sida. ShadowMountPlus använder de vanliga spelmapparna (`homebrew`, `etaHEN/games`), Kraken Mount bara spelen i mapparna `Kraken-Games`.
  - **Kraken Mount påslaget i appen, ShadowMountPlus inte laddat:** Kraken Mount startar även spelen i `homebrew` och `etaHEN/games`.
  - **Kraken Mount skickat separat som payload (inte påslaget i appen):** det får inte köra bredvid ShadowMountPlus, annars fungerar Kraken Mount inte och startar inga spel.
- Skiva: visar vilken skiva som ligger i enheten (PS2/PS3/PS4/PS5, titel-ID), gör en avbild av PS2-DVD och PS3-skivor med CRC-32, MD5 och SHA-1, på begäran kontrollerad mot Redump (efter ps-disc-detect), och dumpar PS5- och PS4-spel som installerats från skiva till en enhet som säkerhetskopia.
- Speltid med temperaturer, säkerhetskopiera och återställ spelsparningar, hitta, dela och installera paket, historik över alla jobb.

**Hantering**
- Filhanterare: visa, redigera, hämta och ladda upp (även hela mappar), skapa mappar, byta namn, kopiera, flytta, ta bort – överallt, med hastighet och återstående tid vid kopiering; borttagning frågar först och anger vad som försvinner. Sökning efter namn i mappen eller under den (även på hela enheten), och mappar med ett titel-ID som namn visar spelets titel.
- NTFS-enheter (Windows): läsa och skriva NTFS-minnen och -diskar i filhanteraren (ladda upp, skapa mappar, kopiera, flytta, ta bort; utan att byta namn eller ersätta), mata ut utan ShadowMountPlus (drivrutin från PS5-NTFS-BROWSER av abcde6543).
- Payloads: se och avsluta pågående, starta egna `.elf` från en mapp eller ett USB-minne, profiler som startföljd; hämta och uppdatera payloads från itsPLK:s Payload Manager-lista och från strongt1mes lista (med SHA-256-kontroll).
- Profil: visningsnamn och profilbild (30 inbyggda bilder eller en egen fil); aktivera ett offlinekonto (som OffAct gör) och skriva en falsk inloggning (np-fake-signin av earthonion).
- Tema: Standard, Ljust, Mörkt och Optimal (snabbast att rita, tänkt för TV:n); varje enhet minns sitt val.
- System: modell, firmware, drifttid, lagring, nätverk; råa sensorer och diagnos i expertläge.
- Sidhuvud på varje sida: viloläge, starta om, stäng av, felsäkert läge (ett klick var).

**Teknik**
- Egen HTTP-server utan tredjepartsbibliotek, ett dokumenterat [JSON-gränssnitt](docs/API.md), inställningar i `/data/PS5-Cooling-Center/config.json`.
- Lite internetåtkomst. Av sig själv frågar appen bara GitHub om det finns en ny version av den: kort efter starten, en gång om dagen och när du öppnar den (högst var tionde minut). Det går att stänga av under System → Appuppdatering. Allt annat hämtas bara när du öppnar det eller trycker på det: katalogen på sidan ”Emulatorer” (prosperostore.net eller dess kopia på GitHub), payload-listor och payloads, appuppdateringar och en nyare utgåva av AMPR EMU NG. Kraken Mount och Dump Forge är inbyggda i appen och hämtas aldrig. I övrigt pratar appen bara med program på konsolen och med webbläsarna i hemnätverket.

</details>

## Snabbstart

1. Hämta `PS5_Cooling_System_Center_v<version>.elf` från [Releases](../../releases).
2. Skicka den till konsolen (ELF-laddare, port **9021**), till exempel:
   ```bash
   nc -q0 <PS5-IP> 9021 < PS5_Cooling_System_Center_v2.17.8.elf
   ```
3. Öppna **`http://<PS5-IP>:8086`** i en webbläsare (aviseringen uppe till vänster på TV:n visar också adressen).

> [!TIP]
> **Starta utan att skicka:** packa upp `FAKE86921.zip` (helskärmsapp med handkontroll) och/eller `FAKE86922.zip` (webbgränssnitt i webbläsaren) från releasen och kopiera mapparna till `/data/homebrew/`. ShadowMountPlus (utan det Kraken Mount, om det är påslaget) lägger till rutorna; ett tryck startar appen.

> [!IMPORTANT]
> Bara **en** instans får köra åt gången, annars kämpar två program om fläkten. En gammal instans kan avslutas på sidan ”Payloads”. Mer i [LIESMICH](docs/LIESMICH.txt) (tyska).

> [!WARNING]
> **ShadowMountPlus och Kraken Mount:** med Kraken Mount påslaget i appen kan ShadowMountPlus köra samtidigt utan problem (detaljer under KrakenMount i funktionslistan). En Kraken Mount-ELF som du själv skickar till konsolen får **inte** köra bredvid ShadowMountPlus: den skulle inte fungera och inte starta några spel. Avsluta först ShadowMountPlus eller slå på Kraken Mount i appen i stället.

## Krav

| | |
| --- | --- |
| **Konsol** | Jailbreakad PS5 med en ELF-laddare på port 9021 ([elfldr](https://github.com/ps5-payload-dev/elfldr) eller liknande) |
| **Firmware** | **Stöd för FW 1.00 till 14.42** |
| **Testad** | PS5 Pro (CFI-7021) och PS5 Slim (CFI-2116), firmware 12.00; flera användare rapporterar att även 4.xx till 10.xx och 13.60 fungerar |
| **Fläkt** | [kstuff](https://github.com/EchoStretch/kstuff-lite) (utan den fungerar sensorer och gränssnitt, men inte fläktstyrningen) |
| **Nätverk** | En webbläsare i samma nätverk, eller konsolens egen webbläsare |
| **Valfritt** | [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus) för att flytta, packa upp och för startrutorna; utan det spelar det inbyggda Kraken Mount dess mappar |

<details>
<summary>Firmware och SDK i detalj</summary>

ELF-filen är byggd med PS5-payload-SDK **v0.52** och dess nyaste startkod (23.12.2026), som känner till alla firmware **från 1.00 upp till 14.42**. En firmware som startkoden inte känner till når aldrig `main()`: programmet startar då inte alls och skriver ingenting i loggen. Grafiktemperaturen finns bara på Pro.
</details>

## Användning

| Sida | Innehåll |
| --- | --- |
| **Kylning** | Status, historik, sensorer, måltemperatur, driftläge, profiler per spel med förslag |
| **Spel** | Bibliotek, speltid, spelsparningar, paket, KrakenMount, Skiva (med skivenhet), säkerhetskopior, historik |
| **Filhanterare** | Mappar på konsolen och enheterna (även NTFS), sökning |
| **Payloads** | Pågående, sparade och USB-payloads, profiler, hämta payloads |
| **System** | Konsol, lagring, nätverk, diagnos |
| **Profil** | Visningsnamn, profilbild, offlinekonto, falsk inloggning |
| **Logg** | Appens händelser och den levande kärnloggen |
| **Medverkande** | Tack till utvecklarna; dessutom **handboken** och **FAQ** på sju språk |

**På handkontrollen (konsolens webbläsare):** L1 / R1 föregående / nästa sida · L2 / R2 rulla upp / ned · Mute två gånger: temperatur och fläkt på TV:n.

> [!WARNING]
> Gränssnittet har **ingen inloggning**: varje enhet i hemnätverket kan läsa och ändra. Ställ inte in portvidarebefordran till port 8086. Vill du bara tillåta konsolens webbläsare, sätt `bind_address` till `127.0.0.1`. Detaljer i [handboken](docs/HANDBUCH.md#zugriff-und-sicherheit-im-heimnetz) och i [säkerhetspolicyn](SECURITY.md).

## Dokumentation

| Dokument | Innehåll |
| --- | --- |
| [Handbok](docs/HANDBUCH.md) | Användning i detalj (tyska; också i appen, på sju språk) |
| [API](docs/API.md) | Alla slutpunkter och konfigurationsfält |
| [Utveckling](docs/ENTWICKLUNG.md) | Bygga, skicka, felsökning, källkodens uppbyggnad |
| [Ändringar](CHANGELOG.md) | Vad som ändrats i vilken version |
| [Beslutslogg](docs/ERWEITERUNGEN.md) | Varför saker är byggda som de är, vad som mätts |
| [Tredjepartsdelar](THIRD_PARTY_NOTICES.md) | Övertagen kod och dess licenser |
| [Bidra](CONTRIBUTING.md) · [Säkerhet](SECURITY.md) | Bidrag och rapportering av sårbarheter |

<details>
<summary><b>Bygga från källkoden</b></summary>

Du behöver [PS5-payload-SDK](https://github.com/EchoStretch/sdk/releases/tag/v0.52) **v0.52** med startkoden för 14.42 (hur man lägger in den: [docs/ENTWICKLUNG.md](docs/ENTWICKLUNG.md#bauen), på tyska); bygget kontrollerar att det känner varje firmware från 1.00 till 14.42 och avbryts annars. I Windows räcker Git Bash med GNU Make och LLVM 21:

```bash
tools/build-windows.sh
```

I Linux eller WSL:

```bash
export PS5_PAYLOAD_SDK=$HOME/ps5sdk/sdk
make
```

Resultatet är `PS5_Cooling_Center.elf`; `tools/make_starter.sh` bygger de två rutorna (kräver WSL). Allt annat står i [docs/ENTWICKLUNG.md](docs/ENTWICKLUNG.md).
</details>

## Juridisk information och ansvarsfriskrivning

> [!CAUTION]
> **Ingen officiell produkt, ingen piratkopiering, inget ansvar.** Projektet har ingen koppling till konsolens rättighetsinnehavare. Det innehåller inga spel, ingen firmware och inga tredjepartsnycklar (bara en offentligt känd nyckel för egenbyggda testpaket, se THIRD_PARTY_NOTICES.md); dumpningen (fliken Disc) låter bara din egen konsol dekryptera spelen som är installerade på den, för en säkerhetskopia. Av sig självt frågar det bara GitHub om en ny version av appen (går att stänga av); allt annat från internet kommer bara när du ber om det: payload-listorna med deras filer, appuppdateringar, emulatorkatalogen med dess nedladdningar och en nyare utgåva av AMPR EMU NG. Att modifiera en konsol kan kosta garanti och konto; risken bär den som gör det. Programmet tillhandahålls **utan någon garanti**.

<details>
<summary>Fullständig text</summary>

> Detta avsnitt är allmän information och ingen juridisk rådgivning. Den som använder projektet ansvarar själv för att användningen är tillåten i det egna landet och gentemot de egna avtalsparterna.

- **Ingen officiell produkt.** ”PlayStation”, ”PS5” och tillhörande logotyper är varumärken som tillhör sina respektive ägare. Projektet har ingen koppling till dem och stöds eller godkänns inte av dem. Alla övriga namn tillhör sina respektive ägare.
- **Din konsol, ditt ansvar.** Programmet körs bara på en konsol som ägaren själv har modifierat. Att modifiera den kan strida mot användarvillkor och leda till förlorad garanti, avstängning av kontot eller konsolen och i vissa länder också rättsliga följder. Risken bär den som modifierar konsolen och använder programmet.
- **Ingen piratkopiering.** Projektet är **inte** avsett att skaffa, sprida eller använda piratkopior och stöder det inte. Kopiering, flyttning och konvertering fungerar bara på spel som redan ligger på din egen konsol och är avsedda för säkerhetskopior av lagligt förvärvade spel. Att hitta, dela, installera och montera paket från USB fungerar bara på paket som du själv har lagt på konsolen eller en enhet; appen skaffar inga. Att sprida upphovsrättsskyddat innehåll är straffbart i de flesta länder. Hjälp med det finns inte här, inte heller i ärenden (issues).
- **Inga tredjeparts systemfiler i förrådet.** Systembibliotek, firmware och proprietära SDK-filer varken levereras eller tas emot (se [CONTRIBUTING](CONTRIBUTING.md)). De 30 profilbilderna har skapats av författaren.
- **Ingen garanti, inget ansvar.** Programmet ingriper i konsolens fläktstyrning och systemfunktioner. Det tillhandahålls i befintligt skick, **utan någon garanti** (GNU GPL, avsnitt 15 och 16). Författaren ansvarar inte för skador på konsol, data eller konton. En dammig konsol kyler sämre, hur fläkten än styrs.
- **Integritet.** Historik, logg och inställningar stannar på konsolen i `/data/PS5-Cooling-Center/`. Appen skickar inget av detta till internet; sökningen efter en ny version frågar bara GitHub efter den senaste utgåvan. I webbläsaren laddar sidan ”Medverkande” den lilla ikonen från github.com en gång för att se om webbläsaren har internet; först då går länkarna att klicka på.
- **Tredjepartsprojekt** står under sina egna licenser, se [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
</details>

## Bidra och rapportera fel

Fel och önskemål är välkomna som [ärende (issue)](../../issues), med konsolmodell, firmware, version och den exporterade loggen (sidan ”Logg”). Bidrag: [CONTRIBUTING.md](CONTRIBUTING.md). Rapportera säkerhetsproblem enligt beskrivningen i [SECURITY.md](SECURITY.md).

## Medverkande och tack

Det här projektet står på axlarna av PS5-homebrew-gemenskapen. **Tack!** Ett alldeles särskilt tack till **[Gezine](https://github.com/Gezine)**: utan Gezines arbete skulle inget homebrew köra på många konsoler, och därmed inte heller den här appen.

<details>
<summary><b>Plattform och verktyg</b></summary>

- **John Törnblom och alla som bidrar till [ps5-payload-dev](https://github.com/ps5-payload-dev)**: [PS5-payload-SDK](https://github.com/ps5-payload-dev/sdk), payload-laddaren [elfldr](https://github.com/ps5-payload-dev/elfldr), [klogsrv](https://github.com/ps5-payload-dev/klogsrv), [ftpsrv](https://github.com/ps5-payload-dev/ftpsrv), [websrv](https://github.com/ps5-payload-dev/websrv) och [OffAct](https://github.com/ps5-payload-dev/offact) (aktivering av offlinekonton, överförd till C).
- **Utvecklarna av kstuff**: [sleirsgoevy](https://github.com/sleirsgoevy), [EchoStretch](https://github.com/EchoStretch) och [drakmor](https://github.com/drakmor) ([kstuff-lite](https://github.com/EchoStretch/kstuff-lite)). Utan kstuff fanns ingen åtkomst till fläktstyrenheten.
</details>

<details>
<summary><b>Kod från andra projekt (porterad eller inbyggd)</b></summary>

- **[gasb07](https://github.com/gasb07), [PS4Mount](https://github.com/gasb07/ps4mount)** (GPL-3.0): PS4-fake-PKG utan installation; PS4-stödet i Kraken Mount (från 0.5.0) är porterat från ps4mount.
- **[RenanGBarreto](https://github.com/RenanGBarreto), [rdmrocha](https://github.com/rdmrocha) och de som bidrar till [MkPFS](https://github.com/PSBrew/MkPFS)** ([PSBrew](https://github.com/PSBrew), GPL-3.0): exFAT-, PFS- och PFSC-avbilder.
- **[SvenGDK](https://github.com/SvenGDK), [UFS2Tool](https://github.com/SvenGDK/UFS2Tool)** (BSD-2-Clause): förebilden för UFS2-/ffpkg-skrivaren.
- **[drakmor](https://github.com/drakmor)**: [ampr_emu](https://github.com/drakmor/ampr_emu) (LZ4-asset-paket, APR-EMU), [pgo_stub](https://github.com/drakmor/pgo_stub) och [dlc_emu](https://github.com/drakmor/dlc_emu) (inbyggda versioner, GPL-3.0).
- **[quer3q](https://github.com/quer3q)** (GPL-3.0-or-later): [AMPR EMU NG](https://github.com/quer3q/ampr-emu-ng), en vidareutveckling av ampr_emu som också läser zstd-paket (0.5.4 och 0.5.3 inbyggda, nyare på begäran); [Kraken Mount](https://github.com/quer3q/kraken-mount), programmet bakom fliken ”KrakenMount” (inbyggd är utgåvan 0.6.5, som innehåller sex rättelser från det här projektet, ändrad i några få byte för att köras bredvid ShadowMountPlus); [Dump Forge](https://github.com/quer3q/ps5-dump-forge), motorn för FPKG och för packning vid konvertering (inbyggt som eget bygge av 0.7.3 som även skriver PS4-paket, med ändrade texter: se THIRD_PARTY_NOTICES.md). Appens zstd-paket och fejksignering följer deras format.
- **BlackBearReloaded, ps5-homebrew-ui, ps5-opengl och ps5-native-app-boilerplate** (GPL-3.0): helskärmsappen bygger på ps5-homebrew-ui (från den bevarade kopian hos [JMUtechnologies](https://github.com/JMUtechnologies/ps5-homebrew-ui)), webbläsarrutan efter boilerplaten.
- **[itsPLK](https://github.com/itsPLK), [ps5-pkg-manager](https://github.com/itsPLK/ps5-pkg-manager)** (GPL-3.0): paketens uppbyggnad och installationsförloppet (egen kod efter denna förebild).
- **[phantomptr](https://github.com/phantomptr), [ps5upload](https://github.com/phantomptr/ps5upload)** (GPL-3.0): profilfunktionen och profilbildens format; sättet att läsa temperaturen på en USB-enhet (SCSI LOG SENSE, sida 0x0D).
- **[EchoStretch](https://github.com/EchoStretch) och slopmaster33, [ps5-app-dumper](https://github.com/EchoStretch/ps5-app-dumper)** 2.10 (GPL-3.0-or-later): grunden för dumpningen på fliken Skiva, övertagen och nyskriven för appen (med self pager av [idlesauce](https://github.com/idlesauce), SELF-strukturer efter Cryptogenics PS5-SELF-Decrypter).
- **slopmaster33, webhb** (GPL-3.0): QR-kodare.
- **[danthespal](https://github.com/danthespal), [MkPFS.CSharp](https://github.com/danthespal/MkPFS.CSharp)** (GPL-3.0): de fyra testade LZ4-profilerna (ASTRO BOT, EA Sports UFC 6, Insomniac-motorn, Unity-motorn), inbyggda oförändrade.
- **[Knutwurst](https://github.com/knutwurst), [PatchDL](https://github.com/knutwurst/ps5-patchdl)** (GPL-3.0): appens egen namnuppslagning och HTTPS-hämtning (för nedladdningarna från GitHub).
- **[abcde6543](https://github.com/abcde6543), [PS5-NTFS-BROWSER](https://github.com/abcde6543/PS5-NTFS-BROWSER)** (GPL-3.0-or-later): NTFS-drivrutinen (läsa och skriva) bakom NTFS-enheterna i filhanteraren, inbyggd (v1.4.0) med tillagda kontroller, en skrivcache och hantering av journalen.
- **[BearSSL](https://bearssl.org/)** 0.6 (Thomas Pornin, MIT): TLS för nedladdningarna från GitHub.
- **[Eric Biggers](https://github.com/ebiggers), [libdeflate](https://github.com/ebiggers/libdeflate)** (MIT) · **[Dave Gamble](https://github.com/DaveGamble), [cJSON](https://github.com/DaveGamble/cJSON)** (MIT) · **[LZ4](https://github.com/lz4/lz4)** (BSD-2-Clause) · **[zstd](https://github.com/facebook/zstd)** (BSD-3-Clause) · **[SQLite](https://sqlite.org/)** (allmän egendom) · **stb_image** (Sean Barrett, allmän egendom eller MIT; helskärmsappen).
</details>

<details>
<summary><b>Samspel, kunskap och förebilder</b></summary>

- **[drakmor](https://github.com/drakmor)**: [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus) (montera, flytta, packa upp spel) och [ps5-hwinfo](https://github.com/drakmor/ps5-hwinfo) (strömskenor, klockfrekvenser).
- **V-10, [exFAT2AMPR](https://github.com/exFAT2AMPR/exfat2ampr)**: listan för ”Automatiskt”, inspelning för att skapa profiler, skötsel av spelens insticksmoduler.
- **theghostonline (Husam Osman), PS5 LZ4 Compression**: filer som måste ligga löst vid packning, rättigheter 0777, reparation vid kontroll av paketen, urval av de testade profilerna.
- **[kerrdec97](https://github.com/kerrdec97), [exFAT Image Builder](https://github.com/kerrdec97/ps5-exfat-builder)**: parametrar för `.ffpkg`-avbilder.
- **[itsPLK](https://github.com/itsPLK)**: [ps5-unified-autoloader](https://github.com/itsPLK/ps5-unified-autoloader) och [Payload Manager](https://github.com/itsPLK/ps5-payload-manager) (förebild och lista för ”Hämta payloads”, [ps5-payloads-mirror](https://github.com/itsPLK/ps5-payloads-mirror)).
- **[StonedModder](https://github.com/StonedModder), [ps-game-state-lib](https://github.com/StonedModder/ps-game-state-lib)** (MIT): igenkänning av pågående spel.
- **[ItsBlurf](https://github.com/ItsBlurf), [BFpilot](https://github.com/ItsBlurf/BFpilot)** (MIT): förebild för helskärm i konsolens webbläsare (hur man hittar och ändrar storleken på ett kort i konsolens meny); idén kommer från [owendswang](https://github.com/owendswang/ps5-web-browser-fullscreen).
- **[earthonion](https://github.com/earthonion), [Garlic SaveMgr](https://github.com/earthonion/garlic-savemgr)**: förebild för att föra över spelsparningar till en annan konsol (ZIP-filens format med `chives.json`, vägen via konsolens egen montering); appens kod är nyskriven. Dessutom np-fake-signin 1.3, inbyggt oförändrat för den falska inloggningen.
- **[etaHEN](https://github.com/etaHEN/etaHEN)** och **[onionHEN](https://github.com/aydencharles/onionHEN)**: systemanrop, mätvärden, bildfrekvens.
- **[Soniciso](https://git.etawen.dev/soniciso), [Elf Arsenal](https://git.etawen.dev/soniciso/elf-arsenal)**: förebild för många funktioner (koden skrevs varje gång om).
- **BestPig, [BackPork](https://github.com/BestPig/BackPork)**: principen med ersättningsbibliotek.
- **Juma Sayeh och Osama Abualia, PS5 Game Compressor**: idéer för kontroll och konvertering (allt omskrivet; källkoden har ingen licens).
- **PS4FFPFSC** 0.2.9 (GPL-3.0-or-later): förebild för vad en PS4-spelmapp behöver för att bli en avbild (nyskrivet i C).
- **Transmission för PS5** (GPL-3.0-or-later): förebild för två skydd vid utmatning (vem som fortfarande har filer öppna på enheten, en utmatning som aldrig kom tillbaka).
- **[Daniel Nylander](https://github.com/yeager)**: den svenska översättningen av webbgränssnittet.
- **Linux-drivrutinen `hid-playstation`** (DualSense-batteri) · **Xbox 360 DashLaunch** (tanken på tyst reglering) · **ps-disc-detect** (förebild för fliken Skiva).
</details>

<details>
<summary><b>Tack till gemenskapen</b></summary>

Deras kod finns inte i den här appen, men utan deras delade arbete skulle scenen inte finnas som den gör: [owendswang](https://github.com/owendswang), [LightningMods](https://github.com/LightningMods), [Andy Nguyen / TheFloW](https://github.com/TheOfficialFloW), [Specter](https://github.com/Cryptogenic), [ChendoChap](https://github.com/ChendoChap), [flatz](https://github.com/flatz), [Al Azif](https://github.com/Al-Azif), [zecoxao](https://github.com/zecoxao), [ArkSama](https://github.com/ArkSama), [nexgen999](https://github.com/nexgen999), [matem6](https://github.com/matem6), [Phoenixx1202](https://github.com/Phoenixx1202), [SiSTR0](https://github.com/SiSTR0) – och alla andra som bidrar med kod, tester, guider eller svar. I appen står alla med bild på sidan ”Medverkande”.
</details>

Saknas du här eller är felaktigt beskriven: säg till, så kompletteras listan gärna.

## Licens

Copyright © 2026 strongt1me · **GNU General Public License v3.0 eller senare**, se [LICENSE](LICENSE). Till och med 1.45.1 gällde MIT; från 1.46.0 gäller GPL-3.0-or-later eftersom delar är hämtade från GPL-projekt (detaljer i [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)).

<sub>Den här README finns också på [Deutsch](README.de.md), [English](README.md), [Italiano](README.it.md), [Español](README.es.md), [Français](README.fr.md) och [Русский](README.ru.md). Handboken och FAQ följer med varje release på alla sju språk.</sub>
