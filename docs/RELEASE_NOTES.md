# PS5 Cooling & System Center – Pro v2.1.0

## Highlights
- **DLC as packages of their own.** When a game is converted to FPKG, the dialog lists the DLC its `dlc_emu.ini` names (with data or licence only), none chosen from the factory. For each one you tick, Dump Forge 0.6.1 builds its own `<content-ID>.pkg` next to the game's package once that is finished and checked – ready to install under "Packages". A failed DLC package never touches the game's package, and "Original afterwards" then leaves the original where it is. Kraken Mount does not need them. Web and fullscreen.
- **Upload queue in the file manager (web).** Every selection becomes an entry: files, a folder, or several folders dragged in. Entries run one after the other, each with its own target; waiting ones can be removed, the running one or all cancelled; total progress, speed and time left on top. What already exists at the target is skipped without being sent, and a busy console is waited for instead of failing the entry.
- **Kraken Mount 0.4.3 and Dump Forge 0.6.1** built in. Kraken Mount's new "Fan" tab is switched off in the app's copy, so it cannot fight the app's fan control.

## What's new
- Payload profiles: a payload sent right after elfldr no longer fails because the loader is restarting – the app retries for up to 5 s (as Payload Manager 0.6.4 does).
- FAQ: "Which profile suits my game?" in all seven languages. `tools/cooling_thresholds.py` checks the thresholds of the profile suggestions against real sessions.

## Fixes
A full check of the app (seven independent reviews, fan simulation, REA binary checks, live reads on both consoles), then a second round on everything that changed:
- **Fan:** starting the app during a game, or the watchdog letting go, no longer sends the fan to full speed for about 20 s (simulation: 37 % instead of 99 %, 57 % instead of 92 %). Automatic mode starts from the console's own setting. The watchdog's own writes no longer count as "the console changed the setting", and a failing write is logged once instead of every 5 s.
- **Kernel log page:** lines could disappear without the gap note when the last read ended inside a repeating message. The app itself no longer writes three lines into the kernel log every 5 s, and "Who holds the drive?" no longer fills it with refusals on firmware 12.00.
- **Upload:** the next file of the queue no longer gets "a file is already being uploaded"; NTFS folders with adjusted names are filled correctly; a file in place of a folder stops the entry with its reason; the "Name already exists" window waits until no other window is open; empty files show 0 B.
- **Convert / DLC:** Dump Forge is stopped properly when a DLC job hangs; image games count their DLC size; FAT32 checks the game's package alone; an own Dump Forge older than 0.6.1 is refused for DLC; the DLC list is read exactly as Dump Forge reads it.
- **Packages:** an install error the app does not know says so, and the log only says "attempt 1 of 3" when another attempt really follows.
- **Fullscreen:** warnings in the check before converting may take four lines and end in "…" when cut.

## Notes
- **On the console:** the Slim ran this state (with the version number of 2.0.0): every page opens without errors, the kernel log no longer gets lines from the app every 5 s, "Who holds the drive?" no longer floods it, and uploads, the new upload check and the answer for an existing folder work on the real drive. No game on the test console has DLC in its `dlc_emu.ini`, so building DLC packages was tested on the PC only.
- **Tested on the PC:** 51 host tests with the fan simulation (new: kernel-log reader), 406 tests of the fullscreen app, the upload queue in 15 scenarios against test servers, three rounds of independent review.
- Send the new ELF to port 9021 and copy the tiles FAKE86921 and FAKE86922 from this release again (the fullscreen app must be closed for that). After that, reload an open web page once.

## Downloads
| File | What it is for |
|---|---|
| `PS5_Cooling_System_Center_v2.1.0.elf` | The main program (send it to port 9021) |
| `FAKE86921.zip` | Fullscreen tile: copy the folder to `/data/homebrew/` |
| `FAKE86922.zip` | Browser tile: copy the folder to `/data/homebrew/` |
| `LIESMICH.txt` | Instructions (German) |
| `payload-manager.json` | List for itsPLK's Payload Manager: enter `https://github.com/strongt1me/ps5-cooling-system-center-pro/releases/latest/download/payload-manager.json` as the source, and it downloads the app from GitHub (with a SHA-256 check) |

## Thanks
To everyone whose work is in the app or makes it possible – the full list is in the app under "Credits" or Profile → Thanks. Especially **quer3q** for Kraken Mount, Dump Forge (and its DLC packages) and AMPR EMU NG, **drakmor** for ShadowMountPlus, **abcde6543** for PS5-NTFS-BROWSER, **gasb07** for PS4Mount, **itsPLK** for the Payload Manager and the payload mirror, and **John Törnblom** and the contributors of the PS5 payload SDK.

**Full Changelog**: https://github.com/strongt1me/ps5-cooling-system-center-pro/compare/v2.0.0...v2.1.0
