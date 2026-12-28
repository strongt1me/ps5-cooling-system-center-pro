<div align="center">

<img src="docs/images/header.jpg" alt="PS5 Cooling &amp; System Center - Pro" width="860">

# PS5 Cooling & System Center - Pro

**Controllo della ventola, monitoraggio della temperatura e centro di sistema per la PlayStation 5 con jailbreak,<br>usabile nel browser (console, telefono, PC) o come app a schermo intero sulla TV con il controller, in sette lingue.**

![Versione](https://img.shields.io/badge/Versione-2.17.6-1f6feb)
![Firmware](https://img.shields.io/badge/FW-da%201.00%20a%2014.42%20supportato-2ea44f)
![Licenza](https://img.shields.io/badge/Licenza-GPL--3.0--or--later-blue)
![Piattaforma](https://img.shields.io/badge/Piattaforma-PS5%20Payload-003791)
![Lingue](https://img.shields.io/badge/Lingue-DE%20%C2%B7%20EN%20%C2%B7%20IT%20%C2%B7%20ES%20%C2%B7%20FR%20%C2%B7%20RU%20%C2%B7%20SV-lightgrey)

[Funzioni](#funzioni) · [Avvio rapido](#avvio-rapido) · [Requisiti](#requisiti) · [Utilizzo](#utilizzo) · [Documentazione](#documentazione) · [Note legali](#note-legali-ed-esclusione-di-responsabilità) · [Riconoscimenti](#riconoscimenti-e-ringraziamenti)

[Deutsch](README.de.md) · [English](README.md) · **Italiano** · [Español](README.es.md) · [Français](README.fr.md) · [Русский](README.ru.md) · [Svenska](README.sv.md)

<img src="docs/images/en/kuehlung.jpg" alt="Raffreddamento: temperatura, ventola, gioco in corso, temperatura obiettivo e modalità" width="860">

</div>

Un payload homebrew (ELF) che legge i sensori di temperatura della PS5, regola la ventola secondo una curva di comfort silenziosa e regolabile e include un'app per browser e un'app a schermo intero. In più: gestione di giochi, file, payload e profilo. Tutto gira sulla console stessa, senza PC e senza Internet.

## Due interfacce

Una sola app, due modi di usarla. L'app a schermo intero fa quasi tutto ciò che fa l'app per browser; solo caricare e scaricare file funziona unicamente nel browser.

<table>
  <tr>
    <td width="50%"><img src="docs/images/en/kuehlung.jpg" alt="App per browser: raffreddamento"></td>
    <td width="50%"><img src="docs/images/en/vollbild-kuehlung.jpg" alt="App a schermo intero: raffreddamento"></td>
  </tr>
  <tr>
    <td valign="top">
      <h3>🌐 App per browser</h3>
      Nel browser della console o da telefono e PC nella rete domestica: <code>http://&lt;PS5-IP&gt;:8086</code>. Con il riquadro <b>FAKE86922</b> un tocco apre il browser della console con l'app. Quattro temi, sette lingue, manuale e FAQ integrati.
    </td>
    <td valign="top">
      <h3>📺 App a schermo intero</h3>
      Il riquadro <b>FAKE86921</b> nell'area multimediale della console riempie la TV e si usa solo con il controller, senza browser. L1/R1 cambiano pagina, L2/R2 la vista, <b>X</b> apre o avvia, <b>Triangolo</b> mostra di più, <b>Quadrato</b> apre le azioni.
    </td>
  </tr>
</table>

## Funzioni

<table>
  <tr>
    <td width="33%" valign="top">
      <h3>🌡️ Raffreddamento</h3>
      Regolazione silenziosa della ventola su una temperatura obiettivo (50–91 °C), modalità, profili per gioco (con suggerimenti dalle tue sessioni e il loro effetto misurato), modalità notte con obiettivo più silenzioso, autotest della ventola, rampa di sicurezza e guardiano della ventola.
    </td>
    <td width="33%" valign="top">
      <h3>📊 Valori</h3>
      CPU, chip principale, GPU (Pro), ventola, carico dei core, frequenze, linee di alimentazione, frame rate e batteria del controller, con storico.
    </td>
    <td width="33%" valign="top">
      <h3>🎮 Giochi</h3>
      Avviare, chiudere, copiare, spostare, eliminare, convertire in exFAT/ffpkg/ffpfsc/FPKG, pacchetti LZ4 e zstd, APR-EMU, PlayGo. Vista grande (predefinita) o compatta.
    </td>
  </tr>
  <tr>
    <td valign="top">
      <h3>💾 Giocare senza installare</h3>
      FPKG PS5, PKG falsi PS4, cartelle di gioco e immagini, con Kraken Mount integrato (quer3q).
    </td>
    <td valign="top">
      <h3>📦 Pacchetti e salvataggi</h3>
      Trovare, dividere e installare PKG; salvare e ripristinare i salvataggi e portarli su un’altra console come ZIP; tempo di gioco con temperature.
    </td>
    <td valign="top">
      <h3>📁 File e payload</h3>
      File manager per console e unità (anche NTFS) con ricerca; scaricare payload da due elenchi (uno è quello del Payload Manager), avviarli e fermarli, caricarli in sequenza come profili.
    </td>
  </tr>
  <tr>
    <td valign="top">
      <h3>🖥️ Sistema e registro</h3>
      Modello, firmware, rete, schermo; registro eventi e log del kernel in diretta con registrazione.
    </td>
    <td valign="top">
      <h3>🕹️ Comandi dal controller</h3>
      L1/R1 cambiano pagina, L2/R2 scorrono; premere due volte Mute mostra temperatura e ventola sulla TV.
    </td>
    <td valign="top">
      <h3>🚀 Riquadri di avvio</h3>
      Due cartelle per <code>/data/homebrew</code>: <code>FAKE86921</code> avvia l'app a schermo intero, <code>FAKE86922</code> apre l'app per browser.
    </td>
  </tr>
</table>

### Schermate dell'app per browser

<table>
  <tr>
    <td width="50%"><img src="docs/images/en/spiele.jpg" alt="Libreria dei giochi"></td>
    <td width="50%"><img src="docs/images/en/spiele-gross.jpg" alt="Giochi in vista grande"></td>
  </tr>
  <tr>
    <td align="center"><sub>Giochi: libreria in vista compatta con avvio, copia, conversione</sub></td>
    <td align="center"><sub>Giochi in vista grande (predefinita): copertine grandi, pulsanti con testo (si cambia nella pagina Giochi)</sub></td>
  </tr>
  <tr>
    <td><img src="docs/images/en/spielzeit.jpg" alt="Tempo di gioco"></td>
    <td><img src="docs/images/en/dateimanager.jpg" alt="File manager"></td>
  </tr>
  <tr>
    <td align="center"><sub>Tempo di gioco con grafico giornaliero e temperature</sub></td>
    <td align="center"><sub>File manager per console e unità USB</sub></td>
  </tr>
  <tr>
    <td><img src="docs/images/en/payloads.jpg" alt="Payload"></td>
    <td><img src="docs/images/en/system.jpg" alt="Sistema"></td>
  </tr>
  <tr>
    <td align="center"><sub>Payload: profili, in esecuzione e salvati</sub></td>
    <td align="center"><sub>Sistema: console, rete, schermo</sub></td>
  </tr>
</table>

<details>
<summary><b>Altre schermate</b> (raffreddamento in dettaglio, salvataggi, pacchetti, profilo, registro, smartphone)</summary>
<br>
<table>
  <tr>
    <td width="50%"><img src="docs/images/en/kuehlung-diagramme.jpg" alt="Curva della ventola, andamento della temperatura e sensori"></td>
    <td width="50%"><img src="docs/images/en/spielstaende.jpg" alt="Backup dei salvataggi"></td>
  </tr>
  <tr>
    <td><img src="docs/images/en/pakete.jpg" alt="Installare pacchetti"></td>
    <td><img src="docs/images/en/profil.jpg" alt="Profilo con 30 immagini integrate"></td>
  </tr>
  <tr>
    <td><img src="docs/images/en/protokoll.jpg" alt="Registro"></td>
    <td align="center"><img src="docs/images/en/kuehlung-mobil.jpg" alt="Raffreddamento sullo smartphone" width="240"></td>
  </tr>
</table>
<sub>Tutte le immagini con dati di esempio e giochi inventati, riprese con la versione 1.99.0; l'interfaccia è mostrata in inglese.</sub>
</details>

### Schermate dell'app a schermo intero

<table>
  <tr>
    <td width="50%"><img src="docs/images/en/vollbild-spiele.jpg" alt="App a schermo intero: giochi"></td>
    <td width="50%"><img src="docs/images/en/vollbild-dateien.jpg" alt="App a schermo intero: gestione file"></td>
  </tr>
  <tr>
    <td align="center"><sub>Giochi: libreria con avvio, dettagli e azioni</sub></td>
    <td align="center"><sub>Gestione file: una cartella dell'unità USB</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/images/en/vollbild-payloads.jpg" alt="App a schermo intero: payload"></td>
    <td width="50%"><img src="docs/images/en/vollbild-spielzeit.jpg" alt="App a schermo intero: tempo di gioco"></td>
  </tr>
  <tr>
    <td align="center"><sub>Payload: vedere e terminare quelli in esecuzione</sub></td>
    <td align="center"><sub>Tempo di gioco con panoramica giornaliera</sub></td>
  </tr>
</table>
<sub>Tutte le immagini con dati di esempio e giochi inventati, riprese con la versione 1.99.0; l'interfaccia è mostrata in inglese.</sub>

<details>
<summary><b>Tutte le funzioni in dettaglio</b></summary>

**Raffreddamento**
- Mantiene una temperatura obiettivo (predefinita 66 °C, regolabile 50–91 °C) con media mobile, zona morta e tendenza, e cambia la velocità solo a piccoli passi.
- Modalità silenziosa, bilanciata e fresca, scelte rapide e regole per gioco.
- Dalla temperatura di sicurezza (predefinita 78 °C) la ventola viene accelerata con decisione; un guardiano della ventola separato la restituisce alla console se la regolazione si blocca e mantiene il raffreddamento pieno in caso di surriscaldamento. Senza l'app, la console regola da sola.
- Modalità notte: tra due orari vale un obiettivo più silenzioso; l'orario è quello del dispositivo su cui è aperta la pagina.
- Protezione da surriscaldamento (disattivata di fabbrica, da attivare tu): spegne la console se il sensore più caldo resta per 15 secondi a 95 °C, oppure per 5 minuti a 85 °C mentre la ventola gira già al massimo; entrambi i limiti sono regolabili, un avviso arriva dieci secondi prima.
- Autotest della ventola con un pulsante e velocità minima della console appresa (20 % a riposo, 34 % in gioco), mostrata nella diagnostica.

**Giochi**
- Avviare (dal browser della console la pagina si chiude subito), chiudere, eliminare (chiede prima), spostare o estrarre con ShadowMountPlus; copiare su un'altra unità come gioco per ShadowMountPlus (`homebrew`), per Kraken Mount (`Kraken-Games`) o come backup.
- Convertire in immagini exFAT, ffpkg e ffpfsc senza PC (stesse tre destinazioni); tutto viene riletto e verificato, con un file `.sha256`, e gli eseguibili PS5 non firmati ricevono una firma fittizia. Inoltre un FPKG di debug (`.pkg`) per Kraken Mount, scritto dal Dump Forge integrato (quer3q).
- Pacchetti LZ4 e zstd, indice AMPR, APR-EMU (ampr_emu e AMPR EMU NG), stub PlayGo e moduli DLC per gioco; verificare, estrarre e riparare immagini.
- KrakenMount: giocare FPKG, cartelle di gioco e immagini dalle cartelle `Kraken-Games` senza installarli, con Kraken Mount di quer3q (integrato, disattivato di fabbrica). Dalla 0.5.0 di Kraken Mount anche giochi PS4: pacchetti di gioco PS4 con firma fake (`.pkg`), cartelle di gioco PS4 e immagini, da qualsiasi unità (SSD interno, USB o M.2). I giochi registrati da PS4Mount nelle versioni precedenti dell'app passano a Kraken Mount con un pulsante nella scheda (gioco, aggiornamenti e DLC vengono spostati in `Kraken-Games`). Una spia nella scheda mostra quale programma gestisce quali cartelle. Insieme a ShadowMountPlus:
  - **ShadowMountPlus in esecuzione e Kraken Mount attivato nell'app:** i due funzionano affiancati. ShadowMountPlus usa le consuete cartelle dei giochi (`homebrew`, `etaHEN/games`), Kraken Mount solo i giochi nelle cartelle `Kraken-Games`.
  - **Kraken Mount attivato nell'app, ShadowMountPlus non caricato:** Kraken Mount avvia anche i giochi in `homebrew` e `etaHEN/games`.
  - **Kraken Mount inviato a parte come payload (non attivato nell'app):** non deve funzionare accanto a ShadowMountPlus, altrimenti Kraken Mount non funziona e non avvia alcun gioco.
- Disc: mostra quale disco c'è nell'unità (PS2/PS3/PS4/PS5, ID titolo), crea un'immagine di DVD PS2 e dischi PS3 con CRC-32, MD5 e SHA-1, verificata con Redump se si vuole (secondo ps-disc-detect), e copia (dump) su un'unità come backup i giochi PS5 e PS4 installati da disco.
- Tempo di gioco con temperature, backup e ripristino dei salvataggi, trovare, dividere e installare pacchetti, cronologia di tutte le operazioni.

**Gestione**
- Gestione file: visualizzare, modificare, scaricare e caricare (anche cartelle intere), creare cartelle, rinominare, copiare, spostare, eliminare – ovunque, con velocità e tempo residuo durante la copia; l'eliminazione chiede prima conferma e indica cosa verrà eliminato. Ricerca per nome nella cartella o sotto di essa (anche su tutta l'unità), e le cartelle con un ID titolo come nome mostrano il titolo del gioco.
- Unità NTFS (Windows): leggere e scrivere chiavette e dischi NTFS nella gestione file (caricare, creare cartelle, copiare, spostare, eliminare; senza rinominare né sostituire), espellere senza ShadowMountPlus (driver da PS5-NTFS-BROWSER di abcde6543).
- Payload: vedere e fermare quelli in esecuzione, avviare i propri `.elf` da una cartella o da una chiavetta USB, profili come sequenza di avvio; scaricare e aggiornare i payload dall'elenco del Payload Manager di itsPLK e da quello di strongt1me (con controllo SHA-256).
- Profilo: nome visualizzato e immagine del profilo (30 immagini integrate o un file proprio); attivare un account offline (come OffAct) e scrivere un accesso fittizio (np-fake-signin di earthonion).
- Tema: standard, chiaro, scuro e ottimale (il più veloce da disegnare, pensato per il televisore); ogni dispositivo ricorda la sua scelta.
- Sistema: modello, firmware, tempo di attività, memoria, rete; sensori grezzi e diagnostica in modalità esperto.
- Intestazione su ogni pagina: modalità riposo, riavvio, spegnimento, modalità provvisoria (un clic ciascuno).

**Tecnica**
- Server HTTP proprio senza librerie esterne, [interfaccia JSON](docs/API.md) documentata, impostazioni in `/data/PS5-Cooling-Center/config.json`.
- Poco accesso a Internet. Da sola l'app chiede solo a GitHub se c'è una sua nuova versione: poco dopo l'avvio, una volta al giorno e all'apertura (al massimo ogni dieci minuti). Si disattiva in Sistema → Aggiornamento dell'app. Tutto il resto lo scarica solo quando lo apri o lo premi: il catalogo della pagina «Emulatori» (prosperostore.net o la sua copia su GitHub), gli elenchi dei payload e i payload, gli aggiornamenti dell'app e una versione più recente di AMPR EMU NG. Kraken Mount e Dump Forge sono integrati nell'app e non vengono scaricati. Per il resto l'app parla solo con programmi sulla console e con i browser della tua rete domestica.

</details>

## Avvio rapido

1. Scaricare `PS5_Cooling_System_Center_v<versione>.elf` dalle [Release](../../releases).
2. Inviarlo alla console (loader ELF, porta **9021**), per esempio:
   ```bash
   nc -q0 <IP-PS5> 9021 < PS5_Cooling_System_Center_v2.17.6.elf
   ```
3. Aprire **`http://<IP-PS5>:8086`** nel browser (l'indirizzo compare anche nella notifica in alto a sinistra sulla TV).

> [!TIP]
> **Avviare senza inviare:** decomprimi `FAKE86921.zip` (app a schermo intero con il controller) e/o `FAKE86922.zip` (interfaccia web nel browser) dalla release e copia le cartelle in `/data/homebrew/`. ShadowMountPlus (senza di esso, Kraken Mount se attivato) crea i riquadri; un tocco avvia l'app.

> [!IMPORTANT]
> Può essere in esecuzione una sola **istanza** alla volta, altrimenti due programmi regolano la ventola uno contro l'altro. Una vecchia istanza si ferma nella pagina "Payload". Altro nel [LIESMICH](docs/LIESMICH.txt) (in tedesco).

> [!WARNING]
> **ShadowMountPlus e Kraken Mount:** con Kraken Mount attivato nell'app, ShadowMountPlus può funzionare in parallelo senza problemi (dettagli sotto KrakenMount nell'elenco delle funzioni). Un ELF di Kraken Mount che invii tu stesso alla console **non** deve funzionare accanto a ShadowMountPlus: non funzionerebbe e non avvierebbe alcun gioco. Chiudi prima ShadowMountPlus oppure attiva Kraken Mount nell'app.

## Requisiti

| | |
| --- | --- |
| **Console** | PS5 con jailbreak e loader ELF sulla porta 9021 ([elfldr](https://github.com/ps5-payload-dev/elfldr) o simile) |
| **Firmware** | **Supporto per FW da 1.00 a 14.42** |
| **Testato** | PS5 Pro (CFI-7021) e PS5 Slim (CFI-2116), firmware 12.00; diversi utenti segnalano che funziona anche su 4.xx–10.xx e su 13.60 |
| **Ventola** | [kstuff](https://github.com/EchoStretch/kstuff-lite) (senza, sensori e interfaccia funzionano, la regolazione no) |
| **Rete** | Un browser nella stessa rete, oppure il browser della console |
| **Opzionale** | [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus) per spostare, estrarre e per i riquadri di avvio; senza di esso, il Kraken Mount integrato gioca le sue cartelle |

<details>
<summary>Firmware e SDK in dettaglio</summary>

L'ELF è compilato con il PS5 payload SDK **v0.52** e il suo codice di avvio più recente (23.12.2026), che conosce ogni firmware **da 1.00 fino a 14.42**. Un firmware che il codice di avvio non conosce non arriva a `main()`: il programma non si avvia affatto e non scrive nulla nel registro. La temperatura della GPU esiste solo sulla Pro.
</details>

## Utilizzo

| Pagina | Contenuto |
| --- | --- |
| **Raffreddamento** | Stato, andamento, sensori, temperatura obiettivo, modalità, profili per gioco con suggerimenti |
| **Giochi** | Libreria, tempo di gioco, salvataggi, pacchetti, KrakenMount, Disc (con unità disco), backup, cronologia |
| **File manager** | Cartelle della console e delle unità (anche NTFS), ricerca |
| **Payload** | Payload in esecuzione, salvati e su USB, profili, scarica payload |
| **Sistema** | Console, memoria, rete, diagnostica |
| **Profilo** | Nome visualizzato, immagine del profilo, account offline, accesso fittizio |
| **Registro** | Eventi dell'app e log del kernel in diretta |
| **Riconoscimenti** | Grazie agli sviluppatori; più **manuale** e **FAQ** in sette lingue |

**Dal controller (browser della console):** L1 / R1 pagina precedente / successiva · L2 / R2 scorrere su / giù · Mute due volte: temperatura e ventola sulla TV.

> [!WARNING]
> L'interfaccia **non ha login**: ogni dispositivo della rete domestica può leggere e modificare. Non impostare l'inoltro della porta 8086. Per consentire solo il browser della console, impostare `bind_address` su `127.0.0.1`. Dettagli nel [manuale](docs/HANDBUCH.md#zugriff-und-sicherheit-im-heimnetz) e nella [politica di sicurezza](SECURITY.md).

## Documentazione

| Documento | Contenuto |
| --- | --- |
| [Manuale](docs/HANDBUCH.md) | Utilizzo in dettaglio (in tedesco; anche nell'app, in sette lingue) |
| [API](docs/API.md) | Tutti gli endpoint e i campi di configurazione |
| [Sviluppo](docs/ENTWICKLUNG.md) | Compilare, inviare, risolvere problemi, struttura del codice |
| [Modifiche](CHANGELOG.md) | Cosa è cambiato in quale versione |
| [Registro delle decisioni](docs/ERWEITERUNGEN.md) | Perché le cose sono fatte così, cosa è stato misurato |
| [Componenti di terzi](THIRD_PARTY_NOTICES.md) | Codice ripreso e relative licenze |
| [Contribuire](CONTRIBUTING.md) · [Sicurezza](SECURITY.md) | Contributi e segnalazione di vulnerabilità |

<details>
<summary><b>Compilare dal codice sorgente</b></summary>

Serve il [PS5 payload SDK](https://github.com/EchoStretch/sdk/releases/tag/v0.52) **v0.52** con il codice di avvio per 14.42 (come inserirlo: [docs/ENTWICKLUNG.md](docs/ENTWICKLUNG.md#bauen), in tedesco); la compilazione verifica che conosca ogni firmware da 1.00 a 14.42 e altrimenti si ferma. Su Windows basta Git Bash con GNU Make e LLVM 21:

```bash
tools/build-windows.sh
```

Su Linux o WSL:

```bash
export PS5_PAYLOAD_SDK=$HOME/ps5sdk/sdk
make
```

Il risultato è `PS5_Cooling_Center.elf`; `tools/make_starter.sh` crea i due riquadri (serve WSL). Il resto è in [docs/ENTWICKLUNG.md](docs/ENTWICKLUNG.md).
</details>

## Note legali ed esclusione di responsabilità

> [!CAUTION]
> **Non è un prodotto ufficiale, niente pirateria, nessuna responsabilità.** Questo progetto non ha legami con i titolari dei diritti della console. Non contiene giochi, firmware né chiavi di terzi (solo una chiave pubblicamente nota per pacchetti di prova autocostruiti, vedi THIRD_PARTY_NOTICES.md); il dump (scheda Disc) fa solo decifrare alla tua console i giochi installati su di essa, per un backup. Da solo chiede soltanto a GitHub se c'è una nuova versione dell'app (disattivabile); tutto il resto arriva da Internet solo su tua richiesta: gli elenchi dei payload con i loro file, gli aggiornamenti dell'app, il catalogo degli emulatori con i suoi download e una versione più recente di AMPR EMU NG. Modificare una console può costare garanzia e account; il rischio è di chi lo fa. Il programma è fornito **senza alcuna garanzia**.

<details>
<summary>Testo completo</summary>

> Questa sezione è un'informazione generale e non una consulenza legale. Chi usa il progetto è responsabile di verificare che l'uso sia consentito nel proprio paese e nei confronti dei propri partner contrattuali.

- **Non è un prodotto ufficiale.** "PlayStation", "PS5" e i relativi loghi sono marchi dei rispettivi proprietari. Questo progetto non ha legami con loro e non è né supportato né approvato da loro. Tutti gli altri nomi appartengono ai rispettivi proprietari.
- **La tua console, la tua responsabilità.** Il programma funziona solo su una console modificata dal proprietario. La modifica può violare le condizioni d'uso e portare alla perdita della garanzia o al blocco dell'account o della console, e in alcuni paesi a conseguenze legali. Il rischio è di chi modifica la console e usa questo programma.
- **Niente pirateria.** Questo progetto **non** serve a procurarsi, distribuire o usare copie pirata, e non lo sostiene. Copiare, spostare e convertire agiscono solo su giochi già presenti sulla propria console e servono per i backup di giochi acquistati legalmente. Trovare, dividere, installare e montare pacchetti da USB agiscono solo su pacchetti messi da te sulla console o su un'unità; l'app non ne procura. La distribuzione di contenuti protetti dal diritto d'autore è un reato nella maggior parte dei paesi. Qui non c'è aiuto in merito, nemmeno nelle issue.
- **Nessun file di sistema di terzi nel repository.** Librerie di sistema, firmware e file proprietari dell'SDK non sono né forniti né accettati (vedi [CONTRIBUTING](CONTRIBUTING.md)). Le 30 immagini del profilo sono state create dall'autore.
- **Nessuna garanzia, nessuna responsabilità.** Il programma interviene sul controllo della ventola e sulle funzioni di sistema della console. È fornito così com'è, **senza alcuna garanzia** (GNU GPL, sezioni 15 e 16). L'autore non risponde di danni a console, dati o account. Una console impolverata raffredda peggio, comunque sia regolata la ventola.
- **Privacy.** Storico, registro e impostazioni restano sulla console in `/data/PS5-Cooling-Center/`. L'app non invia nulla di tutto questo a Internet; la ricerca di una nuova versione chiede a GitHub solo l'ultima pubblicazione. Nel browser la pagina «Credits» carica una volta la piccola icona da github.com per vedere se il browser ha Internet; solo allora i link sono cliccabili.
- **I progetti di terzi** sono sotto le proprie licenze, vedi [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
</details>

## Contribuire e segnalare errori

Errori e richieste sono benvenuti come [issue](../../issues), con modello della console, firmware, versione e registro esportato (pagina "Registro"). Contributi: [CONTRIBUTING.md](CONTRIBUTING.md). Le vulnerabilità vanno segnalate come descritto in [SECURITY.md](SECURITY.md).

## Riconoscimenti e ringraziamenti

Questo progetto poggia sulle spalle della comunità homebrew della PS5. **Grazie!** Un ringraziamento speciale a **[Gezine](https://github.com/Gezine)**: senza il lavoro di Gezine su molte console non girerebbe nessun homebrew, e quindi nemmeno questa app.

<details>
<summary><b>Piattaforma e strumenti</b></summary>

- **John Törnblom e tutti i collaboratori di [ps5-payload-dev](https://github.com/ps5-payload-dev)**: il [PS5 payload SDK](https://github.com/ps5-payload-dev/sdk), il loader [elfldr](https://github.com/ps5-payload-dev/elfldr), [klogsrv](https://github.com/ps5-payload-dev/klogsrv), [ftpsrv](https://github.com/ps5-payload-dev/ftpsrv), [websrv](https://github.com/ps5-payload-dev/websrv) e [OffAct](https://github.com/ps5-payload-dev/offact) (attivazione di account offline, portata in C).
- **Gli sviluppatori di kstuff**: [sleirsgoevy](https://github.com/sleirsgoevy), [EchoStretch](https://github.com/EchoStretch) e [drakmor](https://github.com/drakmor) ([kstuff-lite](https://github.com/EchoStretch/kstuff-lite)). Senza kstuff non ci sarebbe accesso al controller della ventola.
</details>

<details>
<summary><b>Codice da altri progetti (portato o incluso)</b></summary>

- **[gasb07](https://github.com/gasb07), [PS4Mount](https://github.com/gasb07/ps4mount)** (GPL-3.0): PKG falsi PS4 senza installazione; il supporto PS4 di Kraken Mount (dalla 0.5.0) è portato da ps4mount.
- **[RenanGBarreto](https://github.com/RenanGBarreto), [rdmrocha](https://github.com/rdmrocha) e i collaboratori di [MkPFS](https://github.com/PSBrew/MkPFS)** ([PSBrew](https://github.com/PSBrew), GPL-3.0): immagini exFAT, PFS e PFSC.
- **[SvenGDK](https://github.com/SvenGDK), [UFS2Tool](https://github.com/SvenGDK/UFS2Tool)** (BSD-2-Clause): modello per lo scrittore UFS2/ffpkg.
- **[drakmor](https://github.com/drakmor)**: [ampr_emu](https://github.com/drakmor/ampr_emu) (asset pack LZ4, APR-EMU), [pgo_stub](https://github.com/drakmor/pgo_stub) e [dlc_emu](https://github.com/drakmor/dlc_emu) (versioni integrate, GPL-3.0).
- **[quer3q](https://github.com/quer3q)** (GPL-3.0-or-later): [AMPR EMU NG](https://github.com/quer3q/ampr-emu-ng), un'evoluzione di ampr_emu che legge anche i pacchetti zstd (0.5.4 e 0.5.3 integrate, quelle più recenti su richiesta); [Kraken Mount](https://github.com/quer3q/kraken-mount), il programma dietro la scheda «KrakenMount» (incluso: la versione pubblicata 0.6.4, che contiene sei correzioni di questo progetto, modificata in pochi byte per funzionare accanto a ShadowMountPlus); [Dump Forge](https://github.com/quer3q/ps5-dump-forge), il motore per FPKG e per la compressione durante la conversione (incluso come build propria della 0.7.3 che scrive anche pacchetti PS4, con i testi modificati: vedi THIRD_PARTY_NOTICES.md). I pacchetti zstd e la firma fittizia dell'app seguono i loro formati.
- **BlackBearReloaded, ps5-homebrew-ui, ps5-opengl e ps5-native-app-boilerplate** (GPL-3.0): l'app a schermo intero è costruita su ps5-homebrew-ui (dalla copia conservata da [JMUtechnologies](https://github.com/JMUtechnologies/ps5-homebrew-ui)), il riquadro del browser secondo il boilerplate.
- **[itsPLK](https://github.com/itsPLK), [ps5-pkg-manager](https://github.com/itsPLK/ps5-pkg-manager)** (GPL-3.0): struttura dei pacchetti e procedura di installazione (codice proprio su questo modello).
- **[phantomptr](https://github.com/phantomptr), [ps5upload](https://github.com/phantomptr/ps5upload)** (GPL-3.0): funzione del profilo e formato dell'immagine del profilo; il metodo per leggere la temperatura di un'unità USB (SCSI LOG SENSE, pagina 0x0D).
- **[EchoStretch](https://github.com/EchoStretch) e slopmaster33, [ps5-app-dumper](https://github.com/EchoStretch/ps5-app-dumper)** 2.10 (GPL-3.0-or-later): la base del dump nella scheda Disc, ripresa e riscritta per l'app (con il self pager di [idlesauce](https://github.com/idlesauce), strutture SELF secondo PS5-SELF-Decrypter di Cryptogenic).
- **slopmaster33, webhb** (GPL-3.0): codificatore QR.
- **[danthespal](https://github.com/danthespal), [MkPFS.CSharp](https://github.com/danthespal/MkPFS.CSharp)** (GPL-3.0): i quattro profili LZ4 testati (ASTRO BOT, EA Sports UFC 6, motore di Insomniac, motore Unity), inclusi senza modifiche.
- **[Knutwurst](https://github.com/knutwurst), [PatchDL](https://github.com/knutwurst/ps5-patchdl)** (GPL-3.0): la risoluzione dei nomi propria dell'app e il download HTTPS (per i download da GitHub).
- **[abcde6543](https://github.com/abcde6543), [PS5-NTFS-BROWSER](https://github.com/abcde6543/PS5-NTFS-BROWSER)** (GPL-3.0-or-later): il driver NTFS (lettura e scrittura) dietro le unità NTFS della gestione file, integrato (v1.4.0) con controlli aggiuntivi, una cache di scrittura e la gestione del journal.
- **[BearSSL](https://bearssl.org/)** 0.6 (Thomas Pornin, MIT): TLS per i download da GitHub.
- **[Eric Biggers](https://github.com/ebiggers), [libdeflate](https://github.com/ebiggers/libdeflate)** (MIT) · **[Dave Gamble](https://github.com/DaveGamble), [cJSON](https://github.com/DaveGamble/cJSON)** (MIT) · **[LZ4](https://github.com/lz4/lz4)** (BSD-2-Clause) · **[zstd](https://github.com/facebook/zstd)** (BSD-3-Clause) · **[SQLite](https://sqlite.org/)** (pubblico dominio) · **stb_image** (Sean Barrett, pubblico dominio o MIT; app a schermo intero).
</details>

<details>
<summary><b>Collaborazione, conoscenze e modelli</b></summary>

- **[drakmor](https://github.com/drakmor)**: [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus) (montare, spostare, estrarre giochi) e [ps5-hwinfo](https://github.com/drakmor/ps5-hwinfo) (linee di alimentazione, frequenze).
- **V-10, [exFAT2AMPR](https://github.com/exFAT2AMPR/exfat2ampr)**: elenco per "Automatico", registrazione per creare profili, manutenzione dei plugin dei giochi.
- **theghostonline (Husam Osman), PS5 LZ4 Compression**: file che devono restare sciolti nella compressione, permessi 0777, riparazione durante il controllo dei pacchetti, scelta dei profili testati.
- **[kerrdec97](https://github.com/kerrdec97), [exFAT Image Builder](https://github.com/kerrdec97/ps5-exfat-builder)**: parametri per immagini `.ffpkg`.
- **[itsPLK](https://github.com/itsPLK)**: [ps5-unified-autoloader](https://github.com/itsPLK/ps5-unified-autoloader) e [Payload Manager](https://github.com/itsPLK/ps5-payload-manager) (modello ed elenco per «Scarica payload», [ps5-payloads-mirror](https://github.com/itsPLK/ps5-payloads-mirror)).
- **[StonedModder](https://github.com/StonedModder), [ps-game-state-lib](https://github.com/StonedModder/ps-game-state-lib)** (MIT): riconoscimento del gioco in corso.
- **[ItsBlurf](https://github.com/ItsBlurf), [BFpilot](https://github.com/ItsBlurf/BFpilot)** (MIT): modello per lo schermo intero nel browser della console (come trovare e cambiare la dimensione di una scheda nel menu della console); l’idea è di [owendswang](https://github.com/owendswang/ps5-web-browser-fullscreen).
- **[earthonion](https://github.com/earthonion), [Garlic SaveMgr](https://github.com/earthonion/garlic-savemgr)**: modello per portare i salvataggi su un’altra console (formato del file ZIP con `chives.json`, percorso tramite il montaggio proprio della console); il codice di questa app è riscritto da zero. Inoltre np-fake-signin 1.3, incluso invariato per l'accesso fittizio.
- **[etaHEN](https://github.com/etaHEN/etaHEN)** e **[onionHEN](https://github.com/aydencharles/onionHEN)**: chiamate di sistema, valori, frame rate.
- **[Soniciso](https://git.etawen.dev/soniciso), [Elf Arsenal](https://git.etawen.dev/soniciso/elf-arsenal)**: modello per molte funzioni (codice riscritto ogni volta).
- **BestPig, [BackPork](https://github.com/BestPig/BackPork)**: il principio delle librerie sostitutive.
- **Juma Sayeh e Osama Abualia, PS5 Game Compressor**: idee per verifica e conversione (tutto riscritto; il suo codice non ha licenza).
- **PS4FFPFSC** 0.2.9 (GPL-3.0-or-later): modello di ciò che serve a una cartella di gioco PS4 per diventare un'immagine (riscritto in C).
- **Transmission per PS5** (GPL-3.0-or-later): modello per due sicurezze durante l'espulsione (chi ha ancora file aperti sull'unità, un'espulsione che non si è conclusa).
- **[Daniel Nylander](https://github.com/yeager)**: la traduzione svedese dell'interfaccia web.
- **Driver Linux `hid-playstation`** (batteria del DualSense) · **Xbox 360 DashLaunch** (l'idea della regolazione silenziosa) · **ps-disc-detect** (modello per la scheda Disc).
</details>

<details>
<summary><b>Grazie alla comunità</b></summary>

Il loro codice non è in questa app, ma senza il loro lavoro condiviso la scena non esisterebbe così: [owendswang](https://github.com/owendswang), [LightningMods](https://github.com/LightningMods), [Andy Nguyen / TheFloW](https://github.com/TheOfficialFloW), [Specter](https://github.com/Cryptogenic), [ChendoChap](https://github.com/ChendoChap), [flatz](https://github.com/flatz), [Al Azif](https://github.com/Al-Azif), [zecoxao](https://github.com/zecoxao), [ArkSama](https://github.com/ArkSama), [nexgen999](https://github.com/nexgen999), [matem6](https://github.com/matem6), [Phoenixx1202](https://github.com/Phoenixx1202), [SiSTR0](https://github.com/SiSTR0) – e a tutti gli altri che contribuiscono con codice, test, guide o risposte. Nell'app tutti sono elencati con un'immagine nella pagina "Riconoscimenti".
</details>

Chi non si trova qui o si trova descritto in modo errato può segnalarlo: l'elenco sarà volentieri ampliato.

## Licenza

Copyright © 2026 strongt1me · **GNU General Public License v3.0 o successiva**, vedi [LICENSE](LICENSE). Fino alla 1.45.1 il progetto era MIT; dalla 1.46.0 è GPL-3.0-or-later perché contiene parti di progetti GPL (dettagli in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)).

<sub>Questo README è disponibile anche in [Deutsch](README.de.md), [English](README.md), [Español](README.es.md), [Français](README.fr.md), [Русский](README.ru.md) e [Svenska](README.sv.md). Manuale e FAQ accompagnano ogni release in tutte e sette le lingue.</sub>
