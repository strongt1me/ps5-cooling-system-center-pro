<div align="center">

<img src="docs/images/header.jpg" alt="PS5 Cooling &amp; System Center - Pro" width="860">

# PS5 Cooling & System Center - Pro

**Fan control, temperature monitoring and system hub for the jailbroken PlayStation 5,<br>used in a browser (console, phone, PC) or as a fullscreen app on the TV with the controller, in seven languages.**

![Version](https://img.shields.io/badge/Version-2.17.7-1f6feb)
![Firmware](https://img.shields.io/badge/FW-1.00%20to%2014.42%20supported-2ea44f)
![License](https://img.shields.io/badge/License-GPL--3.0--or--later-blue)
![Platform](https://img.shields.io/badge/Platform-PS5%20Payload-003791)
![Languages](https://img.shields.io/badge/Languages-DE%20%C2%B7%20EN%20%C2%B7%20IT%20%C2%B7%20ES%20%C2%B7%20FR%20%C2%B7%20RU%20%C2%B7%20SV-lightgrey)

[Features](#features) · [Quick start](#quick-start) · [Requirements](#requirements) · [Usage](#usage) · [Documentation](#documentation) · [Legal](#legal-notice-and-disclaimer) · [Credits](#credits-and-acknowledgements)

[Deutsch](README.de.md) · **English** · [Italiano](README.it.md) · [Español](README.es.md) · [Français](README.fr.md) · [Русский](README.ru.md) · [Svenska](README.sv.md)

<img src="docs/images/en/kuehlung.jpg" alt="Cooling: temperature, fan, running game, target temperature and mode" width="860">

</div>

A homebrew payload (ELF) that reads the PS5's temperature sensors, drives the fan along a quiet, adjustable comfort curve and comes with a browser app and a fullscreen app. On top of that: game, file, payload and profile management. Everything runs on the console itself, without a PC and without the internet.

## Two interfaces

One app, two ways to use it. The fullscreen app can do almost everything the browser app can; only uploading and downloading files works in the browser alone.

<table>
  <tr>
    <td width="50%"><img src="docs/images/en/kuehlung.jpg" alt="Browser app: cooling"></td>
    <td width="50%"><img src="docs/images/en/vollbild-kuehlung.jpg" alt="Fullscreen app: cooling"></td>
  </tr>
  <tr>
    <td valign="top">
      <h3>🌐 Browser app</h3>
      In the console's browser or from a phone or PC on the home network: <code>http://&lt;PS5-IP&gt;:8086</code>. As the tile <b>FAKE86922</b>, a tap opens the console's browser with the app. Four designs, seven languages, manual and FAQ built in.
    </td>
    <td valign="top">
      <h3>📺 Fullscreen app</h3>
      The tile <b>FAKE86921</b> in the console's media area fills the TV and is operated with the controller only, no browser at all. L1/R1 switch the page, L2/R2 the view, <b>X</b> opens or starts, <b>Triangle</b> shows more, <b>Square</b> opens the actions.
    </td>
  </tr>
</table>

## Features

<table>
  <tr>
    <td width="33%" valign="top">
      <h3>🌡️ Cooling</h3>
      Quiet fan control towards a target temperature (50–91 °C), modes, per-game profiles (with suggestions from your own sessions and their measured effect), a quieter target at night, a fan self-test, a safety ramp and a fan guard.
    </td>
    <td width="33%" valign="top">
      <h3>📊 Readings</h3>
      CPU, SoC, GPU (Pro), fan, core load, clocks, power rails, frame rate and controller battery, with history.
    </td>
    <td width="33%" valign="top">
      <h3>🎮 Games</h3>
      Start, close, copy, move, delete, convert to exFAT/ffpkg/ffpfsc/FPKG, LZ4 and zstd packs, APR-EMU, PlayGo. Large (default) or compact view.
    </td>
  </tr>
  <tr>
    <td valign="top">
      <h3>💾 Play without installing</h3>
      PS5 FPKG, PS4 fake PKGs, game folders and images, with the built-in Kraken Mount (quer3q).
    </td>
    <td valign="top">
      <h3>📦 Packages & saves</h3>
      Find, split and install PKGs; back up and restore save data and carry it to another console as a ZIP; play time with temperatures.
    </td>
    <td valign="top">
      <h3>📁 Files & payloads</h3>
      File manager for the console and drives (NTFS too) with search; download payloads from two lists (one is the Payload Manager's), start and stop them, load them one after another as profiles.
    </td>
  </tr>
  <tr>
    <td valign="top">
      <h3>🖥️ System & log</h3>
      Model, firmware, network, display; event log and live kernel log with recording.
    </td>
    <td valign="top">
      <h3>🕹️ Controller shortcuts</h3>
      L1/R1 switch pages, L2/R2 scroll; pressing Mute twice shows temperature and fan on the TV.
    </td>
    <td valign="top">
      <h3>🚀 Starter tiles</h3>
      Two folders for <code>/data/homebrew</code>: <code>FAKE86921</code> starts the fullscreen app, <code>FAKE86922</code> opens the browser app.
    </td>
  </tr>
</table>

### Screens of the browser app

<table>
  <tr>
    <td width="50%"><img src="docs/images/en/spiele.jpg" alt="Game library"></td>
    <td width="50%"><img src="docs/images/en/spiele-gross.jpg" alt="Games in the large view"></td>
  </tr>
  <tr>
    <td align="center"><sub>Games: library in compact view with start, copy, convert</sub></td>
    <td align="center"><sub>Games in the large view (default): big covers, labelled buttons (switch on the Games page)</sub></td>
  </tr>
  <tr>
    <td><img src="docs/images/en/spielzeit.jpg" alt="Play time"></td>
    <td><img src="docs/images/en/dateimanager.jpg" alt="File manager"></td>
  </tr>
  <tr>
    <td align="center"><sub>Play time with daily chart and temperatures</sub></td>
    <td align="center"><sub>File manager for the console and USB drives</sub></td>
  </tr>
  <tr>
    <td><img src="docs/images/en/payloads.jpg" alt="Payloads"></td>
    <td><img src="docs/images/en/system.jpg" alt="System"></td>
  </tr>
  <tr>
    <td align="center"><sub>Payloads: profiles, running and saved</sub></td>
    <td align="center"><sub>System: console, network, display</sub></td>
  </tr>
</table>

<details>
<summary><b>More screens</b> (cooling in detail, saves, packages, profile, log, phone)</summary>
<br>
<table>
  <tr>
    <td width="50%"><img src="docs/images/en/kuehlung-diagramme.jpg" alt="Fan curve, temperature history and sensors"></td>
    <td width="50%"><img src="docs/images/en/spielstaende.jpg" alt="Save data backup"></td>
  </tr>
  <tr>
    <td><img src="docs/images/en/pakete.jpg" alt="Installing packages"></td>
    <td><img src="docs/images/en/profil.jpg" alt="Profile with 30 built-in profile pictures"></td>
  </tr>
  <tr>
    <td><img src="docs/images/en/protokoll.jpg" alt="Log"></td>
    <td align="center"><img src="docs/images/en/kuehlung-mobil.jpg" alt="Cooling on a phone" width="240"></td>
  </tr>
</table>
<sub>All pictures use sample data and made-up games and were taken with version 1.99.0.</sub>
</details>

### Screens of the fullscreen app

<table>
  <tr>
    <td width="50%"><img src="docs/images/en/vollbild-spiele.jpg" alt="Fullscreen app: games"></td>
    <td width="50%"><img src="docs/images/en/vollbild-dateien.jpg" alt="Fullscreen app: file manager"></td>
  </tr>
  <tr>
    <td align="center"><sub>Games: library with start, details and actions</sub></td>
    <td align="center"><sub>File manager: a folder on the USB drive</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/images/en/vollbild-payloads.jpg" alt="Fullscreen app: payloads"></td>
    <td width="50%"><img src="docs/images/en/vollbild-spielzeit.jpg" alt="Fullscreen app: play time"></td>
  </tr>
  <tr>
    <td align="center"><sub>Payloads: see and end running ones</sub></td>
    <td align="center"><sub>Play time with a daily overview</sub></td>
  </tr>
</table>
<sub>All pictures use sample data and made-up games and were taken with version 1.99.0.</sub>

<details>
<summary><b>All features in detail</b></summary>

**Cooling**
- Holds a target temperature (default 66 °C, adjustable 50–91 °C) with a moving average, dead band and trend, and changes the fan speed only in small steps.
- Quiet, balanced and cool modes, quick picks and per-game rules.
- From the safety temperature (default 78 °C) on, the fan is pushed up hard; a separate fan guard hands it back to the console if the control stalls and holds full cooling on overheating. Without the app, the console regulates on its own.
- Night mode: a quieter target between two clock times; the time is that of the device the page is open on.
- Over-temperature protection (off from the factory, you switch it on): switches the console off if the hottest sensor stays at 95 °C for 15 seconds, or at 85 °C for 5 minutes while the fan is already at full speed; both limits are adjustable, a warning comes ten seconds before.
- Fan self-test at the press of a button and the console's learned minimum fan speed (20 % idle, 34 % in a game), shown in the diagnosis.

**Games**
- Start (from the console's browser the page closes at once), close, delete (asks first), move or unpack with ShadowMountPlus; copy to another drive as a game for ShadowMountPlus (`homebrew`), for Kraken Mount (`Kraken-Games`) or as a backup.
- Convert to exFAT, ffpkg and ffpfsc images without a PC (same three targets); everything is read back and checked, with a `.sha256` file, and unsigned PS5 and PS4 executables are fake-signed. Plus a debug FPKG (`.pkg`) for Kraken Mount, written by the built-in Dump Forge (quer3q).
- LZ4 and zstd packs, AMPR index, APR-EMU (ampr_emu and AMPR EMU NG), PlayGo stub and DLC modules per game; check, unpack and repair images.
- KrakenMount: play FPKG, game folders and images from the `Kraken-Games` folders without installing them, with Kraken Mount by quer3q (built in, off by default). Since Kraken Mount 0.5.0 also PS4 games: fake-signed PS4 game packages (`.pkg`), PS4 game folders and images, from any drive (internal SSD, USB or M.2). Games that PS4Mount registered in earlier versions of the app are handed over to Kraken Mount with one button on the tab (game, updates and DLC are moved into `Kraken-Games`). A lamp on the tab shows which program has which folders. Together with ShadowMountPlus:
  - **ShadowMountPlus running, Kraken Mount switched on in the app:** both run side by side. ShadowMountPlus uses the usual game folders (`homebrew`, `etaHEN/games`), Kraken Mount only the games in the `Kraken-Games` folders.
  - **Kraken Mount switched on in the app, ShadowMountPlus not loaded:** Kraken Mount also starts the games in `homebrew` and `etaHEN/games`.
  - **Kraken Mount sent separately as a payload (not switched on in the app):** it must not run next to ShadowMountPlus, otherwise Kraken Mount does not work and starts no games.
- Disc: shows which disc is in the drive (PS2/PS3/PS4/PS5, title ID), makes an image of PS2 DVDs and PS3 discs with CRC-32, MD5 and SHA-1, checked against Redump if wanted (after ps-disc-detect), and dumps PS5 and PS4 games installed from disc to a drive as a backup.
- Play time with temperatures, back up and restore saves, find, split and install packages, history of all jobs.

**Management**
- File manager: view, edit, download and upload (whole folders too), create folders, rename, copy, move, delete – everywhere, with speed and time left while copying; deleting asks first and names what will go. Search by name in a folder or below it (a whole drive too), and folders named after a title ID show the game's title.
- NTFS drives (Windows): read and write NTFS sticks and hard drives in the file manager (upload, new folders, copy, move, delete; no renaming or replacing), eject without ShadowMountPlus (driver from PS5-NTFS-BROWSER by abcde6543).
- Emulators: download the emulators of the ProsperoStore catalog (signed, checksum-checked) to the internal SSD, M.2 or USB; ShadowMountPlus puts a tile on the Home screen, and you start or delete them from the app.
- Payloads: view and stop running ones, start your own `.elf` from a folder or a USB stick, profiles as a start sequence; download and update the payloads from itsPLK's Payload Manager list and from strongt1me's list (SHA-256 checked).
- Profile: display name and profile picture (30 built-in pictures or your own file); activate an offline account (as OffAct does) and write a fake sign-in (np-fake-signin by earthonion).
- Design: Standard, Light, Dark and Optimal (fastest to draw, meant for the TV); every device remembers its choice.
- System: model, firmware, uptime, storage, network; raw sensors and diagnostics in expert mode.
- Header on every page: rest mode, restart, power off, safe mode (one click each).

**Technology**
- Its own HTTP server without a third-party library, a documented [JSON interface](docs/API.md), settings in `/data/PS5-Cooling-Center/config.json`.
- Little internet access. By itself the app only asks GitHub whether there is a new version of it: shortly after it starts, once a day and when you open it (at most every ten minutes). You can switch that off under System → App update. Everything else is fetched only when you open or press it: the catalogue on the Emulators page (prosperostore.net, or its copy on GitHub), payload lists and payloads, app updates, and a newer version of AMPR EMU NG. Kraken Mount and Dump Forge are built into the app and are never downloaded. Otherwise the app only talks to programs on the console and to the browsers on your home network.

</details>

## Quick start

1. Download `PS5_Cooling_System_Center_v<version>.elf` from the [Releases](../../releases).
2. Send it to the console (ELF loader, port **9021**), for example:
   ```bash
   nc -q0 <PS5-IP> 9021 < PS5_Cooling_System_Center_v2.17.7.elf
   ```
3. Open **`http://<PS5-IP>:8086`** in a browser (the notification at the top left of the TV shows the address too).

> [!TIP]
> **Start without sending:** unpack `FAKE86921.zip` (fullscreen app with the controller) and/or `FAKE86922.zip` (web interface in the browser) from the release and copy the folders to `/data/homebrew/`. ShadowMountPlus (or, without it, Kraken Mount once switched on) adds the tiles; one tap on one starts the app.

> [!IMPORTANT]
> Only **one** instance may run at a time, otherwise two programs fight over the fan. An old instance can be stopped on the "Payloads" page. More in the [LIESMICH](docs/LIESMICH.txt) (German).

> [!WARNING]
> **ShadowMountPlus and Kraken Mount:** with Kraken Mount switched on in the app, ShadowMountPlus can run alongside it without trouble (details under KrakenMount in the feature list). A Kraken Mount ELF that you send to the console yourself must **not** run next to ShadowMountPlus: it would not work and would start no games. Stop ShadowMountPlus first, or switch Kraken Mount on in the app instead.

## Requirements

| | |
| --- | --- |
| **Console** | Jailbroken PS5 with an ELF loader on port 9021 ([elfldr](https://github.com/ps5-payload-dev/elfldr) or similar) |
| **Firmware** | **FW 1.00 to 14.42 supported** |
| **Tested** | PS5 Pro (CFI-7021) and PS5 Slim (CFI-2116), firmware 12.00; several users report 4.xx to 10.xx and 13.60 working too |
| **Fan** | [kstuff](https://github.com/EchoStretch/kstuff-lite) (without it, sensors and interface work, fan control does not) |
| **Network** | A browser on the same network, or the console's own browser |
| **Optional** | [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus) for moving, unpacking and the starter tiles; without it, the built-in Kraken Mount plays its folders |

<details>
<summary>Firmware and SDK in detail</summary>

The ELF is built with PS5 payload SDK **v0.52** and its newest start-up code (23.12.2026), which knows every firmware **from 1.00 up to 14.42**. A firmware the start-up code does not know never reaches `main()`: the program then does not start at all and writes nothing to the log. The GPU temperature exists on the Pro only.
</details>

## Usage

| Page | Contents |
| --- | --- |
| **Cooling** | Status, history, sensors, target temperature, mode, per-game profiles with suggestions |
| **Games** | Library, play time, saves, packages, KrakenMount, Disc (with a drive), backups, history |
| **File manager** | Folders of the console and the drives (NTFS too), search |
| **Payloads** | Running, saved and USB payloads, profiles, download payloads |
| **System** | Console, storage, network, diagnostics |
| **Profile** | Display name, profile picture, offline account, fake sign-in |
| **Log** | App events and the live kernel log |
| **Credits** | Thanks to the developers; plus the **manual** and **FAQ** in seven languages |

**On the controller (console browser):** L1 / R1 previous / next page · L2 / R2 scroll up / down · Mute twice: temperature and fan on the TV.

> [!WARNING]
> The interface has **no login**: every device on your home network can read and change things. Do not set up port forwarding to port 8086. To allow only the console's browser, set `bind_address` to `127.0.0.1`. Details in the [manual](docs/HANDBUCH.md#zugriff-und-sicherheit-im-heimnetz) and the [security policy](SECURITY.md).

## Documentation

| Document | Contents |
| --- | --- |
| [Manual](docs/HANDBUCH.md) | Usage in detail (German; also in the app, in seven languages) |
| [API](docs/API.md) | All endpoints and configuration fields |
| [Development](docs/ENTWICKLUNG.md) | Building, sending, troubleshooting, source layout |
| [Changes](CHANGELOG.md) | What changed in which version |
| [Decision log](docs/ERWEITERUNGEN.md) | Why things are built the way they are, what was measured |
| [Third-party parts](THIRD_PARTY_NOTICES.md) | Code taken over and its licences |
| [Contributing](CONTRIBUTING.md) · [Security](SECURITY.md) | Contributions and reporting vulnerabilities |

<details>
<summary><b>Building from source</b></summary>

You need the [PS5 payload SDK](https://github.com/EchoStretch/sdk/releases/tag/v0.52) **v0.52** with the start-up code for 14.42 (how to put it in: [docs/ENTWICKLUNG.md](docs/ENTWICKLUNG.md#bauen), in German); the build checks that it knows every firmware from 1.00 to 14.42 and stops otherwise. On Windows, Git Bash with GNU Make and LLVM 21 is enough:

```bash
tools/build-windows.sh
```

On Linux or WSL:

```bash
export PS5_PAYLOAD_SDK=$HOME/ps5sdk/sdk
make
```

The result is `PS5_Cooling_Center.elf`; `tools/make_starter.sh` builds the two tiles (needs WSL). Everything else is in [docs/ENTWICKLUNG.md](docs/ENTWICKLUNG.md).
</details>

## Legal notice and disclaimer

> [!CAUTION]
> **Not an official product, no piracy, no liability.** This project has no connection to the console's rights holders. It contains no games, no firmware and no third-party keys (only a publicly known key for self-built test packages, see THIRD_PARTY_NOTICES.md); dumping (Disc tab) only lets your own console decrypt the games installed on it, for a backup. By itself it only asks GitHub for a new version of the app (can be switched off); everything else from the internet comes only when you ask for it: payload lists with their files, app updates, the emulators' catalogue with its downloads, and a newer release of AMPR EMU NG. Modifying a console can cost you your warranty and account; the risk lies with whoever does it. The program is provided **without any warranty**.

<details>
<summary>Full text</summary>

> This section is general information, not legal advice. Anyone using the project is responsible for making sure that their use is permitted in their country and towards their contractual partners.

- **Not an official product.** "PlayStation", "PS5" and the related logos are trademarks of their respective owners. This project has no connection to them and is neither supported nor endorsed by them. All other names belong to their respective owners.
- **Your console, your responsibility.** The program only runs on a console its owner has modified. Modifying it may breach terms of use and lead to loss of warranty or a ban of the account or console, and in some countries to legal consequences. The risk lies with whoever modifies the console and uses this program.
- **No piracy.** This project is **not** meant to obtain, distribute or use pirated copies, and it does not support that. Copying, moving and converting only work on games already on your own console and are meant for backups of legitimately acquired games. Finding, splitting, installing and mounting packages from USB only work on packages you put on the console or a drive yourself; the app does not obtain any. Distributing copyrighted content is a criminal offence in most countries. There is no help with that here, not in issues either.
- **No third-party system files in the repository.** System libraries, firmware and proprietary SDK files are neither shipped nor accepted (see [CONTRIBUTING](CONTRIBUTING.md)). The 30 profile pictures were created by the author.
- **No warranty, no liability.** The program interferes with the console's fan control and system functions. It is provided as is, **without any warranty** (GNU GPL, sections 15 and 16). The author is not liable for damage to consoles, data or accounts. A dusty console cools worse, however the fan is driven.
- **Privacy.** History, log and settings stay on the console in `/data/PS5-Cooling-Center/`. The app sends none of this to the internet; the search for a new version only asks GitHub for the latest release. In the browser, the "Credits" page loads the small icon from github.com once to see whether the browser has internet; only then are the links clickable.
- **Third-party projects** are under their own licences, see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
</details>

## Contributing and reporting bugs

Bugs and wishes are welcome as an [issue](../../issues), with console model, firmware, version and the exported log ("Log" page). Contributions: [CONTRIBUTING.md](CONTRIBUTING.md). Please report security vulnerabilities as described in [SECURITY.md](SECURITY.md).

## Credits and acknowledgements

This project stands on the shoulders of the PS5 homebrew community. **Thank you!** A very special thank you to **[Gezine](https://github.com/Gezine)**: without Gezine's work no homebrew would run on many consoles, and so neither would this app.

<details>
<summary><b>Platform and tools</b></summary>

- **John Törnblom and all contributors to [ps5-payload-dev](https://github.com/ps5-payload-dev)**: the [PS5 payload SDK](https://github.com/ps5-payload-dev/sdk), the payload loader [elfldr](https://github.com/ps5-payload-dev/elfldr), [klogsrv](https://github.com/ps5-payload-dev/klogsrv), [ftpsrv](https://github.com/ps5-payload-dev/ftpsrv), [websrv](https://github.com/ps5-payload-dev/websrv) and [OffAct](https://github.com/ps5-payload-dev/offact) (offline account activation, ported to C).
- **The kstuff developers**: [sleirsgoevy](https://github.com/sleirsgoevy), [EchoStretch](https://github.com/EchoStretch) and [drakmor](https://github.com/drakmor) ([kstuff-lite](https://github.com/EchoStretch/kstuff-lite)). Without kstuff there would be no access to the fan controller.
</details>

<details>
<summary><b>Code from other projects (ported or included)</b></summary>

- **[gasb07](https://github.com/gasb07), [PS4Mount](https://github.com/gasb07/ps4mount)** (GPL-3.0): PS4 fake PKGs without installing; the PS4 support in Kraken Mount (0.5.0 and later) is ported from ps4mount.
- **[RenanGBarreto](https://github.com/RenanGBarreto), [rdmrocha](https://github.com/rdmrocha) and the contributors to [MkPFS](https://github.com/PSBrew/MkPFS)** ([PSBrew](https://github.com/PSBrew), GPL-3.0): exFAT, PFS and PFSC images.
- **[SvenGDK](https://github.com/SvenGDK), [UFS2Tool](https://github.com/SvenGDK/UFS2Tool)** (BSD-2-Clause): the model for the UFS2/ffpkg writer.
- **[drakmor](https://github.com/drakmor)**: [ampr_emu](https://github.com/drakmor/ampr_emu) (LZ4 asset packs, APR-EMU), [pgo_stub](https://github.com/drakmor/pgo_stub) and [dlc_emu](https://github.com/drakmor/dlc_emu) (embedded builds, GPL-3.0).
- **[quer3q](https://github.com/quer3q)** (GPL-3.0-or-later): [AMPR EMU NG](https://github.com/quer3q/ampr-emu-ng), a further development of ampr_emu that also reads zstd packs (0.5.4 and 0.5.3 embedded, newer ones on request); [Kraken Mount](https://github.com/quer3q/kraken-mount), the program behind the “KrakenMount” tab (embedded is the release 0.6.5, which contains six fixes from this project, with a few bytes patched to run next to ShadowMountPlus); [Dump Forge](https://github.com/quer3q/ps5-dump-forge), the engine of FPKG and of packing while converting (embedded as an own build of 0.7.3 that also writes PS4 packages, with its texts changed: see THIRD_PARTY_NOTICES.md). The app's zstd packs and fake signing follow their formats.
- **BlackBearReloaded, [ProsperoStore](https://prosperostore.net)** (GPL-3.0-or-later): the model for the “Emulators” area (catalog, signature and archive rules, rewritten in C); its catalog is used there. **[Monocypher](https://monocypher.org/)** (BSD-2-Clause/CC0) checks the signature, **[miniz](https://github.com/richgel999/miniz)** (MIT) unpacks. The emulators belong to their developers.
- **BlackBearReloaded, ps5-homebrew-ui, ps5-opengl and ps5-native-app-boilerplate** (GPL-3.0): the fullscreen app is built on ps5-homebrew-ui (from the preserved copy by [JMUtechnologies](https://github.com/JMUtechnologies/ps5-homebrew-ui)), the browser tile after the boilerplate.
- **[itsPLK](https://github.com/itsPLK), [ps5-pkg-manager](https://github.com/itsPLK/ps5-pkg-manager)** (GPL-3.0): package layout and the install flow (own code after this model).
- **[phantomptr](https://github.com/phantomptr), [ps5upload](https://github.com/phantomptr/ps5upload)** (GPL-3.0): profile function and profile picture format; the way a USB drive's temperature is read (SCSI LOG SENSE page 0x0D).
- **[EchoStretch](https://github.com/EchoStretch) and slopmaster33, [ps5-app-dumper](https://github.com/EchoStretch/ps5-app-dumper)** 2.10 (GPL-3.0-or-later): the basis of dumping in the Disc tab, taken over and rewritten for the app (with the self pager by [idlesauce](https://github.com/idlesauce), SELF structures after Cryptogenic's PS5-SELF-Decrypter).
- **slopmaster33, webhb** (GPL-3.0): QR encoder.
- **[danthespal](https://github.com/danthespal), [MkPFS.CSharp](https://github.com/danthespal/MkPFS.CSharp)** (GPL-3.0): the four tested LZ4 profiles (ASTRO BOT, EA Sports UFC 6, Insomniac engine, Unity engine), embedded unchanged.
- **[Knutwurst](https://github.com/knutwurst), [PatchDL](https://github.com/knutwurst/ps5-patchdl)** (GPL-3.0): the app's own name resolution and HTTPS fetch (for the downloads from GitHub).
- **[abcde6543](https://github.com/abcde6543), [PS5-NTFS-BROWSER](https://github.com/abcde6543/PS5-NTFS-BROWSER)** (GPL-3.0-or-later): the NTFS driver (reading and writing) behind NTFS drives in the file manager, built in (v1.4.0) with added checks, a write cache and journal handling.
- **[BearSSL](https://bearssl.org/)** 0.6 (Thomas Pornin, MIT): TLS for the downloads from GitHub.
- **[Eric Biggers](https://github.com/ebiggers), [libdeflate](https://github.com/ebiggers/libdeflate)** (MIT) · **[Dave Gamble](https://github.com/DaveGamble), [cJSON](https://github.com/DaveGamble/cJSON)** (MIT) · **[LZ4](https://github.com/lz4/lz4)** (BSD-2-Clause) · **[zstd](https://github.com/facebook/zstd)** (BSD-3-Clause) · **[SQLite](https://sqlite.org/)** (public domain) · **stb_image** (Sean Barrett, public domain or MIT; fullscreen app).
</details>

<details>
<summary><b>Working together, knowledge and inspiration</b></summary>

- **[drakmor](https://github.com/drakmor)**: [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus) (mounting, moving, unpacking games; the app ejects USB drives without ShadowMountPlus with a port of its USB eject, GPL-3.0) and [ps5-hwinfo](https://github.com/drakmor/ps5-hwinfo) (power rails, clocks).
- **V-10, [exFAT2AMPR](https://github.com/exFAT2AMPR/exfat2ampr)**: the list for "Automatic", recording for profile creation, upkeep of the game plugins.
- **theghostonline (Husam Osman), PS5 LZ4 Compression**: files that must stay loose when packing, permissions 0777, repair while checking the packs, choice of the tested profiles.
- **[kerrdec97](https://github.com/kerrdec97), [exFAT Image Builder](https://github.com/kerrdec97/ps5-exfat-builder)**: parameters for `.ffpkg` images.
- **[itsPLK](https://github.com/itsPLK)**: [ps5-unified-autoloader](https://github.com/itsPLK/ps5-unified-autoloader) and [Payload Manager](https://github.com/itsPLK/ps5-payload-manager) (model and list for “Download payloads”, [ps5-payloads-mirror](https://github.com/itsPLK/ps5-payloads-mirror)).
- **[StonedModder](https://github.com/StonedModder), [ps-game-state-lib](https://github.com/StonedModder/ps-game-state-lib)** (MIT): detecting the running game.
- **[ItsBlurf](https://github.com/ItsBlurf), [BFpilot](https://github.com/ItsBlurf/BFpilot)** (MIT): the model for fullscreen in the console’s browser (how the size of a card in the console’s menu is found and changed); the idea comes from [owendswang](https://github.com/owendswang/ps5-web-browser-fullscreen). Also the model for bookmarks, “Enter path”, “New text file”, the picture view, downloading a selection, “Results”, “Largest files”, opening payloads, packages and NTFS images, extracting archives and network shares in the file manager (written anew).
- **[Igor Pavlov](https://www.7-zip.org/sdk.html), LZMA SDK (7-Zip)** (public domain): the decoders for 7z archives in the file manager.
- **[Ronnie Sahlberg](https://github.com/sahlberg/libsmb2), libsmb2** (LGPL-2.1-or-later): reads network shares in the file manager, with additions from BFpilot.
- **[earthonion](https://github.com/earthonion), [Garlic SaveMgr](https://github.com/earthonion/garlic-savemgr)**: model for carrying saved data to another console (format of the ZIP file with `chives.json`, the way through the console’s own mounting); the code of this app is newly written. Also np-fake-signin 1.3, embedded unchanged for the fake sign-in.
- **[etaHEN](https://github.com/etaHEN/etaHEN)** and **[onionHEN](https://github.com/aydencharles/onionHEN)**: system calls, readings, frame rate.
- **[Soniciso](https://git.etawen.dev/soniciso), [Elf Arsenal](https://git.etawen.dev/soniciso/elf-arsenal)**: the model for many features (code rewritten each time).
- **BestPig, [BackPork](https://github.com/BestPig/BackPork)**: the principle of replacement libraries.
- **Juma Sayeh and Osama Abualia, PS5 Game Compressor**: ideas for checking and converting (all rewritten; its source carries no licence).
- **PS4FFPFSC** 0.2.9 (GPL-3.0-or-later): model for what a PS4 game folder needs to become an image (rewritten in C).
- **Transmission for the PS5** (GPL-3.0-or-later): model for two safeguards when ejecting (who still has files open on the drive, an eject that did not come back).
- **[Daniel Nylander](https://github.com/yeager)**: the Swedish translation of the web interface.
- **Linux driver `hid-playstation`** (DualSense battery level) · **Xbox 360 DashLaunch** (the idea of quiet regulation) · **ps-disc-detect** (model for the Disc tab).
</details>

<details>
<summary><b>Thanks to the community</b></summary>

Their code is not in this app, but without their shared work the scene would not exist as it does: [owendswang](https://github.com/owendswang), [LightningMods](https://github.com/LightningMods), [Andy Nguyen / TheFloW](https://github.com/TheOfficialFloW), [Specter](https://github.com/Cryptogenic), [ChendoChap](https://github.com/ChendoChap), [flatz](https://github.com/flatz), [Al Azif](https://github.com/Al-Azif), [zecoxao](https://github.com/zecoxao), [ArkSama](https://github.com/ArkSama), [nexgen999](https://github.com/nexgen999), [matem6](https://github.com/matem6), [Phoenixx1202](https://github.com/Phoenixx1202), [SiSTR0](https://github.com/SiSTR0) – and everyone else who contributes with code, tests, guides or answers. In the app, all of them are listed with a picture on the "Credits" page.
</details>

If you are missing here or described wrongly, please let me know and the list will gladly be extended.

## License

Copyright © 2026 strongt1me · **GNU General Public License v3.0 or later**, see [LICENSE](LICENSE). Up to 1.45.1 the project was MIT; from 1.46.0 it is GPL-3.0-or-later because parts are taken from GPL projects (details in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)).

<sub>This README is also available in [Deutsch](README.de.md), [Italiano](README.it.md), [Español](README.es.md), [Français](README.fr.md), [Русский](README.ru.md) and [Svenska](README.sv.md). The manual and FAQ come with every release in all seven languages.</sub>
